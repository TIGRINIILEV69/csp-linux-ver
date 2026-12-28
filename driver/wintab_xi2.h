/* Included in winex11.drv/wintab.c. Reads the actual Xwayland pens, never the
 * master pointer (which also carries mouse motion). The Wintab windows and the
 * X event queue belong to this Wine thread.
 *
 * Two views of each button are kept. `down` is what the X server believes.
 * `lost` is the part of it that is no longer true, because the compositor moved
 * the pen to another surface and sent the release there or nowhere. The tablet
 * protocol allows that. Xwayland 26.1 has no handling for it.
 *
 * Xwayland also never says that the pen came or left. Without WT_PROXIMITY an
 * application keeps waiting for the pen while the mouse is used. And a desktop
 * has a cursor for each device, but the X server has one pointer. A pen that
 * lies on the tablet reports small movements and would take it from the mouse. */
#include <X11/extensions/XInput2.h>

#define TIP 1u
#define SAME_GESTURE 20     /* ms. A compositor sends "out", "in" and "up" back to back */
#define LIFTED 60           /* ms without pressure after a contact that had some */
#define IDLE 250            /* ms of silence. A pen that touches the tablet reports constantly */
#define AWAY 50             /* ms of silence of a pen in the air, while the mouse moves */
#define STILL 200           /* ms within a small area. A hand moves the pen on */
#define AREA (262144 / 128) /* axis units. 15 pixels of 1920, 3 mm on a 16 inch display */

struct bridge_pen
{
    int device, cursor, valid;
    double axes[6];         /* x, y, pressure, tilt x, tilt y, rotation */
    unsigned int down, lost, stale;
    DWORD stale_time, last_time, zero_time;
    BOOL touched, zero;     /* this contact had pressure. It now has none */
    HWND target;            /* receives the whole stroke, even if the focus changes */
    HWND present;           /* was told that the pen is there */
    BOOL left;              /* the latest event was the reset that Xwayland does when the pen leaves */
    BOOL aside;             /* The mouse is in use. The pen counts again when it touches or moves */
    double rest[2];         /* where the pen has been since rest_time, more or less */
    DWORD rest_time;
};

static __thread struct
{
    struct bridge_pen pen[BRIDGE_PENS];
    HWND owner[16];
    unsigned int pens, owners;
    int master;
    struct bridge_pen *current;     /* moves the X pointer. NULL for the mouse */
    int parked;                     /* the mouse device, if the X pointer is still where the pen was */
    POINT place;                    /* that place */
} bridge;

static BOOL tablet_button(HWND hwnd, XEvent *event, BOOL query_state);
static void bridge_lose(struct bridge_pen *pen, unsigned int mask);

static struct bridge_pen *bridge_find_pen(int device)
{
    unsigned int i;
    for (i = 0; i < bridge.pens; ++i) if (bridge.pen[i].device == device) return &bridge.pen[i];
    return NULL;
}

static BOOL bridge_owns(HWND hwnd)
{
    unsigned int i;
    for (i = 0; hwnd && i < bridge.owners; ++i) if (bridge.owner[i] == hwnd) return TRUE;
    return FALSE;
}

static void bridge_add_owner(HWND hwnd)
{
    unsigned int i, kept = 0;
    if (bridge_owns(hwnd)) return;
    for (i = 0; i < bridge.owners; ++i)
        if (NtUserIsWindow(bridge.owner[i])) bridge.owner[kept++] = bridge.owner[i];
    if (kept == ARRAY_SIZE(bridge.owner)) memmove(bridge.owner, bridge.owner + 1, --kept * sizeof(*bridge.owner));
    bridge.owner[kept++] = hwnd;
    bridge.owners = kept;
}

/* Called for each tablet cursor when an application opens a Wintab context. */
static BOOL bridge_select_pen(Display *display, XDeviceInfo *target, HWND owner, int cursor)
{
    unsigned char pen_bits[XIMaskLen(XI_RawMotion)] = {0}, mouse_bits[XIMaskLen(XI_RawMotion)] = {0};
    int master = x11drv_thread_data()->xinput2_pointer;
    XIEventMask masks[] = {{target->id, sizeof(pen_bits), pen_bits}, {master, sizeof(mouse_bits), mouse_bits}};
    typeof(XISelectEvents) *select_events;
    struct bridge_pen *pen;

    if (!bridge_is_pen(target)) return FALSE;
    pen = bridge_find_pen(target->id);
    if (!pen && bridge.pens == ARRAY_SIZE(bridge.pen)) return FALSE;
    select_events = dlsym(xinput_handle, "XISelectEvents");
    XISetMask(pen_bits, XI_RawMotion);
    XISetMask(pen_bits, XI_RawButtonPress);
    XISetMask(pen_bits, XI_RawButtonRelease);
    XISetMask(mouse_bits, XI_RawButtonPress);
    XISetMask(mouse_bits, XI_RawButtonRelease);
    if (!select_events || select_events(display, DefaultRootWindow(display), masks, master ? 2 : 1) != Success)
        return FALSE;

    if (!pen) pen = &bridge.pen[bridge.pens++];     /* A second context must not reset a stroke. */
    pen->device = target->id;
    pen->cursor = cursor;
    bridge.master = master;
    bridge_add_owner(owner);
    return TRUE;
}

