// The private Wine driver: which Wine it fits, where it is installed, and the changes to the Wine source.
#include "pendriver.h"
#include "diagnostics.h"
#include "support.h"

#include <QRegularExpression>

#include <dlfcn.h>

#include <filesystem>
#include <functional>

using namespace bridge;
using namespace test;

namespace {

std::function<void()> atSymlink;
QString archiveUrl;
QByteArray archiveHash;

} // namespace

/// Replaces the function of the C library, so that Wine can change in the middle of an installation.
extern "C" int symlink(const char *target, const char *path) noexcept
{
    if (atSymlink)
        std::exchange(atSymlink, {})();
    static const auto next = reinterpret_cast<int (*)(const char *, const char *)>(dlsym(RTLD_NEXT, "symlink"));
    return next(target, path);
}

/// The linker sends the driver's calls of fetch() here, see CMakeLists.txt. The real archive has 30 MB and a fixed checksum.
QString servedFetch(const QUrl &url, const QByteArray &sha256, const Report &report) asm("__wrap_" BRIDGE_FETCH);
QString servedFetch(const QUrl &url, const QByteArray &sha256, const Report &report)
{
    archiveUrl = url.toString();
    archiveHash = sha256;
    report("Downloading");
    makeFolder(paths().cache, true);
    return paths().cache + "/" + url.fileName();
}

namespace {

const QStringList Tracked{"bin/wine", "bin/wineserver", "lib/wine/x86_64-unix/wine", "lib/wine/x86_64-unix/wine-preloader",
                          "lib/wine/x86_64-unix/ntdll.so", "lib/wine/x86_64-unix/win32u.so", "lib/wine/x86_64-unix/winex11.so",
                          "lib/wine/x86_64-windows/winex11.drv"};
constexpr char Driver[] = "/lib/wine/x86_64-unix/winex11.so";

// The places of the Wine 11.23 source that the patch looks for. BRIDGE_WINE_SOURCE checks them against the original.
constexpr char EventSource[] = R"(#include "x11drv.h"
    if (count) TRACE( "processed %d events\n", count );
)";
constexpr char MouseSource[] = R"(#include "x11drv.h"
    pXCloseDevice( display, device );
    pXCloseDevice( display, device );
    NtUserSendHardwareInput( hwnd, SEND_HWMSG_RAWINPUT, &input, (LPARAM)raw );
}
    if (!XQueryPointer( display, root_window, &root, &child, &rootX, &rootY, &x, &y, &xstate )) break;
    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_down_data[button], time, NULL );
    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_up_data[button], time, NULL );
    pt = map_event_coords( hwnd, event->window, event->root, root, pt );
    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE, 0, time, NULL );
    pt = map_event_coords( hwnd, event->window, event->root, root, pt );
    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE, 0, time, NULL );
    if (event->extension != xinput2_opcode) return FALSE;
        *pos = root_to_virtual_screen( winX, winY );
)";
constexpr char WindowSource[] = R"(#include "x11drv.h"
    if (!managed_mode) return FALSE;
        owner = NtUserGetAncestor( owner, GA_ROOT );
        if (data->skip_taskbar || (ex_style & WS_EX_NOACTIVATE)
    XReconfigureWMWindow( data->display, data->whole_window, data->vis.screen, mask, &changes );
    if (EqualRect( &data->rects.window, &data->rects.visible )) return 0;
    window_rect_from_visible( &data->rects, data->current_state.rect )
    window_rect_from_visible( &data->rects, data->current_state.rect )
    window_rect_from_visible( &data->rects, *rect )
        if (data->shaped)
        {
            int old_x_offset
            new_state |= (1 << NET_WM_STATE_MAXIMIZED);
        else if (!(style & WS_MINIMIZE))
            new_state |= (1 << NET_WM_STATE_FULLSCREEN);
    case SC_MOVE:
)";
constexpr char WintabSource[] = R"(#include "x11drv.h"
#include <X11/extensions/XInput.h>
    cursor.NPBUTTON = 1;
    cursor.BUTTONMAP[i] = map[i];
    state = pXQueryDeviceState(data->display,device);
static BOOL button_event( HWND hwnd, XEvent *event )
    set_button_state(curnum, button->deviceid);
static BOOL key_event( HWND hwnd, XEvent *event )
    gMsgPacket.pkNormalPressure = motion->axis_data[2];
static BOOL proximity_event( HWND hwnd, XEvent *event )
    gMsgPacket.pkStatus |= (event->type==proximity_out_type)?TPS_PROXIMITY:0;
    proximity_info = MAKELPARAM((event->type == proximity_in_type),
                     (event->type == proximity_in_type) || (event->type == proximity_out_type));
static BOOL tablet_attach_queue( HWND owner )
            pXSelectExtensionEvent(data->display, win, event_list, event_number);
        }
    case NtUserWintabAttach:
    case NtUserWintabPacket:
)";

constexpr char Configuration[]
    = "#define HAVE_X11_EXTENSIONS_XINPUT2_H 1\n#define SONAME_LIBXI \"libXi.so.6\"\n#define SONAME_LIBX11 \"libX11.so.6\"\n"
      "#define SONAME_LIBGL \"libGL.so.1\"\n#define SONAME_LIBVULKAN \"libvulkan.so.1\"\n"
      "#define SONAME_LIBXRANDR \"libXrandr.so.2\"\n";

/// configure finds these for the complete Wine as well.
constexpr char CompleteConfiguration[]
    = "#define SONAME_LIBEGL \"\"\n#define SONAME_LIBFONTCONFIG \"\"\n#define SONAME_LIBFREETYPE \"\"\n#define SONAME_LIBGNUTLS \"\"\n"
      "#define SONAME_LIBXCOMPOSITE \"\"\n#define SONAME_LIBXCURSOR \"\"\n#define SONAME_LIBXEXT \"\"\n#define SONAME_LIBXFIXES \"\"\n"
      "#define SONAME_LIBXINERAMA \"\"\n#define SONAME_LIBXRENDER \"\"\n";

