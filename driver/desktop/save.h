/* Included in Wine 11.23 comdlg32/filedlg.c. Leave custom templates alone. */
static BOOL bridge_save_dialog( const FileOpenDlgInfos *info )
{
    return (info->DlgInfos.dwDlgProp & FODPROP_SAVEDLG) &&
           !(info->ofnInfos->Flags & (OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE)) &&
           GetEnvironmentVariableW( L"CSP_BRIDGE_SAVE", NULL, 0 );
}

static SIZE bridge_save_size;

static void bridge_size_save( HWND hwnd, const FileOpenDlgInfos *info )
{
    HWND owner = info->ofnInfos->hwndOwner;
    MONITORINFO monitor = { .cbSize = sizeof(monitor) };
    const RECT *work = &monitor.rcWork;
    int width, height, dpi = GetDpiForWindow( hwnd );

    if (!GetMonitorInfoW( MonitorFromWindow( owner ? owner : hwnd, MONITOR_DEFAULTTONEAREST ), &monitor )) return;
    width = bridge_save_size.cx ? bridge_save_size.cx : MulDiv( 1040, dpi, 96 );
    height = bridge_save_size.cy ? bridge_save_size.cy : MulDiv( 690, dpi, 96 );
    width = max( info->initial_size.x, min( width, work->right - work->left - 32 ));
    height = max( info->initial_size.y, min( height, work->bottom - work->top - 32 ));
    SetWindowPos( hwnd, NULL, work->left + (work->right - work->left - width) / 2,
                  work->top + (work->bottom - work->top - height) / 2, width, height,
                  SWP_NOACTIVATE | SWP_NOZORDER );
}

static void bridge_columns( HWND dlg, HWND view )
{
    HWND list = FindWindowExW( view, NULL, WC_LISTVIEWW, NULL );
    RECT rect;

    if (list && GetClientRect( list, &rect ))
    {
        int base = GetDpiForWindow( dlg );
        int size = MulDiv( 90, base, 96 ), type = MulDiv( 152, base, 96 ), date = MulDiv( 202, base, 96 );
        SendMessageW( list, WM_SETFONT, SendMessageW( dlg, WM_GETFONT, 0, 0 ), TRUE );
        SendMessageW( list, LVM_SETCOLUMNWIDTH, 0, max( MulDiv( 200, base, 96 ), rect.right - size - type - date - 24 ));
        SendMessageW( list, LVM_SETCOLUMNWIDTH, 1, size );
        SendMessageW( list, LVM_SETCOLUMNWIDTH, 2, type );
        SendMessageW( list, LVM_SETCOLUMNWIDTH, 3, date );
        SendMessageW( list, LVM_SETCOLUMNWIDTH, 4, 0 );
    }
}

/* Navigation creates a fresh shell view, including the places bar and Up button. */
static void bridge_show_folder( HWND dlg, LPCITEMIDLIST pidl )
{
    WCHAR path[MAX_PATH] = {0};
    HWND field = GetDlgItem( dlg, edt2 );
    FileOpenDlgInfos *info = get_filedlg_infoptr( dlg );
    if (!field || !info || !bridge_save_dialog( info )) return;
    if (!SHGetPathFromIDListW( pidl, path ))
        GetDlgItemTextW( dlg, IDC_LOOKIN, path, ARRAY_SIZE(path) );
    SetWindowTextW( field, path );
    SendMessageW( field, EM_SETSEL, lstrlenW(path), lstrlenW(path) );
    SendMessageW( field, EM_SCROLLCARET, 0, 0 );

    bridge_columns( dlg, info->ShellInfos.hwndView );
}
