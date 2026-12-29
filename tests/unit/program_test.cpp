// The command line of the built program: exit codes, messages and what each action does.
#include "support.h"

using namespace bridge;
using namespace test;

namespace {

struct Result {
    int code;
    QString output, errors;
};

} // namespace

class ProgramTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;

    Result run(const QStringList &arguments, const QString &program = CSP_BRIDGE)
    {
        QProcess process;
        process.start(program, arguments);
        if (!process.waitForStarted())
            return {-1, {}, process.errorString()};
        if (!process.waitForFinished(20000))
            return {-2, {}, "It still runs."};
        return {process.exitCode(), QString::fromUtf8(process.readAllStandardOutput()), QString::fromUtf8(process.readAllStandardError())};
    }

    /// Starts the program without a screen and waits until it shows a window of this class.
    /// Qt reports windows in its log. Returns all errors so far.
    QString waitForWindow(QProcess &process, const QStringList &arguments, const QByteArray &name, const QString &program = CSP_BRIDGE)
    {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM", "offscreen");
        environment.insert("QT_FORCE_STDERR_LOGGING", "1");
        environment.insert("QT_LOGGING_RULES", "qt.widgets.showhide.debug=true");
        process.setProcessEnvironment(environment);
        process.start(program, arguments);
        process.setReadChannel(QProcess::StandardError);
        QByteArray errors;
        while (!errors.contains("Showing children of " + name + '(')) {
            if (!process.waitForReadyRead(20000))
                return "No " + name + " appeared.\n" + QString::fromUtf8(errors);
            errors += process.readAllStandardError();
        }
        return QString::fromUtf8(errors);
    }

    static void stop(QProcess &process)
    {
        process.kill();
        process.waitForFinished();
    }

    void installEverything(const QString &version = "2.0")
    {
        sandbox->installApps(Profile(version));
        sandbox->fakeWine();
        sandbox->installPens();
    }

private slots:
    void initTestCase()
    {
        qputenv("LC_ALL", "C.UTF-8"); // Qt warns about any other encoding.
        qunsetenv("QT_QPA_PLATFORM"); // The program takes it for a screen.
    }

    void init()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 6, 0)
        for (const char *name : {"assetLinkAsksFirst", "repeatedLaunchesReuseOneWindow", "errorsOfMenuEntriesHaveAWindow", "launcherWindow"})
            if (!std::strcmp(QTest::currentTestFunction(), name))
                QSKIP("This version of Qt does not report its windows.");