/// One job per thread, but never more than the memory allows.
QString jobs()
{
    const qint64 memory = sysconf(_SC_PHYS_PAGES) / 1024 * sysconf(_SC_PAGESIZE) / 1024 / 1024;
    return QString("-j%1").arg(std::clamp<qint64>(memory, 1, QThread::idealThreadCount()));
}

} // namespace

class PenDriverTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;

    QString text(const QString &name) { return QString::fromUtf8(readFile(sandbox->path(name))); }

    /// A Wine with everything that the runner needs.
    void installWine()
    {
        sandbox->fakeWine();
        for (const QString &name :
             Tracked.mid(2) + QStringList{"lib/wine/x86_64-windows/comdlg32.dll", "lib/wine/x86_64-unix/opengl32.so", "lib/wine/i386-windows/user32.dll", "share/wine/wine.inf"})
            sandbox->write("usr/" + name, name.toUtf8(), 0755);
    }

    void compiledDesktop()
    {
        sandbox->write("win32u.so", "caption");
        sandbox->write("comdlg32.dll", "save");
    }

    /// Name of the installed build, by the same steps as in bridge/wintab.py.
    QString tag()
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (const QString &name : Tracked)
            hash.addData(QCryptographicHash::hash(readFile(sandbox->path("usr/" + name)), QCryptographicHash::Sha256));
        return hash.result().toHex().left(20);
    }

    QString runnerFolder(int revision)
    {
        return paths().root + "/runners/wintab-11.23-" + (revision > 1 ? QString("r%1-").arg(revision) : QString()) + tag();
    }

    void installRunner(int revision)
    {
        const QString folder = QDir(sandbox->home()).relativeFilePath(runnerFolder(revision));
        sandbox->write(folder + Driver);
        sandbox->write(folder + "/bin/wine", {}, 0755);
    }

    void installCompleteWine(int revision)
    {
        const QString folder = "data/csp-bridge/runners/wine-11.23-r" + QString::number(revision);
        sandbox->write(folder + Driver);
        for (const char *name : {"wine", "wineserver", "winepath", "wineboot"})
            sandbox->write(folder + "/bin/" + name, Sandbox::script("case $1 in -w) echo \"Z:$2\";; esac"), 0755);
    }

    void writeSource(const QString &folder)
    {
        sandbox->write(folder + "/dlls/win32u/window.c", R"(static RECT get_visible_rect( HWND hwnd,
    if (get_present_rect( hwnd, &rect, get_thread_dpi() )) return rect;
        region = NtGdiCreateRectRgn( 0, 0, visible.right - visible.left, visible.bottom - visible.top );
        wvr_flags |= send_message( winpos->hwnd, WM_NCCALCSIZE, TRUE, (LPARAM)&params );
        new_rects->client = params.rgrc[0];
        /* Restore to normal position */

        *rect = wpl.rcNormalPosition;
    if (hrgn)
    {
        RGNDATA *data;
        DWORD size;

        if (!(size = NtGdiGetRegionData( hrgn, 0, NULL ))) return FALSE;
)");
        sandbox->write(folder + "/dlls/win32u/sysparams.c", R"(static void monitor_get_info( struct monitor *monitor, MONITORINFO *info, UINT dpi )
    intersect_rect( &info->rcWork, &info->rcWork, &info->rcMonitor );
)");
        sandbox->write(folder + "/dlls/win32u/defwnd.c", R"(static void sys_command_size_move( HWND hwnd, WPARAM wparam )
    if (is_zoomed( hwnd ) || !is_window_visible( hwnd )) return;
                moved = TRUE;
            /* restore previous size/position */
            if (drag_full_windows)
orig_rect.bottom - orig_rect.top,
                                    hittest == HTCAPTION ? SWP_NOSIZE : 0 );
    if (is_iconic(hwnd) && !moved && (style & WS_SYSMENU))
)");
        sandbox->write(folder + "/dlls/comdlg32/comdlg32.rc", "NEWFILEOPENORD DIALOG 0, 0, 280, 164");
        sandbox->write(folder + "/dlls/comdlg32/filedlg.c", R"(static BOOL is_places_bar_enabled(const FileOpenDlgInfos *fodInfos)
{
    DWORD value;
    HKEY hkey;
    for (i = 0; i < ARRAY_SIZE(default_places); i++)
    if (is_places_bar_enabled(fodInfos))
        templateid = NEWFILEOPENV2ORD;
#if 0 /* this is Win2k, Win XP. Vista and Higher don't move/size these controls */
                case IDC_LOOKIN:
                    DeferWindowPos
                case IDC_TOOLBAR:
                    DeferWindowPos
#endif
                /* not resized in windows.
             if( MemDialogSize.cx && MemDialogSize.cy)
              MemDialogSize = fodInfos->sizedlg;
folderSettings.ViewMode = FVM_LIST;
  liInfos->uSelectedItem = iItemPos;
    EndDeferWindowPos( hdwp);
)");
        sandbox->write(folder + "/dlls/winex11.drv/event.c", EventSource);
        sandbox->write(folder + "/dlls/winex11.drv/window.c", WindowSource);
        sandbox->write(folder + "/dlls/winex11.drv/mouse.c", MouseSource);
        sandbox->write(folder + "/dlls/winex11.drv/wintab.c", WintabSource);
    }

    /// Tools that "compile" by copying a patched file, so that the result shows its source.
    void installTools(const QString &configuration = Configuration)
    {
        writeSource("source");
        sandbox->write("source/configure", Sandbox::script("for word; do case $word in --prefix=*) printf %s \"${word#*=}\" > prefix;; esac; done; mkdir include; cat > include/config.h <<'END'\n" + configuration + "END"),
                       0755);
        for (const char *tool : {"gcc", "g++", "bison", "flex", "pkg-config", "xz", "i686-w64-mingw32-gcc", "x86_64-w64-mingw32-gcc"})
            sandbox->fake(tool);
        sandbox->fake("tar", "cp -r \"$HOME/source\" wine-11.23");
        // The complete build installs into the folder that was configured, below DESTDIR.
        sandbox->fake("make", "case \"$*\" in -n) echo cc a.c; echo cc b.c; exit;; esac\n"
                              "for word; do case $word in DESTDIR=*) root=${word#*=}$(cat prefix); mkdir -p \"$root/bin\" \"$root/lib/wine/x86_64-unix\"; "
                              "printf '#!/bin/sh\\n' > \"$root/bin/wine\"; chmod 755 \"$root/bin/wine\"; "
                              "cp dlls/winex11.drv/winex11.so \"$root/lib/wine/x86_64-unix\"; exit;; esac; done\n"
                              "mkdir -p tools/winegcc; printf '#!/bin/sh\\nfor last; do case $last in *.exe) echo program > $last.so;; esac; done\\n' "
                              "> tools/winegcc/wineg++; chmod 755 tools/winegcc/wineg++\n"
                              "mkdir -p dlls/winex11.drv dlls/win32u dlls/comdlg32/x86_64-windows; "
                              "cat ../wine-11.23/dlls/winex11.drv/event.c > dlls/winex11.drv/winex11.so; "
                              "cat ../wine-11.23/dlls/win32u/defwnd.c > dlls/win32u/win32u.so; "
                              "cat ../wine-11.23/dlls/comdlg32/filedlg.c > dlls/comdlg32/x86_64-windows/comdlg32.dll");
        sandbox->fake("strip", "{ cat \"$4\"; echo stripped; } > \"$3\"");
    }

private slots:
    void initTestCase()
    {
        if (QSysInfo::currentCpuArchitecture() != "x86_64")
            QSKIP("The pen driver is for x86-64.");
    }

    void init()
    {
        sandbox = std::make_unique<Sandbox>();
        atSymlink = {};
        archiveUrl.clear();
    }

    // Name and choice of the runner

    void folderNameMatchesThePythonVersion()
    {
        for (const QString &name : Tracked)
            sandbox->write("usr/" + name, name.toUtf8(), 0755);
        QCOMPARE(tag(), "4db3cc906c41e5568fb3"); // From wintab.destination() with the same files.
        QCOMPARE(pendriver::destination(), sandbox->path("data/csp-bridge/runners/wintab-11.23-r14-4db3cc906c41e5568fb3"));
        for (const QString &name : Tracked) {
            sandbox->write("usr/" + name, "changed", 0755);
            QVERIFY2(!pendriver::destination().isEmpty() && !pendriver::destination().endsWith("4db3cc906c41e5568fb3"), qPrintable(name));
            QCOMPARE(pendriver::destination(), runnerFolder(pendriver::Revision));
            QFile::remove(sandbox->path("usr/" + name));
            QVERIFY2(pendriver::destination().isEmpty(), qPrintable(name));
            sandbox->write("usr/" + name, name.toUtf8(), 0755);
        }
    }

    void wineRootHasADefault()
    {
        QCOMPARE(pendriver::wineRoot(), sandbox->path("usr"));
        qunsetenv("CSP_BRIDGE_WINE_ROOT");
        QCOMPARE(pendriver::wineRoot(), "/usr");
    }

    void pathOrder_data()
    {
        // On Arch /bin and /usr/sbin are links to /usr/bin. It is the same Wine.
        QTest::addColumn<QString>("folder");
        QTest::addColumn<bool>("same");
        QTest::newRow("usr/bin") << "usr/bin" << true;
        QTest::newRow("link to it") << "bin" << true;
        QTest::newRow("another copy") << "other" << false;
        QTest::newRow("no Wine") << "" << false;
    }
    void pathOrder()
    {
        QFETCH(QString, folder);
        installWine();
        QFile::link(sandbox->path("usr/bin"), sandbox->path("bin"));
        QDir().mkpath(sandbox->path("other"));
        QVERIFY(QFile::copy(sandbox->path("usr/bin/wine"), sandbox->path("other/wine")));
        qputenv("PATH", sandbox->path(folder).toLocal8Bit());
        QTEST(!pendriver::destination().isEmpty(), "same");
    }

    void chosenRevision_data()
    {
        QTest::addColumn<QList<int>>("installed");
        QTest::addColumn<int>("expected");
        QTest::newRow("none") << QList<int>() << 0;
        const int current = pendriver::Revision;
        QTest::newRow("current") << QList<int>{current} << current;
        QTest::newRow("current before old") << QList<int>{1, current - 1, current} << current;
        QTest::newRow("newest old") << QList<int>{2, 5, 3} << 5;
        QTest::newRow("first") << QList<int>{1} << 1;
        QTest::newRow("from the future") << QList<int>{current + 1} << 0;
    }
    void chosenRevision()
    {
        QFETCH(QList<int>, installed);
        QFETCH(int, expected);
        installWine();
        for (const int revision : installed)
            installRunner(revision);
        QCOMPARE(pendriver::runner(), expected ? runnerFolder(expected) + "/bin/wine" : QString());
    }

    void incompleteRunnersAreIgnored()
    {
        installWine();
        installRunner(pendriver::Revision - 1);
        installRunner(pendriver::Revision);
        QFile::remove(runnerFolder(pendriver::Revision) + Driver);
        QCOMPARE(pendriver::runner(), runnerFolder(pendriver::Revision - 1) + "/bin/wine");
        QFile::setPermissions(runnerFolder(pendriver::Revision - 1) + "/bin/wine", QFile::ReadOwner);
        QCOMPARE(pendriver::runner(), "");
        installRunner(pendriver::Revision);
        QCOMPARE(pendriver::runner(), runnerFolder(pendriver::Revision) + "/bin/wine");
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QCOMPARE(pendriver::runner(), "");
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "0");
        QCOMPARE(pendriver::runner(), runnerFolder(pendriver::Revision) + "/bin/wine");
    }

    void fitsSystem_data()
    {
        QTest::addColumn<QString>("version");
        QTest::addColumn<bool>("complete");
        QTest::addColumn<bool>("fits");
        QTest::newRow("regular") << "wine-11.23" << true << true;
        QTest::newRow("other layout") << "wine-11.23" << false << false;
        QTest::newRow("Staging") << "wine-11.23 (Staging)" << true << false;
        QTest::newRow("newer") << "wine-12.0" << true << false;
        QTest::newRow("older") << "wine-11.2" << true << false;
    }
    void fitsSystem()
    {
        QFETCH(QString, version);
        QFETCH(bool, complete);
        if (complete)
            installWine();
        sandbox->fakeWine(version);
        QTEST(pendriver::fitsSystem(), "fits");
        QCOMPARE(pendriver::unavailable(), ""); // The others get a complete Wine.
    }

    void noWineFits()
    {
        QVERIFY(!pendriver::fitsSystem());
        installWine();
        QVERIFY(pendriver::fitsSystem());
        sandbox->fake("wine", "exit 1");
        QVERIFY(!pendriver::fitsSystem());
    }

    void completeWineRunsEverything()
    {
        const int current = pendriver::Revision;
        QCOMPARE(pendriver::program("wine"), "wine");
        installCompleteWine(current - 1);
        const QString folder = sandbox->path("data/csp-bridge/runners/wine-11.23-r");
        const QString old = folder + QString::number(current - 1) + "/bin/", own = folder + QString::number(current) + "/bin/";
        QCOMPARE(pendriver::runner(), old + "wine"); // No system Wine is needed.
        installCompleteWine(current);
        QCOMPARE(pendriver::runner(), own + "wine");
        for (const char *name : {"wine", "wineserver", "winepath", "wineboot"})
            QCOMPARE(pendriver::program(name), own + name);
        // The driver alone belongs to the installed Wine. It is as good and saves nothing to switch.
        installWine();
        installRunner(current - 1);
        QCOMPARE(pendriver::program("wineserver"), own + "wineserver");
        installRunner(current);
        QCOMPARE(pendriver::runner(), runnerFolder(current) + "/bin/wine");
        QCOMPARE(pendriver::program("wineserver"), "wineserver");
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QCOMPARE(pendriver::runner(), "");
        QCOMPARE(pendriver::program("wine"), "wine");
    }

    void appsUseTheCompleteWine()
    {
        const Profile profile("2.0");
        sandbox->installApps(profile);
        sandbox->write("cat.clip");
        installCompleteWine(pendriver::Revision);
        const QString own = pendriver::completeWine() + "/bin/";
        for (const auto &[action, argument] : {std::pair{"studio", QString()}, {"asset", Link}, {"paint", sandbox->path("cat.clip")}}) {
            sandbox->forgetCalls();
            profile.start(action, argument);
            QTRY_COMPARE(sandbox->calls().size(), action == QString("paint") ? 2 : 1);
            QCOMPARE(sandbox->lastProgram(), own + "wine");
            QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), action == QString("paint") ? "1" : "unset");
        }
        for (const char *arch : {"x86", "x86_64"})
            sandbox->write(QDir(sandbox->home()).relativeFilePath(profile.drive) + "/wine-gecko-2.47.4-" + arch + "/xul.dll");
        sandbox->forgetCalls();
        profile.repair(Silent);
        QCOMPARE(sandbox->calls().size(), 7);
        QCOMPARE(sandbox->calls().last(), "wineserver|-w");
        QCOMPARE(sandbox->lastProgram(), own + "wineserver");
    }

    void states()
    {
        using pendriver::State;
        QCOMPARE(pendriver::state(), State::Missing);
        installWine();
        installRunner(pendriver::Revision - 1);
        QCOMPARE(pendriver::state(), State::Old);
        installRunner(pendriver::Revision);
        QCOMPARE(pendriver::state(), State::Ready);
        // An update of the system's Wine.
        sandbox->write("usr/lib/wine/x86_64-unix/ntdll.so", "next version", 0755);
        QCOMPARE(pendriver::state(), State::Missing);
        installCompleteWine(pendriver::Revision - 1);
        QCOMPARE(pendriver::state(), State::Old);
        installCompleteWine(pendriver::Revision);
        QCOMPARE(pendriver::state(), State::Ready);
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QCOMPARE(pendriver::state(), State::Off);
    }

    void buildFirst()
    {
        // Without any Wine there is no point in going on.
        COMPARE_PART(problem([] { pendriver::buildFirst(Silent); }), "Missing build tools: ");
        sandbox->fakeWine("wine-9.0");
        QCOMPARE(problem([] { pendriver::buildFirst(Silent); }), "no error");
        QFile::remove(sandbox->path("usr/bin/wine"));
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QCOMPARE(problem([] { pendriver::buildFirst(Silent); }), "no error");
    }

    void oneBuildAtATime()
    {
        makeFolder(paths().config);
        auto other = std::make_unique<Child>("lock", QStringList{paths().config + "/pens.lock", "exclusive"});
        QVERIFY(other->ready);
        QStringList messages;
        QString error;
        const auto start = [&] {
            messages.clear();
            std::unique_ptr<QThread> thread(QThread::create([&] {
                error = problem([&] { pendriver::build([&](const QString &line) { messages += line; }); });
            }));
            thread->start();
            return thread;
        };
        const auto cancelled = start();
        QTest::qWait(700);
        QCOMPARE(messages, QStringList("Waiting for pen support, which is already being built"));
        cancelled->requestInterruption();
        QVERIFY(cancelled->wait(5000));
        QCOMPARE(error, "Cancelled.");
        // The other one finishes.
        const auto waiting = start();
        QTest::qWait(700);
        installCompleteWine(pendriver::Revision);
        other.reset();
        QVERIFY(waiting->wait(5000));
        QCOMPARE(error, "no error");
        QCOMPARE(messages.last(), "Pen support is ready");
    }

    // Installation

    void installedLayout()
    {
        installWine();
        compiledDesktop();
        sandbox->write("fixed.so", "fixed", 0755);
        const QString target = pendriver::destination();
        pendriver::installDriver(sandbox->path("fixed.so"), target);
        QCOMPARE(pendriver::runner(), target + "/bin/wine");
        QCOMPARE(readFile(target + Driver), "fixed");
        QCOMPARE(readFile(sandbox->path("usr") + Driver), "lib/wine/x86_64-unix/winex11.so"); // The system stays as it is.
        QCOMPARE(entries(target), QStringList({"bin", "lib", "share"}));
        QCOMPARE(entries(target + "/bin"), QStringList({"wine", "winepath", "wineserver"}));
        QCOMPARE(entries(target + "/lib/wine/x86_64-unix"),
                 QStringList({"ntdll.so", "opengl32.so", "win32u.so", "wine", "wine-preloader", "winex11.so"}));
        // Wine finds its driver next to the real path of its loader, so the loader needs copies.
        for (const char *name :
             {"bin/wine", "lib/wine/x86_64-unix/wine", "lib/wine/x86_64-unix/wine-preloader", "lib/wine/x86_64-unix/ntdll.so"}) {
            QVERIFY2(!QFileInfo(target + "/" + name).isSymLink(), name);
            QCOMPARE(readFile(target + "/" + name), readFile(sandbox->path("usr/") + name));
            QCOMPARE(mode(target + "/" + name), 0755);
        }
        for (const char *name : {"bin/wineserver", "share/wine", "lib/wine/i386-windows", "lib/wine/x86_64-windows/winex11.drv",
                                 "lib/wine/x86_64-unix/opengl32.so"})
            QCOMPARE(QFile::symLinkTarget(target + "/" + name), sandbox->path("usr/") + name);
        QCOMPARE(readFile(target + "/lib/wine/x86_64-unix/win32u.so"), "caption");
        QCOMPARE(readFile(target + "/lib/wine/x86_64-windows/comdlg32.dll"), "save");
        QCOMPARE(std::filesystem::read_symlink(QString(target + "/bin/winepath").toStdString()).string(), std::string("wine"));
        QCOMPARE(entries(paths().root + "/runners"), QStringList(QFileInfo(target).fileName()));
        QCOMPARE(mode(paths().root + "/runners"), 0700);

        sandbox->write("fixed.so", "another");
        pendriver::installDriver(sandbox->path("fixed.so"), target);
        QCOMPARE(readFile(target + Driver), "fixed");
        // A copied loader must never run with the libraries of an updated Wine.
        sandbox->write("usr/lib/wine/x86_64-unix/ntdll.so", "next version", 0755);
        QCOMPARE(pendriver::runner(), "");
        const QString changed = "The installed Wine build changed. Retry with a matching version.";
        QCOMPARE(problem([&] { pendriver::installDriver(sandbox->path("fixed.so"), target); }), changed);
        QCOMPARE(problem([&] { pendriver::installDriver(sandbox->path("fixed.so"), {}); }), changed);
    }

    void failedInstallation()
    {
        installWine();
        const QString target = pendriver::destination();
        compiledDesktop();
        COMPARE_PART(problem([&] { pendriver::installDriver(sandbox->path("missing.so"), target); }),
                     "Cannot copy " + sandbox->path("missing.so"));
        QCOMPARE(entries(paths().root + "/runners"), QStringList());
        sandbox->write("fixed.so");
        atSymlink = [&] { sandbox->write("usr/lib/wine/x86_64-unix/win32u.so", "next version"); };
        QCOMPARE(problem([&] { pendriver::installDriver(sandbox->path("fixed.so"), target); }),
                 "Wine changed during setup. Please try again.");
        QCOMPARE(entries(paths().root + "/runners"), QStringList());
    }

    void onlyPaintUsesTheDriver()
    {
        installWine();
        const Profile profile("2.0");
        sandbox->installApps(profile);
        compiledDesktop();
        sandbox->write("fixed.so");
        sandbox->write("cat.clip");
        pendriver::installDriver(sandbox->path("fixed.so"), pendriver::destination());
        const QString own = pendriver::runner(), system = sandbox->path("usr/bin/wine");
        const auto start = [&](const QString &action, const QString &argument = {}) {
            sandbox->forgetCalls();
            profile.start(action, argument);
            const qsizetype calls = action == "paint" && !argument.isEmpty() ? 2 : 1;
            return QTest::qWaitFor([&] { return sandbox->calls().size() == calls; });
        };
        QVERIFY(start("paint"));
        QCOMPARE(sandbox->lastProgram(), own);
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), "1");
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_SAVE"), "1");
        qputenv("CSP_BRIDGE_SAVE", "0");
        qputenv("CSP_BRIDGE_XI2", "0"); // The user's choice wins.
        QVERIFY(start("paint"));
        QCOMPARE(sandbox->lastProgram(), own);
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), "0");
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_SAVE"), "unset");
        qunsetenv("CSP_BRIDGE_SAVE");
        qunsetenv("CSP_BRIDGE_XI2");
        for (const auto &[action, argument] : {std::pair{"asset", Link}, {"studio", ""}}) {
            QVERIFY(start(action, argument));
            QCOMPARE(sandbox->lastProgram(), system);
            QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), "unset");
            QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_SAVE"), "unset");
        }
        // Its own "winepath" belongs to the same Wine.
        QVERIFY(start("paint", sandbox->path("cat.clip")));
        const QString drawing = QFileInfo(sandbox->path("cat.clip")).canonicalFilePath();
        QCOMPARE(sandbox->calls(), QStringList({"winepath|-w|" + drawing, "wine|" + profile.paint + "|Z:" + drawing}));
        QVERIFY(QFile::remove(sandbox->path("usr/bin/winepath")));
        sandbox->fake("winepath", "exit 1");
        QVERIFY(start("paint", sandbox->path("cat.clip")));
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QVERIFY(start("paint"));
        QCOMPARE(sandbox->lastProgram(), system);
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), "unset");
    }

    // Source and build

    void editNamesThePlaceThatChanged()
    {
        const QString path = sandbox->path("mouse.c");
        sandbox->write("mouse.c", "one two two");
        QCOMPARE(problem([&] { pendriver::edit(path, {{"one", "1"}, {"two", "2"}}); }), "Unexpected Wine source in mouse.c near “two”.");
        QCOMPARE(problem([&] { pendriver::edit(path, {{"\n  three\nfour", "3"}}); }), "Unexpected Wine source in mouse.c near “three”.");
        QCOMPARE(problem([&] { pendriver::edit(path, {{"one", "1", 2}}); }), "Unexpected Wine source in mouse.c near “one”.");
        QCOMPARE(text("mouse.c"), "one two two");
        pendriver::edit(path, {{"one", "1"}, {"two", "2", 2}});
        QCOMPARE(text("mouse.c"), "1 2 2");
        COMPARE_PART(problem([&] { pendriver::edit(sandbox->path("missing.c"), {}); }), "Cannot read ");
    }

    void patchAddsTheDriver()
    {
        writeSource("wine");
        pendriver::patch(sandbox->path("wine"));
        const QString folder = "wine/dlls/winex11.drv/";
        QCOMPARE(entries(sandbox->path(folder)), QStringList({"event.c", "mouse.c", "paint_window.h", "window.c", "wintab.c", "wintab_click.h", "wintab_device.h",
                                                              "wintab_shared.h", "wintab_stats.h", "wintab_xi2.h"}));
        QCOMPARE(text(folder + "wintab_xi2.h"), resource("driver/wintab_xi2.h"));
        QCOMPARE(text(folder + "event.c"), QString(EventSource).replace("drv.h\"", "drv.h\"\n#include \"wintab_shared.h\"")
                                               + "    if (count) bridge_batch_end();\n");
        QCOMPARE(text(folder + "paint_window.h"), resource("driver/paint_window.h"));
        const QString window = text(folder + "window.c");
        COMPARE_PART(window, "hittest == HTCAPTION");
        COMPARE_PART(window, "if (bridge_paint_proxy( hwnd )) return FALSE;");
        COMPARE_PART(window, "if (bridge_paint_proxy( owner )) owner = NtUserGetAncestor( owner, GA_ROOTOWNER );");
        COMPARE_PART(window, "|| bridge_paint_menu( data->hwnd, style, ex_style )");
        COMPARE_PART(window, "if (!bridge_move_frame( data, mask, &changes ))\n        XReconfigureWMWindow");
        COMPARE_PART(window, "    if (bridge_own_frame( data, style, &border )) return 0;");
        QCOMPARE(window.count("bridge_window_rect( data, "), 3);
        COMPARE_PART(window, "        if (data->shaped && !client_side_graphics)\n        {\n            int old_x_offset");
        COMPARE_PART(window, "(data->current_state.net_wm_state & (1 << NET_WM_STATE_FULLSCREEN));\n        else if (!(style & WS_MINIMIZE))");
        const QString mouse = text(folder + "mouse.c"), wintab = text(folder + "wintab.c");
        QCOMPARE(mouse.count("    if (bridge_pointer_moved( root, event->time )) return TRUE;\n    pt = map_event_coords("), 2);
        COMPARE_PART(mouse, "        POINT at = bridge_cursor( winX, winY );\n        *pos = root_to_virtual_screen( at.x, at.y );");
        QCOMPARE(mouse.count("XFree( device );"), 2);
        QVERIFY(!mouse.contains("XCloseDevice"));
        COMPARE_PART(mouse, "(LPARAM)raw );\n}\n\n#include \"wintab_click.h\"");
        COMPARE_PART(mouse, "return FALSE;\n    if (bridge_xi2_event( event )) return TRUE;");
        COMPARE_PART(mouse, "&xstate )) break;\n        xstate &= ~(bridge_lost_buttons() << 8);");
        COMPARE_PART(mouse, "    if (bridge_native_click( hwnd, event->button, TRUE, event->time )) return TRUE;\n"
                            "    if (!button) bridge_count( COUNT_POINTER_DOWN );\n"
                            "    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_down_data");
        COMPARE_PART(mouse, "    if (bridge_native_click( hwnd, event->button, FALSE, event->time )) return TRUE;\n"
                            "    if (!button) bridge_count( COUNT_POINTER_UP );\n"
                            "    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_up_data");
        COMPARE_PART(wintab, "XInput.h>\n#include \"wintab_shared.h\"\n#include \"wintab_stats.h\"\n#include \"wintab_device.h\"\n");
        COMPARE_PART(wintab, "cursor.NPBUTTON = bridge_is_pen(target) ? 0 : 1;");
        COMPARE_PART(wintab, "cursor.BUTTONMAP[i] = bridge_is_pen(target) ? i : map[i];");
        COMPARE_PART(wintab, "XFree(device);\n    if (!state) return;");
        COMPARE_PART(wintab, "    return tablet_button(hwnd, event, TRUE);\n}\n\nstatic BOOL key_event(");
        COMPARE_PART(wintab, "static BOOL tablet_proximity( HWND hwnd, XEvent *event, BOOL entering )\n"
                             "    gMsgPacket.pkStatus |= entering ? 0 : TPS_PROXIMITY;\n    proximity_info = MAKELPARAM(entering, TRUE);\n");
        COMPARE_PART(wintab, "    return tablet_proximity(hwnd, event, event->type == proximity_in_type);\n}\n\n#include \"wintab_xi2.h\"");
        COMPARE_PART(wintab, "#include \"wintab_xi2.h\"\n\nstatic BOOL tablet_attach_queue(");
        COMPARE_PART(wintab, "if (!bridge_select_pen(data->display, target, owner, cur_loop))\n                pXSelectExtensionEvent(");
        COMPARE_PART(wintab,
                     "NtUserWintabAttach:\n        pthread_once(&bridge_once, bridge_prepare);\n        bridge_count(COUNT_ATTACH);");
        COMPARE_PART(wintab, "NtUserWintabPacket:\n        bridge_count(COUNT_READ);");
        COMPARE_PART(wintab, "    bridge_count(COUNT_MOTION);\n    if (gMsgPacket.pkNormalPressure) bridge_count(COUNT_PRESSURE);");
        COMPARE_PART(wintab, "COUNT_TIP_DOWN : COUNT_TIP_UP);\n    if (query_state) set_button_state(");
        COMPARE_PART(problem([&] { pendriver::patch(sandbox->path("wine")); }), "Unexpected Wine source in mouse.c near ");
    }

    void patchFillsTheScreen()
    {
        writeSource("wine");
        pendriver::patchDesktop(sandbox->path("wine"));
        const QString folder = "wine/dlls/win32u/";
        QCOMPARE(text(folder + "bridge_frame.h"), resource("driver/desktop/frame.h"));
        const QString window = text(folder + "window.c"), monitors = text(folder + "sysparams.c");
        COMPARE_PART(window, "#include \"bridge_frame.h\"\n\nstatic RECT get_visible_rect(");
        COMPARE_PART(window, "return rect;\n    if (bridge_hidden_border( hwnd, style, rects, dpi, &visible_rect )) return visible_rect;");
        COMPARE_PART(window, "bridge_full_screen( winpos->hwnd, &new_rects->window );\n        wvr_flags |=");
        COMPARE_PART(window, "params.rgrc[0];\n        bridge_fill_client(");
        COMPARE_PART(window, "rcNormalPosition;\n        bridge_floating_size( hwnd, rect );");
        COMPARE_PART(window, "if (bridge_border_region( hwnd, hrgn )) return NtUserSetWindowRgn( hwnd, 0, redraw );\n\n    if (hrgn)");
        COMPARE_PART(monitors, "if (EqualRect( &bridge_full_monitor, &info->rcMonitor )) info->rcWork = info->rcMonitor;");
    }

    void patchAppliesToWine()
    {
        const QString source = qEnvironmentVariable("BRIDGE_WINE_SOURCE");
        if (source.isEmpty())
            QSKIP("Set BRIDGE_WINE_SOURCE to an unpacked Wine 11.23.");
        for (const QString &file : QStringList{"/dlls/win32u/defwnd.c", "/dlls/win32u/window.c", "/dlls/win32u/sysparams.c", "/dlls/comdlg32/comdlg32.rc", "/dlls/comdlg32/filedlg.c"})
            sandbox->write("wine" + file, readFile(source + file));
        pendriver::patchDesktop(sandbox->path("wine"));
        const QString driver = "/dlls/winex11.drv/";
        const QStringList files = QDir(source + driver).entryList(QDir::Files);
        QVERIFY(files.contains("wintab.c"));
        for (const QString &file : files)
            sandbox->write("wine" + driver + file, readFile(source + driver + file));
        pendriver::patch(sandbox->path("wine"));
        for (const QString &file : files) {
            // The patch only adds text or replaces a few words, so most lines must still be there.
            const QString before = QString::fromUtf8(readFile(source + driver + file)), after = text("wine" + driver + file);
            const bool patched = QStringList{"event.c", "mouse.c", "window.c", "wintab.c"}.contains(file);
            QCOMPARE(after.contains("bridge_", Qt::CaseInsensitive), patched);
            if (!patched)
                QCOMPARE(after, before);
            QStringList lines = before.split('\n');
            const QStringList kept = after.split('\n');
            lines.removeIf([&](const QString &line) { return kept.contains(line); });
            QVERIFY2(lines.size() <= 10, qUtf8Printable(file + ": " + lines.join('\n')));
        }
        COMPARE_PART(text("wine" + driver + "event.c"), "bridge_batch_end");
        COMPARE_PART(problem([&] { pendriver::patch(sandbox->path("wine")); }), "Unexpected Wine source");
    }

    void build()
    {
        installWine();
        installTools();
        const QString target = pendriver::destination();
        QStringList messages;
        pendriver::build([&](const QString &line) { messages += line; });
        QCOMPARE(archiveUrl, "https://dl.winehq.org/wine/source/11.x/wine-11.23.tar.xz");
        QCOMPARE(archiveHash, "b3eeee8837383b3eefb65e5b95851a2568d1dc54702cb100207dd0082b1a227f");
        QCOMPARE(messages, QStringList({"Downloading", "Preparing Wine 11.23 source", "Checking compilers and development libraries",
                                        "Building pen support", "Pen support is ready"}));
        QCOMPARE(sandbox->calls(), QStringList({"wine|--version", "tar|-xf|" + sandbox->path("cache/csp-bridge/wine-11.23.tar.xz"),
                                                "configure|--enable-archs=i386,x86_64|--disable-tests|--prefix=/usr|CFLAGS=-O2 -w|CROSSCFLAGS=-O2 -w",
                                                "make|" + jobs() + "|dlls/winex11.drv/winex11.so|dlls/win32u/win32u.so|dlls/comdlg32/x86_64-windows/comdlg32.dll",
                                                "strip|--strip-unneeded|-o|winex11.so|dlls/winex11.drv/winex11.so",
                                                "strip|--strip-unneeded|-o|win32u.so|dlls/win32u/win32u.so"}));
        COMPARE_PART(readFile(target + "/lib/wine/x86_64-unix/win32u.so"), "bridge_snap( hwnd, msg.pt, floating )");
        COMPARE_PART(readFile(target + "/lib/wine/x86_64-windows/comdlg32.dll"), "bridge_size_save(hwnd, fodInfos)");
        QCOMPARE(pendriver::runner(), target + "/bin/wine");
        const QString driver = readFile(target + Driver);
        COMPARE_PART(driver, "bridge_batch_end();");
        QVERIFY(driver.endsWith("stripped\n"));
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList()); // The build folder is gone.

        sandbox->forgetCalls();
        messages.clear();
        pendriver::build([&](const QString &line) { messages += line; });
        QCOMPARE(messages, QStringList("Pen support is ready"));
        QCOMPARE(sandbox->calls(), QStringList("wine|--version"));
    }

    void completeBuild_data()
    {
        QTest::addColumn<bool>("system");
        QTest::addColumn<bool>("wanted");
        QTest::newRow("no Wine") << false << false;
        QTest::newRow("chosen") << true << true;
    }
    void completeBuild()
    {
        QFETCH(bool, system);
        QFETCH(bool, wanted);
        if (system)
            installWine();
        installTools(QByteArray(Configuration) + CompleteConfiguration);
        installCompleteWine(3);
        installCompleteWine(4);
        for (const char *old : {"runners/wintab-11.23-r9-0123456789", "runners/.build-abc", "backups/2.0"})
            sandbox->write(QString("data/csp-bridge/") + old + "/file");
        sandbox->write("cache/csp-bridge/build-abc/file"); // Someone turned the computer off.
        // Its program is a file in the folder, as with a real Wine.
        const QString busy = sandbox->path("data/csp-bridge/runners/wine-11.23-r4/bin/paint");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), busy));
        const Child user("application", {}, busy);
        QVERIFY(user.ready);
        const QString target = pendriver::completeWine();
        QStringList messages;
        pendriver::build([&](const QString &line) { messages += line; }, wanted);
        const QString building = "Building pen support  ·  ";
        COMPARE_PART(messages.join('\n'), "Checking compilers and development libraries\n" + building + "0%\n");
        QCOMPARE(messages.last(), "Pen support is ready");
        const QStringList calls = sandbox->calls();
        QVERIFY(calls.contains("configure|--enable-archs=i386,x86_64|--disable-tests|--prefix=" + target + "|CFLAGS=-O2 -w|CROSSCFLAGS=-O2 -w"));
        QVERIFY(calls.contains("make|" + jobs()));
        COMPARE_PART(calls.last(), "make|" + jobs() + "|install-lib|INSTALL_PROGRAM_FLAGS=-s|DESTDIR=");
        QCOMPARE(pendriver::runner(), target + "/bin/wine");
        COMPARE_PART(readFile(target + Driver), "bridge_batch_end();");
        QCOMPARE(entries(target + "/bin"), QStringList({diagnostics::probeName(), "paint-window.exe.so", "wine"}));
        // Older ones go, unless a program still uses them.
        QCOMPARE(entries(paths().root + "/runners"), QStringList({"wine-11.23-r14", "wine-11.23-r4"}));
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList());

        messages.clear();
        pendriver::build([&](const QString &line) { messages += line; }, wanted);
        QCOMPARE(messages, QStringList("Pen support is ready"));
    }

    /// configure only warns, and then fonts, HTTPS or the pointer would be missing.
    void completeBuildNeedsMoreLibraries()
    {
        installTools();
        COMPARE_PART(problem([] { pendriver::build(Silent); }),
                     "Wine needs the development files for LIBEGL, LIBFONTCONFIG, LIBFREETYPE, LIBGNUTLS, LIBXCOMPOSITE, LIBXCURSOR, LIBXEXT, "
                     "LIBXFIXES, LIBXINERAMA, LIBXRENDER. ");
        QCOMPARE(entries(paths().root + "/runners"), QStringList());
    }

    void failedCompleteBuild()
    {
        installTools(QByteArray(Configuration) + CompleteConfiguration);
        sandbox->fake("make", "echo 'a.c:1: error: no luck' >&2; exit 2");
        QCOMPARE(problem([] { pendriver::build(Silent); }), "make exited with code 2. a.c:1: error: no luck");
        QCOMPARE(pendriver::runner(), "");
        QCOMPARE(entries(paths().root + "/runners"), QStringList());
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList());
    }

    void buildNeedsItsTools_data()
    {
        QTest::addColumn<QString>("tool");
        for (const char *tool : {"gcc", "g++", "make", "bison", "flex", "pkg-config", "tar", "xz", "strip"})
            QTest::newRow(tool) << tool;
    }
    void buildNeedsItsTools()
    {
        QFETCH(QString, tool);
        installWine();
        installTools();
        QFile::remove(sandbox->path("usr/bin/" + tool));
        COMPARE_PART(problem([] { pendriver::build(Silent); }), "Missing build tools: " + tool + ". Install a C++ compiler, ");
        QCOMPARE(archiveUrl, "");
        sandbox->write("os-release", "ID=debian\n");
        COMPARE_PART(problem([] { pendriver::build(Silent); }), "\nsudo apt install build-essential ");
    }

    void compilersForWindows()
    {
        installWine();
        installTools();
        QFile::remove(sandbox->path("usr/bin/i686-w64-mingw32-gcc"));
        COMPARE_PART(problem([] { pendriver::build(Silent); }), "Missing build tools: MinGW-w64. ");
        sandbox->fake("clang");
        COMPARE_PART(problem([] { pendriver::build(Silent); }), "Missing build tools: MinGW-w64. ");
        sandbox->fake("ld.lld");
        QCOMPARE(problem([] { pendriver::build(Silent); }), "no error");
    }

    void buildNeedsItsLibraries_data()
    {
        QTest::addColumn<QString>("missing");
        QTest::addColumn<QString>("error");
        QTest::newRow("XInput2") << "HAVE_X11_EXTENSIONS_XINPUT2_H" << "Wine needs the development files for XInput2. ";
        for (const char *library : {"LIBXI", "LIBX11", "LIBGL", "LIBVULKAN", "LIBXRANDR"})
            QTest::newRow(library) << QString("SONAME_") + library << QString("Wine needs the development files for %1. ").arg(library);
    }
    void buildNeedsItsLibraries()
    {
        QFETCH(QString, missing);
        installWine();
        // This is how configure writes a missing one.
        installTools(QString(Configuration).replace(QRegularExpression("#define " + missing + " .*"), "/* #undef " + missing + " */"));
        QFETCH(QString, error);
        COMPARE_PART(problem([] { pendriver::build(Silent); }), error);
        QCOMPARE(pendriver::runner(), "");
        QVERIFY(!sandbox->calls().last().startsWith("make|"));
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList());
    }

    void failedBuild()
    {
        installWine();
        installTools();
        sandbox->fake("make", "echo 'event.c:1: error: no luck' >&2; exit 2");
        QCOMPARE(problem([] { pendriver::build(Silent); }), "make exited with code 2. event.c:1: error: no luck");
        QCOMPARE(pendriver::runner(), "");
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList());
    }
};

int main(int argc, char **argv)
{
    if (playPart(argc, argv))
        return 0;
    QCoreApplication application(argc, argv);
    PenDriverTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "pendriver_test.moc"
