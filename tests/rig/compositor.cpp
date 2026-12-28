// A headless Wayland compositor with one simulated mouse and one simulated pen.
//
// Xwayland connects to it like it would to KWin or Mutter and creates its real
// "xwayland-tablet stylus" device. Commands arrive on stdin, one per line, and
// map one to one onto protocol events, so a test can replay the exact sequence
// a desktop compositor sends, including the ones that omit a release.
//
//   ptr enter X Y | ptr leave | ptr motion X Y | ptr button CODE 0|1 | ptr wheel STEPS
//   pen in | out | motion X Y | pressure N | tilt X Y | down | up
//       | button CODE 0|1 | frame          (same for "eraser")
//   sleep MS | quit
//
// Several commands can share a line, separated by ";". They are then flushed
// together. Every line is answered with "ok" or "error".
#include "relative-pointer-protocol.h"
#include "tablet-protocol.h"
#include "xdg-shell-protocol.h"

#include <wayland-server.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

namespace {

struct Surface {
    wl_resource *buffer = nullptr, *xdg = nullptr, *toplevel = nullptr;
    bool configured = false;
};

struct Tool {
    std::string name;
    zwp_tablet_tool_v2_type type;
    wl_resource *resource;
};

wl_display *display;
wl_resource *mainSurface, *pointer, *relativePointer, *tablet;
wl_fixed_t pointerX, pointerY;
Tool tools[] = {{"pen", ZWP_TABLET_TOOL_V2_TYPE_PEN, nullptr}, {"eraser", ZWP_TABLET_TOOL_V2_TYPE_ERASER, nullptr}};

uint32_t now()
{
    using namespace std::chrono;
    return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void destroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

/// Stands in for every request that has no effect here, whatever its arguments are.
template <class... Arguments>
void ignore(Arguments...)
{
}

/// Creates the object that a client asked for.
wl_resource *create(wl_client *client, const wl_interface &type, int version, uint32_t id, const void *requests,
                    void *data = nullptr, wl_resource_destroy_func_t gone = nullptr)
{
    wl_resource *resource = wl_resource_create(client, &type, version, id);
    wl_resource_set_implementation(resource, requests, data, gone);
    return resource;
}

Surface *surfaceOf(wl_resource *resource)
{
    return static_cast<Surface *>(wl_resource_get_user_data(resource));
}

// Surfaces. Nothing is drawn. Buffers are returned at once.

void attach(wl_client *, wl_resource *resource, wl_resource *buffer, int32_t, int32_t)
{
    surfaceOf(resource)->buffer = buffer;
}

void requestFrame(wl_client *client, wl_resource *, uint32_t id)
{
    wl_resource *callback = wl_resource_create(client, &wl_callback_interface, 1, id);
    wl_callback_send_done(callback, now());
    wl_resource_destroy(callback);
}

void commit(wl_client *, wl_resource *resource)
{
    Surface *surface = surfaceOf(resource);
    if (surface->buffer)
        wl_buffer_send_release(surface->buffer);
    surface->buffer = nullptr;
    if (surface->toplevel && !surface->configured) {
        wl_array states;
        wl_array_init(&states);
        surface->configured = true;
        xdg_toplevel_send_configure(surface->toplevel, 0, 0, &states);
        xdg_surface_send_configure(surface->xdg, wl_display_next_serial(display));
        mainSurface = resource;
    }
}

void surfaceGone(wl_resource *resource)
{
    if (mainSurface == resource)
        mainSurface = nullptr;
    delete surfaceOf(resource);
}

// Assigned by name, because newer versions of Wayland append requests that no client of version 4 can send.
const auto surfaceRequests = [] {
    struct wl_surface_interface requests = {};
    requests.destroy = destroy;
    requests.attach = attach;
    requests.damage = ignore;
    requests.frame = requestFrame;
    requests.set_opaque_region = ignore;
    requests.set_input_region = ignore;
    requests.commit = commit;
    requests.set_buffer_transform = ignore;
    requests.set_buffer_scale = ignore;
    requests.damage_buffer = ignore;
    return requests;
}();
const struct wl_region_interface regionRequests = {destroy, ignore, ignore};

void createSurface(wl_client *client, wl_resource *compositor, uint32_t id)
{
    create(client, wl_surface_interface, wl_resource_get_version(compositor), id, &surfaceRequests, new Surface, surfaceGone);
}

void createRegion(wl_client *client, wl_resource *, uint32_t id)
{
    create(client, wl_region_interface, 1, id, &regionRequests);
}

const auto compositorRequests = [] {
    struct wl_compositor_interface requests = {};
    requests.create_surface = createSurface;
    requests.create_region = createRegion;
    return requests;
}();

// The single rootful Xwayland window.

const struct xdg_toplevel_interface toplevelRequests = {destroy, ignore, ignore, ignore, ignore, ignore, ignore,
                                                        ignore, ignore, ignore, ignore, ignore, ignore, ignore};

void getToplevel(wl_client *client, wl_resource *xdgSurface, uint32_t id)
{
    surfaceOf(xdgSurface)->toplevel =
        create(client, xdg_toplevel_interface, wl_resource_get_version(xdgSurface), id, &toplevelRequests);
}

const struct xdg_surface_interface xdgSurfaceRequests = {destroy, getToplevel, ignore, ignore, ignore};

void getXdgSurface(wl_client *client, wl_resource *shell, uint32_t id, wl_resource *resource)
{
    Surface *surface = surfaceOf(resource);
    surface->xdg = create(client, xdg_surface_interface, wl_resource_get_version(shell), id, &xdgSurfaceRequests, surface);
}

const struct xdg_wm_base_interface shellRequests = {destroy, ignore, getXdgSurface, ignore};

// Mouse

const struct wl_pointer_interface pointerRequests = {ignore, destroy};

void getPointer(wl_client *client, wl_resource *seat, uint32_t id)
{
    pointer = create(client, wl_pointer_interface, wl_resource_get_version(seat), id, &pointerRequests);
}

const struct zwp_relative_pointer_v1_interface relativePointerRequests = {destroy};

/// Every desktop has this. Xwayland then uses another device for the mouse.
void getRelativePointer(wl_client *client, wl_resource *manager, uint32_t id, wl_resource *)
{
    relativePointer = create(client, zwp_relative_pointer_v1_interface, wl_resource_get_version(manager), id, &relativePointerRequests);
}

const struct zwp_relative_pointer_manager_v1_interface relativeManagerRequests = {destroy, getRelativePointer};

const struct wl_seat_interface seatRequests = {getPointer, ignore, ignore, destroy};

// Tablet

const struct zwp_tablet_tool_v2_interface toolRequests = {ignore, destroy};
const struct zwp_tablet_v2_interface tabletRequests = {destroy};
const struct zwp_tablet_seat_v2_interface tabletSeatRequests = {destroy};

void getTabletSeat(wl_client *client, wl_resource *manager, uint32_t id, wl_resource *)
{
    const int version = wl_resource_get_version(manager);
    wl_resource *seat = create(client, zwp_tablet_seat_v2_interface, version, id, &tabletSeatRequests);
    tablet = create(client, zwp_tablet_v2_interface, version, 0, &tabletRequests);
    zwp_tablet_seat_v2_send_tablet_added(seat, tablet);
    zwp_tablet_v2_send_name(tablet, "Simulated Pen Display");
    zwp_tablet_v2_send_id(tablet, 0x256c, 0x6d);
    zwp_tablet_v2_send_done(tablet);
    for (Tool &tool : tools) {
        tool.resource = create(client, zwp_tablet_tool_v2_interface, version, 0, &toolRequests);
        zwp_tablet_seat_v2_send_tool_added(seat, tool.resource);
        zwp_tablet_tool_v2_send_type(tool.resource, tool.type);
        zwp_tablet_tool_v2_send_capability(tool.resource, ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE);
        zwp_tablet_tool_v2_send_capability(tool.resource, ZWP_TABLET_TOOL_V2_CAPABILITY_TILT);
        zwp_tablet_tool_v2_send_done(tool.resource);
    }
}

const struct zwp_tablet_manager_v2_interface tabletManagerRequests = {getTabletSeat, destroy};

// Globals

template <const wl_interface &Type, const auto &Requests>
void bind(wl_client *client, void *, uint32_t version, uint32_t id)
{
    create(client, Type, version, id, &Requests);
}

void bindSeat(wl_client *client, void *, uint32_t version, uint32_t id)
{
    wl_resource *seat = create(client, wl_seat_interface, version, id, &seatRequests);
    wl_seat_send_capabilities(seat, WL_SEAT_CAPABILITY_POINTER);
    if (version >= WL_SEAT_NAME_SINCE_VERSION)
        wl_seat_send_name(seat, "rig");
}

void bindOutput(wl_client *client, void *, uint32_t version, uint32_t id)
{
    wl_resource *output = create(client, wl_output_interface, version, id, nullptr);
    wl_output_send_geometry(output, 0, 0, 340, 190, 0, "Rig", "Virtual", 0);
    wl_output_send_mode(output, WL_OUTPUT_MODE_CURRENT, 1920, 1080, 60000);
    wl_output_send_scale(output, 1);
    wl_output_send_done(output);
}

// Commands

bool runMouse(const std::string &what, double a, double b)
{
    const wl_fixed_t x = wl_fixed_from_double(a), y = wl_fixed_from_double(b);
    if (what == "enter")
        wl_pointer_send_enter(pointer, wl_display_next_serial(display), mainSurface, x, y);
    else if (what == "leave")
        wl_pointer_send_leave(pointer, wl_display_next_serial(display), mainSurface);
    else if (what == "motion") {
        wl_pointer_send_motion(pointer, now(), x, y);
        if (relativePointer)
            zwp_relative_pointer_v1_send_relative_motion(relativePointer, 0, now() * 1000, x - pointerX, y - pointerY, x - pointerX, y - pointerY);
    } else if (what == "button")
        wl_pointer_send_button(pointer, wl_display_next_serial(display), now(), uint32_t(a), uint32_t(b));
    else if (what == "wheel")
        wl_pointer_send_axis(pointer, now(), WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_double(15 * a)),
            wl_pointer_send_axis_discrete(pointer, WL_POINTER_AXIS_VERTICAL_SCROLL, int32_t(a));
    else
        return false;
    if (what == "enter" || what == "motion")
        pointerX = x, pointerY = y;
    if (wl_resource_get_version(pointer) >= WL_POINTER_FRAME_SINCE_VERSION)
        wl_pointer_send_frame(pointer);
    return true;
}

bool runTool(wl_resource *tool, const std::string &what, double a, double b)
{
    const wl_fixed_t x = wl_fixed_from_double(a), y = wl_fixed_from_double(b);
    if (what == "in")
        zwp_tablet_tool_v2_send_proximity_in(tool, wl_display_next_serial(display), tablet, mainSurface);
    else if (what == "out")
        zwp_tablet_tool_v2_send_proximity_out(tool);
    else if (what == "motion")
        zwp_tablet_tool_v2_send_motion(tool, x, y);
    else if (what == "pressure")
        zwp_tablet_tool_v2_send_pressure(tool, uint32_t(a));
    else if (what == "tilt")
        zwp_tablet_tool_v2_send_tilt(tool, x, y);
    else if (what == "down")
        zwp_tablet_tool_v2_send_down(tool, wl_display_next_serial(display));
    else if (what == "up")
        zwp_tablet_tool_v2_send_up(tool);
    else if (what == "button")
        zwp_tablet_tool_v2_send_button(tool, wl_display_next_serial(display), uint32_t(a), uint32_t(b));
    else if (what == "frame")
        zwp_tablet_tool_v2_send_frame(tool, now());
    else
        return false;
    return true;
}

bool run(const std::string &command)
{
    std::istringstream words(command);
    std::string who, what;
    double a = 0, b = 0;
    if (!(words >> who))
        return true;
    if (who == "quit")
        std::exit(0);
    if (who == "sleep") {
        words >> a;
        wl_display_flush_clients(display);
        std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(a));
        return true;
    }
    words >> what >> a >> b;
    if (!mainSurface)
        return false;
    if (who == "ptr")
        return pointer && runMouse(what, a, b);
    for (const Tool &tool : tools)
        if (who == tool.name)
            return tool.resource && runTool(tool.resource, what, a, b);
    return false;
}

/// Standard input is readable.
int readCommands(int, uint32_t, void *)
{
    do {
        std::string line, command;
        if (!std::getline(std::cin, line))
            std::exit(0);
        bool ok = true;
        for (std::istringstream commands(line); std::getline(commands, command, ';');)
            ok = run(command) && ok;
        wl_display_flush_clients(display);
        std::cout << (ok ? "ok" : "error") << std::endl;
    } while (std::cin.rdbuf()->in_avail() > 0); // Lines that arrived together do not make it readable again.
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    std::ios::sync_with_stdio(false);
    display = wl_display_create();
    if (argc != 2 || wl_display_add_socket(display, argv[1]))
        return 1;
    wl_display_init_shm(display);
    wl_global_create(display, &wl_compositor_interface, 4, nullptr, bind<wl_compositor_interface, compositorRequests>);
    wl_global_create(display, &wl_output_interface, 2, nullptr, bindOutput);
    wl_global_create(display, &xdg_wm_base_interface, 1, nullptr, bind<xdg_wm_base_interface, shellRequests>);
    wl_global_create(display, &wl_seat_interface, 5, nullptr, bindSeat);
    wl_global_create(display, &zwp_relative_pointer_manager_v1_interface, 1, nullptr,
                     bind<zwp_relative_pointer_manager_v1_interface, relativeManagerRequests>);
    wl_global_create(display, &zwp_tablet_manager_v2_interface, 1, nullptr,
                     bind<zwp_tablet_manager_v2_interface, tabletManagerRequests>);
    wl_event_loop_add_fd(wl_display_get_event_loop(display), 0, WL_EVENT_READABLE, readCommands, nullptr);
    std::cout << "ready" << std::endl;
    wl_display_run(display);
    return 0;
}
