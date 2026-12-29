/* Included by Wine 11.23's winex11.drv/window.c. */

static BOOL bridge_paint_class( HWND hwnd, const WCHAR *expected )
{
    WCHAR name[256];
    UNICODE_STRING str = {0, sizeof(name), name};

    return process_name && !strcmp( process_name, "clipstudiopaint.exe" ) &&
           NtUserGetClassName( hwnd, FALSE, &str ) && !wcscmp( name, expected );
}

/* Paint 2.0.6 puts a chain of transparent 1x1 owners between the frame and
 * its dialogues. Keep their HWNDs, but don't turn them into desktop windows.
 * The real dialogues get a WM_TRANSIENT_FOR pointing at the frame instead. */
static BOOL bridge_paint_proxy( HWND hwnd )
{
    return (NtUserGetWindowLongW( hwnd, GWL_EXSTYLE ) & WS_EX_LAYERED) &&
           bridge_paint_class( hwnd, u"742DEA58-ED6B-4402-BC11-20DFC6D08040-2D2FC079-EABA-46f4-9B20-A910FB25B322" );
}

/* Menus take focus and share a class with dialogues. Only the borderless
 * owned popups should be skipped in Alt+Tab. */
static BOOL bridge_paint_menu( HWND hwnd, DWORD style, DWORD ex_style )
{
    return (style & (WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU)) == WS_POPUP &&
           !(ex_style & WS_EX_APPWINDOW) && NtUserGetWindowRelative( hwnd, GW_OWNER ) &&
           bridge_paint_class( hwnd, u"742DEA58-ED6B-4402-BC11-20DFC6D08040-6571DDC4-B3AA-45e4-9D35-57C0C1E90AD5" );
}

/* KWin keeps an ordinary ConfigureRequest inside the work area. During a
 * Wine caption drag, send the requested position to the WM explicitly.
 * Unlike _NET_WM_MOVERESIZE this leaves the pointer grab with Wine, so a
 * pen or mouse release still ends the move. */
static BOOL bridge_move_frame( struct x11drv_win_data *data, UINT mask, const XWindowChanges *changes )
{
    GUITHREADINFO info = { .cbSize = sizeof(info) };
    XEvent event = {0};
    Atom move;

    if (!data->managed || data->pending_state.wm_state != NormalState ||
        (mask & (CWX | CWY | CWWidth | CWHeight)) != (CWX | CWY) ||
        !getenv( "CSP_BRIDGE_WINDOWED" ) ||
        !NtUserGetGUIThreadInfo( GetCurrentThreadId(), &info ) || info.hwndMoveSize != data->hwnd)
        return FALSE;

    move = XInternAtom( data->display, "_NET_MOVERESIZE_WINDOW", False );
    if (!is_net_supported( move )) return FALSE;

    event.xclient.type = ClientMessage;
    event.xclient.window = data->whole_window;
    event.xclient.message_type = move;
    event.xclient.format = 32;
    /* EWMH: static gravity, x and y present, source = application. */
    event.xclient.data.l[0] = StaticGravity | (1 << 8) | (1 << 9) | (1 << 12);
    event.xclient.data.l[1] = changes->x;
    event.xclient.data.l[2] = changes->y;
    return XSendEvent( data->display, root_window, False,
                       SubstructureRedirectMask | SubstructureNotifyMask, &event );
}

/* The part of a frame that Paint draws itself, kept outside the monitor while
 * the window is maximised or full screen. The other half is win32u's
 * bridge_hidden_border. */
static BOOL bridge_own_frame( const struct x11drv_win_data *data, DWORD style, int *border )
{
    UINT dpi = NtUserGetDpiForWindow( data->hwnd );
    const RECT *window = &data->rects.window, *client = &data->rects.client;

    *border = NtUserGetSystemMetricsForDpi( SM_CXSIZEFRAME, dpi ) + NtUserGetSystemMetricsForDpi( SM_CXPADDEDBORDER, dpi );
    return data->managed && (style & (WS_CHILD | WS_CAPTION | WS_THICKFRAME)) == (WS_CAPTION | WS_THICKFRAME) &&
           client->left - window->left <= *border && client->top - window->top <= *border && !IsRectEmpty( client );
}

static BOOL bridge_covers_monitor( const RECT *rect )
{
    MONITORINFO info = { .cbSize = sizeof(info) };

    return NtUserGetMonitorInfo( NtUserMonitorFromRect( rect, MONITOR_DEFAULTTONEAREST ), &info ) &&
           EqualRect( rect, &info.rcMonitor );
}

/* The window manager reports the area that is on screen. */
static RECT bridge_window_rect( const struct x11drv_win_data *data, RECT rect, BOOL maximized )
{
    int border;

    if (!bridge_own_frame( data, NtUserGetWindowLongW( data->hwnd, GWL_STYLE ), &border ))
        return window_rect_from_visible( &data->rects, rect );
    if (maximized || bridge_covers_monitor( &rect )) InflateRect( &rect, border, border );
    return rect;
}
