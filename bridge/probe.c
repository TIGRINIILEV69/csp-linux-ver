/* A separate Winelib process. No hooks, input grabs, pixel reads or keystrokes.
 * Only emit numeric aggregates. A slow observer cannot stall the Paint process. */
#include <windows.h>
#include <tlhelp32.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/Xdamage.h>
#include <stdio.h>
#include <stdlib.h>
#include <poll.h>
#include <unistd.h>
#include <string.h>

static Display *display;
static Window root, watched;
static Atom active_atom, pid_atom;
static unsigned long linux_pid;
static int xi, damage_event, have_damage, stylus = -1, axis = -1;
static int focused, motion, contact, peak, updated, selection, changes;
static Damage damage;
static HWND main_window;
static DWORD win_pid;
static long area;

static int ignore_gone_window(Display *d, XErrorEvent *e) {
    return 0; /* Paint can destroy a popup between two X calls. */
}

static unsigned long property(Window window, Atom atom, Atom type) {
    unsigned char *data = NULL;
    Atom actual;
    int format;
    unsigned long count, remaining, value = 0;
    if (window && XGetWindowProperty(display, window, atom, 0, 1, False, type,
           &actual, &format, &count, &remaining, &data) == Success &&
           data && count && format == 32 && actual == type)
        value = *(unsigned long *)data;
    if (data) XFree(data);
    return value;
}

static void select_motion(int on) {
    unsigned char bits[XIMaskLen(XI_RawMotion)] = {0};
    XIEventMask mask = {stylus, sizeof(bits), bits};
    if (stylus < 0) return;
    if (on) XISetMask(bits, XI_RawMotion);
    XISelectEvents(display, root, &mask, 1);
    XFlush(display);
}

static void find_pen(void) {
    int count = 0, device = -1, pressure = -1;
    XIDeviceInfo *list = XIQueryDevice(display, XIAllDevices, &count);
    Atom label = XInternAtom(display, "Abs Pressure", True);
    for (int i = 0; list && i < count; ++i) {
        XIDeviceInfo *dev = list + i;
        if (!dev->enabled || dev->use != XISlavePointer || !dev->name) continue;
        if (strstr(dev->name, "eraser") || strstr(dev->name, "cursor")) continue;
        for (int j = 0; j < dev->num_classes; ++j) {
            if (dev->classes[j]->type != XIValuatorClass) continue;
            XIValuatorClassInfo *val = (XIValuatorClassInfo *)dev->classes[j];
            if (label && val->label == label) {device = dev->deviceid; pressure = val->number; break;}
        }
        if (device >= 0) break;
    }
    if (list) XIFreeDeviceInfo(list);
    if (stylus != device) {
        select_motion(0);
        stylus = device;
        if (focused) select_motion(1);
    }
    axis = pressure;
}

/* Count Wine's own XInput 1 Wintab selections before selecting XI2 raw motion.
 * Never select legacy tablet events here. That would mask a lost subscription. */
static int pen_events(Window w) {
    XEventClass *ours = NULL, *all = NULL;
    int my_count = 0, count = 0, found = 0;
    if (!w || stylus < 0) return -1;
    XGetSelectedExtensionEvents(display, w, &my_count, &ours, &count, &all);
    for (int i = 0; i < count; ++i) if ((int)(all[i] >> 8) == stylus) ++found;
    if (ours) XFree(ours);
    if (all) XFree(all);
    return found;
}

static void focus(void) {
    Window current = property(root, active_atom, XA_WINDOW);
    int now = property(current, pid_atom, XA_CARDINAL) == linux_pid;
    if (now != focused) {
        ++changes;
        focused = now;
        select_motion(now);
    }
    if (!focused) return;
    if (watched != current) {
        if (damage) XDamageDestroy(display, damage);
        watched = current;
        if (have_damage) damage = XDamageCreate(display, current, XDamageReportNonEmpty);
    }
}

