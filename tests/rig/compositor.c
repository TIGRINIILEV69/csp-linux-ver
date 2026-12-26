/* A headless Wayland compositor with one simulated mouse and one simulated pen.
 *
 * Xwayland connects to it like it would to KWin or Mutter and creates its real
 * "xwayland-tablet stylus" device. Commands arrive on stdin, one per line, and
 * map one to one onto protocol events, so a test can replay the exact sequence
 * a desktop compositor sends, including the ones that omit a release.
 *
 *   ptr enter X Y | ptr leave | ptr motion X Y | ptr button CODE 0|1
 *   pen in | out | motion X Y | pressure N | tilt X Y | down | up
 *       | button CODE 0|1 | frame          (same for "eraser")
 *   sleep MS | quit
 *
 * Several commands can share a line, separated by ";". They are then flushed
 * together. Every line is answered with "ok". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server.h>
#include "xdg-shell-protocol.h"
#include "tablet-protocol.h"

static struct wl_display *display;
static struct wl_resource *main_surface, *pointer, *tablet;
static struct tool {
    const char *name;
    int type;
    struct wl_resource *resource;
} tools[] = {{"pen", ZWP_TABLET_TOOL_V2_TYPE_PEN}, {"eraser", ZWP_TABLET_TOOL_V2_TYPE_ERASER}};

static uint32_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void destroy(struct wl_client *c, struct wl_resource *r) {wl_resource_destroy(r);}
static void ignore() {}

/* Surfaces. Nothing is drawn. Buffers are returned at once. */
struct surface {struct wl_resource *buffer, *xdg, *toplevel; int configured;};

static void surface_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buffer, int32_t x, int32_t y) {
    ((struct surface *)wl_resource_get_user_data(r))->buffer = buffer;
}
static void surface_frame(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *callback = wl_resource_create(c, &wl_callback_interface, 1, id);
    wl_callback_send_done(callback, now());
    wl_resource_destroy(callback);
}
static void surface_commit(struct wl_client *c, struct wl_resource *r) {
    struct surface *s = wl_resource_get_user_data(r);
    if (s->buffer) wl_buffer_send_release(s->buffer);
    s->buffer = NULL;
    if (s->toplevel && !s->configured) {
        struct wl_array states;
        wl_array_init(&states);
        s->configured = 1;
        xdg_toplevel_send_configure(s->toplevel, 0, 0, &states);
        xdg_surface_send_configure(s->xdg, wl_display_next_serial(display));
        main_surface = r;
    }
}
static const struct wl_surface_interface surface_impl = {
    .destroy = destroy, .attach = surface_attach, .damage = ignore, .frame = surface_frame,
    .set_opaque_region = ignore, .set_input_region = ignore, .commit = surface_commit,
    .set_buffer_transform = ignore, .set_buffer_scale = ignore, .damage_buffer = ignore, .offset = ignore,
};
static void surface_gone(struct wl_resource *r) {
    if (main_surface == r) main_surface = NULL;
    free(wl_resource_get_user_data(r));
}
static const struct wl_region_interface region_impl = {.destroy = destroy, .add = ignore, .subtract = ignore};
static void create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *s = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s, &surface_impl, calloc(1, sizeof(struct surface)), surface_gone);
}
static void create_region(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    wl_resource_set_implementation(wl_resource_create(c, &wl_region_interface, 1, id), &region_impl, NULL, NULL);
}
static const struct wl_compositor_interface compositor_impl = {create_surface, create_region};

/* The single rootful Xwayland window. */
static const struct xdg_toplevel_interface toplevel_impl = {
    destroy, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore, ignore};
