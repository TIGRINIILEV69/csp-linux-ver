// Files, commands, links, installation, launching, downloads and library backups.
#include "tablets.h"
#include "system.h"
#include "pendriver.h"
#include "library.h"
#include "links.h"
#include "support.h"

#include <QMutex>
#include <QRegularExpression>
#include <QSemaphore>
#include <QTcpServer>
#include <QTcpSocket>

#include <sys/xattr.h>
#include <dlfcn.h>
#include <sys/vfs.h>

#include <atomic>
#include <chrono>
#include <filesystem>

using namespace bridge;
using namespace test;

namespace {

// The linker prefers these two functions to those of the C library, also for Qt and the C++ library.
// A test can then have a full disk and a rename that fails.
std::function<bool(const QString &from, const QString &to)> refuseRename;
quint64 freeSpace = 0;
bool askedForSpace = false;
/// Checksums that files seem to have, by name. Nobody can make a file that matches the built-in ones.
QMap<QString, QByteArray> pretendedSha256;

template <class Function> Function *original(const char *name)
{
    return reinterpret_cast<Function *>(dlsym(RTLD_NEXT, name));
}

} // namespace

extern "C" int rename(const char *from, const char *to) noexcept
{
    if (refuseRename && refuseRename(QString::fromUtf8(from), QString::fromUtf8(to))) {
        errno = EIO;
        return -1;
    }
    static const auto next = original<int(const char *, const char *)>("rename");
    return next(from, to);
}

extern "C" int statfs64(const char *path, struct statfs64 *info) noexcept
{
    static const auto next = original<int(const char *, struct statfs64 *)>("statfs64");
    const int result = next(path, info);
    askedForSpace = true;
    if (freeSpace)
        info->f_bavail = freeSpace / info->f_bsize;
    return result;
}

/// The linker sends the calls of sha256() in src/ here, see CMakeLists.txt.
QByteArray realSha256(const QString &path) asm("__real_" BRIDGE_SHA256);
QByteArray checkedSha256(const QString &path) asm("__wrap_" BRIDGE_SHA256);
QByteArray checkedSha256(const QString &path)
{
    const QByteArray pretended = pretendedSha256.value(QFileInfo(path).fileName());
    return pretended.isEmpty() || !QFileInfo::exists(path) ? realSha256(path) : pretended;
}

namespace {

constexpr quint64 GiB = 1024ULL * 1024 * 1024;

QByteArray hashOf(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

/// Answers each request with fixed bytes. It has its own thread because fetch() blocks this one.
class Server {
public:
    explicit Server(const QByteArray &answer)
    {
        thread.reset(QThread::create([this, answer] { run(answer); }));
        thread->start();
        ready.acquire();
    }
    ~Server()
    {
        stopping = true;
        thread->wait();
    }
    QUrl url(const QString &name) const { return QString("http://127.0.0.1:%1/files/%2").arg(port.load()).arg(name); }
    QList<QByteArray> requests()
    {
        const QMutexLocker lock(&mutex);
        return received;
    }

private:
    void run(const QByteArray &answer)
    {
        QTcpServer server;
        server.setProxy(QNetworkProxy::NoProxy);
        server.listen(QHostAddress::LocalHost);
        port = server.serverPort();
        ready.release();
        while (!stopping) {
            if (!server.waitForNewConnection(20))
                continue;
            const std::unique_ptr<QTcpSocket> socket(server.nextPendingConnection());
            QByteArray request;
            while (!request.contains("\r\n\r\n") && socket->waitForReadyRead(5000))
                request += socket->readAll();
            {
                const QMutexLocker lock(&mutex);
                received += request;
            }
            socket->write(answer);
            socket->disconnectFromHost();
            if (socket->state() != QAbstractSocket::UnconnectedState)
                socket->waitForDisconnected(5000);
        }
    }

    std::unique_ptr<QThread> thread;
    std::atomic<bool> stopping = false;
    std::atomic<quint16> port = 0;
    QSemaphore ready;
    QMutex mutex;
    QList<QByteArray> received;
};

/// Shell code for a fake "wine" that installs the applications when it gets a setup program.
QString installer(const QString &rest = {})
{
    return QString(R"sh(case "$1" in *[sS][eE][tT][uU][pP].[eE][xX][eE])
    base="$WINEPREFIX/drive_c/Program Files/CELSYS/CLIP STUDIO 1.5"
    mkdir -p "$base/CLIP STUDIO PAINT" "$base/CLIP STUDIO"
    : > "$base/CLIP STUDIO PAINT/CLIPStudioPaint.exe"
    : > "$base/CLIP STUDIO/CLIPStudio.exe"
    %1
esac
)sh").arg(rest);
}

/// Shell code for "wineboot". The new prefix has Gecko, so nothing has to be downloaded.
constexpr char Boot[] = R"sh(: > "$WINEPREFIX/system.reg"
for arch in x86 x86_64; do
    mkdir -p "$WINEPREFIX/drive_c/wine-gecko-2.47.4-$arch"
    : > "$WINEPREFIX/drive_c/wine-gecko-2.47.4-$arch/xul.dll"
done
)sh";

const QStringList HtmlCalls{
    R"(wine|reg|add|HKLM\Software\Wine\MSHTML\2.47.4|/v|GeckoPath|/d|C:\wine-gecko-2.47.4-x86|/f|/reg:32)",
    R"(wine|C:\windows\syswow64\regsvr32.exe|/s|mshtml.dll)",
    R"(wine|reg|add|HKLM\Software\Wine\MSHTML\2.47.4|/v|GeckoPath|/d|C:\wine-gecko-2.47.4-x86_64|/f|/reg:64)",
    R"(wine|C:\windows\system32\regsvr32.exe|/s|mshtml.dll)"};
const QStringList CompatibilityCalls{
    R"(wine|reg|add|HKCU\Software\Wine\AppDefaults\CLIPStudioPaint.exe|/v|Version|/t|REG_SZ|/d|win81|/f)",
    R"(wine|reg|add|HKCU\Software\Wine\AppDefaults\CLIPStudio.exe|/v|Version|/t|REG_SZ|/d|win81|/f)",
    "wineserver|-w"}; // Until the registry is on the disk.

} // namespace

class CoreTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;
    std::unique_ptr<Profile> profile;

    /// A prefix with Wine Gecko, as "wineboot" leaves it here.
    void preparePrefix(const Profile &p)
    {
        for (const char *name : {"system.reg", "drive_c/wine-gecko-2.47.4-x86/xul.dll", "drive_c/wine-gecko-2.47.4-x86_64/xul.dll"})
            sandbox->write(QDir(sandbox->home()).relativeFilePath(p.prefix + "/" + name));
    }

    /// Path of a file in the library, relative to the home folder.
    QString library(const QString &name, const QString &user = "artist")
    {
        return ".local/share/csp-2.0/prefix/drive_c/users/" + user + "/AppData/Roaming/CELSYSUserData/" + name;
    }

