#include "pendriver.h"

#include "runtime.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>

#include <filesystem>

namespace fs = std::filesystem;

namespace bridge::pendriver {

namespace {

constexpr char Source[] = "https://dl.winehq.org/wine/source/11.x/wine-11.23.tar.xz";
constexpr char SourceSha256[] = "b3eeee8837383b3eefb65e5b95851a2568d1dc54702cb100207dd0082b1a227f";
constexpr char Version[] = "wine-11.23";
constexpr char Windows[] = "lib/wine/x86_64-windows/";
constexpr char Unix[] = "lib/wine/x86_64-unix/";
// Never combine locally copied loader components with an upgraded system ABI.
constexpr const char *Tracked[] = {
    "bin/wine", "bin/wineserver", "lib/wine/x86_64-unix/wine", "lib/wine/x86_64-unix/wine-preloader",
    "lib/wine/x86_64-unix/ntdll.so", "lib/wine/x86_64-unix/win32u.so", "lib/wine/x86_64-unix/winex11.so",
    "lib/wine/x86_64-windows/winex11.drv"};

fs::path native(const QString &path)
{
    return QFile::encodeName(path).toStdString();
}

/// Whether "wine" means the distribution's copy. /bin and /usr/sbin can be links to /usr/bin.
bool isSystemWine()
{
    const QString found = which("wine");
    std::error_code problem;
    return !found.isEmpty() && fs::equivalent(native(found), native(wineRoot() + "/bin/wine"), problem);
}

QString folderName(int revision, const QString &tag)
{
    return revision > 1 ? QString("wintab-11.23-r%1-%2").arg(revision).arg(tag) : "wintab-11.23-" + tag;
}

/// Identifies the installed Wine build. Empty if a file is missing.
QString buildTag()
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const char *name : Tracked) {
        const QByteArray digest = sha256(wineRoot() + "/" + name);
        if (digest.isEmpty())
            return {};
        hash.addData(QByteArray::fromHex(digest));
    }
    return QString::fromLatin1(hash.result().toHex().left(20));
}

void link(const QString &target, const QString &path)
{
    fs::create_symlink(native(target), native(path));
}

void copy(const QString &source, const QString &target)
{
    if (!QFile::copy(source, target))
        throw Error("Cannot copy " + source + " to " + target + ".");
}

} // namespace

QString wineRoot()
{
    return qEnvironmentVariable("CSP_BRIDGE_WINE_ROOT", "/usr");
}

QString destination()
{
    if (QSysInfo::currentCpuArchitecture() != "x86_64" || !isSystemWine())
        return {};
    const QString tag = buildTag();
    return tag.isEmpty() ? tag : paths().root + "/runners/" + folderName(Revision, tag);
}

QString runner()
{
    const QString folder = paths().root + "/runners/";
    if (qEnvironmentVariable("CSP_BRIDGE_SYSTEM_WINE") == "1" || !QFileInfo(folder).isDir())
        return {};
    const QString current = destination();
    if (current.isEmpty())
        return {};
    // Existing installations can keep using their old driver until upgraded.
    for (int revision = Revision; revision > 0; --revision) {
        const QString root = folder + folderName(revision, current.right(20));
        if (QFileInfo(root + "/" + Unix + "winex11.so").isFile() && QFileInfo(root + "/bin/wine").isExecutable())
            return root + "/bin/wine";
    }
    return {};
}

QString unavailable()
{
    QString version;
    try {
        version = command({"wine", "--version"}, {.folder = {}, .seconds = 8});
    } catch (const Error &) {
        return "Install Wine 11.23 first.";
    }
    if (version == Version)
        return destination().isEmpty() ? "It needs the x86-64 Arch Linux layout with Wine in /usr." : "";
    if (version.startsWith(Version)) // Wine Staging patches winex11.drv, wintab32 and win32u together.
        return "It needs the regular Wine 11.23 package. Found " + version + ".";
    return "It is for Wine 11.23. Found " + version + ".";
}

