/* Included in mouse.c after send_mouse_input. XI2 raw events normally precede
 * a core X button event with the same timestamp. Let Wine handle that event.
 * Only fill a gap if the batch ends or the next tip transition arrives. */
struct bridge_edge {
    HWND target;
    POINT pos;
    DWORD time;
    BOOL down, has_position;
};

static __thread struct {
    struct bridge_edge pending;
    HWND pressed;
    DWORD native[2], supplied[2];
    BOOL native_valid[2], supplied_valid[2];
} bridge_click;

void bridge_flush_click(void);
void bridge_tip(HWND target, POINT pos, DWORD time, BOOL down);

void bridge_flush_click(void)
{
    struct bridge_edge edge = bridge_click.pending;
    UINT flags;
    if (!edge.target) return;
    bridge_click.pending.target = 0;
    if (edge.down && edge.target != NtUserGetForegroundWindow())
    {
        bridge_click.pressed = 0;
        return;
    }
    if (NtUserGetWindowThread(edge.target, NULL) != GetCurrentThreadId()) return;
    flags = edge.down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    bridge_click.supplied[edge.down] = edge.time;
    bridge_click.supplied_valid[edge.down] = TRUE;
    bridge_count(edge.down ? 8 : 9);
    if (edge.has_position) flags |= MOUSEEVENTF_ABSOLUTE;
    send_mouse_input(edge.target, edge.pos, flags, 0,
                     EVENT_x11_time_to_win32_time(edge.time), NULL);
}

void bridge_tip(HWND target, POINT pos, DWORD time, BOOL down)
{
    RECT rect;
    BOOL has_position = !!target;
    bridge_flush_click();
    if (down)
    {
        bridge_click.pressed = 0;
        if (!target || NtUserGetWindowThread(target, NULL) != GetCurrentThreadId() ||
            !NtUserGetWindowRect(target, &rect, 0) || pos.x < rect.left || pos.x >= rect.right ||
            pos.y < rect.top || pos.y >= rect.bottom) return;
        bridge_click.pressed = target;
    }
    else
    {
        /* Opening a menu can move focus before the release. Pair it with
         * the original press, never start a click in the newly active app. */
        target = bridge_click.pressed;
        bridge_click.pressed = 0;
        if (!target) return;
    }
    if (bridge_click.native_valid[down] && bridge_click.native[down] == time)
    {
        bridge_click.native_valid[down] = FALSE;
        return;
    }
    bridge_click.pending = (struct bridge_edge){target, pos, time, down, has_position};
}

static BOOL bridge_native_click(DWORD time, BOOL down)
{
    if (bridge_click.pending.target && bridge_click.pending.time == time &&
        bridge_click.pending.down == down)
    {
        bridge_click.pending.target = 0;
        return FALSE;
    }
    if (bridge_click.supplied_valid[down] && bridge_click.supplied[down] == time)
    {
        bridge_click.supplied_valid[down] = FALSE;
        return TRUE;
    }
    bridge_click.native[down] = time;
    bridge_click.native_valid[down] = TRUE;
    return FALSE;
}