unsigned int bridge_lost_buttons(void)
{
    unsigned int i, lost = 0;
    for (i = 0; i < bridge.pens; ++i) lost |= bridge.pen[i].lost;
    return lost;
}

unsigned int bridge_held_buttons(void)
{
    unsigned int i, held = 0;
    for (i = 0; i < bridge.pens; ++i) held |= bridge.pen[i].down;
    return held;
}

/* The same absolute axes that Wintab uses, as a fraction of the X screen. */
static const double *bridge_position(const struct bridge_pen *pen, double position[2])
{
    int xmax = gSysDevice.X.axMax, ymax = gSysDevice.Y.axMax;
    if (xmax <= 0 || ymax <= 0 || (pen->valid & 3) != 3) return NULL;
    position[0] = pen->axes[0] / (xmax + 1.0);
    position[1] = pen->axes[1] / (ymax + 1.0);
    return position;
}

/* A foreground canvas gets the pen without asking the X server. If a palette
 * or another application was active, the stroke belongs to the canvas under it.
 * A menu or a palette under the pen uses ordinary pointer events. */
static HWND bridge_receiver(const double *position)
{
    HWND hwnd = NtUserGetForegroundWindow();
    if (bridge_owns(hwnd)) return hwnd;
    hwnd = bridge_window_at(position);
    return bridge_owns(hwnd) && NtUserIsWindowEnabled(hwnd) ? hwnd : 0;
}

/* Tell the application that the pen came to one of its windows, or with 0 that it
 * left. The packet of that message has no contact in it. */
static void bridge_proximity(struct bridge_pen *pen, HWND target, DWORD time)
{
    XProximityNotifyEvent event = {.deviceid = pen->device, .time = time, .axes_count = 6};
    unsigned int i;

    if (pen->present == target) return;
    for (i = 0; i < 6; ++i) event.axis_data[i] = i == 2 ? 0 : pen->axes[i];
    button_state[pen->cursor] = 0;
    if (pen->present)
    {
        bridge_count(COUNT_PEN_OUT);
        tablet_proximity(pen->present, (XEvent *)&event, FALSE);
    }
    pen->present = target;
    if (!target) return;
    /* If the other end of the pen was there, it was turned over. */
    for (i = 0; i < bridge.pens; ++i)
    {
        if (&bridge.pen[i] == pen) continue;
        bridge_lose(&bridge.pen[i], ~0u);
        bridge_proximity(&bridge.pen[i], 0, time);
    }
    bridge_count(COUNT_PEN_IN);
    tablet_proximity(target, (XEvent *)&event, TRUE);
}

static void bridge_packet(struct bridge_pen *pen, HWND target, unsigned int button, BOOL down, DWORD time)
{
    XEvent event = {0};
    XDeviceMotionEvent *motion = (XDeviceMotionEvent *)&event;
    XDeviceButtonEvent *click = (XDeviceButtonEvent *)&event;
    int i;

    if ((pen->valid & 3) != 3) return;
    bridge_proximity(pen, target, time);
    /* Use the state at event time. Querying the X server here can block and
     * can see a later button state during quick successive taps. */
    button_state[pen->cursor] = pen->down & ~pen->lost;
    if (button)
    {
        click->type = down ? button_press_type : button_release_type;
        click->deviceid = pen->device;
        click->time = time;
        click->button = button;
        click->axes_count = 6;
        for (i = 0; i < 6; ++i) click->axis_data[i] = pen->axes[i];
        tablet_button(target, &event, FALSE);
    }
    else
    {
        motion->type = motion_type;
        motion->deviceid = pen->device;
        motion->time = time;
        motion->axes_count = 6;
        for (i = 0; i < 6; ++i) motion->axis_data[i] = pen->axes[i];
        motion_event(target, &event);
    }
}

/* Finish the presses whose release will not come in time, or not at all. */
static void bridge_lose(struct bridge_pen *pen, unsigned int mask)
{
    unsigned int button;

    mask &= pen->down & ~pen->lost;
    pen->stale = 0;
    if (!mask) return;
    if (mask & TIP) pen->axes[2] = 0;
    for (button = 1; button <= 32; ++button)
    {
        unsigned int bit = 1u << (button - 1);
        if (!(mask & bit)) continue;
        pen->lost |= bit;
        bridge_count(COUNT_LOST_RELEASE);
        bridge_button_lost(pen - bridge.pen, button, pen->last_time);
        if (pen->target) bridge_packet(pen, pen->target, button, FALSE, pen->last_time);
    }
    if (!(pen->down & ~pen->lost)) pen->target = 0;
}