void installDriver(const QString &driver, const QString &target)
{
    if (target.isEmpty() || target != destination())
        throw Error("The installed Wine build changed. Retry with a matching version.");
    if (QFileInfo(target + "/" + Unix + "winex11.so").isFile())
        return;
    const QString system = wineRoot(), base = QFileInfo(target).path();
    makeFolder(base, true);
    const QTemporaryDir work(base + "/.build-XXXXXX");
    const QString root = work.filePath("wine");
    if (!work.isValid() || !QDir().mkpath(root + "/bin") || !QDir().mkpath(root + "/share") || !QDir().mkpath(root + "/" + Unix))
        throw Error("Cannot write to " + base + ".");
    try {
        copy(system + "/bin/wine", root + "/bin/wine");
        link("wine", root + "/bin/winepath");
        for (const char *path : {"bin/wineserver", "share/wine", "lib/wine/i386-windows"})
            link(system + "/" + path, root + "/" + path);
        // Wine resolves builtin DLLs from the runner before the prefix. Keep
        // all the other Windows modules linked to the distribution's copies.
        const QString objects = QFileInfo(driver).path();
        makeFolder(root + "/" + Windows);
        for (const QFileInfo &file : QDir(system + "/" + Windows).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System)) {
            const QString place = root + "/" + Windows + file.fileName();
            if (file.fileName() == "comdlg32.dll")
                copy(objects + "/comdlg32.dll", place);
            else
                link(file.filePath(), place);
        }
        const QString helper = objects + "/paint-window.exe.so";
        if (QFileInfo(helper).isFile())
            copy(helper, root + "/bin/paint-window.exe.so");
        const QStringList keep{"wine", "wine-preloader", "ntdll.so"};
        for (const QFileInfo &file : QDir(system + "/" + Unix).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System)) {
            const QString place = root + "/" + Unix + file.fileName();
            if (file.fileName() == "winex11.so")
                copy(driver, place);
            else if (file.fileName() == "win32u.so")
                copy(objects + "/win32u.so", place);
            else if (keep.contains(file.fileName())) // Wine resolves its driver directory from the physical loader path.
                copy(file.filePath(), place);
            else
                link(file.filePath(), place);
        }
        if (destination() != target)
            throw Error("Wine changed during setup. Please try again.");
        fs::rename(native(root), native(target));
    } catch (const fs::filesystem_error &error) {
        throw Error(QString("Cannot install the driver. %1").arg(error.what()));
    }
}

void edit(const QString &path, const std::vector<Change> &changes)
{
    QString code = QString::fromUtf8(readFile(path));
    for (const Change &change : changes) {
        if (code.count(change.before) != change.count)
            throw Error(QString("Unexpected Wine source in %1 near “%2”.")
                            .arg(QFileInfo(path).fileName(), change.before.trimmed().section('\n', 0, 0)));
        code.replace(change.before, change.after);
    }
    replaceFile(path, code.toUtf8(), 0644);
}

