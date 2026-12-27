/* A separate Winelib process. No hooks, input grabs, pixel reads or keystrokes.
 * Only emit numeric aggregates. A slow observer cannot stall the Paint process. */
#include <windows.h>
#include <tlhelp32.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/Xdamage.h>
#include <poll.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

struct XDelete {
    void operator()(void *data) const { XFree(data); }
};
template <class T> using XData = std::unique_ptr<T, XDelete>;

Display *display;
Window root, watched;
Atom active_atom, pid_atom;
unsigned long linux_pid;
int xi, damage_event, stylus = -1, axis = -1;
bool have_damage, focused, updated;
int motion, contact, peak, changes;
Damage damage;
HWND main_window;
DWORD win_pid;
long area;

/* Paint can destroy a popup between two X calls. */
int ignore_gone_window(Display *, XErrorEvent *) { return 0; }

unsigned long property(Window window, Atom atom, Atom type) {
    unsigned char *data = nullptr;
    Atom actual;
    int format;
    unsigned long count, remaining;
    if (!window || XGetWindowProperty(display, window, atom, 0, 1, False, type,
                                      &actual, &format, &count, &remaining, &data) != Success) return 0;
    XData<unsigned char> owner(data);
    return data && count && format == 32 && actual == type ? *reinterpret_cast<unsigned long *>(data) : 0;
}

void select_motion(bool on) {
    unsigned char bits[XIMaskLen(XI_RawMotion)] = {};
    XIEventMask mask = {stylus, sizeof(bits), bits};
    if (stylus < 0) return;
    if (on) XISetMask(bits, XI_RawMotion);
    XISelectEvents(display, root, &mask, 1);
    XFlush(display);
}

/* Number of the pressure axis, or -1 if this is not an enabled stylus. */
int pressure_axis(const XIDeviceInfo &device, Atom label) {
    if (!device.enabled || device.use != XISlavePointer || !device.name) return -1;
    if (strstr(device.name, "eraser") || strstr(device.name, "cursor")) return -1;
    for (int i = 0; i < device.num_classes; ++i) {
        if (device.classes[i]->type != XIValuatorClass) continue;
        auto valuator = reinterpret_cast<const XIValuatorClassInfo *>(device.classes[i]);
        if (label && valuator->label == label) return valuator->number;
    }
    return -1;
}

void find_pen() {
    int count = 0, device = -1, pressure = -1;
    XIDeviceInfo *list = XIQueryDevice(display, XIAllDevices, &count);
    Atom label = XInternAtom(display, "Abs Pressure", True);
    for (int i = 0; list && i < count && device < 0; ++i) {
        pressure = pressure_axis(list[i], label);
        if (pressure >= 0) device = list[i].deviceid;
    }
    if (list) XIFreeDeviceInfo(list);
    if (stylus != device) {
        select_motion(false);
        stylus = device;
        if (focused) select_motion(true);
    }
    axis = pressure;
}

/* Count Wine's own XInput 1 Wintab selections before selecting XI2 raw motion.
 * Never select legacy tablet events here. That would mask a lost subscription. */
int pen_events(Window window) {
    XEventClass *ours = nullptr, *all = nullptr;
    int my_count = 0, count = 0, found = 0;
    if (!window || stylus < 0) return -1;
    XGetSelectedExtensionEvents(display, window, &my_count, &ours, &count, &all);
    XData<XEventClass> own(ours), every(all);
    for (int i = 0; i < count; ++i) if (int(all[i] >> 8) == stylus) ++found;
    return found;
}

void focus() {
    Window current = property(root, active_atom, XA_WINDOW);
    bool now = property(current, pid_atom, XA_CARDINAL) == linux_pid;
    if (now != focused) {
        ++changes;
        focused = now;
        select_motion(now);
    }
    if (!focused || watched == current) return;
    if (damage) XDamageDestroy(display, damage);
    watched = current;
    if (have_damage) damage = XDamageCreate(display, current, XDamageReportNonEmpty);
}

void raw_motion(const XIRawEvent &raw) {
    if (!focused || (raw.sourceid != stylus && raw.deviceid != stylus)) return;
    ++motion;
    if (axis < 0 || axis >= raw.valuators.mask_len * 8 || !XIMaskIsSet(raw.valuators.mask, axis)) return;
    int k = 0;
    for (int i = 0; i < axis; ++i) if (XIMaskIsSet(raw.valuators.mask, i)) ++k;
    int pressure = int(raw.valuators.values[k]);
    if (pressure > 0) ++contact;
    if (pressure > peak) peak = pressure;
}

