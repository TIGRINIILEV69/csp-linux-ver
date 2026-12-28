/* Included by Wine 11.23 win32u/defwnd.c at the caption move loop. */
#include <stdlib.h>

static BOOL bridge_caption( HWND hwnd, WPARAM command, DWORD style )
{
    WCHAR name[128];
    UNICODE_STRING str = {0, sizeof(name), name};

    return command == (SC_MOVE | HTCAPTION) && !(style & WS_CHILD) &&
           getenv( "CSP_BRIDGE_WINDOWED" ) && NtUserGetClassName( hwnd, FALSE, &str ) &&
           !wcscmp( name, u"742DEA58-ED6B-4402-BC11-20DFC6D08040" );
}

/* Only the Paint frame can be tiled. Preserve its floating size when dragging
 * straight from one edge to another. A manual resize invalidates the match. */
static _Thread_local HWND bridge_tiled;
static _Thread_local RECT bridge_tile, bridge_floating;

static void bridge_unsnap( HWND hwnd, POINT grab, RECT *rect, BOOL zoomed )
{
    RECT normal;
    int width, offset;

    if (zoomed)
    {
        NtUserShowWindow( hwnd, SW_RESTORE );
        if (!get_window_rect_rel( hwnd, COORDS_PARENT, &normal, get_thread_dpi() )) return;
    }
    else if (hwnd == bridge_tiled && EqualRect( rect, &bridge_tile )) normal = bridge_floating;
    else return;

    width = normal.right - normal.left;
    offset = muldiv( grab.x - rect->left, width, max( 1, rect->right - rect->left ));
    OffsetRect( &normal, grab.x - offset - normal.left, rect->top - normal.top );
    *rect = normal;
    NtUserSetWindowPos( hwnd, 0, normal.left, normal.top, width, normal.bottom - normal.top,
                        SWP_NOZORDER | SWP_NOACTIVATE );
}

static void bridge_snap( HWND hwnd, POINT pt, RECT floating )
{
    RECT point = { pt.x, pt.y, pt.x + 1, pt.y + 1 };
    MONITORINFO monitor = monitor_info_from_rect( point, get_thread_dpi() );
    RECT work = monitor.rcWork;
    int edge = max( 8, get_system_metrics( SM_CXDRAG ) * 2 );
    int middle = work.left + (work.right - work.left) / 2;

    bridge_tiled = 0;
    if (pt.y < work.top + edge)
    {
        /* Give Restore an on-screen rectangle on the destination display. */
        int width = floating.right - floating.left, height = floating.bottom - floating.top;
        NtUserSetWindowPos( hwnd, 0, middle - width / 2, work.top + max( 0, (work.bottom - work.top - height) / 2 ),
                            width, height, SWP_NOZORDER | SWP_NOACTIVATE );
        NtUserShowWindow( hwnd, SW_MAXIMIZE );
        return;
    }
    if (pt.x < work.left + edge) work.right = middle;
    else if (pt.x >= work.right - edge) work.left = middle;
    else return;

    if (NtUserSetWindowPos( hwnd, 0, work.left, work.top, work.right - work.left, work.bottom - work.top,
                            SWP_NOZORDER | SWP_NOACTIVATE ))
    {
        bridge_tiled = hwnd;
        bridge_tile = work;
        bridge_floating = floating;
    }
}
