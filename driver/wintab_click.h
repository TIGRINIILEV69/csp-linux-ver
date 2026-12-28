/* Included in mouse.c after send_mouse_input.
 *
 * The X server merges all pointer devices into one. It reports a button press
 * only if no other device holds that button. If a compositor drops a release,
 * the button stays held and later clicks of BOTH devices disappear. Raw XI2
 * events are not merged, so they show what really happened.
 *
 * A raw event precedes its ordinary twin, and no other click comes in between.
 * Let Wine handle the twin if it comes. Fill the gap only if the event batch ends
 * or the next transition arrives without it.
 *
 * The X server also has one position for all devices. A mouse click that follows
 * a pen event without a motion in between is reported where the pen was. */
#define TWIN_DELAY 10   /* ms. Usually 0, but Xwayland 26.1 sometimes stamps the twin 1 ms later */

struct bridge_edge
{
    unsigned int source;
    unsigned int button;            /* X number. 0 marks an unused entry */
    BOOL down, positioned;
    DWORD time;
    double position[2];
    HWND hwnd;
};

static __thread struct
{
    struct bridge_edge pending;     /* raw event waiting for its ordinary twin */
    struct bridge_edge passed;      /* the latest one, if it was left to its twin. That can be in the next batch */
    struct bridge_edge native;      /* ordinary event that came first */
    struct bridge_edge supplied[32];/* already sent. The late twin is ignored */
    unsigned int next;
    struct
    {
        HWND hwnd;
        BOOL down;
        BOOL supplied;              /* the press came from here, so the release must too */
        BOOL stale;                 /* released here before the X server noticed */
        BOOL hidden;                /* a pen held the button, so the X server reports no press */
    } held[BRIDGE_MOUSE + 1][BRIDGE_BUTTONS + 1];
    POINT pointer;                  /* root position of the latest pointer motion */
    POINT mouse;                    /* the same for the mouse alone */
    BOOL mouse_seen;
} bridge_click;

static BOOL bridge_same(const struct bridge_edge *edge, unsigned int button, BOOL down, DWORD time)
{
    return edge->button == button && edge->down == !!down && edge->time == time;
}

static BOOL bridge_twin(const struct bridge_edge *edge, unsigned int button, BOOL down, DWORD time)
{
    return edge->button == button && edge->down == !!down && time - edge->time <= TWIN_DELAY;
}

static void bridge_expect_twin(unsigned int button, BOOL down, DWORD time)
{
    bridge_click.supplied[bridge_click.next++ % ARRAY_SIZE(bridge_click.supplied)] =
        (struct bridge_edge){.button = button, .down = !!down, .time = time};
}

static int bridge_ignore_error(Display *display, XErrorEvent *event, void *arg)
{
    return 1;   /* A window can close between two requests. */
}

/* Ask the X server which window is on top at a root position. Only it knows the
 * stacking order and the windows of other applications. Returns 0 if the window
 * is not ours. Call it with bridge_ignore_error in place. */
static HWND bridge_top_window(int x, int y)
{
    struct x11drv_thread_data *data = x11drv_thread_data();
    Window root = DefaultRootWindow(data->display), window = root, child;
    HWND hwnd = 0;
    int dx, dy, level;

    for (level = 0; level < 16; ++level)
    {
        if (!XTranslateCoordinates(data->display, root, window, x, y, &dx, &dy, &child) || !child) return 0;
        window = child;
        if (!XFindContext(data->display, window, winContext, (char **)&hwnd)) break;
        if (window == data->clip_window) hwnd = NtUserGetForegroundWindow();
        if (hwnd) break;
    }
    return NtUserGetWindowThread(hwnd, NULL) == GetCurrentThreadId() ? hwnd : 0;
}

/* DisplayWidth() keeps the size from startup. The layout may have changed. */
static void bridge_screen_size(Display *display, unsigned int *width, unsigned int *height)
{
    unsigned int border, depth;
    Window ignored;
    int x, y;

    *width = *height = 0;
    XGetGeometry(display, DefaultRootWindow(display), &ignored, &x, &y, width, height, &border, &depth);
}