static void get_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct surface *s = wl_resource_get_user_data(r);
    s->toplevel = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->toplevel, &toplevel_impl, NULL, NULL);
}
static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = destroy, .get_toplevel = get_toplevel, .get_popup = ignore,
    .set_window_geometry = ignore, .ack_configure = ignore,
};
static void get_xdg_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface) {
    struct surface *s = wl_resource_get_user_data(surface);
    s->xdg = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->xdg, &xdg_surface_impl, s, NULL);
}
static const struct xdg_wm_base_interface shell_impl = {destroy, ignore, get_xdg_surface, ignore};

/* Mouse */
static const struct wl_pointer_interface pointer_impl = {ignore, destroy};
static void get_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    pointer = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(pointer, &pointer_impl, NULL, NULL);
}
static const struct wl_seat_interface seat_impl = {get_pointer, ignore, ignore, destroy};

/* Tablet */
static const struct zwp_tablet_tool_v2_interface tool_impl = {ignore, destroy};
static const struct zwp_tablet_v2_interface tablet_impl = {destroy};
static const struct zwp_tablet_seat_v2_interface tablet_seat_impl = {destroy};
static void get_tablet_seat(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat) {
    int v = wl_resource_get_version(r);
    struct wl_resource *ts = wl_resource_create(c, &zwp_tablet_seat_v2_interface, v, id);
    wl_resource_set_implementation(ts, &tablet_seat_impl, NULL, NULL);
    tablet = wl_resource_create(c, &zwp_tablet_v2_interface, v, 0);
    wl_resource_set_implementation(tablet, &tablet_impl, NULL, NULL);
    zwp_tablet_seat_v2_send_tablet_added(ts, tablet);
    zwp_tablet_v2_send_name(tablet, "Simulated Pen Display");
    zwp_tablet_v2_send_id(tablet, 0x256c, 0x6d);
    zwp_tablet_v2_send_done(tablet);
    for (unsigned i = 0; i < 2; ++i) {
        struct wl_resource *t = tools[i].resource = wl_resource_create(c, &zwp_tablet_tool_v2_interface, v, 0);
        wl_resource_set_implementation(t, &tool_impl, NULL, NULL);
        zwp_tablet_seat_v2_send_tool_added(ts, t);
        zwp_tablet_tool_v2_send_type(t, tools[i].type);
        zwp_tablet_tool_v2_send_capability(t, ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE);
        zwp_tablet_tool_v2_send_capability(t, ZWP_TABLET_TOOL_V2_CAPABILITY_TILT);
        zwp_tablet_tool_v2_send_done(t);
    }
}
static const struct zwp_tablet_manager_v2_interface tablet_manager_impl = {get_tablet_seat, destroy};

static void bind_simple(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    const struct wl_interface *type = data;
    struct wl_resource *r = wl_resource_create(c, type, version, id);
    if (type == &wl_compositor_interface) wl_resource_set_implementation(r, &compositor_impl, NULL, NULL);
    if (type == &xdg_wm_base_interface) wl_resource_set_implementation(r, &shell_impl, NULL, NULL);
    if (type == &zwp_tablet_manager_v2_interface) wl_resource_set_implementation(r, &tablet_manager_impl, NULL, NULL);
    if (type == &wl_seat_interface) {
        wl_resource_set_implementation(r, &seat_impl, NULL, NULL);
        wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER);
        if (version >= 2) wl_seat_send_name(r, "rig");
    }
    if (type == &wl_output_interface) {
        wl_output_send_geometry(r, 0, 0, 340, 190, 0, "Rig", "Virtual", 0);
        wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT, 1920, 1080, 60000);
        wl_output_send_scale(r, 1);
        wl_output_send_done(r);
    }
}

