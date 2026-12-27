// Keep a mouse crosshair on Paint's transparent canvas cursor under Xwayland.
// No grabs, motion tracking or input injection. Exit with the main window.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/XInput2.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <poll.h>

static volatile std::sig_atomic_t stop;
static void finish(int) { stop = 1; }

static bool isMouse(Display *d)
{
    int id, count;
    if (!XIGetClientPointer(d, None, &id)) return false;
    XIDeviceInfo *list = XIQueryDevice(d, XIAllDevices, &count);
    int source = -1;
    for (int i = 0; i < count; ++i)
        if (list[i].deviceid == id)
            for (int k = 0; k < list[i].num_classes; ++k)
                if (list[i].classes[k]->type == XIButtonClass)
                    source = list[i].classes[k]->sourceid;
    bool mouse = false;
    for (int i = 0; i < count; ++i)
        if (list[i].deviceid == source && list[i].name)
            mouse = !std::strncmp(list[i].name, "xwayland-pointer:", 17)
                 || !std::strncmp(list[i].name, "xwayland-relative-pointer:", 26);
    if (list) XIFreeDeviceInfo(list);
    return mouse;
}

static Cursor makeCursor(Display *d, Window w, bool visible)
{
    constexpr int size = 23, half = 11;
    char shape[size * 3]{}, mask[size * 3]{};
    if (visible) for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const int dx = std::abs(x - half), dy = std::abs(y - half);
        const int i = y * 3 + x / 8, bit = 1 << (x % 8);
        if ((dx <= 1 && dy >= 3) || (dy <= 1 && dx >= 3)) mask[i] |= bit;
        if ((!dx && dy >= 4 && dy < half) || (!dy && dx >= 4 && dx < half)) shape[i] |= bit;
    }
    Pixmap src = XCreateBitmapFromData(d, w, shape, size, size);
    Pixmap alpha = XCreateBitmapFromData(d, w, mask, size, size);
    XColor black{}, white{};
    white.red = white.green = white.blue = 65535;
    Cursor c = XCreatePixmapCursor(d, src, alpha, &black, &white, half, half);
    XFreePixmap(d, src);
    XFreePixmap(d, alpha);
    return c;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    Window paint = std::strtoul(argv[1], nullptr, 0);
    Display *d = XOpenDisplay(nullptr);
    if (!paint || !d) return 1;
    XSetErrorHandler([](Display*, XErrorEvent*) { stop = 1; return 0; });
    XClassHint cls{};
    if (!XGetClassHint(d, paint, &cls) || !cls.res_class || strcasecmp(cls.res_class, "clipstudiopaint.exe")) return 1;
    XFree(cls.res_name);
    XFree(cls.res_class);
    int event, error, major = 2, minor = 0;
    if (!XFixesQueryExtension(d, &event, &error) || XIQueryVersion(d, &major, &minor) != Success) return 1;
    Window root = DefaultRootWindow(d);
    XSelectInput(d, paint, StructureNotifyMask | EnterWindowMask);
    XFixesSelectCursorInput(d, paint, XFixesDisplayCursorNotifyMask);
    unsigned char bits[XIMaskLen(XI_DeviceChanged)]{};
    XISetMask(bits, XI_DeviceChanged);
    XIEventMask device{XIAllMasterDevices, sizeof(bits), bits};
    XISelectEvents(d, root, &device, 1);
    Cursor cross = makeCursor(d, paint, true), blank = makeCursor(d, paint, false);
    const char *name = "csp-bridge-mouse-crosshair";
    XFixesSetCursorName(d, cross, name);
    Atom ourName = XInternAtom(d, name, False);
    std::signal(SIGTERM, finish);
    std::signal(SIGINT, finish);
    bool check = true;
    while (!stop) {
        while (!stop && XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == DestroyNotify) stop = 1;
            if (e.type == GenericEvent || e.type == EnterNotify || e.type == event + XFixesCursorNotify)
                check = true;
        }
        if (stop) break;
        if (check) {
            check = false;
            Window ignored, child;
            int x, y;
            unsigned state;
            if (XQueryPointer(d, root, &ignored, &child, &x, &y, &x, &y, &state) && child == paint) {
                XFixesCursorImage *image = XFixesGetCursorImage(d);
                if (!image) break;
                bool hidden = true, ours = image->atom == ourName;
                for (int i = 0; i < image->width * image->height; ++i)
                    if (image->pixels[i] & 0xff000000UL) { hidden = false; break; }
                XFree(image);
                if (hidden || ours) {
                    bool mouse = isMouse(d);
                    if ((mouse && hidden) || (!mouse && ours)) {
                        XDefineCursor(d, paint, mouse ? cross : blank);
                        XFlush(d);
                    }
                }
            }
        }
        if (!XPending(d)) {
            pollfd fd{ConnectionNumber(d), POLLIN, 0};
            if (poll(&fd, 1, -1) < 0) break;
        }
    }
    XCloseDisplay(d);
}