/* Our window at a position, and the root position itself. Needs a few round trips, for rare cases only. */
static HWND bridge_window_on(const double *position, POINT *place)
{
    Display *display = x11drv_thread_data()->display;
    unsigned int width, height;
    int x, y;
    HWND hwnd;

    X11DRV_expect_error(display, bridge_ignore_error, NULL);
    bridge_screen_size(display, &width, &height);
    /* Undo the scaling to tablet units. The margin absorbs its rounding. */
    x = floor(position[0] * width + 1.0 / 256);
    y = floor(position[1] * height + 1.0 / 256);
    hwnd = bridge_top_window(x, y);
    X11DRV_check_error();
    *place = (POINT){x, y};
    return hwnd;
}

/* Our window under the mouse. The queue can hold several clicks, so the place
 * of this one is the latest motion Wine has seen, not where the pointer is now.
 * That motion can be old if the pointer went to another application. */
static HWND bridge_mouse_window(void)
{
    Display *display = x11drv_thread_data()->display;
    Window root = DefaultRootWindow(display), ignored;
    unsigned int mask;
    int x = 0, y = 0, dx, dy;
    HWND hwnd = 0;

    X11DRV_expect_error(display, bridge_ignore_error, NULL);
    XQueryPointer(display, root, &ignored, &ignored, &x, &y, &dx, &dy, &mask);
    if (bridge_top_window(x, y)) hwnd = bridge_top_window(bridge_click.pointer.x, bridge_click.pointer.y);
    X11DRV_check_error();
    return hwnd;
}

HWND bridge_window_at(const double *position)
{
    POINT place;
    return position ? bridge_window_on(position, &place) : 0;
}

struct bridge_waiting {int x, y; BOOL found;};

static Bool bridge_find_motion(Display *display, XEvent *event, char *arg)
{
    struct bridge_waiting *to = (struct bridge_waiting *)arg;
    if (event->type == MotionNotify) to->found |= event->xmotion.x_root == to->x && event->xmotion.y_root == to->y;
    if (event->type == EnterNotify) to->found |= event->xcrossing.x_root == to->x && event->xcrossing.y_root == to->y;
    return False;   /* Leave it in the queue. */
}

/* Where the mouse itself is. Its device keeps that while the X pointer follows a
 * pen. The value is in pixels for the relative device of Xwayland, which every
 * desktop uses. Others, like the XTEST device, do not know the position. */
BOOL bridge_mouse_position(int device, double position[2])
{
    Display *display = x11drv_thread_data()->display;
    struct bridge_waiting now = {0};
    unsigned int width, height, found = 0;
    XIDeviceInfo *info;
    int i, count;
    XEvent event;

    X11DRV_expect_error(display, bridge_ignore_error, NULL);
    bridge_screen_size(display, &width, &height);
    info = pXIQueryDevice(display, device, &count);
    X11DRV_check_error();
    if (!info) return FALSE;
    if (width && height && !strncmp(info->name, "xwayland-relative-pointer:", 26))
        for (i = 0; i < info->num_classes; ++i)
        {
            const XIValuatorClassInfo *axis = (const XIValuatorClassInfo *)info->classes[i];
            if (axis->type != XIValuatorClass || axis->number > 1) continue;
            *(axis->number ? &now.y : &now.x) = floor(axis->value);
            found |= 1 << axis->number;
        }
    pXIFreeDeviceInfo(info);
    if (found != 3) return FALSE;
    /* A busy application is late. If the mouse has moved on since this click, the
     * motion is still in the queue. Its place is then the latest one seen. */
    XCheckIfEvent(display, &event, bridge_find_motion, (char *)&now);
    if (now.found && bridge_click.mouse_seen) now.x = bridge_click.mouse.x, now.y = bridge_click.mouse.y;
    position[0] = (now.x + 0.5) / width;
    position[1] = (now.y + 0.5) / height;
    return TRUE;
}

BOOL bridge_mouse_held(void)
{
    unsigned int button;
    for (button = 1; button <= BRIDGE_BUTTONS; ++button)
        if (bridge_click.held[BRIDGE_MOUSE][button].down) return TRUE;
    return FALSE;
}

