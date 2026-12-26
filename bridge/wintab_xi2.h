/* Included in winex11.drv/wintab.c. Use the actual Xwayland pen, never the
 * master pointer (which also carries mouse events). The Wintab owner and
 * the X event queue belong to this Wine thread. */
#include <X11/extensions/XInput2.h>

static __thread struct {
    HWND owner;
    int device, cursor, valid, axes[6];
} bridge_pen;

static BOOL bridge_select_pen(Display *display, XDeviceInfo *target, HWND owner, int cursor)
{
    unsigned char bits[XIMaskLen(XI_RawMotion)] = {0};
    XIEventMask mask = {target->id, sizeof(bits), bits};
    typeof(XISelectEvents) *select_events;
    if (!bridge_is_pen(target)) return FALSE;
    select_events = dlsym(xinput_handle, "XISelectEvents");
    XISetMask(bits, XI_RawMotion);
    XISetMask(bits, XI_RawButtonPress);
    XISetMask(bits, XI_RawButtonRelease);
    if (!select_events || select_events(display, DefaultRootWindow(display), &mask, 1) != Success)
        return FALSE;

    memset(&bridge_pen, 0, sizeof(bridge_pen));
    bridge_pen.owner = owner;
    bridge_pen.device = target->id;
    bridge_pen.cursor = cursor;
    return TRUE;
}

BOOL bridge_pen_event(XGenericEventCookie *cookie);
BOOL bridge_pen_event(XGenericEventCookie *cookie)
{
    XIRawEvent *raw = cookie->data;
    HWND foreground;
    XEvent event = {0};
    int i, k = 0;
    XDeviceMotionEvent *motion = (XDeviceMotionEvent *)&event;
    XDeviceButtonEvent *button = (XDeviceButtonEvent *)&event;

    if (!bridge_pen.owner || (cookie->evtype != XI_RawMotion &&
        cookie->evtype != XI_RawButtonPress && cookie->evtype != XI_RawButtonRelease) ||
        raw->deviceid != bridge_pen.device) return FALSE;

    foreground = NtUserGetForegroundWindow();
    if (foreground != bridge_pen.owner)
    {
        bridge_pen.axes[2] = 0;
        button_state[bridge_pen.cursor] = 0;
        if (!foreground || NtUserGetWindowThread(foreground, NULL) != GetCurrentThreadId())
        {
            /* Motion outside Paint invalidates coordinates, not the matching
             * release. Complete only a press owned by our window, without
             * moving the pointer or using another application's coordinates. */
            if (cookie->evtype == XI_RawButtonRelease && raw->detail == 1)
                bridge_tip(0, (POINT){0, 0}, raw->time, FALSE);
            bridge_pen.valid = 0;
            return TRUE;
        }
    }
    /* XI2 only sends changed axes, with no gaps in the values array. */
    for (i = 0; i < 6 && i < raw->valuators.mask_len * 8; ++i)
        if (XIMaskIsSet(raw->valuators.mask, i))
        {
            bridge_pen.axes[i] = (int)raw->valuators.values[k++];
            bridge_pen.valid |= 1 << i;
        }
    if (cookie->evtype != XI_RawMotion && raw->detail == 1)
    {
        if ((bridge_pen.valid & 3) == 3) bridge_pointer(raw, foreground, bridge_pen.axes);
        else if (cookie->evtype == XI_RawButtonRelease)
            bridge_tip(0, (POINT){0, 0}, raw->time, FALSE);
    }
    if (foreground != bridge_pen.owner)
    {
        /* Popups on Paint's UI thread use pointer events, not Wintab. */
        if (cookie->evtype == XI_RawMotion && bridge_pen.axes[2] > 0) bridge_count(10);
        bridge_pen.axes[2] = 0;
        return TRUE;
    }
    if (cookie->evtype == XI_RawMotion)
    {
        if ((bridge_pen.valid & 3) != 3) return TRUE;
        motion->type = motion_type;
        motion->deviceid = raw->deviceid;
        motion->time = raw->time;
        motion->axes_count = 6;
        memcpy(motion->axis_data, bridge_pen.axes, sizeof(bridge_pen.axes));
        motion_event(bridge_pen.owner, &event);
    }
    else if (raw->detail > 0 && raw->detail <= 32)
    {
        /* XInput numbers physical buttons from 1. The Wintab primary tip
         * occupies bit 0, matching the first physical button in WTInfo. */
        unsigned int bit = 1u << (raw->detail - 1);
        /* Use the state at event time. Querying the X server here can block
         * and can see a later button state during quick successive taps. */
        if (cookie->evtype == XI_RawButtonPress)
            button_state[bridge_pen.cursor] |= bit;
        else
        {
            button_state[bridge_pen.cursor] &= ~bit;
            if (raw->detail == 1) bridge_pen.axes[2] = 0;
        }
        if ((bridge_pen.valid & 3) != 3) return TRUE;
        button->type = cookie->evtype == XI_RawButtonPress ? button_press_type : button_release_type;
        button->deviceid = raw->deviceid;
        button->time = raw->time;
        button->button = raw->detail;
        button->axes_count = 6;
        memcpy(button->axis_data, bridge_pen.axes, sizeof(bridge_pen.axes));
        tablet_button(bridge_pen.owner, &event, FALSE);
    }
    return TRUE;
}
