/* Just enough of a window manager for Wine: map, configure, activate.
 * Activation is explicit so a test controls the order of focus and pen input.
 *
 *   focus NAME        activate the window whose title is NAME, "foreign" or "none".
 *                     Wine keeps its foreground window for "none", which is what
 *                     KWin publishes while a native Wayland window is active.
 *   foreign X Y W H   show an unrelated client's window on top
 *   hide              remove it again
 *   mask              print the X server's idea of the pressed pointer buttons
 *
 * "moveresize" is printed when a client asks for an interactive move. */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static Display *d;
static Window root, foreign;
static Atom active, moveresize, protocols, take_focus;

static int ignore(Display *display, XErrorEvent *e) {return 0;}

static void activate(Window w) {
    XSetInputFocus(d, w ? w : root, RevertToPointerRoot, CurrentTime);
    if (w && w != foreign) {
        XEvent e = {.xclient = {.type = ClientMessage, .window = w, .message_type = protocols, .format = 32,
                                .data.l = {take_focus, CurrentTime}}};
        XSendEvent(d, w, False, NoEventMask, &e);
    }
    XChangeProperty(d, root, active, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&w, 1);
    XSync(d, False);
}

static Window find(const char *title) {
    Window ignored, *list, result = None;
    unsigned count;
    if (!XQueryTree(d, root, &ignored, &ignored, &list, &count)) return None;
    for (unsigned i = 0; i < count; ++i) {
        char *name = NULL;
        if (XFetchName(d, list[i], &name) && name && !strcmp(name, title)) result = list[i];
        if (name) XFree(name);
    }
    XFree(list);
    return result;
}

static void command(char *line) {
    int x, y, w, h;
    char name[64];
    if (sscanf(line, "focus %63s", name) == 1) {
        Window target = !strcmp(name, "foreign") ? foreign : strcmp(name, "none") ? find(name) : None;
        activate(target);
        puts(target || !strcmp(name, "none") ? "ok" : "error");
    } else if (sscanf(line, "foreign %d %d %d %d", &x, &y, &w, &h) == 4) {
        foreign = XCreateSimpleWindow(d, root, x, y, w, h, 0, 0, 0xffffff);
        XSetWindowAttributes a = {.override_redirect = True};
        XChangeWindowAttributes(d, foreign, CWOverrideRedirect, &a);
        XSelectInput(d, foreign, ButtonPressMask | ButtonReleaseMask);
        XMapRaised(d, foreign);
        XSync(d, False);
        puts("ok");
    } else if (!strncmp(line, "hide", 4)) {
        if (foreign) XDestroyWindow(d, foreign);
        foreign = None;
        XSync(d, False);
        puts("ok");
    } else if (!strncmp(line, "mask", 4)) {
        Window r, c;
        unsigned mask = 0;
        XQueryPointer(d, root, &r, &c, &x, &y, &w, &h, &mask);
        printf("mask %u\n", (mask >> 8) & 7);
    } else puts("error");
}

int main(void) {
    char buffer[4096];
    size_t used = 0;
    if (!(d = XOpenDisplay(NULL))) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    XSetErrorHandler(ignore);
    root = DefaultRootWindow(d);
    active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    moveresize = XInternAtom(d, "_NET_WM_MOVERESIZE", False);
    protocols = XInternAtom(d, "WM_PROTOCOLS", False);
    take_focus = XInternAtom(d, "WM_TAKE_FOCUS", False);
    Atom check = XInternAtom(d, "_NET_SUPPORTING_WM_CHECK", False);
    Atom supported[] = {active, moveresize, check, XInternAtom(d, "_NET_WM_STATE", False)};
    Window id = XCreateSimpleWindow(d, root, -1, -1, 1, 1, 0, 0, 0);
    XStoreName(d, id, "rig-wm");
    XChangeProperty(d, id, check, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&id, 1);
    XChangeProperty(d, root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&id, 1);
    XChangeProperty(d, root, XInternAtom(d, "_NET_SUPPORTED", False), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)supported, 4);
    XSelectInput(d, root, SubstructureRedirectMask | SubstructureNotifyMask);
    XSync(d, False);
    puts("ready");
    struct pollfd fds[] = {{ConnectionNumber(d), POLLIN}, {0, POLLIN}};
    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == MapRequest) {
                long normal[] = {NormalState, None};
                Atom state = XInternAtom(d, "WM_STATE", False);
                XChangeProperty(d, e.xmaprequest.window, state, state, 32, PropModeReplace, (unsigned char *)normal, 2);
                XMapWindow(d, e.xmaprequest.window);
                activate(e.xmaprequest.window);
            } else if (e.type == ConfigureRequest) {
                XConfigureRequestEvent *c = &e.xconfigurerequest;
                XWindowChanges changes = {c->x, c->y, c->width, c->height, c->border_width, c->above, c->detail};
                XConfigureWindow(d, c->window, c->value_mask, &changes);
            } else if (e.type == ClientMessage && e.xclient.message_type == active) activate(e.xclient.window);
            else if (e.type == ClientMessage && e.xclient.message_type == moveresize) puts("moveresize");
            else if (e.type == ButtonPress) puts("foreign press");
        }
        XFlush(d);
        if (poll(fds, 2, -1) < 0) return 1;
        if (fds[1].revents) {
            ssize_t n = read(0, buffer + used, sizeof(buffer) - used - 1);
            char *end;
            if (n <= 0) return 0;
            buffer[used += n] = 0;
            while ((end = strchr(buffer, '\n'))) {
                *end = 0;
                command(buffer);
                used -= end + 1 - buffer;
                memmove(buffer, end + 1, used + 1);
            }
        }
    }
}
