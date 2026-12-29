// Just enough of a window manager for Wine: map, configure, activate.
// Activation is explicit so a test controls the order of focus and pen input.
//
//   focus NAME        activate the window whose title is NAME, "foreign" or "none".
//                     Wine keeps its foreground window for "none", which is what
//                     KWin publishes while a native Wayland window is active.
//   foreign X Y W H   show an unrelated client's window on top
//   hide              remove it again
//   mask              print the X server's idea of the pressed pointer buttons
//   panel             reserve a 30-pixel desktop panel below the work area
//   at NAME X Y       check a window's position on the X server
//   look NAME         print its place on the X server and the box of its shape
//   fullscreen NAME 0|1   start or end full screen, as the window menu of KDE does
//   unmanaged NAME    check that a helper bypasses the window manager
//   transient NAME PARENT   check WM_TRANSIENT_FOR
//   skip|switchable NAME   check KDE's skip-switcher hint
//
// "moveresize" is printed when a client asks for an interactive move.
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <poll.h>

#include <iostream>
#include <sstream>
#include <string>

namespace {

Display *display;
Window root, foreign;
Atom active, moveresize, moveWindow, protocols, takeFocus, wmState, skipSwitcher, netState, maxVert, maxHorz, fullScreen;
int workHeight = 1080;
Window special; // the window that is maximised or in full screen
bool isMaximized, isFullScreen;
XRectangle floating;

/// A window can close between two requests.
int ignoreError(Display *, XErrorEvent *)
{
    return 0;
}

Atom atom(const char *name)
{
    return XInternAtom(display, name, False);
}

/// Replaces a property. Xlib takes 32-bit items as longs, like Atom and Window.
template <class Item, int Count>
void setProperty(Window window, Atom property, Atom type, const Item (&items)[Count])
{
    XChangeProperty(display, window, property, type, 32, PropModeReplace, reinterpret_cast<const unsigned char *>(items), Count);
}

void activate(Window window)
{
    XSetInputFocus(display, window ? window : root, RevertToPointerRoot, CurrentTime);
    if (window && window != foreign) {
        XEvent event = {};
        event.xclient.type = ClientMessage;
        event.xclient.window = window;
        event.xclient.message_type = protocols;
        event.xclient.format = 32;
        event.xclient.data.l[0] = long(takeFocus);
        event.xclient.data.l[1] = CurrentTime;
        XSendEvent(display, window, False, NoEventMask, &event);
    }
    setProperty(root, active, XA_WINDOW, {window});
    XSync(display, False);
}

Window find(const std::string &title)
{
    Window ignored, *list, result = None;
    unsigned count;
    if (!XQueryTree(display, root, &ignored, &ignored, &list, &count))
        return None;
    for (unsigned i = 0; i < count; ++i) {
        char *name = nullptr;
        if (XFetchName(display, list[i], &name) && name && name == title)
            result = list[i];
        if (name)
            XFree(name);
    }
    if (list)
        XFree(list);
    return result;
}

void showForeign(int x, int y, unsigned width, unsigned height)
{
    foreign = XCreateSimpleWindow(display, root, x, y, width, height, 0, 0, 0xffffff);
    XSetWindowAttributes attributes = {};
    attributes.override_redirect = True;
    XChangeWindowAttributes(display, foreign, CWOverrideRedirect, &attributes);
    XSelectInput(display, foreign, ButtonPressMask | ButtonReleaseMask);
    XMapRaised(display, foreign);
}

unsigned pressedButtons()
{
    Window ignored;
    int x, y;
    unsigned mask = 0;
    XQueryPointer(display, root, &ignored, &ignored, &x, &y, &x, &y, &mask);
    return (mask >> 8) & 7;
}

std::string place(int x, int y, unsigned width, unsigned height)
{
    std::ostringstream text;
    text << x << ' ' << y << ' ' << width << ' ' << height;
    return text.str();
}

/// Gives a window the size and the properties of its new state.
void changeState(Window window, bool maximize, bool full)
{
    const bool wasFloating = !isMaximized && !isFullScreen;
    if (wasFloating) {
        XWindowAttributes now{};
        XGetWindowAttributes(display, window, &now);
        floating = {short(now.x), short(now.y), static_cast<unsigned short>(now.width), static_cast<unsigned short>(now.height)};
    }
    special = maximize || full ? window : None;
    isMaximized = maximize;
    isFullScreen = full;
    if (maximize && full)
        setProperty(window, netState, XA_ATOM, {maxVert, maxHorz, fullScreen});
    else if (maximize)
        setProperty(window, netState, XA_ATOM, {maxVert, maxHorz});
    else if (full)
        setProperty(window, netState, XA_ATOM, {fullScreen});
    else
        XDeleteProperty(display, window, netState);
    if (full)
        XMoveResizeWindow(display, window, 0, 0, 1920, 1080);
    else if (maximize)
        XMoveResizeWindow(display, window, 0, 0, 1920, unsigned(workHeight));
    else if (!wasFloating)
        XMoveResizeWindow(display, window, floating.x, floating.y, floating.width, floating.height);
    XSync(display, False);
}

/// Runs one command and returns the answer.
std::string run(const std::string &line)
{
    std::istringstream words(line);
    std::string what, name;
    int x, y;
    unsigned width, height;
    words >> what;
    if (what == "focus" && words >> name) {
        const Window target = name == "foreign" ? foreign : name == "none" ? None : find(name);
        activate(target);
        return target || name == "none" ? "ok" : "error";
    }
    if (what == "foreign" && words >> x >> y >> width >> height) {
        showForeign(x, y, width, height);
        XSync(display, False);
        return "ok";
    }
    if (what == "hide") {
        if (foreign)
            XDestroyWindow(display, foreign);
        foreign = None;
        XSync(display, False);
        return "ok";
    }
    if (what == "mask")
        return "mask " + std::to_string(pressedButtons());
    if (what == "panel") {
        workHeight = 1050;
        setProperty(root, atom("_NET_WORKAREA"), XA_CARDINAL, {0L, 0L, 1920L, 1050L});
        XSync(display, False);
        return "ok";
    }
    if (words >> name) {
        const Window target = find(name);
        if (!target)
            return "error";
        XWindowAttributes attributes{};
        if (what == "at" && words >> x >> y && XGetWindowAttributes(display, target, &attributes))
            return attributes.x == x && attributes.y == y ? "ok" : "error";
        if (what == "look" && XGetWindowAttributes(display, target, &attributes)) {
            Bool shaped, clipped;
            int left, top, ignored;
            unsigned across, down, unused;
            XShapeQueryExtents(display, target, &shaped, &left, &top, &across, &down, &clipped, &ignored, &ignored, &unused, &unused);
            return "look " + place(attributes.x, attributes.y, unsigned(attributes.width), unsigned(attributes.height)) + " shape "
                   + (shaped ? place(left, top, across, down) : "none");
        }
        if (what == "fullscreen" && words >> x) {
            changeState(target, isMaximized, x);
            return "ok";
        }
        if (what == "unmanaged" && XGetWindowAttributes(display, target, &attributes))
            return attributes.override_redirect ? "ok" : "error";
        Window owner;
        if (what == "transient" && words >> name && XGetTransientForHint(display, target, &owner))
            return owner == find(name) ? "ok" : "error";
        if (what == "skip" || what == "switchable") {
            Atom type;
            int format;
            unsigned long count, remaining;
            unsigned char *data = nullptr;
            if (XGetWindowProperty(display, target, atom("_NET_WM_STATE"), 0, 32, False, XA_ATOM,
                                   &type, &format, &count, &remaining, &data) != Success)
                return "error";
            bool skip = false;
            for (unsigned long i = 0; format == 32 && i < count; ++i)
                skip |= reinterpret_cast<Atom *>(data)[i] == skipSwitcher;
            XFree(data);
            return skip == (what == "skip") ? "ok" : "error";
        }
    }
    return "error";
}

/// ICCCM 4.1.5. Wine sends no further changes until it knows how the last one ended.
void refuse(const XConfigureRequestEvent &request)
{
    XWindowAttributes now{};
    XGetWindowAttributes(display, request.window, &now);
    XEvent event = {};
    event.xconfigure.type = ConfigureNotify;
    event.xconfigure.event = event.xconfigure.window = request.window;
    event.xconfigure.x = now.x;
    event.xconfigure.y = now.y;
    event.xconfigure.width = now.width;
    event.xconfigure.height = now.height;
    XSendEvent(display, request.window, False, StructureNotifyMask, &event);
}

void handle(const XEvent &event)
{
    if (event.type == MapRequest) {
        const Window window = event.xmaprequest.window;
        setProperty(window, wmState, wmState, {long(NormalState), long(None)});
        XMapWindow(display, window);
        activate(window);
    } else if (event.type == ConfigureRequest && event.xconfigurerequest.window == special) {
        refuse(event.xconfigurerequest);
    } else if (event.type == ConfigureRequest) {
        const XConfigureRequestEvent &request = event.xconfigurerequest;
        XWindowChanges changes = {request.x, request.y, request.width, request.height,
                                  request.border_width, request.above, request.detail};
        XConfigureWindow(display, request.window, unsigned(request.value_mask), &changes);
    } else if (event.type == ClientMessage && event.xclient.message_type == active) {
        activate(event.xclient.window);
    } else if (event.type == ClientMessage && event.xclient.message_type == moveresize) {
        std::cout << "moveresize" << std::endl;
    } else if (event.type == ClientMessage && event.xclient.message_type == moveWindow) {
        const auto &message = event.xclient;
        if (message.data.l[0] == (StaticGravity | (3 << 8) | (1 << 12))) {
            XMoveWindow(display, message.window, message.data.l[1], message.data.l[2]);
            std::cout << "position " << message.data.l[1] << ' ' << message.data.l[2] << std::endl;
        }
    } else if (event.type == ClientMessage && event.xclient.message_type == netState) {
        const auto &message = event.xclient;
        if (Atom(message.data.l[1]) == maxVert && Atom(message.data.l[2]) == maxHorz) {
            changeState(message.window, message.data.l[0], isFullScreen);
        } else if (Atom(message.data.l[1]) == fullScreen) {
            changeState(message.window, isMaximized, message.data.l[0]);
        }
    } else if (event.type == ButtonPress) {
        std::cout << "foreign press" << std::endl;
    }
}

/// Tells Wine that a window manager is here and what it can do.
void announce()
{
    const Atom check = atom("_NET_SUPPORTING_WM_CHECK");
    const Window window = XCreateSimpleWindow(display, root, -1, -1, 1, 1, 0, 0, 0);
    XStoreName(display, window, "rig-wm");
    setProperty(window, check, XA_WINDOW, {window});
    setProperty(root, check, XA_WINDOW, {window});
    setProperty(root, atom("_NET_SUPPORTED"), XA_ATOM, {active, moveresize, moveWindow, skipSwitcher, check, netState, maxVert, maxHorz, fullScreen});
    XSelectInput(display, root, SubstructureRedirectMask | SubstructureNotifyMask);
    XSync(display, False);
}

} // namespace

