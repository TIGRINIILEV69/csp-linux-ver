/* Translate the same absolute tablet axes used by Wintab to Wine desktop
 * coordinates. Keep the pointer path independent of tablet context focus. */
extern void bridge_tip(HWND target, POINT pos, DWORD time, BOOL down);

static void bridge_pointer(XIRawEvent *raw, HWND foreground, int *axes)
{
    Display *display = raw->display;
    int screen = DefaultScreen(display);
    int width = DisplayWidth(display, screen), height = DisplayHeight(display, screen);
    int xmax = gSysDevice.X.axMax, ymax = gSysDevice.Y.axMax;
    POINT pos;

    if (xmax <= 0 || ymax <= 0 || axes[0] < 0 || axes[1] < 0) return;
    pos = root_to_virtual_screen((long long)axes[0] * width / (xmax + 1LL),
                                 (long long)axes[1] * height / (ymax + 1LL));
    bridge_tip(foreground, pos, raw->time, raw->evtype == XI_RawButtonPress);
}