void patch(const QString &source)
{
    const QString driver = source + "/dlls/winex11.drv/";
    for (const QString &name : resources("driver"))
        if (name.endsWith(".h"))
            replaceFile(driver + name, resource("driver/" + name), 0644);
    const Change shared{R"(#include "x11drv.h")", "#include \"x11drv.h\"\n#include \"wintab_shared.h\""};

    const QString flush = R"(    if (count) TRACE( "processed %d events\n", count );)";
    edit(driver + "event.c", {shared, {flush, flush + "\n    if (count) bridge_batch_end();"}});

    const QString sent = "    NtUserSendHardwareInput( hwnd, SEND_HWMSG_RAWINPUT, &input, (LPARAM)raw );\n}";
    const QString opcode = "    if (event->extension != xinput2_opcode) return FALSE;";
    const QString moving = "    if (!XQueryPointer( display, root_window, &root, &child, &rootX, &rootY, &x, &y, &xstate )) break;";
    const QString moved = "    pt = map_event_coords( hwnd, event->window, event->root, root, pt );\n"
                          "    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE, 0, time, NULL );";
    const QString cursor = "        *pos = root_to_virtual_screen( winX, winY );";
    std::vector<Change> mouse{
        shared,
        {sent, sent + "\n\n#include \"wintab_click.h\""},
        {opcode, opcode + "\n    if (bridge_xi2_event( event )) return TRUE;"},
        {moved, "    if (bridge_pointer_moved( root, event->time )) return TRUE;\n" + moved, 2},
        {cursor, "        POINT at = bridge_cursor( winX, winY );\n        *pos = root_to_virtual_screen( at.x, at.y );"},
        // Without this a lost release keeps an interactive move running forever.
        {moving, moving + "\n        xstate &= ~(bridge_lost_buttons() << 8);"},
        // XCloseDevice drops the client's tablet event selections as well (Wine bug 60550).
        {"pXCloseDevice( display, device );", "XFree( device );", 2},
    };
    for (const auto &[action, down, counter] : {std::tuple{"down", "TRUE", "COUNT_POINTER_DOWN"}, {"up", "FALSE", "COUNT_POINTER_UP"}}) {
        const QString call = QString("    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_%1_data[button], time, NULL );").arg(action);
        mouse.push_back({call, QString("    if (bridge_native_click( hwnd, event->button, %1, event->time )) return TRUE;\n"
                                       "    if (!button) bridge_count( %2 );\n").arg(down, counter) + call});
    }
    edit(driver + "mouse.c", mouse);

    // A delegated move ungrabs the pointer and polls Xwayland's merged button
    // state, which can stay pressed after KWin takes the grab. Use win32u's
    // normal capture and WM_LBUTTONUP loop for pointer-driven caption moves.
    const QString move = "    case SC_MOVE:";
    const QString managed = "    if (!managed_mode) return FALSE;";
    const QString owner = "        owner = NtUserGetAncestor( owner, GA_ROOT );";
    const QString skip = "        if (data->skip_taskbar || (ex_style & WS_EX_NOACTIVATE)";
    const QString configure = "    XReconfigureWMWindow( data->display, data->whole_window, data->vis.screen, mask, &changes );";
    edit(driver + "window.c", {
        {"#include \"x11drv.h\"", "#include \"x11drv.h\"\n#include \"paint_window.h\""},
        {managed, managed + "\n    if (bridge_paint_proxy( hwnd )) return FALSE;"},
        {owner, owner + "\n        if (bridge_paint_proxy( owner )) owner = NtUserGetAncestor( owner, GA_ROOTOWNER );"},
        {skip, skip + "\n            || bridge_paint_menu( data->hwnd, style, ex_style )"},
        {move, move + R"(
        if (hittest == HTCAPTION && getenv( "CSP_BRIDGE_WINDOWED" )) goto failed;)"},
        {configure, "    if (!bridge_move_frame( data, mask, &changes ))\n    " + configure},
    });

    const QString xinput = "#include <X11/extensions/XInput.h>";
    const QString attach = "static BOOL tablet_attach_queue( HWND owner )";
    const QString button = "static BOOL button_event( HWND hwnd, XEvent *event )";
    const QString key = "static BOOL key_event( HWND hwnd, XEvent *event )";
    const QString pressure = "    gMsgPacket.pkNormalPressure = motion->axis_data[2];";
    const QString proximity = "static BOOL proximity_event( HWND hwnd, XEvent *event )";
    edit(driver + "wintab.c", {
        {xinput, xinput + "\n#include \"wintab_shared.h\"\n#include \"wintab_stats.h\"\n#include \"wintab_device.h\""},
        // Report the same zero-based tip in WTInfo as in the XI2 packets.
        {"cursor.NPBUTTON = 1;", "cursor.NPBUTTON = bridge_is_pen(target) ? 0 : 1;"},
        {"cursor.BUTTONMAP[i] = map[i];", "cursor.BUTTONMAP[i] = bridge_is_pen(target) ? i : map[i];"},
        {"    state = pXQueryDeviceState(data->display,device);",
         "    if (!device) return;\n    state = pXQueryDeviceState(data->display,device);\n"
         "    XFree(device);\n    if (!state) return;"},
        {"            pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }",
         "            if (!bridge_select_pen(data->display, target, owner, cur_loop))\n"
         "                pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }\n"
         "        XFree(the_device);"},
        // The XI2 path knows the button state. The original path asks the X server.
        {button, "static BOOL tablet_button( HWND hwnd, XEvent *event, BOOL query_state )"},
        {key, button + "\n{\n    return tablet_button(hwnd, event, TRUE);\n}\n\n" + key},
        // The pens of Xwayland have no proximity events. The XI2 path knows when a pen comes and leaves.
        {proximity, "static BOOL tablet_proximity( HWND hwnd, XEvent *event, BOOL entering )"},
        {"(event->type==proximity_out_type)?TPS_PROXIMITY:0;", "entering ? 0 : TPS_PROXIMITY;"},
        {"MAKELPARAM((event->type == proximity_in_type),\n"
         "                     (event->type == proximity_in_type) || (event->type == proximity_out_type));",
         "MAKELPARAM(entering, TRUE);"},
        {attach, proximity + "\n{\n    return tablet_proximity(hwnd, event, event->type == proximity_in_type);\n}\n\n"
                             "#include \"wintab_xi2.h\"\n\n" + attach},
        {"    case NtUserWintabAttach:", "    case NtUserWintabAttach:\n"
         "        pthread_once(&bridge_once, bridge_prepare);\n        bridge_count(COUNT_ATTACH);"},
        {"    case NtUserWintabPacket:", "    case NtUserWintabPacket:\n        bridge_count(COUNT_READ);"},
        {pressure, pressure + "\n    bridge_count(COUNT_MOTION);\n    if (gMsgPacket.pkNormalPressure) bridge_count(COUNT_PRESSURE);"},
        {"    set_button_state(curnum, button->deviceid);",
         "    if (button->button == 1)\n        bridge_count(event->type == button_press_type ? COUNT_TIP_DOWN : COUNT_TIP_UP);\n"
         "    if (query_state) set_button_state(curnum, button->deviceid);"},
    });
}