int main()
{
    std::ios::sync_with_stdio(false);
    display = XOpenDisplay(nullptr);
    if (!display)
        return 1;
    XSetErrorHandler(ignoreError);
    root = DefaultRootWindow(display);
    active = atom("_NET_ACTIVE_WINDOW");
    moveresize = atom("_NET_WM_MOVERESIZE");
    moveWindow = atom("_NET_MOVERESIZE_WINDOW");
    skipSwitcher = atom("_KDE_NET_WM_STATE_SKIP_SWITCHER");
    protocols = atom("WM_PROTOCOLS");
    takeFocus = atom("WM_TAKE_FOCUS");
    wmState = atom("WM_STATE");
    netState = atom("_NET_WM_STATE");
    maxVert = atom("_NET_WM_STATE_MAXIMIZED_VERT");
    maxHorz = atom("_NET_WM_STATE_MAXIMIZED_HORZ");
    fullScreen = atom("_NET_WM_STATE_FULLSCREEN");
    announce();
    std::cout << "ready" << std::endl;

    pollfd inputs[] = {{ConnectionNumber(display), POLLIN, 0}, {0, POLLIN, 0}};
    for (;;) {
        while (XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
            handle(event);
        }
        XFlush(display);
        if (poll(inputs, 2, -1) < 0)
            return 1;
        if (!inputs[1].revents)
            continue;
        do {
            std::string line;
            if (!std::getline(std::cin, line))
                return 0;
            std::cout << run(line) << std::endl;
        } while (std::cin.rdbuf()->in_avail() > 0); // Lines that arrived together do not make it readable again.
    }
}