private slots:
    void init()
    {
        sandbox = std::make_unique<Sandbox>();
        profile = std::make_unique<Profile>("2.0");
        refuseRename = {};
        pretendedSha256.clear();
        freeSpace = 5 * GiB;
    }

    void cleanup()
    {
        refuseRename = {};
        profile.reset();
        sandbox.reset();
    }

    // Files and commands

    void foldersFollowTheEnvironment()
    {
        const Paths custom = paths();
        QCOMPARE(custom.home, sandbox->home());
        QCOMPARE(custom.data, sandbox->path("data"));
        QCOMPARE(custom.root, sandbox->path("data/csp-bridge"));
        QCOMPARE(custom.cache, sandbox->path("cache/csp-bridge"));
        QCOMPARE(custom.config, sandbox->path("config/csp-bridge"));
        QCOMPARE(custom.state, sandbox->path("state/csp-bridge"));
        for (const char *name : {"XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME"})
            qunsetenv(name);
        qputenv("XDG_STATE_HOME", ""); // Empty means unset.
        const Paths usual = paths();
        QCOMPARE(usual.root, sandbox->path(".local/share/csp-bridge"));
        QCOMPARE(usual.cache, sandbox->path(".cache/csp-bridge"));
        QCOMPARE(usual.config, sandbox->path(".config/csp-bridge"));
        QCOMPARE(usual.state, sandbox->path(".local/state/csp-bridge"));
    }

    void commandResult_data()
    {
        QTest::addColumn<QString>("code");
        QTest::addColumn<QString>("output");
        QTest::addColumn<QString>("error");
        QTest::newRow("trimmed output") << "echo '  fine  '; echo ignored >&2" << "fine" << "no error";
        QTest::newRow("end of a long log")
            << "i=0; while [ $i -lt 20000 ]; do echo warning $i >&2; i=$((i+1)); done; echo 'fatal: disk full' >&2; exit 2" << ""
            << "sh exited with code 2. fatal: disk full";
        QTest::newRow("reason on standard output") << "echo only output; exit 3" << "" << "sh exited with code 3. only output";
        QTest::newRow("errors come first") << "echo output; echo reason >&2; exit 1" << "" << "sh exited with code 1. reason";
        QTest::newRow("silent") << "exit 4" << "" << "sh exited with code 4. Check your installation and try again.";
        QTest::newRow("long line") << "printf '%0300d' 0; exit 5" << "" << "sh exited with code 5. " + QString(250, '0');
        QTest::newRow("killed") << "echo last words >&2; kill -9 $$" << "" << "sh exited with code -1. last words";
    }
    void commandResult()
    {
        QFETCH(QString, code);
        QString output;
        QTEST(problem([&] { output = command({"/bin/sh", "-c", code}); }), "error");
        QTEST(output, "output");
    }

    void commandReturnsTheStartOfLongOutput()
    {
        const QString output = command({"/bin/sh", "-c", "printf first; printf '%070000d' 0"});
        QCOMPARE(output.size(), 65536);
        QVERIFY(output.startsWith("first000"));
    }

    void commandUsesItsOptions()
    {
        CommandOptions options;
        options.folder = sandbox->home();
        options.environment.insert("COLOR", "red");
        options.environment.insert("PATH", SystemPath);
        // Without an input, or "cat" would wait for one.
        QCOMPARE(command({"/bin/sh", "-c", "cat; pwd -P; echo $COLOR"}, options),
                 QFileInfo(sandbox->home()).canonicalFilePath() + "\nred");
    }

    void commandReportsItsProgress()
    {
        QList<qint64> seen;
        const QString code = "PATH='" + SystemPath + "'; echo one; echo two >&2; sleep 1.5; echo three; printf four";
        command({"/bin/sh", "-c", code}, {.folder = sandbox->home(), .seconds = 20, .progress = [&](qint64 lines) { seen += lines; }});
        QVERIFY(seen.size() >= 2);
        QCOMPARE(seen.first(), 1);
        QCOMPARE(seen.last(), 2);
    }

    void compilerErrorsAreTheReason()
    {
        const QString code = "echo 'a.c:1: warning: x' >&2; echo 'a.c:5:2: error: no luck' >&2; echo 'a.c:9:2: error: later' >&2; "
                             "echo 'make: *** [a.o] Error 1' >&2; exit 2";
        QCOMPARE(problem([&] { command({"/bin/sh", "-c", code}); }), "sh exited with code 2. a.c:5:2: error: no luck");
    }

    void commandNeedsItsProgram()
    {
        COMPARE_PART(problem([] { command({"missing-tool"}); }), "Cannot run missing-tool. ");
        QCOMPARE(which("missing-tool"), "");
        sandbox->fake("tool");
        QCOMPARE(which("tool"), sandbox->path("usr/bin/tool"));
    }

    void commandNeedsATemporaryFolder()
    {
        const QByteArray previous = qgetenv("TMPDIR");
        qputenv("TMPDIR", "/proc"); // Not even root can create a file there.
        const QString text = problem([] { command({"/bin/sh", "-c", "exit 0"}); });
        previous.isEmpty() ? qunsetenv("TMPDIR") : qputenv("TMPDIR", previous);
        COMPARE_PART(text, "Cannot create a temporary file.");
    }

    void commandTimesOut()
    {
        QElapsedTimer timer;
        timer.start();
        const QString code = "echo $$ > pid; PATH='" + SystemPath + "' exec sleep 20";
        QCOMPARE(problem([&] { command({"/bin/sh", "-c", code}, {.folder = sandbox->home(), .seconds = 1}); }),
                 "sh timed out. Check for an open dialogue.");
        QVERIFY(timer.elapsed() < 10000);
        QVERIFY(!QFileInfo::exists("/proc/" + readFile(sandbox->path("pid")).trimmed()));
    }

    void commandDoesNotWaitForBackgroundPrograms()
    {
        // Wine services inherit the output of the installer that started them.
        QElapsedTimer timer;
        timer.start();
        const QString code = "PATH='" + SystemPath + "'; sleep 20 & echo $!";
        const pid_t background = command({"/bin/sh", "-c", code}).toInt();
        QVERIFY(timer.elapsed() < 10000);
        QVERIFY(background > 0);
        QCOMPARE(kill(background, SIGKILL), 0);
    }

    void replaceFileIsCompleteOrNothing()
    {
        const QString path = sandbox->path("folder/file");
        QDir().mkpath(sandbox->path("folder"));
        replaceFile(path, "one");
        QCOMPARE(readFile(path), "one");
        refuseRename = [](const QString &, const QString &) { return true; };
        COMPARE_PART(problem([&] { replaceFile(path, "two"); }), "Cannot write " + path);
        refuseRename = {};
        QCOMPARE(readFile(path), "one");
        QCOMPARE(entries(sandbox->path("folder")), QStringList("file"));
        replaceFile(path, "three");
        QCOMPARE(readFile(path), "three");
        COMPARE_PART(problem([&] { replaceFile(sandbox->path("missing/file"), "x"); }), "Cannot write ");
    }

    void replaceFileSetsPermissions_data()
    {
        QTest::addColumn<int>("before");
        QTest::addColumn<int>("wanted");
        QTest::newRow("new program") << 0 << 0755;
        QTest::newRow("new private file") << 0 << 0600;
        QTest::newRow("old private program") << 0600 << 0755;
        QTest::newRow("old public file") << 0644 << 0600;
    }
    void replaceFileSetsPermissions()
    {
        QFETCH(int, before);
        QFETCH(int, wanted);
        if (before)
            sandbox->write("file", "old", before);
        replaceFile(sandbox->path("file"), "new", wanted);
        QCOMPARE(mode(sandbox->path("file")), wanted);
    }

    void readFileNamesTheProblem()
    {
        COMPARE_PART(problem([&] { readFile(sandbox->path("missing")); }), "Cannot read " + sandbox->path("missing"));
        QCOMPARE(sha256(sandbox->path("missing")), QByteArray());
        sandbox->write("text", "abc");
        QCOMPARE(sha256(sandbox->path("text")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    void makeFolderCanBePrivate()
    {
        makeFolder(sandbox->path("one/two/three"), true);
        QCOMPARE(mode(sandbox->path("one/two/three")), 0700);
        makeFolder(sandbox->path("one/open"));
        QCOMPARE(mode(sandbox->path("one/open")), mode(sandbox->path("one")));
        makeFolder(sandbox->path("one/open"), true); // Existing folders keep their permissions.
        QCOMPARE(mode(sandbox->path("one/open")), mode(sandbox->path("one")));
        sandbox->write("file");
        QCOMPARE(problem([&] { makeFolder(sandbox->path("file/sub")); }), "Cannot create the folder " + sandbox->path("file") + ".");
    }

    void builtInFiles()
    {
        QCOMPARE(resources("driver"),
                 QStringList({"paint_window.h", "probe.cpp", "wintab_click.h", "wintab_device.h", "wintab_shared.h", "wintab_stats.h", "wintab_xi2.h"}));
        QVERIFY(resource("mark.svg").contains("<svg"));
        QVERIFY(resource("landscape.svg").contains("<svg"));
    }

    void lockModes_data()
    {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        QTest::addColumn<bool>("both");
        QTest::newRow("shared shared") << int(FileLock::Shared) << int(FileLock::Shared) << true;
        QTest::newRow("shared exclusive") << int(FileLock::Shared) << int(FileLock::Exclusive) << false;
        QTest::newRow("exclusive shared") << int(FileLock::Exclusive) << int(FileLock::Shared) << false;
        QTest::newRow("exclusive exclusive") << int(FileLock::Exclusive) << int(FileLock::Exclusive) << false;
    }
    void lockModes()
    {
        QFETCH(int, first);
        QFETCH(int, second);
        const QString path = sandbox->path("lock");
        FileLock lock = FileLock::tryLock(path, FileLock::Mode(first));
        QVERIFY(lock);
        QTEST(bool(FileLock::tryLock(path, FileLock::Mode(second))), "both");
        FileLock moved(std::move(lock));
        QVERIFY(moved && !lock);
        QTEST(bool(FileLock::tryLock(path, FileLock::Mode(second))), "both");
        moved = FileLock();
        QVERIFY(FileLock::tryLock(path, FileLock::Mode(second)));
        COMPARE_PART(problem([&] { FileLock::tryLock(sandbox->path("missing/lock"), FileLock::Shared); }), "Cannot open ");
    }

    // Links

    void materialLinks_data()
    {
        QTest::addColumn<QString>("link");
        QTest::newRow("plain") << QString(Link);
        QTest::newRow("escaped comma") << QString(Link).replace(',', "%2C");
        QTest::newRow("lower case escape") << QString(Link).replace(',', "%2c");
        QTest::newRow("query") << QString(Link) + Query;
        QTest::newRow("trailing slash") << QString(Link) + "/";
        QTest::newRow("login sharing") << QString(Link) + LoginSharing;
        QTest::newRow("escaped login sharing") << QString(Link).replace(',', "%2C") + QString(LoginSharing).replace("[]", "%5B%5D");
        QTest::newRow("no dashes") << "clipstudio://assets.clip-studio.com/materialdownload/1234567,a4a182a6d7724b9580ab055df82bb949";
    }
    void materialLinks()
    {
        QFETCH(QString, link);
        QCOMPARE(materialId(link), "1234567");
    }

    void rejectedLinks_data()
    {
        const QString link = Link;
        QTest::addColumn<QString>("bad");
        QTest::newRow("line break") << link + "\n";
        QTest::newRow("quote") << link + "?q=%22";
        QTest::newRow("null") << link + "?q=%00";
        QTest::newRow("escaped line break") << link + "?q=%0a";
        QTest::newRow("escaped backslash") << link + "?q=%5C";
        QTest::newRow("bad escape") << link + "?x=%xy";
        QTest::newRow("cut escape") << link + "?x=%2";
        QTest::newRow("second argument") << link + " -url";
        QTest::newRow("shell") << link + "?x=$(id)";
        QTest::newRow("too long") << link + "?x=" + QString(4100, 'a');
        QTest::newRow("empty query") << link + "?";
        QTest::newRow("extra path") << link + "/other" + LoginSharing;
        QTest::newRow("double slash") << link + "/" + LoginSharing;
        QTest::newRow("invalid login sharing") << link + LoginSharing + "%0a";
        QTest::newRow("login sharing on other host") << QString(link).replace(".com/", ".com.example/") + LoginSharing;
        QTest::newRow("short key") << link.chopped(1);
        QTest::newRow("long key") << link + "0";
        QTest::newRow("long number") << QString(link).replace("1234567", "123456789012345");
        QTest::newRow("other host") << QString(link).replace(".com/", ".com.example/");
        QTest::newRow("other action") << QString(link).replace("download", "delete");
        QTest::newRow("other scheme") << QString(link).replace("clipstudio:", "http:");
        QTest::newRow("text before") << " " + link;
        QTest::newRow("file") << "file:///tmp/test";
        QTest::newRow("empty") << "";
    }
    void rejectedLinks()
    {
        QFETCH(QString, bad);
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        QCOMPARE(problem([&] { profile->start("asset", bad); }), "Only official Clip Studio Assets material download links are supported.");
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void siteLanguages_data()
    {
        QTest::addColumn<QStringList>("languages");
        QTest::addColumn<QString>("site");
        QTest::newRow("English") << QStringList({"en-GB", "en"}) << "en-us";
        QTest::newRow("German") << QStringList({"de-DE", "de", "en"}) << "de-de";
        QTest::newRow("Austrian") << QStringList({"de-Latn-AT", "de"}) << "de-de";
        QTest::newRow("Japanese") << QStringList("ja") << "ja-jp";
        QTest::newRow("Korean") << QStringList("ko-KR") << "ko-kr";
        QTest::newRow("Mexican") << QStringList("es-MX") << "es-es";
        QTest::newRow("Chinese") << QStringList("zh-CN") << "zh-tw";
        QTest::newRow("second choice") << QStringList({"it-IT", "fr-FR"}) << "fr-fr";
        QTest::newRow("no page") << QStringList({"pl-PL", "pl"}) << "en-us";
        QTest::newRow("similar name") << QStringList("den-CA") << "en-us"; // Slavey
        QTest::newRow("none") << QStringList() << "en-us";
    }
    void siteLanguages()
    {
        QFETCH(QStringList, languages);
        QTEST(siteLanguage(languages), "site");
    }

    void officialPages()
    {
        QCOMPARE(assetsPage(), "https://assets.clip-studio.com/en-us/");
        QCOMPARE(assetsPage("download-list"), "https://assets.clip-studio.com/en-us/download-list");
        QCOMPARE(helpPage(DeviceHelp), "https://support.clip-studio.com/en-us/faq/articles/20190102");
        for (const QString &page : {assetsPage(), profilePage(), accountPage(), helpPage(SignInHelp)})
            QVERIFY2(isTrusted(QUrl(page)), qPrintable(page));
    }

    void distributions_data()
    {
        QTest::addColumn<QByteArray>("release");
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("command");
        QTest::newRow("Arch") << QByteArray("NAME=\"Arch Linux\"\nPRETTY_NAME=\"Arch Linux\"\nID=arch\n") << "Arch Linux" << "sudo pacman -S --needed xdg-utils";
        QTest::newRow("CachyOS") << QByteArray("PRETTY_NAME=\"CachyOS\"\nID=cachyos\nID_LIKE=arch\n") << "CachyOS" << "sudo pacman -S --needed xdg-utils";
        QTest::newRow("Mint") << QByteArray("NAME=\"Linux Mint\"\nID=linuxmint\nID_LIKE=\"ubuntu debian\"\n") << "Linux Mint" << "sudo apt install xdg-utils";
        QTest::newRow("Debian") << QByteArray("PRETTY_NAME='Debian GNU/Linux 13 (trixie)'\nID=debian") << "Debian GNU/Linux 13 (trixie)"
                                << "sudo apt install xdg-utils";
        QTest::newRow("Nobara") << QByteArray("PRETTY_NAME=Nobara\nID=nobara\nID_LIKE=\"rhel centos fedora\"\n") << "Nobara" << "sudo dnf install xdg-utils";
        QTest::newRow("Kinoite") << QByteArray("PRETTY_NAME=Kinoite\nID=fedora\nOSTREE_VERSION='43.1'\n") << "Kinoite" << "rpm-ostree install xdg-utils";
        QTest::newRow("Tumbleweed") << QByteArray("PRETTY_NAME=\"openSUSE Tumbleweed\"\nID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\"\n")
                                    << "openSUSE Tumbleweed" << "sudo zypper install xdg-utils";
        QTest::newRow("other") << QByteArray("PRETTY_NAME=NixOS\nID=nixos\n") << "NixOS" << "";
        QTest::newRow("no file") << QByteArray() << "this system" << "";
    }
    void distributions()
    {
        QFETCH(QByteArray, release);
        QFETCH(QString, command);
        if (!release.isEmpty())
            sandbox->write("os-release", release);
        const System system = currentSystem();
        QTEST(system.name, "name");
        QCOMPARE(installCommand(Packages::DesktopTools), command);
        QCOMPARE(installHint(Packages::DesktopTools), command.isEmpty() ? QString("Install xdg-utils using your distribution’s package manager.")
                                                                        : "Run this in a terminal and try again:\n" + command);
        for (const Packages packages : {Packages::Wine, Packages::Pens}) {
            QCOMPARE(installCommand(packages).isEmpty(), command.isEmpty());
            QVERIFY(!installHint(packages).isEmpty());
            QVERIFY(command.isEmpty() || installCommand(packages).size() > installCommand(packages).indexOf(packages == Packages::Wine ? "wine" : "flex") + 3);
        }
        if (system.family == System::Debian) // The installers are 32-bit programs.
            COMPARE_PART(installCommand(Packages::Wine), "wine32:i386");
    }

    /// ./install works before the program is built, so it reads the names itself.
    void installScriptKnowsThePackages()
    {
        const QString script = QFileInfo(QFINDTESTDATA("core_test.cpp")).path() + "/../../install";
        QProcessEnvironment environment = programEnvironment();
        environment.insert("PATH", SystemPath);
        for (const char *id : {"arch", "debian", "fedora", "opensuse"}) {
            sandbox->write("os-release", QByteArray("ID=") + id + '\n');
            const QStringList printed = command({"/bin/sh", script, "--packages"}, {.environment = environment, .folder = {}}).split(' ');
            for (const Packages packages : {Packages::Pens, Packages::DesktopTools})
                for (const QString &name : installCommand(packages).split(' '))
                    QVERIFY2(printed.contains(name), qPrintable(name));
            QVERIFY(printed.contains("cmake"));
            QCOMPARE(QSet<QString>(printed.begin(), printed.end()).size(), printed.size()); // No name twice
        }
        sandbox->write("os-release", "ID=nixos\n");
        COMPARE_PART(command({"/bin/sh", script, "--packages"}, {.environment = environment, .folder = {}}), "This distribution is unknown.");
    }

    void cancelledCommand()
    {
        QString error;
        QElapsedTimer timer;
        timer.start();
        const std::unique_ptr<QThread> thread(QThread::create([&] {
            const QString code = "echo $$ > pid; PATH='" + SystemPath + "' exec sleep 20";
            error = problem([&] { command({"/bin/sh", "-c", code}, {.folder = sandbox->home()}); });
        }));
        thread->start();
        QTRY_VERIFY(QFileInfo(sandbox->path("pid")).size() > 0);
        thread->requestInterruption();
        QVERIFY(thread->wait(10000));
        QCOMPARE(error, "Cancelled.");
        QVERIFY(!QFileInfo::exists("/proc/" + readFile(sandbox->path("pid")).trimmed()));
    }

    void tablets_data()
    {
        QTest::addColumn<QStringList>("device"); // id, name, firmware, keys, axes, properties
        QTest::addColumn<QString>("description");
        const QString pen = "1c01 0 0 0 0 0", eraser = "1c03 0 0 0 0 0", all = "1000d000003", plain = "1000003", nothing = "3";
        QTest::newRow("Wacom") << QStringList({"056a:0357", "Wacom Intuos Pro M Pen", "", eraser, all, "0"})
                               << "Wacom Intuos Pro M  ·  pressure, tilt, eraser";
        QTest::newRow("name by firmware") << QStringList({"256c:006d", "HUION Huion Tablet Pen", "HUION_M19s_200610", pen, all, "2"})
                                          << "Huion KAMVAS 16 GS1562  ·  pen display, pressure, tilt";
        QTest::newRow("brand of a shared number") << QStringList({"256c:006d", "GAOMON Gaomon Tablet Pen", "OEM02_T18e", pen, plain, "1"})
                                                  << "Gaomon M10K 2018  ·  pressure";
        QTest::newRow("unknown model") << QStringList({"256c:0099", "Tablet Pen", "", pen, plain, "0"}) << "Huion Tablet  ·  pressure";
        QTest::newRow("name by device") << QStringList({"28bd:0928", "UGTABLET 6 inch PenTablet", "", pen, plain, "0"})
                                        << "XP-Pen Deco mini7  ·  pressure";
        QTest::newRow("same number, other device") << QStringList({"28bd:0928", "XPPen Star Stylus", "", pen, all, "0"})
                                                   << "XPPen Star  ·  pressure, tilt";
        QTest::newRow("no pressure") << QStringList({"1234:5678", "Digitizer", "", pen, nothing, "0"}) << "Digitizer  ·  no pressure";
        QTest::newRow("touch screen") << QStringList({"1234:5678", "Touch", "", "400 0 0 0 0 0", plain, "2"}) << "";
        QTest::newRow("mouse") << QStringList({"256c:006d", "HUION Mouse", "", "1f0000 0 0 0 0", nothing, "0"}) << "";
        QTest::newRow("empty") << QStringList({"", "", "", "", "", ""}) << "";
    }
    void tablets()
    {
        QFETCH(QStringList, device);
        const auto database = [&](const QString &file, const QByteArray &name, const QByteArray &match) {
            sandbox->write("libwacom/" + file, "# comment\n[Device]\nName=" + name + "\nDeviceMatch=" + match + "\n[Features]\nStylus=true\n");
        };
        database("wacom-intuos-pro-2-m.tablet", "Wacom Intuos Pro M", "usb|056a|0357;bluetooth|056a|0360");
        database("huion-kamvas-16-gs1562.tablet", "KAMVAS 16 GS1562", "usb|256c|006d||HUION_M19s");
        database("gaomon-m10k-2018.tablet", "M10K 2018", "usb|256c|006e||OEM02_T18e;usb|256c|006d||OEM02_T18e;");
        database("xp-pen-deco-mini7.tablet", "Deco mini7", "usb|28bd|0928|UGTABLET 6 inch PenTablet");
        const QStringList files{"id/vendor", "name", "uniq", "capabilities/key", "capabilities/abs", "properties"};
        for (const char *node : {"event3", "event4"}) { // One tablet often has two nodes.
            const QString folder = QString("sys/class/input/") + node + "/device/";
            for (qsizetype i = 1; i < files.size(); ++i)
                sandbox->write(folder + files[i], device[i].toUtf8() + '\n');
            sandbox->write(folder + "id/vendor", device[0].section(':', 0, 0).toUtf8() + '\n');
            sandbox->write(folder + "id/product", device[0].section(':', 1).toUtf8() + '\n');
        }
        QStringList found;
        for (const TabletDevice &tablet : connectedTablets())
            found += describe(tablet);
        QCOMPARE(found.join('\n'), QTest::currentDataTag() == QByteArray("empty") ? "" : found.value(0));
        QTEST(found.value(0), "description");
    }

    /// The tablet is there, but no driver reports a pen.
    void tabletWithoutAPen()
    {
        const auto connect = [&](const QString &port, const QByteArray &vendor, const QByteArray &product, const QByteArray &name) {
            sandbox->write("sys/bus/usb/devices/" + port + "/idVendor", vendor + '\n');
            sandbox->write("sys/bus/usb/devices/" + port + "/idProduct", product + '\n');
            sandbox->write("sys/bus/usb/devices/" + port + "/product", name + '\n');
        };
        connect("1-1", "046d", "c077", "Mouse");
        connect("1-2", "0458", "0186", "Genius Mouse"); // This company makes mice as well.
        QVERIFY(connectedTablets().isEmpty());
        connect("1-3", "28bd", "0999", "Artist 99");
        const QList<TabletDevice> found = connectedTablets();
        QCOMPARE(found.size(), 1);
        QVERIFY(!found[0].pen);
        COMPARE_PART(describe(found[0]), "XP-Pen Artist 99  ·  Linux has no pen for it.");
        // With a driver the same tablet is listed once.
        sandbox->write("sys/class/input/event7/device/id/vendor", "28bd\n");
        sandbox->write("sys/class/input/event7/device/id/product", "0999\n");
        sandbox->write("sys/class/input/event7/device/name", "Artist 99 Pen\n");
        sandbox->write("sys/class/input/event7/device/capabilities/key", "1c03 0 0 0 0 0\n");
        QCOMPARE(connectedTablets().size(), 1);
        QVERIFY(connectedTablets()[0].pen);
    }

    void trustedOrigins_data()
    {
        QTest::addColumn<QUrl>("url");
        QTest::addColumn<bool>("trusted");
        QTest::newRow("assets") << QUrl("https://assets.clip-studio.com/en-us/") << true;
        QTest::newRow("start page") << QUrl(assetsPage()) << true;
        QTest::newRow("domain") << QUrl("https://clip-studio.com") << true;
        QTest::newRow("capitals") << QUrl("https://Accounts.CLIP-STUDIO.com/login") << true;
        QTest::newRow("usual port") << QUrl("https://assets.clip-studio.com:443/") << true;
        QTest::newRow("shop") << QUrl("https://www.clipstudio.net/") << true;
        QTest::newRow("vendor") << QUrl("https://www.celsys.com/") << true;
        QTest::newRow("longer domain") << QUrl("https://clip-studio.com.example/") << false;
        QTest::newRow("similar domain") << QUrl("https://evil-clip-studio.com/") << false;
        QTest::newRow("no encryption") << QUrl("http://assets.clip-studio.com/") << false;
        QTest::newRow("other port") << QUrl("https://assets.clip-studio.com:8443") << false;
        QTest::newRow("user") << QUrl("https://bad@clip-studio.com") << false;
        QTest::newRow("other vendor host") << QUrl("https://files.celsys.com/") << false;
        QTest::newRow("file") << QUrl("file:///tmp/x") << false;
        QTest::newRow("empty") << QUrl() << false;
    }
    void trustedOrigins()
    {
        QFETCH(QUrl, url);
        QTEST(isTrusted(url), "trusted");
    }

    // Releases

    void profilesAreSeparate()
    {
        QStringList seen;
        for (const Release &release : Releases) {
            const Profile other(release.version);
            QCOMPARE(other.release, release.number);
            seen += {other.prefix, other.backups};
        }
        QCOMPARE(seen.size(), 10);
        QCOMPARE(seen.removeDuplicates(), 0);
        // The 2.0 prefix is older than Bridge and does not follow XDG_DATA_HOME.
        QCOMPARE(profile->prefix, sandbox->path(".local/share/csp-2.0/prefix"));
        QCOMPARE(Profile("3.0").prefix, sandbox->path("data/csp-bridge/prefixes/3.0"));
        QCOMPARE(problem([] { Profile("6.0"); }), "Unknown Clip Studio release");
    }

    void selectedRelease_data()
    {
        QTest::addColumn<QStringList>("installed");
        QTest::addColumn<QByteArray>("active");
        QTest::addColumn<QString>("expected");
        QTest::newRow("nothing") << QStringList() << QByteArray() << "2.0";
        QTest::newRow("only one") << QStringList("4.0") << QByteArray() << "4.0";
        QTest::newRow("preferred") << QStringList({"1.0", "2.0", "5.0"}) << QByteArray() << "2.0";
        QTest::newRow("preferred without 2.0") << QStringList({"1.0", "3.0"}) << QByteArray() << "1.0";
        QTest::newRow("chosen") << QStringList("2.0") << QByteArray("3.0\n") << "3.0";
        QTest::newRow("unknown") << QStringList("4.0") << QByteArray("../../x") << "4.0";
    }
    void selectedRelease()
    {
        QFETCH(QStringList, installed);
        QFETCH(QByteArray, active);
        for (const QString &version : installed)
            sandbox->installApps(Profile(version));
        if (!active.isEmpty())
            sandbox->write("config/csp-bridge/active", active);
        QTEST(bridge::selectedRelease(), "expected");
    }

    void selectRelease()
    {
        bridge::selectRelease("3.0");
        QCOMPARE(bridge::selectedRelease(), "3.0");
        QCOMPARE(mode(sandbox->path("config/csp-bridge")), 0700);
        QCOMPARE(readFile(sandbox->path("config/csp-bridge/active")), "3.0"); // The Python version reads it as well.
        QCOMPARE(problem([] { bridge::selectRelease("../../x"); }), "Unknown Clip Studio release");
        QCOMPARE(bridge::selectedRelease(), "3.0");
    }

    // Launching

    void start_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("argument");
        QTest::addColumn<bool>("isPaint");
        QTest::addColumn<QString>("rest");
        QTest::newRow("asset") << "asset" << QString(Link) + Query << false << QString("|-url|") + Link + Query;
        QTest::newRow("signed-in asset") << "asset" << QString(Link) + LoginSharing << false << QString("|-url|") + Link + LoginSharing;
        QTest::newRow("studio") << "studio" << "" << false << "";
        QTest::newRow("paint") << "paint" << "" << true << "";
    }
    void start()
    {
        QFETCH(QString, action);
        QFETCH(QString, argument);
        QFETCH(bool, isPaint);
        QFETCH(QString, rest);
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        qputenv("WINEPREFIX", "/somewhere/else");
        QVERIFY(profile->start(action, argument) > 0);
        const QString program = isPaint ? profile->paint : profile->studio;
        QTRY_COMPARE(sandbox->calls(), QStringList("wine|" + program + rest));
        QCOMPARE(sandbox->variable("wine", "WINEPREFIX"), profile->prefix);
        QCOMPARE(sandbox->variable("wine", "WINEDEBUG"), "-all");
        COMPARE_PART(sandbox->variable("wine", "WINEDLLOVERRIDES"), "winemenubuilder.exe,mscoree=;concrt140,");
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_XI2"), "unset"); // System Wine has no pen driver.
        QCOMPARE(sandbox->variable("wine", "FOLDER"), QFileInfo(program).path());
        for (const char *stream : {"INPUT", "OUTPUT", "ERRORS"})
            QCOMPARE(sandbox->variable("wine", stream), "/dev/null");
    }

    void otherProgramsDoNotGetOurFiles()
    {
        // The embedded browser opens many files that a started program would inherit.
        sandbox->installApps(*profile);
        sandbox->fakeWine("wine-11.23", "ls -l /proc/$$/fd > \"$HOME/files\"");
        const int file = open(QFile::encodeName(sandbox->path("calls")).constData(), O_RDWR | O_CREAT, 0644); // without O_CLOEXEC
        profile->start("paint");
        QTRY_VERIFY(QFileInfo(sandbox->path("files")).size() > 0);
        command({"wine"});
        close(file);
        QVERIFY2(!readFile(sandbox->path("files")).contains("/calls"), readFile(sandbox->path("files")));
    }

    void startWithADrawing()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        sandbox->write("drawings/my cat $1.clip");
        QFile::link("my cat $1.clip", sandbox->path("drawings/link.clip"));
        const QString drawing = QFileInfo(sandbox->path("drawings/my cat $1.clip")).canonicalFilePath();
        profile->start("paint", sandbox->path("drawings/link.clip"));
        QTRY_COMPARE(sandbox->calls(), QStringList({"winepath|-w|" + drawing, "wine|" + profile->paint + "|Z:" + drawing}));
        QCOMPARE(sandbox->variable("winepath", "WINEPREFIX"), profile->prefix);
        sandbox->forgetCalls();
        QCOMPARE(problem([&] { profile->start("paint", "/missing.clip"); }), "Cannot find /missing.clip.");
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void startNeedsAnInstallation()
    {
        sandbox->fakeWine();
        const Profile other("3.0");
        for (const char *action : {"paint", "studio"})
            QCOMPARE(problem([&] { other.start(action); }), "Install Clip Studio 3.0.8 first.");
        QCOMPARE(problem([&] { other.start("asset", Link); }), "Install Clip Studio 3.0.8 first.");
        sandbox->installApps(*profile);
        QVERIFY(profile->ready());
        QCOMPARE(problem([&] { profile->start("browser"); }), "Unknown application");
        sandbox->write(".local/share/csp-2.0/prefix/.bridge-installing", "installing");
        QVERIFY(!profile->ready());
        QCOMPARE(problem([&] { profile->start("paint"); }), "Install Clip Studio 2.0.6 first.");
        QFile::remove(profile->marker);
        QFile::remove(profile->studio);
        QVERIFY(!profile->ready());
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void startNeedsWine_data()
    {
        QTest::addColumn<QString>("tool");
        for (const char *tool : {"wine", "wineserver", "winepath"})
            QTest::newRow(tool) << tool;
    }
    void startNeedsWine()
    {
        QFETCH(QString, tool);
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        QFile::remove(sandbox->path("usr/bin/" + tool));
        const QString expected = "Missing " + tool + ". Install Wine with support for 32-bit programs using your distribution’s package manager.";
        QCOMPARE(problem([&] { profile->start("paint"); }), expected);
        QCOMPARE(problem([&] { profile->repair(Silent); }), expected);
        QCOMPARE(problem([&] { profile->install(Silent); }), expected);
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void startWithABrokenWine()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        sandbox->write("usr/bin/wine", "#!/missing/interpreter\n", 0755);
        COMPARE_PART(problem([&] { profile->start("paint"); }), "Cannot start Wine. ");
    }

    void startedAppIsIndependent()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        // A real program, so that Linux shows its arguments as it does for Wine.
        QFile::remove(sandbox->path("usr/bin/wine"));
        QFile::link(QCoreApplication::applicationFilePath(), sandbox->path("usr/bin/wine"));
        qputenv("BRIDGE_TEST_PART", "application");
        const pid_t pid = pid_t(profile->start("paint"));
        const auto stop = qScopeGuard([pid] { kill(pid, SIGKILL); });
        QTRY_COMPARE(processFile(pid, "comm"), "wine\n"); // Linux reports the start just before it changes the name.
        QVERIFY(getsid(pid) != getsid(0)); // Closing the terminal does not close Paint.
        QTRY_VERIFY(profile->running()); // Linux shows the name before the arguments.
        QVERIFY(!Profile("3.0").running());
        const QString closeFirst = "Close Paint and Clip Studio before changing this installation.";
        QCOMPARE(problem([&] { static_cast<void>(profile->maintenance()); }), closeFirst);
        QCOMPARE(problem([&] { profile->repair(Silent); }), closeFirst);
        QCOMPARE(problem([&] { backupLibrary(*profile, Silent); }), closeFirst);
        QCOMPARE(problem([&] { restoreLibrary(*profile, "x", Silent); }), closeFirst);
        // The application must not inherit the lock.
        QVERIFY(FileLock::tryLock(sandbox->path("config/csp-bridge/2.0.lock"), FileLock::Exclusive));
        kill(pid, SIGKILL);
        QTRY_VERIFY(!profile->running());
        QCOMPARE(problem([&] { static_cast<void>(profile->maintenance()); }), "no error");
    }

    void runningPrograms_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<bool>("expected");
        const QString windows = R"(C:\Program Files\CELSYS\CLIP STUDIO 1.5\CLIP STUDIO\CLIPStudio.exe)";
        QTest::newRow("renamed by Wine") << "CLIPStudioPaint.exe" << QStringList() << true;
        QTest::newRow("starting with a Unix path") << "wine" << QStringList("/prefix/CLIPStudioPaint.exe") << true;
        QTest::newRow("starting with a Windows path") << "wine" << QStringList(windows) << true;
        QTest::newRow("loader") << "wine-preloader" << QStringList(windows) << true;
        QTest::newRow("installer") << "CSP_206w_setup.exe" << QStringList() << true;
        QTest::newRow("starting installer") << "wine" << QStringList("/cache/CSP_206w_setup.exe") << true;
        QTest::newRow("inner installer") << "Setup.exe" << QStringList() << true;
        QTest::newRow("other program in Wine") << "wine" << QStringList({"notepad.exe", windows}) << false;
        QTest::newRow("folder name only") << "wine" << QStringList("/CLIP STUDIO/clipstudio.exe/notepad.exe") << false;
        QTest::newRow("Wine service") << "wineserver" << QStringList() << false;
        QTest::newRow("editor") << "editor" << QStringList(windows) << false;
    }
    void runningPrograms()
    {
        QFETCH(QString, name);
        QFETCH(QStringList, arguments);
        QFETCH(bool, expected);
        QVERIFY(!profile->running());
        const auto child = startAs(*sandbox, name, profile->prefix, arguments);
        QVERIFY(child->ready);
        QCOMPARE(processFile(child->pid(), "comm").trimmed(), name.left(15).toUtf8());
        QVERIFY(processes().contains(child->pid()));
        QCOMPARE(profile->running(), expected);
        QVERIFY(!Profile("4.0").running());
        const auto elsewhere = startAs(*sandbox, name, profile->prefix + "-copy", arguments);
        child->process.kill();
        child->process.waitForFinished();
        QVERIFY(elsewhere->ready);
        QVERIFY(!profile->running());
    }

    /// Wine refuses to work with the server of another version, and nobody would see its message.
    void serverOfAnotherWine()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        const auto system = startAs(*sandbox, "wineserver", profile->prefix);
        QVERIFY(system->ready);
        QCOMPARE(problem([&] { profile->start("studio"); }), "no error");
        const QString own = "data/csp-bridge/runners/wine-11.23-r" + QString::number(pendriver::Revision);
        sandbox->write(own + "/lib/wine/x86_64-unix/winex11.so");
        for (const char *name : {"wine", "winepath"})
            sandbox->write(own + "/bin/" + name, Sandbox::script(""), 0755);
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), sandbox->path(own + "/bin/wineserver")));
        const QString changed = "Bridge has updated its Wine. Close Paint and Clip Studio, wait a few seconds and start them again.";
        QCOMPARE(problem([&] { profile->start("studio"); }), changed);
        QCOMPARE(problem([&] { profile->start("paint"); }), changed);
        system->process.kill();
        system->process.waitForFinished();
        const Child server("application", {}, sandbox->path(own + "/bin/wineserver"), {{"WINEPREFIX", profile->prefix}});
        QVERIFY(server.ready);
        QCOMPARE(problem([&] { profile->start("studio"); }), "no error");
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QCOMPARE(problem([&] { profile->start("studio"); }), changed);
    }

    void lockOfAnotherProcess_data()
    {
        // Older versions hold the same file: shared during a launch, exclusive during a change.
        QTest::addColumn<QString>("held");
        QTest::addColumn<QString>("start");
        const QString busy = "This installation is busy. Please try again shortly.";
        QTest::newRow("launching") << "shared" << "no error";
        QTest::newRow("changing") << "exclusive" << busy;
    }
    void lockOfAnotherProcess()
    {
        QFETCH(QString, held);
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        makeFolder(sandbox->path("config/csp-bridge"));
        const QString busy = "This installation is busy. Please try again shortly.";
        {
            const Child other("lock", {sandbox->path("config/csp-bridge/2.0.lock"), held});
            QVERIFY(other.ready);
            QTEST(problem([&] { profile->start("studio"); }), "start");
            QCOMPARE(problem([&] { static_cast<void>(profile->maintenance()); }), busy);
            QCOMPARE(problem([&] { profile->repair(Silent); }), busy);
            QCOMPARE(problem([&] { backupLibrary(*profile, Silent); }), busy);
            QCOMPARE(problem([] { static_cast<void>(Profile("3.0").maintenance()); }), "no error");
        }
        QCOMPARE(problem([&] { static_cast<void>(profile->maintenance()); }), "no error");
    }

    void maintenanceKeepsOthersOut()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        const QString path = sandbox->path("config/csp-bridge/2.0.lock");
        {
            const FileLock lock = profile->maintenance();
            QVERIFY(!Child("lock", {path, "shared"}).ready);
            QCOMPARE(problem([&] { profile->start("asset", Link); }), "This installation is busy. Please try again shortly.");
        }
        QVERIFY(Child("lock", {path, "exclusive"}).ready);
        QCOMPARE(sandbox->calls(), QStringList());
    }

    // Installation

    void install()
    {
        sandbox->fakeWine("wine-11.23", installer());
        sandbox->fake("wineboot", Boot + QString("cp \"$WINEPREFIX/.bridge-installing\" \"$HOME/marker\""));
        sandbox->write("Downloads/csp_206W_setup.exe");
        QStringList messages;
        profile->install([&](const QString &text) { messages += text; }, sandbox->path("Downloads/csp_206W_setup.exe"));
        const QString program = QFileInfo(sandbox->path("Downloads/csp_206W_setup.exe")).canonicalFilePath();
        QCOMPARE(sandbox->calls(), QStringList("wineboot|-i") + HtmlCalls
                                       + QStringList("wine|" + program + "|/L1033|/S|/v/qn REBOOT=ReallySuppress") + CompatibilityCalls);
        QCOMPARE(messages, QStringList({"Creating a separate Wine environment", "Registering HTML support (x86)",
                                        "Registering HTML support (x86_64)", "Installing Clip Studio 2.0.6 and its bundled components",
                                        "Applying application compatibility settings", "Clip Studio 2.0.6 is ready"}));
        QCOMPARE(sandbox->variable("wineboot", "WINEDLLOVERRIDES"), "winemenubuilder.exe,mscoree,mshtml=");
        QCOMPARE(sandbox->variable("wineboot", "WINEPREFIX"), profile->prefix);
        QCOMPARE(sandbox->variable("wine", "WINEPREFIX"), profile->prefix);
        QCOMPARE(readFile(sandbox->path("marker")), "installing");
        QVERIFY(profile->ready());
        QCOMPARE(mode(profile->prefix), 0700);
        QCOMPARE(readFile(sandbox->path("config/csp-bridge/active")), "2.0");
        QCOMPARE(problem([&] { profile->install(Silent); }), "Already installed. Use Repair instead.");
    }

    void installOfAnotherRelease()
    {
        // Only the 2.0 installer is known to work without its window.
        const Profile other("3.0");
        sandbox->fakeWine("wine-11.23", installer());
        sandbox->fake("wineboot", Boot);
        sandbox->write("CSP_308w_setup.exe");
        other.install(Silent, sandbox->path("CSP_308w_setup.exe"));
        QVERIFY(sandbox->calls().contains("wine|" + QFileInfo(sandbox->path("CSP_308w_setup.exe")).canonicalFilePath()));
        QVERIFY(other.ready());
        QCOMPARE(bridge::selectedRelease(), "3.0");
    }

    void installAfterAnInterruption_data()
    {
        QTest::addColumn<QByteArray>("marker");
        QTest::addColumn<bool>("apps");
        QTest::addColumn<bool>("runsInstaller");
        QTest::newRow("while the installer ran") << QByteArray("installing") << true << true;
        QTest::newRow("after the installer") << QByteArray("installed") << true << false;
        QTest::newRow("without applications") << QByteArray("installed") << false << true;
    }
    void installAfterAnInterruption()
    {
        QFETCH(QByteArray, marker);
        QFETCH(bool, apps);
        QFETCH(bool, runsInstaller);
        if (apps)
            sandbox->installApps(*profile);
        preparePrefix(*profile);
        sandbox->fakeWine("wine-11.23", installer());
        sandbox->write(".local/share/csp-2.0/prefix/.bridge-installing", marker);
        sandbox->write("CSP_206w_setup.exe");
        QVERIFY(!profile->ready());
        const QString program = QFileInfo(sandbox->path("CSP_206w_setup.exe")).canonicalFilePath();
        profile->install(Silent, program);
        const QStringList setup = runsInstaller ? QStringList("wine|" + program + "|/L1033|/S|/v/qn REBOOT=ReallySuppress") : QStringList();
        QCOMPARE(sandbox->calls(), HtmlCalls + setup + CompatibilityCalls);
        QVERIFY(profile->ready());
        QVERIFY(!QFileInfo::exists(profile->marker));
    }

    void failedInstall_data()
    {
        QTest::addColumn<QString>("code");
        QTest::addColumn<QString>("error");
        QTest::addColumn<QByteArray>("marker");
        QTest::newRow("installer fails") << installer("echo no space >&2; exit 7") << "wine exited with code 7. no space"
                                         << QByteArray("installing");
        QTest::newRow("other folder") << QString() << "Setup did not finish. Use the default installation folder and retry."
                                      << QByteArray("installed");
        QTest::newRow("registry fails") << installer() + "case \"$*\" in *win81*) exit 1;; esac"
                                        << "wine exited with code 1. Check your installation and try again." << QByteArray("installed");
    }
    void failedInstall()
    {
        QFETCH(QString, code);
        preparePrefix(*profile);
        sandbox->fakeWine("wine-11.23", code);
        sandbox->write("CSP_206w_setup.exe");
        QTEST(problem([&] { profile->install(Silent, sandbox->path("CSP_206w_setup.exe")); }), "error");
        QTEST(readFile(profile->marker), "marker");
        QVERIFY(!profile->ready());
        QVERIFY(!QFileInfo::exists(sandbox->path("config/csp-bridge/active")));
        // Trying again continues where it stopped.
        sandbox->fakeWine("wine-11.23", installer());
        profile->install(Silent, sandbox->path("CSP_206w_setup.exe"));
        QVERIFY(profile->ready());
    }

    void installChecksItsFileAndTheDisk()
    {
        sandbox->fakeWine();
        sandbox->write("CSP_308w_setup.exe");
        QCOMPARE(problem([&] { profile->install(Silent, sandbox->path("CSP_308w_setup.exe")); }),
                 "Select CSP_206w_setup.exe for this profile.");
        QCOMPARE(problem([&] { profile->install(Silent, "/missing.exe"); }), "Cannot find /missing.exe.");
        askedForSpace = false;
        freeSpace = 4 * GiB - 1024 * 1024;
        const QString text = problem([&] { profile->install(Silent, sandbox->path("CSP_308w_setup.exe")); });
        if (!askedForSpace)
            QSKIP("This Qt asks the system for free space in another way.");
        QCOMPARE(text, "Free at least 4 GiB before installation.");
        QVERIFY(!QFileInfo::exists(profile->marker));
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void installDownloadsFromTheVendor_data()
    {
        QTest::addColumn<QString>("version");
        QTest::addColumn<QString>("name");
        QTest::newRow("2.0") << "2.0" << "CSP_206w_setup.exe";
        QTest::newRow("1.0") << "1.0" << "CSP_1132w_setup.exe";
        QTest::newRow("4.0") << "4.0" << "CSP_4010w_setup.exe";
    }
    void installDownloadsFromTheVendor()
    {
        // A proxy sees which host is wanted without any contact to it.
        QFETCH(QString, version);
        QFETCH(QString, name);
        Server proxy("HTTP/1.1 503 Offline\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", quint16(proxy.url({}).port())));
        sandbox->fakeWine();
        const Profile other(version);
        COMPARE_PART(problem([&] { other.install(Silent); }), "Cannot download " + name + ". ");
        QVERIFY(!proxy.requests().isEmpty());
        QVERIFY2(proxy.requests().first().startsWith("CONNECT vd.clipstudio.net:443 "), proxy.requests().first());
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList());
        QVERIFY(!QFileInfo::exists(other.marker));
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void installFromEarlierDownloads_data()
    {
        QTest::addColumn<bool>("packaged");
        QTest::newRow("downloaded Gecko") << false;
        QTest::newRow("Gecko from the distribution") << true;
    }
    void installFromEarlierDownloads()
    {
        QFETCH(bool, packaged);
        // With the checksums of the vendors nothing is loaded again. The proxy of the sandbox refuses everything.
        pretendedSha256 = {{"CSP_206w_setup.exe", "eda9635af9308ea38a2287d4936d360b0e2222aeaac41c1807c43c2b682a3c4c"},
                           {"wine-gecko-2.47.4-x86.msi", "26cecc47706b091908f7f814bddb074c61beb8063318e9efc5a7f789857793d6"},
                           {"wine-gecko-2.47.4-x86_64.msi", "e590b7d988a32d6aa4cf1d8aa3aa3d33766fdd4cf4c89c2dcc2095ecb28d066f"}};
        for (const QString &name : pretendedSha256.keys())
            sandbox->write("cache/csp-bridge/" + name);
        const QString cache = sandbox->path("cache/csp-bridge/");
        sandbox->fakeWine("wine-11.23", installer());
        sandbox->fake("wineboot");
        for (const char *arch : {"x86", "x86_64"})
            if (packaged)
                sandbox->write(QString("usr/share/wine/gecko/wine-gecko-2.47.4-%1/xul.dll").arg(arch));
        profile->install(Silent);
        QStringList expected{"wineboot|-i"};
        for (const auto &[arch, folder] : {std::pair{"x86", "syswow64"}, {"x86_64", "system32"}}) {
            if (!packaged)
                expected += "wine|msiexec|/i|" + cache + "wine-gecko-2.47.4-" + arch + ".msi|/qn";
            expected += QString("wine|C:\\windows\\%1\\regsvr32.exe|/s|mshtml.dll").arg(folder);
        }
        expected += "wine|" + cache + "CSP_206w_setup.exe|/L1033|/S|/v/qn REBOOT=ReallySuppress";
        QCOMPARE(sandbox->calls(), expected + CompatibilityCalls);
        QVERIFY(profile->ready());
    }

    void repair()
    {
        sandbox->fakeWine();
        QCOMPARE(problem([&] { profile->repair(Silent); }), "Finish installation before repairing it.");
        sandbox->installApps(*profile);
        preparePrefix(*profile);
        QString last;
        profile->repair([&](const QString &text) { last = text; });
        QCOMPARE(sandbox->calls(), HtmlCalls + CompatibilityCalls);
        QCOMPARE(last, "Clip Studio 2.0.6 is ready");
        QVERIFY(profile->ready());
        QCOMPARE(readFile(sandbox->path("config/csp-bridge/active")), "2.0");
    }

    // Downloads

    void download()
    {
        Server server("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello");
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        QStringList messages;
        const QString file = fetch(server.url("setup.exe"), hashOf("hello"), [&](const QString &text) { messages += text; });
        QCOMPARE(file, sandbox->path("cache/csp-bridge/setup.exe"));
        QCOMPARE(readFile(file), "hello");
        QCOMPARE(mode(sandbox->path("cache/csp-bridge")), 0700);
        QCOMPARE(messages, QStringList({"Downloading setup.exe", "Downloading setup.exe  ·  100%"}));
        QCOMPARE(server.requests().size(), 1);
        QVERIFY(server.requests().first().startsWith("GET /files/setup.exe HTTP/1.1\r\n"));
        QVERIFY(server.requests().first().toLower().contains("accept-encoding: identity\r\n"));
        // The second time the file is already there.
        messages.clear();
        QCOMPARE(fetch(server.url("setup.exe"), hashOf("hello"), [&](const QString &text) { messages += text; }), file);
        QCOMPARE(messages, QStringList());
        QCOMPARE(server.requests().size(), 1);
        // A damaged file or one without a known digest is loaded again.
        replaceFile(file, "jello");
        fetch(server.url("setup.exe"), hashOf("hello"), Silent);
        QCOMPARE(readFile(file), "hello");
        fetch(server.url("setup.exe"), {}, Silent);
        QCOMPARE(server.requests().size(), 3);
    }

    void downloadOfUnknownSize()
    {
        const QByteArray data(5 << 19, 'x'); // 2.5 MiB
        const Server server("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + data);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        QString last;
        QCOMPARE(readFile(fetch(server.url("big.msi"), hashOf(data), [&](const QString &text) { last = text; })), data);
        QCOMPARE(last, "Downloading big.msi  ·  2 MiB");
    }

    void failedDownload_data()
    {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<QString>("error");
        QTest::newRow("cut off") << QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 202\r\n\r\npartial")
                                 << "Download verification failed for old.exe.";
        QTest::newRow("other content") << QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhellO")
                                       << "Download verification failed for old.exe.";
        QTest::newRow("other content of unknown size") << QByteArray("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nhellO")
                                                       << "Download verification failed for old.exe.";
        QTest::newRow("empty") << QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") << "Download verification failed for old.exe.";
        QTest::newRow("redirect") << QByteArray("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:9/x\r\nContent-Length: 0\r\n\r\n")
                                  << "The vendor changed its download address. Check the official downloads page.";
        QTest::newRow("missing") << QByteArray("HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\ngone") << "Cannot download old.exe. ";
        QTest::newRow("no answer") << QByteArray() << "Cannot download old.exe. ";
    }
    void failedDownload()
    {
        QFETCH(QByteArray, answer);
        QFETCH(QString, error);
        const Server server(answer);
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        sandbox->write("cache/csp-bridge/old.exe", "old");
        COMPARE_PART(problem([&] { fetch(server.url("old.exe"), hashOf("hello"), Silent); }), error);
        QCOMPARE(readFile(sandbox->path("cache/csp-bridge/old.exe")), "old");
        QCOMPARE(entries(sandbox->path("cache/csp-bridge")), QStringList("old.exe"));
    }

    void downloadThatCannotBeSaved()
    {
        sandbox->write("cache/csp-bridge/folder.exe/file");
        COMPARE_PART(problem([] { fetch(QUrl("http://127.0.0.1/folder.exe"), {}, Silent); }),
                     "Cannot write " + sandbox->path("cache/csp-bridge/folder.exe"));
    }

    // Library

    void backupAndRestore()
    {
        sandbox->write(library("CELSYS/test.sut"), "first");
        sandbox->installApps(*profile);
        QFile::link(profile->paint, sandbox->path(library("CELSYS/link")));
        QStringList messages;
        const Report report = [&](const QString &text) { messages += text; };
        backupLibrary(*profile, report);
        QCOMPARE(messages, QStringList({"Copying brushes, materials and Paint settings", "Library backed up"}));
        const QStringList first = libraryBackups(*profile);
        QCOMPARE(first.size(), 1);
        QVERIFY(QRegularExpression("^\\d{4}(-\\d\\d){2}_\\d\\d-\\d\\d-\\d\\d-\\d{6}$").match(first[0]).hasMatch());
        QCOMPARE(entries(profile->backups), first);
        QCOMPARE(mode(profile->backups), 0700);
        QCOMPARE(entries(profile->backups + "/" + first[0] + "/CELSYS"), QStringList("test.sut"));

        sandbox->write(library("CELSYS/test.sut"), "second");
        sandbox->write(library("CELSYS/new.sut"));
        messages.clear();
        restoreLibrary(*profile, first[0], report);
        QCOMPARE(messages.last(), "Restored library. Previous data saved as a new backup.");
        QCOMPARE(readFile(sandbox->path(library("CELSYS/test.sut"))), "first");
        QCOMPARE(entries(sandbox->path(library("CELSYS"))), QStringList("test.sut"));
        QCOMPARE(entries(QFileInfo(userData(*profile)).path()), QStringList("CELSYSUserData")); // No work folder is left.
        const QStringList both = libraryBackups(*profile);
        QCOMPARE(both.size(), 2);
        QCOMPARE(both[1], first[0]); // The newest one comes first.
        QCOMPARE(readFile(profile->backups + "/" + both[0] + "/CELSYS/test.sut"), "second");
        QCOMPARE(readFile(profile->backups + "/" + both[1] + "/CELSYS/test.sut"), "first");
    }

    void restoreRefusesOtherNames_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *name : {"", ".", "..", "linked", "link", "empty", "missing", "../2.0/good", "good/../good"})
            QTest::newRow(name) << name;
        QTest::newRow("absolute") << "/good";
    }
    void restoreRefusesOtherNames()
    {
        QFETCH(QString, name);
        sandbox->write(library("CELSYS/test.sut"), "first");
        sandbox->write("data/csp-bridge/backups/2.0/good/CELSYS/test.sut", "good");
        makeFolder(profile->backups + "/empty");
        makeFolder(profile->backups + "/linked");
        QFile::link(sandbox->path(library("CELSYS")), profile->backups + "/linked/CELSYS");
        QFile::link("good", profile->backups + "/link");
        const QStringList before = entries(profile->backups);
        if (name.startsWith('/'))
            name = profile->backups + name;
        QCOMPARE(problem([&] { restoreLibrary(*profile, name, Silent); }), "Choose a valid backup for this release.");
        QCOMPARE(readFile(sandbox->path(library("CELSYS/test.sut"))), "first");
        QCOMPARE(entries(profile->backups), before);
        QCOMPARE(problem([&] { restoreLibrary(*profile, "good", Silent); }), "no error");
    }

    void backupKeepsTimesAndFolders()
    {
        namespace fs = std::filesystem;
        const fs::path root = sandbox->path(library("CELSYS")).toStdString();
        sandbox->write(library("CELSYS/a/b/deep.sut"), "deep", 0640);
        sandbox->write(library("CELSYS/a/.hidden"), "hidden");
        fs::create_directories(root / "empty");
        // Not a whole second, because Paint compares times of its database.
        const auto time = fs::file_time_type::clock::now() - std::chrono::hours(5000) + std::chrono::nanoseconds(123456789);
        for (const char *name : {"a/b/deep.sut", "a/.hidden", "a/b", "a", "empty"})
            fs::last_write_time(root / name, time);
        backupLibrary(*profile, Silent);
        const QString copy = profile->backups + "/" + libraryBackups(*profile).value(0) + "/CELSYS";
        QCOMPARE(readFile(copy + "/a/b/deep.sut"), "deep");
        QCOMPARE(readFile(copy + "/a/.hidden"), "hidden");
        QCOMPARE(mode(copy + "/a/b/deep.sut"), 0640);
        QCOMPARE(entries(copy), QStringList({"a", "empty"}));
        for (const char *name : {"a/b/deep.sut", "a/.hidden", "a/b", "a", "empty"})
            QVERIFY2(fs::last_write_time(fs::path(copy.toStdString()) / name) == time, name);
    }

    void linksStayOutOfBackups()
    {
        sandbox->write("outside/brush.sut", "outside");
        sandbox->write(library("CELSYS/test.sut"));
        QFile::link(sandbox->path("outside"), sandbox->path(library("CELSYS/folder")));
        QFile::link("/missing", sandbox->path(library("CELSYS/broken")));
        backupLibrary(*profile, Silent);
        const QString name = libraryBackups(*profile).value(0);
        QCOMPARE(entries(profile->backups + "/" + name + "/CELSYS"), QStringList("test.sut"));
        // The replaced library is deleted, but not the folder behind its link.
        restoreLibrary(*profile, name, Silent);
        QCOMPARE(readFile(sandbox->path("outside/brush.sut")), "outside");
    }

    void backupOfAReadOnlyFolder()
    {
        sandbox->write(library("CELSYS/locked/test.sut"), "first");
        QVERIFY(QFile::setPermissions(sandbox->path(library("CELSYS/locked")), QFile::ReadOwner | QFile::ExeOwner));
        backupLibrary(*profile, Silent);
        const QString name = libraryBackups(*profile).value(0);
        QCOMPARE(mode(profile->backups + "/" + name + "/CELSYS/locked"), 0500);
        restoreLibrary(*profile, name, Silent);
        QCOMPARE(mode(sandbox->path(library("CELSYS/locked"))), 0500);
        QCOMPARE(entries(QFileInfo(userData(*profile)).path()), QStringList("CELSYSUserData"));
        // Otherwise the temporary folder of this test could not be deleted.
        for (const QString &folder : libraryBackups(*profile))
            QFile::setPermissions(profile->backups + "/" + folder + "/CELSYS/locked", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QFile::setPermissions(sandbox->path(library("CELSYS/locked")), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }

    void backupKeepsWineAttributes()
    {
        sandbox->write(library("CELSYS/hidden.sut"));
        const auto file = [](const QString &path) { return QFile::encodeName(path); };
        if (setxattr(file(sandbox->path(library("CELSYS/hidden.sut"))).constData(), "user.DOSATTRIB", "0x2", 3, 0))
            QSKIP("The temporary folder has no extended attributes");
        backupLibrary(*profile, Silent);
        char value[8] = {};
        const QString copy = profile->backups + "/" + libraryBackups(*profile).value(0) + "/CELSYS/hidden.sut";
        QCOMPARE(getxattr(file(copy).constData(), "user.DOSATTRIB", value, sizeof(value)), 3);
        QCOMPARE(value, "0x2");
    }

    void restoreRemovesNamesThatAreNotUtf8()
    {
        sandbox->write(library("CELSYS/test.sut"));
        const QByteArray odd = QFile::encodeName(sandbox->path(library("CELSYS/"))) + "\xe9.dat";
        QVERIFY(close(open(odd.constData(), O_WRONLY | O_CREAT, 0644)) == 0);
        backupLibrary(*profile, Silent);
        restoreLibrary(*profile, libraryBackups(*profile).value(0), Silent);
        QVERIFY(access(odd.constData(), F_OK) == 0);
        QCOMPARE(entries(QFileInfo(userData(*profile)).path()), QStringList("CELSYSUserData"));
    }

    void severalWineUsers()
    {
        QCOMPARE(problem([&] { userData(*profile); }), "Open Paint once and close it to initialise your material library.");
        sandbox->write(library("CELSYS/test.sut", "noah"));
        QCOMPARE(userData(*profile), profile->drive + "/users/noah/AppData/Roaming/CELSYSUserData");
        // A link to somewhere else is not a library of this prefix.
        sandbox->write("elsewhere/CELSYS/test.sut");
        makeFolder(profile->drive + "/users/linked/AppData/Roaming");
        QFile::link(sandbox->path("elsewhere"), profile->drive + "/users/linked/AppData/Roaming/CELSYSUserData");
        QCOMPARE(userData(*profile), profile->drive + "/users/noah/AppData/Roaming/CELSYSUserData");
        sandbox->write(library("CELSYS/test.sut", "mia"));
        const QString expected = "Found libraries of several Wine users (mia, noah). Move all but one out of " + profile->drive + "/users.";
        QCOMPARE(problem([&] { userData(*profile); }), expected);
        QCOMPARE(problem([&] { backupLibrary(*profile, Silent); }), expected);
        QCOMPARE(libraryBackups(*profile), QStringList());
    }

    void restoreOverALinkedLibrary()
    {
        sandbox->write("data/csp-bridge/backups/2.0/good/CELSYS/test.sut", "good");
        const QString user = profile->drive + "/users/artist";
        sandbox->write("real/CELSYS/test.sut", "real");
        makeFolder(user + "/AppData/Roaming");
        QVERIFY(QDir().rename(sandbox->path("real"), user + "/real"));
        QVERIFY(QFile::link(user + "/real", user + "/AppData/Roaming/CELSYSUserData"));
        QCOMPARE(problem([&] { restoreLibrary(*profile, "good", Silent); }), "Cannot replace a linked library.");
        QCOMPARE(readFile(user + "/real/CELSYS/test.sut"), "real");
    }

    void failedRestoreKeepsTheLibrary_data()
    {
        QTest::addColumn<QString>("refused");
        QTest::newRow("the old library cannot move") << "old";
        QTest::newRow("the new library cannot move") << "CELSYSUserData";
    }
    void failedRestoreKeepsTheLibrary()
    {
        QFETCH(QString, refused);
        sandbox->write(library("CELSYS/test.sut"), "mine");
        sandbox->write("data/csp-bridge/backups/2.0/good/CELSYS/test.sut", "good");
        bool failed = false;
        refuseRename = [&](const QString &, const QString &to) {
            return !failed && (failed = to.endsWith('/' + refused)); // Once, so that the way back works.
        };
        COMPARE_PART(problem([&] { restoreLibrary(*profile, "good", Silent); }), "Copying failed. ");
        QVERIFY(failed);
        QCOMPARE(readFile(sandbox->path(library("CELSYS/test.sut"))), "mine");
        QCOMPARE(entries(QFileInfo(userData(*profile)).path()), QStringList("CELSYSUserData"));
        QCOMPARE(libraryBackups(*profile).size(), 2);
    }

    void failedBackupLeavesNothing()
    {
        sandbox->write(library("CELSYS/test.sut"));
        refuseRename = [](const QString &, const QString &) { return true; };
        COMPARE_PART(problem([&] { backupLibrary(*profile, Silent); }), "Copying failed. ");
        QCOMPARE(entries(profile->backups), QStringList());
    }
};

int main(int argc, char **argv)
{
    if (playPart(argc, argv))
        return 0;
    QCoreApplication application(argc, argv);
    CoreTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "core_test.moc"