static int run(char *line) {
    char who[16] = "", what[16] = "";
    double a = 0, b = 0;
    struct wl_resource *t = NULL;
    int count = sscanf(line, "%15s %15s %lf %lf", who, what, &a, &b);
    if (count < 1) return 1;
    if (!strcmp(who, "quit")) exit(0);
    if (!strcmp(who, "sleep")) {wl_display_flush_clients(display); usleep(1000 * atoi(what)); return 1;}
    if (!strcmp(who, "ptr") && pointer && main_surface) {
        if (!strcmp(what, "enter"))
            wl_pointer_send_enter(pointer, wl_display_next_serial(display), main_surface,
                                  wl_fixed_from_double(a), wl_fixed_from_double(b));
        else if (!strcmp(what, "leave")) wl_pointer_send_leave(pointer, wl_display_next_serial(display), main_surface);
        else if (!strcmp(what, "motion"))
            wl_pointer_send_motion(pointer, now(), wl_fixed_from_double(a), wl_fixed_from_double(b));
        else if (!strcmp(what, "button")) wl_pointer_send_button(pointer, wl_display_next_serial(display), now(), a, b);
        else return 0;
        if (wl_resource_get_version(pointer) >= 5) wl_pointer_send_frame(pointer);
        return 1;
    }
    for (unsigned i = 0; i < 2; ++i) if (!strcmp(who, tools[i].name)) t = tools[i].resource;
    if (!t || !main_surface) return 0;
    if (!strcmp(what, "in")) zwp_tablet_tool_v2_send_proximity_in(t, wl_display_next_serial(display), tablet, main_surface);
    else if (!strcmp(what, "out")) zwp_tablet_tool_v2_send_proximity_out(t);
    else if (!strcmp(what, "motion")) zwp_tablet_tool_v2_send_motion(t, wl_fixed_from_double(a), wl_fixed_from_double(b));
    else if (!strcmp(what, "pressure")) zwp_tablet_tool_v2_send_pressure(t, a);
    else if (!strcmp(what, "tilt")) zwp_tablet_tool_v2_send_tilt(t, wl_fixed_from_double(a), wl_fixed_from_double(b));
    else if (!strcmp(what, "down")) zwp_tablet_tool_v2_send_down(t, wl_display_next_serial(display));
    else if (!strcmp(what, "up")) zwp_tablet_tool_v2_send_up(t);
    else if (!strcmp(what, "button")) zwp_tablet_tool_v2_send_button(t, wl_display_next_serial(display), a, b);
    else if (!strcmp(what, "frame")) zwp_tablet_tool_v2_send_frame(t, now());
    else return 0;
    return 1;
}

static int command(int fd, uint32_t mask, void *data) {
    static char buffer[1 << 16];
    static size_t used;
    ssize_t n = read(fd, buffer + used, sizeof(buffer) - used - 1);
    char *end;
    if (n <= 0) exit(0);
    buffer[used += n] = 0;
    while ((end = strchr(buffer, '\n'))) {
        int ok = 1;
        *end = 0;
        for (char *part = strtok(buffer, ";"); part; part = strtok(NULL, ";")) ok &= run(part);
        wl_display_flush_clients(display);
        puts(ok ? "ok" : "error");
        used -= end + 1 - buffer;
        memmove(buffer, end + 1, used + 1);
    }
    return 0;
}

int main(int argc, char **argv) {
    display = wl_display_create();
    if (argc != 2 || wl_display_add_socket(display, argv[1])) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    wl_display_init_shm(display);
    wl_global_create(display, &wl_compositor_interface, 4, (void *)&wl_compositor_interface, bind_simple);
    wl_global_create(display, &wl_output_interface, 2, (void *)&wl_output_interface, bind_simple);
    wl_global_create(display, &xdg_wm_base_interface, 1, (void *)&xdg_wm_base_interface, bind_simple);
    wl_global_create(display, &wl_seat_interface, 5, (void *)&wl_seat_interface, bind_simple);
    wl_global_create(display, &zwp_tablet_manager_v2_interface, 1, (void *)&zwp_tablet_manager_v2_interface, bind_simple);
    wl_event_loop_add_fd(wl_display_get_event_loop(display), 0, WL_EVENT_READABLE, command, NULL);
    puts("ready");
    wl_display_run(display);
    return 0;
}