/* XInput numbers physical buttons from 1. The Wintab primary tip occupies
 * bit 0, matching the first physical button in WTInfo. */
static void bridge_press(struct bridge_pen *pen, unsigned int button, DWORD time)
{
    double values[2];
    const double *position = bridge_position(pen, values);
    unsigned int i, bit = 1u << (button - 1);

    /* The other end of the pen cannot touch the tablet at the same time. */
    for (i = 0; i < bridge.pens; ++i) if (&bridge.pen[i] != pen) bridge_lose(&bridge.pen[i], ~0u);
    if (!(pen->down & ~pen->lost)) pen->target = bridge_receiver(position);
    pen->down |= bit;
    pen->lost &= ~bit;
    pen->aside = FALSE;
    if (bit == TIP)
    {
        pen->touched = pen->axes[2] > 0;
        pen->zero = FALSE;
    }
    bridge_button(pen - bridge.pen, button, TRUE, time, position);
    if (pen->target) bridge_packet(pen, pen->target, button, TRUE, time);
}

static void bridge_release(struct bridge_pen *pen, unsigned int button, DWORD time)
{
    double values[2];
    unsigned int bit = 1u << (button - 1);
    BOOL known = pen->lost & bit;

    pen->down &= ~bit;
    pen->lost &= ~bit;
    pen->stale &= ~bit;
    if (bit == TIP) pen->axes[2] = 0;
    bridge_button(pen - bridge.pen, button, FALSE, time, bridge_position(pen, values));
    if (!known && pen->target) bridge_packet(pen, pen->target, button, FALSE, time);
    if (!(pen->down & ~pen->lost)) pen->target = 0;
}

/* The mouse is in use. A pen that went quiet with a button down has left.
 * One that still reports pressure is drawing, and the mouse was only nudged.
 * That is also likely if the pen is moving through the air. */
static void bridge_mouse_used(BOOL pressed, DWORD time)
{
    unsigned int i;
    for (i = 0; i < bridge.pens; ++i)
    {
        struct bridge_pen *pen = &bridge.pen[i];
        DWORD quiet = time - pen->last_time;
        if (pen->stale) bridge_lose(pen, pen->stale);
        if ((pen->down & ~pen->lost) &&
            (quiet >= IDLE || ((pen->down & TIP) && pen->touched && pen->axes[2] <= 0)))
            bridge_lose(pen, ~0u);
        if (pen->aside || (pen->down & ~pen->lost)) continue;
        if (!pressed && quiet < AWAY && time - pen->rest_time < STILL) continue;
        pen->aside = TRUE;
        bridge_proximity(pen, 0, time);
    }
}

enum bridge_origin bridge_ordinary_motion(POINT root, DWORD time)
{
    if (!bridge.pens) return MOTION_MOUSE;
    if (bridge.current)
    {
        bridge.place = root;
        return bridge.current->aside ? MOTION_IGNORE : MOTION_PEN;
    }
    /* Not a motion. Another window came up under the X pointer. */
    if (bridge.parked && root.x == bridge.place.x && root.y == bridge.place.y) return MOTION_IGNORE;
    bridge.parked = 0;
    bridge_mouse_used(FALSE, time);
    return MOTION_MOUSE;
}

BOOL bridge_pen_aside(void)
{
    return bridge.current && bridge.current->aside;
}

/* Decide whether the pen is in use, or only lies there. */
static void bridge_watch_rest(struct bridge_pen *pen, DWORD time)
{
    BOOL used = pen->axes[2] > 0 || (pen->down & ~pen->lost);

    if (!used && fabs(pen->axes[0] - pen->rest[0]) <= AREA && fabs(pen->axes[1] - pen->rest[1]) <= AREA) return;
    pen->rest[0] = pen->axes[0];
    pen->rest[1] = pen->axes[1];
    pen->rest_time = time;
    if (used || !bridge_mouse_held()) pen->aside = FALSE;
}