void event(XEvent &e) {
    if (e.type == PropertyNotify && e.xproperty.atom == active_atom) focus();
    if (damage && e.type == damage_event + XDamageNotify &&
        reinterpret_cast<XDamageNotifyEvent &>(e).damage == damage) updated = true;
    if (e.type != GenericEvent || e.xcookie.extension != xi || !XGetEventData(display, &e.xcookie)) return;
    if (e.xcookie.evtype == XI_RawMotion && e.xcookie.data) raw_motion(*static_cast<XIRawEvent *>(e.xcookie.data));
    XFreeEventData(display, &e.xcookie);
}

BOOL CALLBACK find_window(HWND window, LPARAM) {
    DWORD pid;
    RECT rect;
    GetWindowThreadProcessId(window, &pid);
    if (pid != win_pid || !IsWindowVisible(window) || !GetWindowRect(window, &rect)) return TRUE;
    long size = (rect.right - rect.left) * (rect.bottom - rect.top);
    if (size > area) {area = size; main_window = window;}
    return TRUE;
}

DWORD paint_pid() {
    DWORD id = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 p = {};
    p.dwSize = sizeof(p);
    if (Process32First(snap, &p)) do {
        if (!lstrcmpiA(p.szExeFile, "CLIPStudioPaint.exe")) {id = p.th32ProcessID; break;}
    } while (Process32Next(snap, &p));
    CloseHandle(snap);
    return id;
}

void report() {
    int latency = -1, enabled = -1;
    if (!main_window || !IsWindowVisible(main_window)) {
        win_pid = paint_pid();
        area = 1;
        main_window = nullptr;
        if (win_pid) EnumWindows(find_window, 0);
    }
    if (main_window) {
        DWORD_PTR ignored = 0;
        DWORD start = GetTickCount();
        enabled = IsWindowEnabled(main_window);
        latency = SendMessageTimeoutA(main_window, WM_NULL, 0, 0,
            SMTO_BLOCK | SMTO_ABORTIFHUNG, 700, &ignored) ? int(GetTickCount() - start) : -2;
    }
    Window main_xid = main_window ? reinterpret_cast<Window>(GetPropA(main_window, "__wine_x11_whole_window")) : None;
    int selection = pen_events(main_xid ? main_xid : focused ? watched : None);
    /* The launcher reads these ten numbers. See ProbeFields in diagnostics.cpp. */
    printf("%d %d %d %d %d %d %d %d %d %d\n", latency, enabled, focused,
        changes, stylus, selection, motion, contact, peak, focused && damage ? updated : -1);
    fflush(stdout);
    if (damage && updated) XDamageSubtract(display, damage, None, None);
    motion = contact = peak = changes = 0;
    updated = false;
}

} // namespace

int main(int argc, char **argv) {
    int ev, err, major = 2, minor = 0;
    if (argc != 2 || !(linux_pid = strtoul(argv[1], nullptr, 10))) return 2;
    display = XOpenDisplay(nullptr);
    if (!display) return 3;
    root = DefaultRootWindow(display);
    XSetErrorHandler(ignore_gone_window);
    if (!XQueryExtension(display, "XInputExtension", &xi, &ev, &err) ||
        XIQueryVersion(display, &major, &minor) != Success) return 4;
    have_damage = XDamageQueryExtension(display, &damage_event, &err);
    active_atom = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    pid_atom = XInternAtom(display, "_NET_WM_PID", False);
    XSelectInput(display, root, PropertyChangeMask);
    pollfd fd = {ConnectionNumber(display), POLLIN, 0};
    ULONGLONG next = GetTickCount64();
    pid_t parent = getppid();
    while (getppid() == parent && !ferror(stdout)) {
        if (GetTickCount64() >= next) {
            find_pen();
            focus();
            report();
            next = GetTickCount64() + 2000;
        }
        XFlush(display);
        if (!XPending(display)) poll(&fd, 1, 500);
        for (int n = 0; n < 512 && XPending(display); ++n) {
            XEvent e;
            XNextEvent(display, &e);
            event(e);
        }
    }
    return 0;
}