static void bridge_supply(HWND hwnd, unsigned int button, BOOL down, DWORD time, const POINT *pos)
{
    static const POINT nowhere;
    UINT flags = down ? button_down_flags[button - 1] : button_up_flags[button - 1];
    struct x11drv_win_data *data;

    /* A popup can close on the press. Wine must still see the release, or it
     * believes the button is down. Without a window it uses the cursor position. */
    if (hwnd && NtUserGetWindowThread(hwnd, NULL) != GetCurrentThreadId()) hwnd = 0;
    if (down && (data = get_win_data(hwnd)))
    {
        window_set_user_time(data, time, FALSE);
        release_win_data(data);
    }
    bridge_expect_twin(button, down, time);
    send_mouse_input(hwnd, pos ? *pos : nowhere, flags | (pos ? MOUSEEVENTF_ABSOLUTE : 0),
                     down ? button_down_data[button - 1] : 0, EVENT_x11_time_to_win32_time(time), NULL);
}

/* A step of the wheel, where the mouse is and not where the pen was. */
static void bridge_wheel(unsigned int button, DWORD time, const double *position)
{
    POINT place;
    HWND hwnd = bridge_window_on(position, &place);

    bridge_click.pointer = place;
    place = root_to_virtual_screen(place.x, place.y);
    if (hwnd) bridge_supply(hwnd, button, TRUE, time, &place);
    else bridge_expect_twin(button, TRUE, time);
}

/* A stuck button also keeps the X server's automatic grab, which sends every
 * pointer event to the window of the lost press. */
static void bridge_ungrab(void)
{
    if (!clipping_cursor) XUngrabPointer(x11drv_thread_data()->display, CurrentTime);
}

void bridge_flush_click(void)
{
    struct bridge_edge edge = bridge_click.pending;
    typeof(bridge_click.held[0][0]) *held = &bridge_click.held[edge.source][edge.button];
    BOOL supplied = held->supplied;
    HWND hwnd = held->hwnd, under = 0;
    POINT place, pos;

    if (!edge.button) return;
    bridge_click.pending.button = 0;
    bridge_click.passed = edge;
    held->down = held->supplied = FALSE;
    if (edge.positioned)
    {
        under = bridge_window_on(edge.position, &place);
        pos = root_to_virtual_screen(place.x, place.y);
    }
    /* A missing mouse click is normal over other applications. Step in only if
     * the pen is known to block this button. */
    else if (edge.source == BRIDGE_MOUSE)
    {
        if (edge.down ? !(bridge_lost_buttons() & (1u << (edge.button - 1))) : !supplied) return;
        if (edge.down) under = bridge_mouse_window();
    }
    if (edge.down)
    {
        if (!under)
        {
            if (edge.source != BRIDGE_MOUSE || !edge.positioned) return;
            /* This click is for another application, although the server reports it here. */
            bridge_click.passed.button = 0;
            held->hidden = TRUE;
            bridge_expect_twin(edge.button, TRUE, edge.time);
            return;
        }
        held->hwnd = hwnd = under;
        held->down = held->supplied = TRUE;
        held->hidden = FALSE;
    }
    bridge_click.passed.button = 0;
    if (edge.source != BRIDGE_MOUSE) bridge_count(edge.down ? COUNT_RECOVERED_DOWN : COUNT_RECOVERED_UP);
    else if (edge.down) bridge_count(edge.positioned ? COUNT_MOUSE_PLACED : COUNT_MOUSE_RECOVERED);
    if (edge.source == BRIDGE_MOUSE && edge.positioned) bridge_click.pointer = place;
    bridge_supply(hwnd, edge.button, edge.down, edge.time, edge.positioned ? &pos : NULL);
}