static void bridge_motion(struct bridge_pen *pen, XIRawEvent *raw)
{
    double old[6];
    BOOL reset;
    DWORD time = raw->time;
    HWND foreground, target;
    int i, k = 0;

    if (pen->stale && time - pen->stale_time > SAME_GESTURE) bridge_lose(pen, pen->stale);
    memcpy(old, pen->axes, sizeof(old));
    /* XI2 only sends changed axes, with no gaps in the values array. */
    for (i = 0; i < 6 && i < raw->valuators.mask_len * 8; ++i)
        if (XIMaskIsSet(raw->valuators.mask, i))
        {
            pen->axes[i] = raw->valuators.values[k++];
            pen->valid |= 1 << i;
        }
    /* Xwayland resets everything but the position when the pen leaves. */
    reset = !pen->axes[2] && !pen->axes[3] && !pen->axes[4] && !pen->axes[5] &&
            (old[2] || old[3] || old[4] || old[5]) && pen->axes[0] == old[0] && pen->axes[1] == old[1];
    pen->left = reset && (old[3] || old[4] || old[5]);  /* Without tilt it can be an ordinary lift. */
    bridge_watch_rest(pen, time);

    if (pen->axes[2] > 0)
    {
        pen->touched = TRUE;
        pen->zero = FALSE;
        pen->stale = 0;
        /* The server still has the old press, so it will not announce this one. */
        if (pen->lost & TIP) bridge_press(pen, 1, time);
    }
    else if (pen->down & ~pen->lost)
    {
        /* A release can follow in the next frame, so decide when the batch ends. */
        if (reset)
        {
            if (!pen->stale) pen->stale_time = time;
            pen->stale = pen->down & ~pen->lost;
        }
        /* Or the release was consumed without a notice, by a title bar for
         * example, and the pen is back and hovering. */
        else if ((pen->down & ~pen->lost & TIP) && pen->touched)
        {
            if (!pen->zero) pen->zero_time = time;
            else if (!pen->stale && time - pen->zero_time >= LIFTED)
            {
                pen->stale = TIP;
                pen->stale_time = time;
            }
            pen->zero = TRUE;
        }
    }

    if (pen->aside) return;
    foreground = NtUserGetForegroundWindow();
    target = (pen->down & ~pen->lost) ? pen->target : bridge_owns(foreground) ? foreground : 0;
    if (target) bridge_packet(pen, target, 0, FALSE, time);
    else if (pen->axes[2] > 0 && NtUserGetWindowThread(foreground, NULL) == GetCurrentThreadId())
        bridge_count(COUNT_OTHER_WINDOW);
}

/* Sees all XI2 events first. Returns TRUE for those Wine did not ask for. */
BOOL bridge_xi2_event(XGenericEventCookie *cookie)
{
    XIRawEvent *raw = cookie->data;
    struct bridge_pen *pen;
    BOOL down = cookie->evtype == XI_RawButtonPress;

    if (!bridge.pens) return FALSE;
    if (cookie->evtype == XI_DeviceChanged)
    {
        XIDeviceChangedEvent *change = cookie->data;
        if (change->reason != XISlaveSwitch || change->deviceid != bridge.master) return FALSE;
        pen = bridge_find_pen(change->sourceid);
        if (pen) bridge.parked = 0;
        else if (bridge.current) bridge.parked = change->sourceid;
        bridge.current = pen;
        if (!pen) bridge_mouse_used(FALSE, change->time);
        return FALSE;
    }
    if (cookie->evtype != XI_RawMotion && !down && cookie->evtype != XI_RawButtonRelease) return FALSE;

    if ((pen = bridge_find_pen(raw->deviceid)))
    {
        bridge.current = pen;
        bridge.parked = 0;
        if (cookie->evtype == XI_RawMotion) bridge_motion(pen, raw);
        else if (raw->detail > 0 && raw->detail <= 32)
        {
            if (down) bridge_press(pen, raw->detail, raw->time);
            else bridge_release(pen, raw->detail, raw->time);
        }
        pen->last_time = raw->time;
        return TRUE;
    }
    if (raw->deviceid != bridge.master || cookie->evtype == XI_RawMotion) return FALSE;
    /* The master repeats the pen's buttons. Only the mouse is new here. */
    if (!bridge_find_pen(raw->sourceid))
    {
        double position[2];
        unsigned int held;
        BOOL known;
        if (down) bridge_mouse_used(TRUE, raw->time);
        /* While the pen is drawing or holds the same button, a click of the mouse is an accident. */
        held = bridge_held_buttons() & ~bridge_lost_buttons();
        known = raw->sourceid == bridge.parked && raw->detail > 0 && raw->detail <= BRIDGE_WHEEL &&
                !(held & (TIP | 1u << (raw->detail - 1))) && bridge_mouse_position(raw->sourceid, position);
        bridge_button(BRIDGE_MOUSE, raw->detail, down, raw->time, known ? position : NULL);
    }
    return TRUE;
}

/* All queued X events have been handled. */
void bridge_batch_end(void)
{
    unsigned int i;
    for (i = 0; i < bridge.pens; ++i)
    {
        struct bridge_pen *pen = &bridge.pen[i];
        if (pen->stale) bridge_lose(pen, pen->stale);
        if (pen->left && !(pen->down & ~pen->lost)) bridge_proximity(pen, 0, pen->last_time);
    }
    bridge_flush_click();
}