static void event(XEvent *e) {
    if (e->type == PropertyNotify && e->xproperty.atom == active_atom) focus();
    if (damage && e->type == damage_event + XDamageNotify &&
        ((XDamageNotifyEvent *)e)->damage == damage) updated = 1;
    if (e->type != GenericEvent || e->xcookie.extension != xi ||
        !XGetEventData(display, &e->xcookie)) return;
    XIRawEvent *raw = e->xcookie.data;
    if (e->xcookie.evtype == XI_RawMotion && focused && raw &&
        (raw->sourceid == stylus || raw->deviceid == stylus)) {
        ++motion;
        if (axis >= 0 && axis < raw->valuators.mask_len * 8 &&
            XIMaskIsSet(raw->valuators.mask, axis)) {
            int k = 0;
            for (int i = 0; i < axis; ++i) if (XIMaskIsSet(raw->valuators.mask, i)) ++k;
            int pressure = (int)raw->valuators.values[k];
            if (pressure > 0) ++contact;
            if (pressure > peak) peak = pressure;
        }
    }
    XFreeEventData(display, &e->xcookie);
}

static BOOL CALLBACK find_window(HWND window, LPARAM unused) {
    DWORD pid;
    RECT rect;
    GetWindowThreadProcessId(window, &pid);
    if (pid != win_pid || !IsWindowVisible(window) || !GetWindowRect(window, &rect)) return TRUE;
    long size = (rect.right - rect.left) * (rect.bottom - rect.top);
    if (size > area) {area = size; main_window = window;}
    return TRUE;
}

static DWORD paint_pid(void) {
    DWORD id = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 p = {.dwSize=sizeof(p)};
    if (Process32First(snap, &p)) do {
        if (!lstrcmpiA(p.szExeFile, "CLIPStudioPaint.exe")) {id = p.th32ProcessID; break;}
    } while (Process32Next(snap, &p));
    CloseHandle(snap);
    return id;
}

static void report(void) {
    int latency = -1, enabled = -1;
    if (!main_window || !IsWindowVisible(main_window)) {
        win_pid = paint_pid();
        area = 1;
        main_window = NULL;
        if (win_pid) EnumWindows(find_window, 0);
    }
    if (main_window) {
        DWORD_PTR ignored = 0;
        DWORD start = GetTickCount();
        enabled = IsWindowEnabled(main_window);
        latency = SendMessageTimeoutA(main_window, WM_NULL, 0, 0,
            SMTO_BLOCK | SMTO_ABORTIFHUNG, 700, &ignored) ? (int)(GetTickCount()-start) : -2;
    }
    Window main_xid = main_window ? (Window)GetPropA(main_window, "__wine_x11_whole_window") : None;
    selection = pen_events(main_xid ? main_xid : (focused ? watched : None));
    printf("%d %d %d %d %d %d %d %d %d %d\n", latency, enabled, focused,
        changes, stylus, selection, motion, contact, peak, focused && damage ? updated : -1);
    fflush(stdout);
    if (damage && updated) XDamageSubtract(display, damage, None, None);
    motion = contact = peak = updated = changes = 0;
}

int main(int argc, char **argv) {
    int ev, err, major = 2, minor = 0;
    if (argc != 2 || !(linux_pid = strtoul(argv[1], NULL, 10))) return 2;
    display = XOpenDisplay(NULL);
    if (!display) return 3;
    root = DefaultRootWindow(display);
    XSetErrorHandler(ignore_gone_window);
    if (!XQueryExtension(display, "XInputExtension", &xi, &ev, &err) ||
        XIQueryVersion(display, &major, &minor) != Success) return 4;
    have_damage = XDamageQueryExtension(display, &damage_event, &err);
    active_atom = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
    pid_atom = XInternAtom(display, "_NET_WM_PID", False);
    XSelectInput(display, root, PropertyChangeMask);
    struct pollfd fd = { .fd = ConnectionNumber(display), .events = POLLIN };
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
            event(&e);
        }
    }
    return 0;
}