void patchDesktop(const QString &source)
{
    const QString user = source + "/dlls/win32u/", dialog = source + "/dlls/comdlg32/";
    replaceFile(user + "bridge_snap.h", resource("driver/desktop/snap.h"), 0644);
    replaceFile(dialog + "bridge_save.h", resource("driver/desktop/save.h"), 0644);

    // Stay in Wine's own mouse/pen capture loop. Only commit a snap on a
    // real caption drag ending in button-up, never on a resize or Escape.
    const QString move = "static void sys_command_size_move( HWND hwnd, WPARAM wparam )";
    const QString finish = "    if (is_iconic(hwnd) && !moved && (style & WS_SYSMENU))";
    edit(user + "defwnd.c", {
        {move, "#include \"bridge_snap.h\"\n\n" + move},
        {"    if (is_zoomed( hwnd ) || !is_window_visible( hwnd )) return;", R"(    BOOL caption = bridge_caption( hwnd, wparam, style );
    BOOL zoomed = is_zoomed( hwnd );
    RECT floating = {0};

    if ((zoomed && !caption) || !is_window_visible( hwnd )) return;)"},
        {"                moved = TRUE;", R"(                if (caption)
                {
                    if (abs(dx) < get_system_metrics(SM_CXDRAG) && abs(dy) < get_system_metrics(SM_CYDRAG)) continue;
                    bridge_unsnap( hwnd, capture_point, &sizing_rect, zoomed );
                    floating = sizing_rect;
                }
                moved = TRUE;)"},
        {"            /* restore previous size/position */\n            if (drag_full_windows)",
         "            /* restore previous size/position */\n            if (caption && zoomed) NtUserShowWindow( hwnd, SW_MAXIMIZE );\n"
         "            else if (drag_full_windows)"},
        {"orig_rect.bottom - orig_rect.top,\n                                    hittest == HTCAPTION ? SWP_NOSIZE : 0 );",
         "orig_rect.bottom - orig_rect.top,\n                                    !caption && hittest == HTCAPTION ? SWP_NOSIZE : 0 );"},
        {finish, "    if (caption && moved && msg.message == WM_LBUTTONUP) bridge_snap( hwnd, msg.pt, floating );\n\n" + finish},
    });

    const QString templateStart = "NEWFILEOPENORD DIALOG 0, 0, 280, 164";
    edit(dialog + "comdlg32.rc", {{templateStart, QString::fromUtf8(resource("driver/desktop/save.rc")) + "\n" + templateStart}});
    const QString places = "static BOOL is_places_bar_enabled(const FileOpenDlgInfos *fodInfos)\n{\n    DWORD value;\n    HKEY hkey;";
    const QString resize = "             if( MemDialogSize.cx && MemDialogSize.cy)";
    edit(dialog + "filedlg.c", {
        {places, "#include \"bridge_save.h\"\n\n" + places + "\n    if (bridge_save_dialog(fodInfos)) return TRUE;"},
        {"    for (i = 0; i < ARRAY_SIZE(default_places); i++)", R"(    if (bridge_save_dialog(fodInfos))
        SHGetSpecialFolderLocation(NULL, CSIDL_MYPICTURES, &fodInfos->places[3]);
    for (i = 0; i < ARRAY_SIZE(default_places); i++))"},
        {"    if (is_places_bar_enabled(fodInfos))\n        templateid = NEWFILEOPENV2ORD;", R"(    if (bridge_save_dialog(fodInfos))
    {
        templateid = 32001;
        fodInfos->ofnInfos->Flags |= OFN_ENABLESIZING;
    }
    else if (is_places_bar_enabled(fodInfos))
        templateid = NEWFILEOPENV2ORD;)"},
        {"#if 0 /* this is Win2k, Win XP. Vista and Higher don't move/size these controls */",
         "                case edt2:"},
        {"                case IDC_LOOKIN:\n                    DeferWindowPos",
         "                case IDC_LOOKIN:\n                    if (!bridge_save_dialog(fodInfos)) break;\n                    DeferWindowPos"},
        {"                case IDC_TOOLBAR:\n                    DeferWindowPos",
         "                case IDC_TOOLBAR:\n                    if (!bridge_save_dialog(fodInfos)) break;\n                    DeferWindowPos"},
        {"#endif\n                /* not resized in windows.", "                /* not resized in windows."},
        {resize, "             if (bridge_save_dialog(fodInfos)) bridge_size_save(hwnd, fodInfos);\n             else " + resize.trimmed()},
        {"              MemDialogSize = fodInfos->sizedlg;",
         "          {\n              if (bridge_save_dialog(fodInfos)) bridge_save_size = fodInfos->sizedlg;\n"
         "              else MemDialogSize = fodInfos->sizedlg;\n          }"},
        {"folderSettings.ViewMode = FVM_LIST;", "folderSettings.ViewMode = bridge_save_dialog(fodInfos) ? FVM_DETAILS : FVM_LIST;"},
        {"  liInfos->uSelectedItem = iItemPos;", "  liInfos->uSelectedItem = iItemPos;\n  bridge_show_folder(GetParent(hwnd), pidl);"},
        {"    EndDeferWindowPos( hdwp);", "    EndDeferWindowPos( hdwp);\n"
         "    if (bridge_save_dialog(fodInfos)) bridge_columns(hwnd, fodInfos->ShellInfos.hwndView);"},
    });
}

