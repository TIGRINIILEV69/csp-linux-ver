#include "pendriver.h"

#include "diagnostics.h"
#include "runtime.h"
#include "system.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>

#include <unistd.h>

#include <algorithm>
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

QString runners()
{
    return paths().root + "/runners/";
}

QString completeName(int revision)
{
    return QString("wine-11.23-r%1").arg(revision);
}

bool isRunner(const QString &folder)
{
    return QFileInfo(folder + "/" + Unix + "winex11.so").isFile() && QFileInfo(folder + "/bin/wine").isExecutable();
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

/// Programs that run next to Paint in the same Wine.
void copyHelpers(const QString &objects, const QString &root)
{
    for (const QString &name : {QString("paint-window.exe.so"), diagnostics::probeName()})
        if (QFileInfo(objects + "/" + name).isFile())
            copy(objects + "/" + name, root + "/bin/" + name);
}

/// Everything that configure and make need. They would only name the first missing one.
void requireTools()
{
    QStringList missing;
    for (const char *tool : {"gcc", "g++", "make", "bison", "flex", "pkg-config", "tar", "xz", "strip"})
        if (which(tool).isEmpty())
            missing += tool;
    // The Windows half of Wine needs its own compilers.
    const bool mingw = !which("i686-w64-mingw32-gcc").isEmpty() && !which("x86_64-w64-mingw32-gcc").isEmpty();
    if (!mingw && (which("clang").isEmpty() || which("ld.lld").isEmpty()))
        missing += "MinGW-w64";
    if (!missing.isEmpty())
        throw Error("Missing build tools: " + missing.join(", ") + ". " + installHint(Packages::Pens));
}

void requireLibraries(const QByteArray &config, bool complete)
{
    QStringList missing;
    if (!config.contains("#define HAVE_X11_EXTENSIONS_XINPUT2_H "))
        missing += "XInput2";
    QList<QByteArray> libraries{"LIBXI", "LIBX11", "LIBGL", "LIBVULKAN", "LIBXRANDR"};
    if (complete) // configure only warns about these. Fonts, HTTPS or the pointer would be missing.
        libraries += {"LIBEGL", "LIBFONTCONFIG", "LIBFREETYPE", "LIBGNUTLS", "LIBXCOMPOSITE", "LIBXCURSOR", "LIBXEXT", "LIBXFIXES",
                      "LIBXINERAMA", "LIBXRENDER"};
    for (const QByteArray &library : libraries)
        if (!config.contains("#define SONAME_" + library + ' '))
            missing += library;
    if (!missing.isEmpty())
        throw Error("Wine needs the development files for " + missing.join(", ") + ". " + installHint(Packages::Pens));
}

/// Compilers of a large Wine file need several hundred MiB each.
QString jobs()
{
    const qint64 memory = sysconf(_SC_PHYS_PAGES) / 1024 * sysconf(_SC_PAGESIZE) / 1024 / 1024; // GiB
    return QString("-j%1").arg(std::clamp<qint64>(memory, 1, QThread::idealThreadCount()));
}

/// Paint works without them, but its first window can be too small.
void buildHelpers(const QStringList &compiler, const QStringList &libraries, const CommandOptions &options)
{
    replaceFile(options.folder + "/paint-window.cpp", resource("extras/paint-desktop/paint-window.cpp"));
    command(compiler + QStringList{"-m64", "-O2", "-w", "paint-window.cpp", "-o", "paint-window.exe"}
                + libraries, options);
    try {
        diagnostics::buildProbe(options.folder, compiler, libraries, options);
    } catch (const Error &) { // Needs libXdamage. Only the diagnostics use it.
    }
}

/// Number of lines that a command writes.
qint64 commandLines(const QStringList &arguments, CommandOptions options)
{
    qint64 result = 0;
    options.progress = [&](qint64 lines) { result = lines; };
    command(arguments, options);
    return result;
}

bool inUse(const QString &folder)
{
    const QString programs = QFileInfo(folder).canonicalFilePath() + "/";
    return std::ranges::any_of(processes(), [&](qint64 pid) {
        return QFile::symLinkTarget(QString("/proc/%1/exe").arg(pid)).startsWith(programs);
    });
}

/// Removes runners that nothing can use any more.
void removeOldRunners(const QString &target)
{
    const QStringList kept{QFileInfo(target).fileName(), QFileInfo(destination()).fileName()};
    for (const QString &name : QDir(runners()).entryList({"wintab-*", "wine-*"}, QDir::Dirs))
        if (!kept.contains(name) && !inUse(runners() + name))
            QDir(runners() + name).removeRecursively();
}

/// What an interrupted build left behind. Only for the owner of the lock.
void removeLeftovers()
{
    for (const auto &[folder, pattern] : {std::pair{paths().cache + "/", "build-*"}, {runners(), ".build-*"}})
        for (const QString &name : QDir(folder).entryList({pattern}, QDir::Dirs | QDir::Hidden))
            QDir(folder + name).removeRecursively();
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
    return tag.isEmpty() ? tag : runners() + folderName(Revision, tag);
}

QString completeWine()
{
    return runners() + completeName(Revision);
}

QString runner()
{
    if (qEnvironmentVariable("CSP_BRIDGE_SYSTEM_WINE") == "1" || !QFileInfo(runners()).isDir())
        return {};
    const QString current = destination();
    // Existing installations can keep using their old driver until upgraded.
    for (int revision = Revision; revision > 0; --revision) {
        if (!current.isEmpty())
            if (const QString root = runners() + folderName(revision, current.right(20)); isRunner(root))
                return root + "/bin/wine";
        if (const QString root = runners() + completeName(revision); isRunner(root))
            return root + "/bin/wine";
    }
    return {};
}

QString program(const QString &name)
{
    const QString own = runner();
    return own.startsWith(runners() + "wine-") ? QFileInfo(own).path() + "/" + name : name;
}

bool fitsSystem()
{
    try { // Wine Staging patches winex11.drv, wintab32 and win32u together. Its version has a suffix.
        return !destination().isEmpty() && command({"wine", "--version"}, {.folder = {}, .seconds = 8}) == Version;
    } catch (const Error &) {
        return false;
    }
}

QString unavailable()
{
    return QSysInfo::currentCpuArchitecture() == "x86_64" ? "" : "Pen support needs a 64-bit processor from Intel or AMD.";
}

State state()
{
    if (qEnvironmentVariable("CSP_BRIDGE_SYSTEM_WINE") == "1" || !unavailable().isEmpty())
        return State::Off;
    const QString current = runner();
    if (current.isEmpty())
        return State::Missing;
    const QString folder = QFileInfo(QFileInfo(current).path()).path();
    return folder == destination() || folder == completeWine() ? State::Ready : State::Old;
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
        copyHelpers(objects, root);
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
    const QString bare = "    if (EqualRect( &data->rects.window, &data->rects.visible )) return 0;";
    const QString shaped = "        if (data->shaped)\n        {\n            int old_x_offset";
    const QString orElse = "        else if (!(style & WS_MINIMIZE))\n            new_state |= (1 << NET_WM_STATE_FULLSCREEN);";
    const QString maximize = "            new_state |= (1 << NET_WM_STATE_MAXIMIZED);\n" + orElse;
    edit(driver + "window.c", {
        {"#include \"x11drv.h\"", "#include \"x11drv.h\"\n#include \"paint_window.h\""},
        {managed, managed + "\n    if (bridge_paint_proxy( hwnd )) return FALSE;"},
        {owner, owner + "\n        if (bridge_paint_proxy( owner )) owner = NtUserGetAncestor( owner, GA_ROOTOWNER );"},
        {skip, skip + "\n            || bridge_paint_menu( data->hwnd, style, ex_style )"},
        {move, move + R"(
        if (hittest == HTCAPTION && getenv( "CSP_BRIDGE_WINDOWED" )) goto failed;)"},
        {configure, "    if (!bridge_move_frame( data, mask, &changes ))\n    " + configure},
        // Paint's own frame stays outside the monitor. See bridge_hidden_border.
        {bare, "    int border;\n\n" + bare + "\n    if (bridge_own_frame( data, style, &border )) return 0;"},
        {"window_rect_from_visible( &data->rects, data->current_state.rect )", 
         "bridge_window_rect( data, data->current_state.rect, data->current_state.net_wm_state & (1 << NET_WM_STATE_MAXIMIZED) )", 2},
        {"window_rect_from_visible( &data->rects, *rect )", "bridge_window_rect( data, *rect, style & WS_MAXIMIZE )"},
        // Window surfaces carry their own shape, which win32u has already moved.
        {shaped, "        if (data->shaped && !client_side_graphics)" + shaped.mid(shaped.indexOf('\n'))},
        // Don't end the full screen that the window manager gave to a maximised window.
        {maximize, "            new_state |= (1 << NET_WM_STATE_MAXIMIZED) |\n"
                   "                         (data->current_state.net_wm_state & (1 << NET_WM_STATE_FULLSCREEN));\n" + orElse},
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

    replaceFile(user + "bridge_frame.h", resource("driver/desktop/frame.h"), 0644);
    const QString area = "static RECT get_visible_rect( HWND hwnd,";
    const QString present = "    if (get_present_rect( hwnd, &rect, get_thread_dpi() )) return rect;";
    const QString region = "        region = NtGdiCreateRectRgn( 0, 0, visible.right - visible.left, visible.bottom - visible.top );";
    const QString measure = "        wvr_flags |= send_message( winpos->hwnd, WM_NCCALCSIZE, TRUE, (LPARAM)&params );";
    const QString client = "        new_rects->client = params.rgrc[0];";
    const QString setRegion = "    if (hrgn)\n    {\n        RGNDATA *data;\n        DWORD size;\n\n"
                              "        if (!(size = NtGdiGetRegionData( hrgn, 0, NULL ))) return FALSE;";
    const QString normal = "        /* Restore to normal position */\n\n        *rect = wpl.rcNormalPosition;";
    edit(user + "window.c", {
        {setRegion, "    if (bridge_border_region( hwnd, hrgn )) return NtUserSetWindowRgn( hwnd, 0, redraw );\n\n" + setRegion},
        {area, "#include \"bridge_frame.h\"\n\n" + area},
        {present, present + "\n    if (bridge_hidden_border( hwnd, style, rects, dpi, &visible_rect )) return visible_rect;"},
        {measure, "        bridge_full_screen( winpos->hwnd, &new_rects->window );\n" + measure},
        {client, client + "\n        bridge_fill_client( winpos->hwnd, &new_rects->window, &new_rects->client );"},
        // Paint's window region starts at the hidden border, the surface behind it.
        {region, "        NtGdiOffsetRgn( shape, win->rects.window.left - win->rects.visible.left,\n"
                 "                        win->rects.window.top - win->rects.visible.top );\n" + region},
        {normal, normal + "\n        bridge_floating_size( hwnd, rect );"},
    });

    const QString work = "    intersect_rect( &info->rcWork, &info->rcWork, &info->rcMonitor );";
    const QString monitorInfo = "static void monitor_get_info( struct monitor *monitor, MONITORINFO *info, UINT dpi )";
    edit(user + "sysparams.c", {
        {monitorInfo, "extern RECT bridge_full_monitor;\n\n" + monitorInfo},
        {work, work + "\n    if (EqualRect( &bridge_full_monitor, &info->rcMonitor )) info->rcWork = info->rcMonitor;"},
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

void build(const Report &report, bool complete)
{
    if (const QString reason = unavailable(); !reason.isEmpty())
        throw Error(reason);
    makeFolder(paths().config, true);
    FileLock lock;
    for (bool told = false; !(lock = FileLock::tryLock(paths().config + "/pens.lock", FileLock::Exclusive)); told = true) {
        if (!told)
            report("Waiting for pen support, which is already being built");
        stopIfCancelled();
        QThread::msleep(500);
    }
    complete = complete || !fitsSystem();
    const QString target = complete ? completeWine() : destination();
    if (isRunner(target)) {
        report("Pen support is ready");
        return;
    }
    requireTools();
    makeFolder(paths().cache, true);
    makeFolder(runners(), true);
    removeLeftovers();
    if (complete)
        for (const QString &folder : {paths().cache, runners()})
            if (QStorageInfo(folder).bytesAvailable() < 3LL << 30)
                throw Error("Pen support needs 3 GiB of free space in " + folder + " while it is built.");
    const QString archive = fetch(QUrl(Source), SourceSha256, report);
    const QTemporaryDir work(paths().cache + "/build-XXXXXX");
    if (!work.isValid())
        throw Error("Cannot write to " + paths().cache + ". " + work.errorString());
    const QString objects = work.filePath("build"), source = work.filePath(Version);
    CommandOptions options{.folder = objects, .seconds = 300, .background = true};
    options.environment.insert("LC_ALL", "C"); // command() looks for "error:".
    makeFolder(objects);
    report("Preparing Wine 11.23 source");
    command({"tar", "-xf", archive}, {.folder = work.path(), .seconds = 180});
    patch(source);
    patchDesktop(source);
    report("Checking compilers and development libraries");
    // Nobody reads the warnings, and without them each line of the log is a step.
    command({source + "/configure", "--enable-archs=i386,x86_64", "--disable-tests", "--prefix=" + (complete ? target : "/usr"),
             "CFLAGS=-O2 -w", "CROSSCFLAGS=-O2 -w"}, options);
    requireLibraries(readFile(objects + "/include/config.h"), complete);

    if (!complete) {
        report("Building pen support");
        const QString driver = "dlls/winex11.drv/winex11.so";
        const QString user = "dlls/win32u/win32u.so", dialog = "dlls/comdlg32/x86_64-windows/comdlg32.dll";
        options.seconds = 1800;
        command({"make", jobs(), driver, user, dialog}, options);
        command({"strip", "--strip-unneeded", "-o", "winex11.so", driver}, options);
        command({"strip", "--strip-unneeded", "-o", "win32u.so", user}, options);
        copy(objects + "/" + dialog, objects + "/comdlg32.dll");
        if (!which("wineg++").isEmpty())
            buildHelpers({"wineg++"}, {"-luser32"}, options);
        installDriver(objects + "/winex11.so", target);
    } else {
        const qint64 steps = std::max<qint64>(1, commandLines({"make", "-n"}, options));
        const QString building = "Building pen support  ·  %1%";
        report(building.arg(0));
        options.seconds = 4 * 3600;
        options.progress = [&, last = qint64(0)](qint64 lines) mutable {
            const qint64 percent = std::min<qint64>(99, 100 * lines / steps);
            if (percent > last)
                report(building.arg(last = percent));
        };
        command({"make", jobs()}, options);
        report("Installing pen support");
        options.progress = {};
        // The import libraries for programs in ELF files are only part of a developer installation.
        command({"make", jobs(), "libs/winecrt0/libwinecrt0.a", "dlls/user32/libuser32.a", "dlls/kernel32/libkernel32.a",
                 "dlls/ntdll/libntdll.a"}, options);
        buildHelpers({objects + "/tools/winegcc/wineg++", "--wine-objdir=" + objects, "-I" + source + "/include", "-I" + objects + "/include"},
                     {"-lwinecrt0", "-luser32", "-lkernel32", "-lntdll"}, options);
        const QTemporaryDir stage(runners() + ".build-XXXXXX");
        command({"make", jobs(), "install-lib", "INSTALL_PROGRAM_FLAGS=-s", "DESTDIR=" + stage.path()}, options);
        copyHelpers(objects, stage.path() + target);
        if (!isRunner(stage.path() + target))
            throw Error("Wine was not installed completely.");
        std::error_code problem;
        fs::rename(native(stage.path() + target), native(target), problem);
        if (problem)
            throw Error("Cannot write to " + target + ". " + QString::fromStdString(problem.message()));
    }
    removeOldRunners(target);
    report("Pen support is ready");
}

void buildFirst(const Report &report)
{
    if (state() == State::Off)
        return;
    try {
        build(report);
    } catch (const Error &) {
        if (which("wine").isEmpty())
            throw;
    }
}

} // namespace bridge::pendriver