/* A raw press or release. */
void bridge_button(unsigned int source, unsigned int button, BOOL down, DWORD time, const double *position)
{
    typeof(bridge_click.held[0][0]) *held, *mouse;

    if (button > BRIDGE_BUTTONS && button <= BRIDGE_WHEEL && down && position) bridge_wheel(button, time, position);
    if (button < 1 || button > BRIDGE_BUTTONS) return;
    held = &bridge_click.held[source][button];
    bridge_flush_click();
    if (!down && held->stale)
    {
        held->stale = FALSE;
        bridge_expect_twin(button, FALSE, time);
        return;
    }
    if (!down && held->hidden)
    {
        /* The application never saw the press, so its release must not come alone. */
        bridge_expect_twin(button, FALSE, time);
        return;
    }
    if (!down && !held->down) return;   /* pressed in another application */
    held->stale = FALSE;
    held->hidden = source == BRIDGE_MOUSE && down && (bridge_held_buttons() & (1u << (button - 1)));
    mouse = &bridge_click.held[BRIDGE_MOUSE][button];
    if (down && source != BRIDGE_MOUSE && mouse->down)
    {
        /* The pointer left with this button down and its release was dropped.
         * Xwayland catches up when the pointer returns. */
        mouse->down = mouse->supplied = FALSE;
        mouse->stale = TRUE;
        bridge_supply(mouse->hwnd, button, FALSE, time, NULL);
        bridge_ungrab();
    }
    if (bridge_same(&bridge_click.native, button, down, time))
    {
        held->hwnd = bridge_click.native.hwnd;
        held->down = down;
        held->supplied = FALSE;
        bridge_click.native.button = 0;
        return;
    }
    bridge_click.pending = (struct bridge_edge){source, button, !!down, !!position, time};
    if (position) memcpy(bridge_click.pending.position, position, sizeof(bridge_click.pending.position));
    /* The position of the twin is wrong. Do not wait for it. */
    if (position && source == BRIDGE_MOUSE) bridge_flush_click();
}

/* The pen left the surface, but its release was dropped. */
void bridge_button_lost(unsigned int source, unsigned int button, DWORD time)
{
    typeof(bridge_click.held[0][0]) *held = &bridge_click.held[source][button];

    if (button < 1 || button > BRIDGE_BUTTONS) return;
    bridge_flush_click();
    if (held->down) bridge_supply(held->hwnd, button, FALSE, time, NULL);
    held->down = held->supplied = FALSE;
    held->stale = TRUE;
    bridge_ungrab();
}

/* An ordinary press or release. Returns TRUE if it was already delivered. */
static BOOL bridge_native_click(HWND hwnd, unsigned int button, BOOL down, DWORD time)
{
    struct bridge_edge *edge = NULL;
    unsigned int i;

    if (bridge_twin(&bridge_click.pending, button, down, time)) edge = &bridge_click.pending;
    else if (bridge_twin(&bridge_click.passed, button, down, time)) edge = &bridge_click.passed;
    if (edge)
    {
        typeof(bridge_click.held[0][0]) *held = &bridge_click.held[edge->source][button];
        held->hwnd = hwnd;
        held->down = down;
        held->supplied = held->hidden = FALSE;
        edge->button = 0;
        return FALSE;
    }
    for (i = 0; i < ARRAY_SIZE(bridge_click.supplied); ++i)
        if (bridge_twin(&bridge_click.supplied[i], button, down, time))
        {
            bridge_click.supplied[i].button = 0;
            return TRUE;
        }
    if (button < 1 || button > BRIDGE_BUTTONS) return FALSE;
    if (!down) bridge_click.held[BRIDGE_MOUSE][button].down = FALSE;    /* Now no device holds it. */
    bridge_click.native = (struct bridge_edge){.button = button, .down = !!down, .time = time, .hwnd = hwnd};
    return FALSE;
}

/* Ordinary motion. The twin of an earlier raw event would have come before it,
 * and a recovered press must not arrive after the stroke has moved on. Returns
 * TRUE if the application must not see it. */
static BOOL bridge_pointer_moved(POINT root, DWORD time)
{
    bridge_flush_click();
    switch (bridge_ordinary_motion(root, time))
    {
    case MOTION_IGNORE: return TRUE;
    case MOTION_MOUSE: bridge_click.mouse = root; bridge_click.mouse_seen = TRUE; /* fall through */
    case MOTION_PEN: bridge_click.pointer = root;
    }
    return FALSE;
}

/* Wine asks for the pointer if there was no input for a moment. */
static POINT bridge_cursor(int x, int y)
{
    POINT pointer = {x, y};
    return bridge_pen_aside() ? bridge_click.pointer : pointer;
}