#endif
        sandbox = std::make_unique<Sandbox>();
    }

    void help()
    {
        for (const char *option : {"-h", "--help"}) {
            const Result result = run({option});
            QCOMPARE(result.code, 0);
            QCOMPARE(result.errors, "");
            QVERIFY(result.output.startsWith("CSP Bridge " BRIDGE_VERSION " • Clip Studio Paint for Linux\n"));
            for (const char* action : {"home", "assets", "paint", "studio", "asset", "install", "repair", "backup", "register",
                                       "shortcuts", "pen-fix", "diagnostics", "status"})
                QVERIFY2(result.output.contains(QString("\n  ") + action + ' '), action);
            QVERIFY(!result.output.contains("_watch"));
        }
    }

    void wrongUsage_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QString>("error");
        QTest::newRow("action") << QStringList("launch") << "Unknown arguments: launch";
        QTest::newRow("too many") << QStringList({"paint", "a.clip", "b.clip"}) << "Unknown arguments: paint a.clip b.clip";
        QTest::newRow("private link") << QStringList({"asset", QString(Link) + LoginSharing, "extra"})
                                      << "Invalid arguments for a Clip Studio link.";
        QTest::newRow("option") << QStringList({"--fast", "paint"}) << "Unknown option 'fast'.";
        QTest::newRow("no release") << QStringList({"status", "--version"}) << "Missing value after '--version'.";
        QTest::newRow("release") << QStringList({"--version", "2.5", "status"}) << "Unknown release 2.5.";
        QTest::newRow("empty release") << QStringList({"--version=", "status"}) << "Unknown release .";
        QTest::newRow("path as release") << QStringList({"--version", "../../x", "status"}) << "Unknown release ../../x.";
        QTest::newRow("diagnostics") << QStringList({"diagnostics", "maybe"}) << "Use diagnostics on or diagnostics off.";
        QTest::newRow("pen fix") << QStringList({"pen-fix", "maybe"}) << "Use pen-fix or pen-fix complete.";
    }
    void wrongUsage()
    {
        QFETCH(QStringList, arguments);
        QFETCH(QString, error);
        const Result result = run(arguments);
        QCOMPARE(result.errors, "csp-bridge: " + error + "\nTry csp-bridge --help.\n");
        QCOMPARE(result.output, "");
        QCOMPARE(result.code, 2);
    }

    void errors_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QString>("error");
        const QString badLink = "Only official Clip Studio Assets material download links are supported.";
        const QString noScreen = "The window needs a graphical session. See csp-bridge --help for terminal commands.";
        QTest::newRow("paint") << QStringList("paint") << "Install Clip Studio 2.0.6 first.";
        QTest::newRow("studio") << QStringList({"studio", "--version", "3.0"}) << "Install Clip Studio 3.0.8 first.";
        QTest::newRow("bad link") << QStringList({"asset", "https://example.com"}) << badLink;
        QTest::newRow("no link") << QStringList("asset") << badLink;
        QTest::newRow("asset without a screen") << QStringList({"asset", Link}) << noScreen;
        QTest::newRow("home without a screen") << QStringList() << noScreen;
        QTest::newRow("assets without a screen") << QStringList("assets") << noScreen;
        QTest::newRow("repair") << QStringList("repair") << "Finish installation before repairing it.";
        QTest::newRow("backup") << QStringList("backup") << "Open Paint once and close it to initialise your material library.";
        QTest::newRow("installer") << QStringList({"install", "/missing.exe"}) << "Cannot find /missing.exe."; // wine-10.0 can do without pens.
        QTest::newRow("register") << QStringList("register") << "Bridge needs xdg-utils for browser links and drawing files. Install xdg-utils using your distribution’s package manager.";
        QTest::newRow("shortcuts") << QStringList("shortcuts") << "Bridge needs xdg-utils for browser links and drawing files. Install xdg-utils using your distribution’s package manager.";
        QTest::newRow("pen-fix") << QStringList("pen-fix") << "Missing build tools: gcc, g++, make, bison, flex, pkg-config, tar, xz, strip, MinGW-w64. "
                                                                 "Install a C++ compiler, MinGW-w64 for 32 and 64 bits and the development files Wine "
                                                                 "needs. The installation guide has a list.";
    }
    void errors()
    {
        QFETCH(QStringList, arguments);
        QFETCH(QString, error);
        sandbox->fakeWine("wine-10.0");
        const Result result = run(arguments);
        QCOMPARE(result.errors, "CSP Bridge: " + error + '\n');
        QCOMPARE(result.output, "");
        QCOMPARE(result.code, 1);
    }

    void status()
    {
        const Result result = run({"status"});
        QCOMPARE(result.output, "Release 2.0.6 Installed no\nWine prefix " + Profile("2.0").prefix
                                    + "\nAssets handler unknown\nPaint runner system Wine\n"); // There is no xdg-mime.
        QCOMPARE(result.errors, "");
        QCOMPARE(result.code, 0);
    }

    void statusOfAnotherRelease()
    {
        installEverything("3.0");
        sandbox->fake("xdg-mime", "echo browser.desktop");
        const QString expected = "Release 3.0.8 Installed yes\nWine prefix " + Profile("3.0").prefix
                                 + "\nAssets handler browser.desktop\nPaint runner " + pendriver::runner() + '\n';
        QCOMPARE(run({"status"}).output, expected); // The only installed one.
        QCOMPARE(run({"--version", "3.0", "status"}).output, expected);
        QCOMPARE(run({"status", "--version=1.0"}).output.section('\n', 0, 0), "Release 1.13.2 Installed no");
    }

    void diagnosticsSwitch()
    {
        const QString log = "Local log " + sandbox->path("state/csp-bridge/2.0/paint.log") + '\n';
        for (const auto &[argument, state] : {std::pair{"", "off"}, {"on", "on"}, {"", "on"}, {"off", "off"}, {"off", "off"}}) {
            const Result result = run(QStringList("diagnostics") + (*argument ? QStringList(argument) : QStringList()));
            QCOMPARE(result.output, QString("Diagnostics ") + state + '\n' + log);
            QCOMPARE(result.code, 0);
            QCOMPARE(QFileInfo::exists(sandbox->path("state/csp-bridge/2.0/enabled")), QString(state) == "on");
        }
    }

    void paint()
    {
        installEverything();
        sandbox->write("my cat.clip");
        const Result result = run({"--dialog", "paint", sandbox->path("my cat.clip")}); // As in the menu entry.
        QCOMPARE(result.code, 0);
        QCOMPARE(result.output + result.errors, "");
        const QString drawing = QFileInfo(sandbox->path("my cat.clip")).canonicalFilePath();
        QTRY_COMPARE(sandbox->calls(), QStringList({"winepath|-w|" + drawing, "wine|" + Profile("2.0").paint + "|Z:" + drawing}));
    }

    void paintWithoutPens()
    {
        installEverything();
        QVERIFY(QDir(sandbox->path("data/csp-bridge/runners")).removeRecursively());
        const Result result = run({"paint"});
        QCOMPARE(result.code, 1);
        COMPARE_PART(result.errors, "CSP Bridge: Missing build tools: ");
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        const auto reset = qScopeGuard([] { qunsetenv("CSP_BRIDGE_SYSTEM_WINE"); });
        QCOMPARE(run({"paint"}).code, 0);
        QTRY_VERIFY(sandbox->calls().contains("wine|" + Profile("2.0").paint));
    }

    void studioOfAnotherRelease()
    {
        installEverything("4.0");
        QCOMPARE(run({"--version", "4.0", "studio"}).code, 0);
        QTRY_COMPARE(sandbox->calls(), QStringList("wine|" + Profile("4.0").studio));
        QCOMPARE(sandbox->variable("wine", "WINEPREFIX"), Profile("4.0").prefix);
    }

    void backup()
    {
        sandbox->write(".local/share/csp-2.0/prefix/drive_c/users/mia/AppData/Roaming/CELSYSUserData/CELSYS/test.sut");
        const Result result = run({"backup"});
        QCOMPARE(result.output, "Copying brushes, materials and Paint settings\nLibrary backed up\n");
        QCOMPARE(result.code, 0);
        QCOMPARE(entries(sandbox->path("data/csp-bridge/backups/2.0")).size(), 1);
    }

    void installAndRepair()
    {
        installEverything();
        for (const char *name : {"system.reg", "drive_c/wine-gecko-2.47.4-x86/xul.dll", "drive_c/wine-gecko-2.47.4-x86_64/xul.dll"})
            sandbox->write(QString(".local/share/csp-2.0/prefix/") + name);
        sandbox->write(".local/share/csp-2.0/prefix/.bridge-installing", "installed");
        const QString finish
            = "Registering HTML support (x86)\nRegistering HTML support (x86_64)\nApplying application compatibility settings\n"
              "Clip Studio 2.0.6 is ready\n";
        const Result installed = run({"install"});
        QCOMPARE(installed.output, "Pen support is ready\n" + finish);
        QCOMPARE(installed.code, 0);
        QCOMPARE(run({"install"}).errors, "CSP Bridge: Already installed. Use Repair instead.\n");
        QCOMPARE(run({"repair"}).output, finish);
    }

    void registration()
    {
        // In a folder of its own, to have it with and without the store module.
        const QString program = sandbox->path("build/csp-bridge"), installed = sandbox->path("data/csp-bridge/csp-bridge");
        QDir().mkpath(sandbox->path("build"));
        QVERIFY(QFile::copy(CSP_BRIDGE, program));
        sandbox->write("build/csp-bridge-web.so", "store");
        sandbox->fake("xdg-mime",
                      "case $1 in query) cat \"$HOME/${3##*/}\" 2> /dev/null;; default) echo \"$2\" > \"$HOME/${3##*/}\";; esac; exit 0");
        sandbox->write("clipstudio", "custom.desktop\n");
        const Result kept = run({"register"}, program);
        QCOMPARE(kept.errors, "");
        QCOMPARE(kept.output, "Kept your existing browser handler. Change it in the Assets tab if needed.\n");
        QCOMPARE(run({"register", "--replace-handler"}, program).output, "Browser downloads enabled\n");
        QCOMPARE(readFile(sandbox->path("clipstudio")), "csp-bridge-assets.desktop\n");
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList({"csp-bridge", "csp-bridge-web.so"}));
        QCOMPARE(sha256(installed), sha256(program));
        QCOMPARE(readFile(sandbox->path("data/csp-bridge/csp-bridge-web.so")), "store");

        QCOMPARE(run({"status"}, installed).code, 0);
        // The installed program can register again. It must not remove its own module then.
        QVERIFY(QFile::setPermissions(installed, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QCOMPARE(run({"register"}, installed).output, "Browser downloads enabled\n");
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList({"csp-bridge", "csp-bridge-web.so"}));

        QVERIFY(QFile::remove(sandbox->path("build/csp-bridge-web.so")));
        QCOMPARE(run({"register"}, program).code, 0);
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList("csp-bridge"));
    }

    // With windows

    void assetLinkAsksFirst()
    {
        installEverything();
        QProcess process;
        const QString errors = waitForWindow(process, {"--dialog", "asset", QString(Link) + LoginSharing}, "QMessageBox");
        COMPARE_PART(errors, "Showing children of QMessageBox(");
        QVERIFY(!process.waitForFinished(200));
        QVERIFY(!processFile(process.processId(), "cmdline").contains("login_sharing_code"));
        QCOMPARE(sandbox->calls(), QStringList());
        // A question is no reason to load a whole browser.
        QVERIFY(!processFile(process.processId(), "maps").contains("csp-bridge-web"));
        qputenv("QT_QPA_PLATFORM", "offscreen");
        const auto reset = qScopeGuard([] { qunsetenv("QT_QPA_PLATFORM"); });
        QCOMPARE(run({"asset", Link}).code, 0); // No second confirmation.
        QVERIFY(!process.waitForFinished(100));
        stop(process);
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void repeatedLaunchesReuseOneWindow()
    {
        const QString program = sandbox->path("csp-bridge");
        QVERIFY(QFile::copy(CSP_BRIDGE, program));
        QProcess first;
        COMPARE_PART(waitForWindow(first, {}, "bridge::Window", program), "Showing children of bridge::Window(");
        qputenv("QT_QPA_PLATFORM", "offscreen");
        const auto reset = qScopeGuard([] { qunsetenv("QT_QPA_PLATFORM"); });
        for (int i = 0; i < 7; ++i) {
            const Result next = run({i % 2 ? "assets" : "home"}, program);
            QCOMPARE(next.code, 0);
        }
        QVERIFY(!first.waitForFinished(100));
        stop(first);
        // Killing it leaves a stale socket. A new launcher must recover.
        QProcess restarted;
        COMPARE_PART(waitForWindow(restarted, {}, "bridge::Window", program), "Showing children of bridge::Window(");
        stop(restarted);
    }

    void errorsOfMenuEntriesHaveAWindow()
    {
        QProcess process;
        const QString errors = waitForWindow(process, {"--dialog", "paint"}, "QMessageBox");
        COMPARE_PART(errors, "CSP Bridge: Install Clip Studio 2.0.6 first.\n"); // The terminal gets it as well.
        COMPARE_PART(errors, "Showing children of QMessageBox(");
        stop(process);
    }

    void launcherWindow_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QByteArray>("module");
        QTest::newRow("no store module") << QStringList() << QByteArray();
        QTest::newRow("damaged store module") << QStringList("assets") << QByteArray("no library");
    }
    void launcherWindow()
    {
        // In a folder of its own, because the real module would load a real page.
        QFETCH(QStringList, arguments);
        QFETCH(QByteArray, module);
        const QString program = sandbox->path("csp-bridge");
        QVERIFY(QFile::copy(CSP_BRIDGE, program));
        if (!module.isEmpty())
            sandbox->write("csp-bridge-web.so", module);
        QProcess process;
        COMPARE_PART(waitForWindow(process, arguments, "bridge::Window", program), "Showing children of bridge::Window(");
        QVERIFY(!process.waitForFinished(100));
        stop(process);
    }
};

QTEST_GUILESS_MAIN(ProgramTest)

#include "program_test.moc"
