/* Included by Wine 11.23's win32u/window.c before get_visible_rect.
 *
 * Paint draws its own title bar and frame. When it is maximised, it expects
 * Windows to keep the resize border outside the monitor. X11 window managers
 * fit the X window to the screen instead. Paint also cuts the border off with
 * a window region, so the desktop showed through a gap at the edges. Leave the
 * border out of the X window, and the picture fills the screen. */
#include <stdlib.h>

static int bridge_border( UINT dpi )
{
    return NtUserGetSystemMetricsForDpi( SM_CXSIZEFRAME, dpi ) + NtUserGetSystemMetricsForDpi( SM_CXPADDEDBORDER, dpi );
}

static BOOL bridge_frame_style( UINT style )
{
    return (style & (WS_CHILD | WS_MINIMIZE | WS_CAPTION | WS_THICKFRAME)) == (WS_CAPTION | WS_THICKFRAME);
}

/* The monitor that a maximised Paint fills in the window manager's full screen.
 * Paint places its picture and menus in the work area, so there it has to be
 * the whole monitor. */
RECT bridge_full_monitor;

static void bridge_full_screen( HWND hwnd, const RECT *window )
{
    UINT style = NtUserGetWindowLongW( hwnd, GWL_STYLE ), dpi = get_dpi_for_window( hwnd );
    int border = bridge_border( dpi );
    MONITORINFO monitor;
    RECT inner = *window;

    if (!bridge_frame_style( style )) return;
    InflateRect( &inner, -border, -border );
    monitor = monitor_info_from_rect( inner, dpi );
    if ((style & WS_MAXIMIZE) && EqualRect( &inner, &monitor.rcMonitor )) bridge_full_monitor = inner;
    else SetRectEmpty( &bridge_full_monitor );
}

/* Paint computes its maximised client area from the work area. It leaves the
 * last row free, because Wine always reports a taskbar that hides itself. */
static void bridge_fill_client( HWND hwnd, const RECT *window, RECT *client )
{
    UINT style = NtUserGetWindowLongW( hwnd, GWL_STYLE ), dpi = get_dpi_for_window( hwnd );
    int border = bridge_border( dpi );
    MONITORINFO monitor;
    RECT inner = *window;

    if (!bridge_frame_style( style ) || !(style & WS_MAXIMIZE)) return;
    InflateRect( &inner, -border, -border );
    monitor = monitor_info_from_rect( inner, dpi );
    if ((client->left == inner.left && client->top == inner.top && client->right == inner.right &&
         (client->bottom == inner.bottom || client->bottom == inner.bottom - 1)) ||
        (client->left == monitor.rcWork.left && client->top == monitor.rcWork.top && client->right == monitor.rcWork.right &&
         (client->bottom == monitor.rcWork.bottom || client->bottom == monitor.rcWork.bottom - 1)))
        *client = inner;
}

static BOOL bridge_hidden_border( HWND hwnd, UINT style, const struct window_rects *rects, UINT dpi, RECT *visible )
{
    int border = bridge_border( dpi );
    RECT inner = rects->window;

    if (!bridge_frame_style( style )) return FALSE;
    InflateRect( &inner, -border, -border );
    if (IsRectEmpty( &inner )) return FALSE;
    if (style & WS_MAXIMIZE)
    {
        /* Frames drawn by the window manager have the caption above the client area. */
        if (!EqualRect( &rects->client, &inner )) return FALSE;
    }
    else
    {
        /* Full screen by the window manager. See bridge_window_rect in winex11.drv. */
        MONITORINFO monitor = monitor_info_from_rect( inner, dpi );
        if (!EqualRect( &rects->window, &rects->client ) || !EqualRect( &inner, &monitor.rcMonitor )) return FALSE;
    }
    *visible = inner;
    return TRUE;
}

/* The region that only cuts off the border is not needed any more. It would
 * also cut the part of a full screen that belongs to the panel. */
static BOOL bridge_border_region( HWND hwnd, HRGN region )
{
    int border = bridge_border( get_thread_dpi() );
    UINT style = NtUserGetWindowLongW( hwnd, GWL_STYLE );
    RECT box;

    return region && bridge_frame_style( style ) && (style & WS_MAXIMIZE) &&
           NtGdiGetRgnBox( region, &box ) == SIMPLEREGION && box.left == border && box.top == border;
}

/* Paint can remember a floating size as large as the screen. Restore Down and
 * dragging the title bar would then change nothing, so use 80% instead. The
 * start-up helper knows that size from the 90% that older versions left. */
static void bridge_floating_size( HWND hwnd, RECT *rect )
{
    int slack = 2 * bridge_border( get_thread_dpi() );
    MONITORINFO monitor = monitor_info_from_rect( *rect, get_thread_dpi() );
    int width = monitor.rcWork.right - monitor.rcWork.left, height = monitor.rcWork.bottom - monitor.rcWork.top;

    if (!getenv( "CSP_BRIDGE_WINDOWED" ) ||
        !bridge_frame_style( NtUserGetWindowLongW( hwnd, GWL_STYLE )) ||
        rect->right - rect->left < width || rect->bottom - rect->top < height ||
        rect->right - rect->left > monitor.rcMonitor.right - monitor.rcMonitor.left + slack ||
        rect->bottom - rect->top > monitor.rcMonitor.bottom - monitor.rcMonitor.top + slack)
        return;
    SetRect( rect, monitor.rcWork.left + width / 10, monitor.rcWork.top + height / 10,
             monitor.rcWork.left + width / 10 + width * 8 / 10, monitor.rcWork.top + height / 10 + height * 8 / 10 );
}