void build(const Report &report)
{
    const QString reason = unavailable(), target = destination();
    if (!reason.isEmpty())
        throw Error("The pen fix is unavailable. " + reason);
    if (QFileInfo(target + "/" + Unix + "winex11.so").isFile()) {
        report("The Wine pen fix is already active.");
        return;
    }
    for (const char *tool : {"gcc", "make", "bison", "flex", "tar", "strip"})
        if (which(tool).isEmpty())
            throw Error(QString("Missing build tool %1. Install the development tools first.").arg(tool));
    const QString archive = fetch(QUrl(Source), SourceSha256, report);
    const QTemporaryDir work(paths().cache + "/build-XXXXXX");
    if (!work.isValid())
        throw Error("Cannot write to " + paths().cache + ". " + work.errorString());
    const QString objects = work.filePath("build");
    makeFolder(objects);
    report("Preparing Wine 11.23 source");
    command({"tar", "-xf", archive}, {.folder = work.path(), .seconds = 180});
    patch(work.filePath(Version));
    patchDesktop(work.filePath(Version));
    report("Checking X11 and graphics development libraries");
    command({QString("../") + Version + "/configure", "--enable-archs=i386,x86_64", "--without-tests", "--prefix=/usr"},
            {.folder = objects, .seconds = 300});
    const QByteArray config = readFile(objects + "/include/config.h");
    if (!config.contains("#define HAVE_X11_EXTENSIONS_XINPUT2_H "))
        throw Error("Wine needs the XInput2 development headers.");
    for (const char *library : {"LIBXI", "LIBX11", "LIBGL", "LIBVULKAN", "LIBXRANDR"})
        if (!config.contains(QByteArray("#define SONAME_") + library + ' '))
            throw Error(QString("Wine needs the development files for %1.").arg(library));
    report("Building the private X11 driver for Paint");
    const QString driver = "dlls/winex11.drv/winex11.so";
    const QString user = "dlls/win32u/win32u.so", dialog = "dlls/comdlg32/x86_64-windows/comdlg32.dll";
    command({"make", QString("-j%1").arg(QThread::idealThreadCount()), driver, user, dialog}, {.folder = objects, .seconds = 1200});
    command({"strip", "--strip-unneeded", "-o", "winex11.so", driver}, {.folder = objects});
    command({"strip", "--strip-unneeded", "-o", "win32u.so", user}, {.folder = objects});
    copy(objects + "/" + dialog, objects + "/comdlg32.dll");
    if (!which("wineg++").isEmpty()) {
        replaceFile(objects + "/paint-window.cpp", resource("extras/paint-desktop/paint-window.cpp"));
        command({"wineg++", "-m64", "-O2", "paint-window.cpp", "-o", "paint-window.exe", "-luser32"},
                {.folder = objects, .seconds = 60});
    }
    installDriver(objects + "/winex11.so", target);
    report("Wine pen fix installed. Restart Paint to use it.");
}

} // namespace bridge::pendriver
