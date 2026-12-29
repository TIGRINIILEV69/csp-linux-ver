// The optional pen log: samples, counters, the log file and the observer process.
#include "diagnostics.h"
#include "pendriver.h"
#include "support.h"

#include <QRegularExpression>

#include <ctime>
#include <numeric>
#include <set>

using namespace bridge;
using namespace bridge::diagnostics;
using namespace test;

namespace {

using Edits = QMap<QByteArray, int>;

constexpr char Drawing[] = "12 1 1 0 10 3 800 720 63000 1";
constexpr char Runner[] = "data/csp-bridge/runners/wintab-11.23-r7-0123456789/lib/wine/x86_64-unix/winex11.so";

QByteArray bytes(const std::vector<quint32> &values)
{
    return QByteArray(reinterpret_cast<const char *>(values.data()), qsizetype(4 * values.size()));
}

} // namespace

class DiagnosticsTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;
    std::unique_ptr<Profile> profile;

    /// Messages of the log without their times.
    QStringList logged()
    {
        QFile file(logFile(*profile));
        QStringList result;
        if (file.open(QIODevice::ReadOnly))
            for (const QByteArray &line : file.readAll().split('\n'))
                if (!line.isEmpty())
                    result += QString::fromUtf8(line.mid(line.indexOf(' ') + 1));
        return result;
    }

    std::unique_ptr<Child> openPaint(const QMap<QString, QString> &variables = {})
    {
        return startAs(*sandbox, "CLIPStudioPaint.exe", profile->prefix, {}, variables);
    }
    /// With a loaded driver, so that the observer does not wait for one.
    std::unique_ptr<Child> openPaintWithDriver() { return openPaint({{"BRIDGE_TEST_MAP", sandbox->path(Runner)}}); }

    /// A compiler and a Wine whose probe runs some shell code. "await name" waits for a file in the home folder.
    void fakeProbe(const QString &probe, const QString &compiler = {})
    {
        sandbox->fake("wineg++", ": > monitor.exe.so\n" + compiler);
        sandbox->fakeWine("wine-11.23", "await() { while [ -d \"$HOME\" ] && [ ! -e \"$HOME/$1\" ]; do sleep 0.02; done; }\n"
                                        "case \"$1\" in *.exe.so) " + probe + ";; esac");
        sandbox->write(Runner, "driver");
        sandbox->write("state/csp-bridge/2.0/enabled");
        qputenv("DISPLAY", ":99");
    }

    static void observe(QProcess &observer, qint64 pid)
    {
        observer.start(CSP_BRIDGE, {"--version", "2.0", "_watch", QString::number(pid)});
        observer.waitForStarted();
    }
    /// Whether an observer ended on its own and without a complaint.
    static bool ended(QProcess &observer)
    {
        return (observer.state() == QProcess::NotRunning || observer.waitForFinished(20000))
               && observer.exitStatus() == QProcess::NormalExit && observer.exitCode() == 0 && observer.readAllStandardError().isEmpty();
    }

    QStringList compilations() { return sandbox->calls().filter("wineg++|"); }

private slots:
    void initTestCase() { qputenv("LC_ALL", "C.UTF-8"); }

    void init()
    {
        sandbox = std::make_unique<Sandbox>();
        profile = std::make_unique<Profile>("2.0");
    }

    void loggingIsPerProfileAndOptional()
    {
        QCOMPARE(folder(*profile), sandbox->path("state/csp-bridge/2.0"));
        QCOMPARE(logFile(*profile), sandbox->path("state/csp-bridge/2.0/paint.log"));
        QCOMPARE(counters(*profile), sandbox->path("state/csp-bridge/2.0/wintab"));
        QVERIFY(!enabled(*profile));
        setEnabled(*profile, false);
        QVERIFY(!QFileInfo::exists(folder(*profile)));
        setEnabled(*profile, true);
        QVERIFY(enabled(*profile));
        QVERIFY(!enabled(Profile("3.0")));
        QCOMPARE(mode(folder(*profile)), 0700);
        setEnabled(*profile, false);
        QVERIFY(!enabled(*profile));
    }

    // Samples

    void onlyNumbersFromTheProbe_data()
    {
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<QByteArray>("text");
        const QByteArray drawing = "reply_ms=12 enabled=1 focused=1 focus_changes=0 pen_id=10 subscriptions=3 motion=800 "
                                   "pressure_samples=720 peak=63000 redraw=1";
        QTest::newRow("sample") << QByteArray(Drawing) << drawing;
        QTest::newRow("line end") << QByteArray(Drawing) + "\r\n" << drawing;
        QTest::newRow("limits") << QByteArray("-2 -1 0 0 0 0 0 0 2147483648 -1")
                                << QByteArray("reply_ms=-2 enabled=-1 focused=0 focus_changes=0 pen_id=0 subscriptions=0 motion=0 "
                                              "pressure_samples=0 peak=2147483648 redraw=-1");
        QTest::newRow("Wine message") << QByteArray("diagnostic https://private.example/account") << QByteArray();
        QTest::newRow("ten words") << QByteArray("a b c d e f g h i j") << QByteArray();
        QTest::newRow("text at the end") << QByteArray(Drawing) + " extra" << QByteArray();
        QTest::newRow("one number too many") << QByteArray(Drawing) + " 1" << QByteArray();
        QTest::newRow("cut") << QByteArray("99 888") << QByteArray();
        QTest::newRow("too large") << QByteArray("12 1 1 0 10 3 800 720 999999999999999 1") << QByteArray();
        QTest::newRow("just too large") << QByteArray("12 1 1 0 10 3 800 720 2147483649 1") << QByteArray();
        QTest::newRow("too small") << QByteArray("-3 1 1 0 10 3 800 720 63000 1") << QByteArray();
        QTest::newRow("fraction") << QByteArray("12 1 1 0 10 3 800 720 0.5 1") << QByteArray();
        QTest::newRow("empty") << QByteArray() << QByteArray();
    }
    void onlyNumbersFromTheProbe()
    {
        QFETCH(QByteArray, line);
        QFETCH(QByteArray, text);
        const std::optional<Sample> sample = parseSample(line);
        QCOMPARE(sample.has_value(), !text.isEmpty());
        if (sample)
            QCOMPARE(sample->text(), text);
    }

    void sampleFields()
    {
        Sample sample;
        QCOMPARE(sample.text(), "");
        sample.set("b", 1);
        sample.set("a", -2);
        sample.set("b", 3);
        QCOMPARE(sample.text(), "b=3 a=-2");
        QCOMPARE(sample.value("b"), 3);
        QCOMPARE(sample.value("c"), 0);
        QCOMPARE(sample.value("c", 7), 7);
        QVERIFY(!sample.find("c"));
        QVERIFY(sample.find("a") == -2);
    }

    void summaries_data()
    {
        QTest::addColumn<Edits>("edits");
        QTest::addColumn<int>("revision");
        QTest::addColumn<QByteArray>("expected");
        const auto row = [](const char *name, const Edits &edits, int revision, const char *expected) {
            QTest::newRow(name) << edits << revision << QByteArray(expected);
        };
        row("drawing", {}, 0, "pen_activity");
        row("window timeout", {{"reply_ms", -2}, {"focused", 0}}, 0, "window_timeout");
        row("no window", {{"reply_ms", -1}, {"focused", 0}}, 0, "no_window");
        row("no stylus", {{"pen_id", -1}}, 0, "no_stylus");
        row("background", {{"focused", 0}, {"pen_id", -1}}, 0, "background");
        row("no subscription", {{"subscriptions", 0}}, 0, "pressure_without_subscription");
        row("no redraw", {{"redraw", 0}}, 0, "pressure_without_redraw");
        row("unknown redraw", {{"redraw", -1}}, 0, "pen_activity");
        row("hover", {{"pressure_samples", 0}, {"subscriptions", 0}, {"redraw", 0}, {"wine_pressure", 0}}, 0, "pen_activity");
        row("quiet", {{"pressure_samples", 0}, {"motion", 0}}, 0, "responsive");
        // From revision 3 the driver reads XInput2 events and needs no old subscription.
        row("XInput2", {{"subscriptions", 0}, {"wine_pressure", 720}}, 3, "pen_activity");
        row("XInput2 with an old driver", {{"subscriptions", 0}, {"wine_pressure", 720}}, 2, "pressure_without_subscription");
        row("lost in Wine", {{"subscriptions", 0}, {"wine_pressure", 0}}, 3, "pressure_missing_in_wine");
        row("lost in an old driver", {{"wine_pressure", 0}}, 2, "pressure_missing_in_wine");
        row("on another window", {{"subscriptions", 0}, {"wine_pressure", 0}, {"other_window_pressure", 720}}, 6, "other_window_input");
        row("partly on another window", {{"subscriptions", 0}, {"wine_pressure", 0}, {"other_window_pressure", 719}}, 6,
            "pressure_missing_in_wine");
    }
    void summaries()
    {
        QFETCH(Edits, edits);
        QFETCH(int, revision);
        Sample sample = parseSample(Drawing).value();
        for (const auto &[name, value] : edits.asKeyValueRange())
            sample.set(name, value);
        QTEST(summary(sample, revision), "expected");
    }

    // Driver

    void counterSizes()
    {
        const QString path = sandbox->path("counters");
        QVERIFY(!readCounters(path));
        for (size_t count = 0; count <= 15; ++count) {
            std::vector<quint32> values(count);
            std::iota(values.begin(), values.end(), 4294967290U);
            sandbox->write("counters", bytes(values));
            const bool known = std::set<size_t>{6, 8, 10, 11, 13, 16}.contains(count);
            const std::optional<std::vector<quint32>> found = readCounters(path);
            QVERIFY2(found.has_value() == known, qPrintable(QString::number(count)));
            QVERIFY(!known || *found == values);
        }
        for (const char *text : {"short", "0123456789012345678901234"}) {
            sandbox->write("counters", text);
            QVERIFY(!readCounters(path));
        }
    }

    void countersMatchTheDriver()
    {
        const std::pair<const char*, const char*> fields[] = {{"COUNT_MOTION", "wine_motion"},
                                                              {"COUNT_PRESSURE", "wine_pressure"},
                                                              {"COUNT_TIP_DOWN", "tip_down"},
                                                              {"COUNT_TIP_UP", "tip_up"},
                                                              {"COUNT_READ", "wintab_reads"},
                                                              {"COUNT_ATTACH", "wintab_attach"},
                                                              {"COUNT_POINTER_DOWN", "pointer_down"},
                                                              {"COUNT_POINTER_UP", "pointer_up"},
                                                              {"COUNT_RECOVERED_DOWN", "recovered_down"},
                                                              {"COUNT_RECOVERED_UP", "recovered_up"},
                                                              {"COUNT_OTHER_WINDOW", "other_window_pressure"},
                                                              {"COUNT_LOST_RELEASE", "lost_release"},
                                                              {"COUNT_MOUSE_RECOVERED", "mouse_recovered"},
                                                              {"COUNT_PEN_IN", "pen_in"},
                                                              {"COUNT_PEN_OUT", "pen_out"},
                                                              {"COUNT_MOUSE_PLACED", "mouse_placed"}};
        const QString shared = QString::fromUtf8(resource("driver/wintab_shared.h")).section("enum bridge_counter", 1).section('}', 0, 0);
        QStringList names, expected;
        for (const auto &match : QRegularExpression("COUNT_\\w+").globalMatch(shared))
            names += match.captured();
        for (const auto &field : fields)
            expected += field.first;
        QCOMPARE(names, expected);
        QCOMPARE(DriverFields.size(), std::size(fields));
        for (size_t i = 0; i < DriverFields.size(); ++i)
            QCOMPARE(DriverFields[i], fields[i].second);
        QVERIFY(resource("driver/probe.cpp").contains("printf(\"%d %d %d %d %d %d %d %d %d %d\\n\""));
    }

    void revisionOfALoadedDriver_data()
    {
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<int>("revision");
        const QByteArray start = "7f00 r-xp 00000000 00:1f 1 ", end = "/lib/wine/x86_64-unix/winex11.so";
        QTest::newRow("new") << start + "/home/a/.local/share/csp-bridge/runners/wintab-11.23-r12-0123456789" + end << 12;
        QTest::newRow("complete Wine") << start + "/home/a/.local/share/csp-bridge/runners/wine-11.23-r14" + end << 14;
        QTest::newRow("first") << start + "/home/a/.local/share/csp-bridge/runners/wintab-11.23-0123456789" + end << 1;
        QTest::newRow("system") << start + "/usr/lib/wine/x86_64-unix/winex11.so" << 0;
        QTest::newRow("misleading home") << start + "/home/wintab-11.23-r5-x/wine" + end << 0;
        QTest::newRow("empty") << QByteArray() << 0;
    }
    void revisionOfALoadedDriver()
    {
        QFETCH(QByteArray, line);
        QTEST(driverRevision(line), "revision");
    }

    void onlyPaintIsObserved_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("expected");
        QTest::newRow("Paint") << "CLIPStudioPaint.exe" << true;
        QTest::newRow("companion") << "CLIPStudio.exe" << false;
        QTest::newRow("starting") << "wine" << false;
    }
    void onlyPaintIsObserved()
    {
        QFETCH(QString, name);
        QFETCH(bool, expected);
        const auto child = startAs(*sandbox, name, profile->prefix, {profile->paint});
        QVERIFY(child->ready);
        QCOMPARE(isPaint(*profile, child->pid()), expected);
        QVERIFY(!isPaint(Profile("3.0"), child->pid()));
        const qint64 pid = child->pid();
        child->process.kill();
        child->process.waitForFinished();
        QVERIFY(!isPaint(*profile, pid));
    }

    // Log

    void rotation()
    {
        const QString path = logFile(*profile);
        sandbox->write("state/csp-bridge/2.0/paint.log", "old\n", 0644);
        umask(0); // The log is private in any case.
        {
            Log log(path, 256);
            QCOMPARE(mode(path), 0600);
            for (int i = 0; i < 50; ++i)
                log.write("responsive sample=" + QByteArray::number(i));
        }
        QCOMPARE(entries(folder(*profile)), QStringList({"paint.log", "paint.log.1", "paint.log.2"}));
        QStringList kept;
        for (const char *end : {".2", ".1", ""}) {
            const QFileInfo file(path + end);
            QVERIFY(file.size() > 256 - 60 && file.size() < 256);
            QCOMPARE(mode(file.filePath()), 0600);
            for (const QByteArray &line : readFile(file.filePath()).trimmed().split('\n'))
                kept += QString::fromUtf8(line).section('=', 1);
        }
        // Nothing is lost between the files.
        QCOMPARE(kept.last(), "49");
        QCOMPARE(kept.first().toInt(), 50 - kept.size());
        Log(path).write("next");
        COMPARE_PART(QString::fromUtf8(readFile(path)), "sample=49");
        QVERIFY(readFile(path).endsWith(" next\n"));
        COMPARE_PART(problem([&] { Log log(folder(*profile)); }), "Cannot write ");
    }

    void lineFormat_data()
    {
        QTest::addColumn<QByteArray>("zone");
        QTest::addColumn<QByteArray>("offset");
        QTest::newRow("Greenwich") << QByteArray("UTC0") << QByteArray("+0000");
        QTest::newRow("east") << QByteArray("AAA-1") << QByteArray("+0100");
        QTest::newRow("west") << QByteArray("AAA3:30") << QByteArray("-0330");
        QTest::newRow("far east") << QByteArray("AAA-12:45") << QByteArray("+1245");
    }
    void lineFormat()
    {
        // Older logs have this format, from strftime() with %Y-%m-%dT%H:%M:%S%z.
        QFETCH(QByteArray, zone);
        const auto now = [] {
            char text[64];
            const time_t time = std::time(nullptr);
            std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S%z", std::localtime(&time));
            return QByteArray(text);
        };
        const QByteArray previous = qgetenv("TZ");
        qputenv("TZ", zone);
        tzset();
        const QByteArray before = now();
        Log(logFile(*profile)).write("message");
        const QByteArray after = now();
        previous.isEmpty() ? qunsetenv("TZ") : qputenv("TZ", previous);
        tzset();
        const QByteArray line = readFile(logFile(*profile));
        QTEST(before.right(5), "offset");
        QVERIFY2(line == before + " message\n" || line == after + " message\n", line);
    }

    // Launch

    void paintHasNoPipeAndAssetsAreExcluded()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        for (const char *name : {"x86_64-unix/wine", "x86_64-unix/wine-preloader", "x86_64-unix/ntdll.so", "x86_64-unix/win32u.so",
                                 "x86_64-unix/winex11.so", "x86_64-windows/winex11.drv"})
            sandbox->write(QString("usr/lib/wine/") + name);
        const QString target = QDir(sandbox->home()).relativeFilePath(pendriver::destination());
        sandbox->write(target + "/lib/wine/x86_64-unix/winex11.so");
        sandbox->write(target + "/bin/wine", Sandbox::script({}), 0755);
        QVERIFY(!pendriver::runner().isEmpty());
        const auto run = [&](const char *action) {
            sandbox->forgetCalls();
            const qint64 pid = profile->start(action);
            return QTest::qWaitFor([&] { return sandbox->calls().size() == 1; }) ? pid : 0;
        };
        QVERIFY(run("paint"));
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_WINTAB_COUNTERS"), "unset");
        QVERIFY(!QFileInfo::exists(sandbox->path("watch")));

        sandbox->write("state/csp-bridge/2.0/enabled");
        const qint64 pid = run("paint");
        QVERIFY(pid);
        QCOMPARE(sandbox->lastProgram(), pendriver::runner());
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_WINTAB_COUNTERS"), counters(*profile));
        QCOMPARE(sandbox->variable("wine", "OUTPUT"), "/dev/null");
        QCOMPARE(sandbox->variable("wine", "ERRORS"), "/dev/null");
        const QByteArray expected = "--version 2.0 _watch " + QByteArray::number(pid) + '\n';
        QTRY_COMPARE(QFileInfo(sandbox->path("watch")).size(), expected.size());
        QCOMPARE(readFile(sandbox->path("watch")), expected);

        QVERIFY(run("studio"));
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_WINTAB_COUNTERS"), "unset");
        // System Wine has no counters, but its windows can be observed.
        qputenv("CSP_BRIDGE_SYSTEM_WINE", "1");
        QVERIFY(run("paint"));
        QCOMPARE(sandbox->variable("wine", "CSP_BRIDGE_WINTAB_COUNTERS"), "unset");
        QTRY_COMPARE(readFile(sandbox->path("watch")).count('\n'), 2);
    }

    void openWindowsGetAnObserver()
    {
        const auto paint = openPaint();
        const auto other = startAs(*sandbox, "CLIPStudioPaint.exe", Profile("3.0").prefix);
        const auto studio = startAs(*sandbox, "CLIPStudio.exe", profile->prefix);
        QVERIFY(paint->ready && other->ready && studio->ready);
        diagnostics::start(*profile, paint->pid()); // Off, so nothing happens.
        setEnabled(*profile, true);
        const QByteArray expected = "--version 2.0 _watch " + QByteArray::number(paint->pid()) + '\n';
        QTRY_VERIFY(QFileInfo(sandbox->path("watch")).size() >= expected.size());
        QTest::qWait(50);
        QCOMPARE(readFile(sandbox->path("watch")), expected);
    }

    // Observer

    void observerLifecycle()
    {
        // Two samples with news, and then one that repeats itself.
        fakeProbe("echo 'fixme: https://private.example/account'\n"
                  "echo '12 1 1 1 10 0 200 196 63000 1'; await second\n"
                  "echo '3 1 1 0 10 0 0 0 0 0'; await third\n"
                  "while :; do echo '4 1 1 0 10 0 0 0 0 0'; sleep 0.02; done");
        const auto paint = openPaintWithDriver();
        QVERIFY(paint->ready);
        const QString pid = QString::number(paint->pid()), counterFile = counters(*profile) + "-" + pid;
        const QString counterName = QDir(sandbox->home()).relativeFilePath(counterFile);
        sandbox->write(counterName, bytes({4294967290U, 196, 1, 1, 9, 1, 1, 1, 0, 0, 0, 0, 0}));
        QProcess observer;
        observe(observer, paint->pid());
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 2, 20000);
        sandbox->write(counterName, bytes({4, 200, 1, 2, 9, 1, 1, 1, 0, 0, 0, 1, 0})); // The first one has wrapped.
        sandbox->write("second");
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 3, 20000);
        sandbox->write("third");
        QTest::qWait(100);
        QCOMPARE(logged().size(), 3);
        paint->process.kill();
        paint->process.waitForFinished();
        QVERIFY(ended(observer));

        const QStringList lines = logged();
        QCOMPARE(lines[0], "start pid=" + pid + " release=2.0.6 driver_revision=7");
        const QRegularExpression resources(" VmRSS=[1-9]\\d* Threads=1$");
        for (int i = 1; i <= 2; ++i)
            QVERIFY2(lines[i].contains(resources), qPrintable(lines[i]));
        QCOMPARE(QString(lines[1]).remove(resources),
                 "pen_activity reply_ms=12 enabled=1 focused=1 focus_changes=1 pen_id=10 subscriptions=0 motion=200 "
                 "pressure_samples=196 peak=63000 redraw=1 "
                 "wine_motion=4294967290 wine_pressure=196 tip_down=1 tip_up=1 wintab_reads=9 wintab_attach=1 pointer_down=1 pointer_up=1 "
                 "recovered_down=0 recovered_up=0 other_window_pressure=0 lost_release=0 mouse_recovered=0");
        QCOMPARE(QString(lines[2]).remove(resources),
                 "responsive reply_ms=3 enabled=1 focused=1 focus_changes=0 pen_id=10 subscriptions=0 motion=0 "
                 "pressure_samples=0 peak=0 redraw=0 "
                 "wine_motion=10 wine_pressure=4 tip_down=0 tip_up=1 wintab_reads=0 wintab_attach=0 pointer_down=0 pointer_up=0 "
                 "recovered_down=0 recovered_up=0 other_window_pressure=0 lost_release=1 mouse_recovered=0");
        QCOMPARE(lines.last(), "stop pid=" + pid);
        QVERIFY(!QFileInfo::exists(counterFile));
        QCOMPARE(mode(logFile(*profile)), 0600);

        const QString probe = entries(paths().cache).value(0);
        QVERIFY(QRegularExpression("^monitor-[0-9a-f]{16}\\.exe\\.so$").match(probe).hasMatch());
        QCOMPARE(entries(paths().cache).size(), 1);
        QCOMPARE(sandbox->calls(), QStringList({"wine|--version", "wineg++|-m64|-O2|-w|probe.cpp|-o|monitor.exe|-lXdamage|-lXi|-lX11|-luser32",
                                                "wine|" + paths().cache + "/" + probe + "|" + pid}));
        QCOMPARE(sandbox->variable("wine", "WINEPREFIX"), profile->prefix);
    }

    void probeIsCompiledOncePerWine()
    {
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'");
        const auto paint = openPaintWithDriver();
        for (int run = 1; run <= 2; ++run) {
            QProcess observer;
            observe(observer, paint->pid());
            QVERIFY(ended(observer));
            QCOMPARE(logged().size(), 4 * run);
            QCOMPARE(logged().value(4 * run - 2), "monitor_exited");
            QCOMPARE(compilations().size(), 1);
        }
        sandbox->fakeWine("wine-12.0");
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QCOMPARE(compilations().size(), 2);
        QCOMPARE(entries(paths().cache).size(), 2);
    }

    void repeatedSamplesAreNotLogged()
    {
        // Only the first one, a slow answer and changed facts about the window and the pen are worth a line.
        fakeProbe("for line in '5 1 1 0 10 3' '6 1 1 0 10 3' '101 1 1 0 10 3' '100 1 1 0 10 3' "
                  "'5 0 1 0 10 3' '5 0 1 0 11 3' '5 0 1 0 11 4' '5 0 1 0 11 4'; do\n"
                  "echo \"$line 0 0 0 0\"; done");
        const auto paint = openPaintWithDriver();
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QStringList seen;
        for (const QString &line : logged().filter("responsive "))
            seen += line.section(' ', 1, 6).remove(QRegularExpression("[a-z_]+="));
        QCOMPARE(seen, QStringList({"5 1 1 0 10 3", "101 1 1 0 10 3", "5 0 1 0 10 3", "5 0 1 0 11 3", "5 0 1 0 11 4"}));
    }

    void missingProbe_data()
    {
        QTest::addColumn<QString>("missing");
        QTest::addColumn<QString>("reason");
        QTest::newRow("no compiler") << "compiler" << "no_tools";
        QTest::newRow("compiler fails") << "headers" << "compiler_failed";
        QTest::newRow("no X11") << "display" << "no_display";
    }
    void missingProbe()
    {
        QFETCH(QString, missing);
        QFETCH(QString, reason);
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'", missing == "headers" ? "exit 1" : "");
        if (missing == "compiler")
            QFile::remove(sandbox->path("usr/bin/wineg++"));
        if (missing == "display")
            qunsetenv("DISPLAY");
        const auto paint = openPaintWithDriver();
        const QString pid = QString::number(paint->pid());
        sandbox->write("state/csp-bridge/2.0/wintab-" + pid);
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QCOMPARE(logged(),
                 QStringList({"start pid=" + pid + " release=2.0.6 driver_revision=7", "monitor_unavailable reason=" + reason, "stop pid=" + pid}));
        QVERIFY(!QFileInfo::exists(counters(*profile) + "-" + pid));
        QCOMPARE(entries(paths().cache), QStringList());
    }

    void observerOfAClosedWindow()
    {
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'");
        QProcess gone;
        observe(gone, 999999999);
        QVERIFY(ended(gone));
        QFile::remove(folder(*profile) + "/enabled");
        const auto paint = openPaintWithDriver();
        QProcess off;
        observe(off, paint->pid());
        QVERIFY(ended(off));
        QVERIFY(!QFileInfo::exists(logFile(*profile)));
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void observerWaitsForTheName()
    {
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'");
        const auto paint = startAs(*sandbox, "wine", profile->prefix, {profile->paint},
                                   {{"BRIDGE_TEST_LATE_NAME", "CLIPStudioPaint"}, {"BRIDGE_TEST_MAP", sandbox->path(Runner)}});
        QVERIFY(paint->ready);
        QVERIFY(!isPaint(*profile, paint->pid()));
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QCOMPARE(logged().size(), 4);
    }

    void observerOfAWaylandWindow()
    {
        // The Wayland driver has no counters. The X11 driver will never come, so there is no reason to wait for it.
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'");
        sandbox->write("usr/lib/wine/x86_64-unix/winewayland.so", "driver");
        const auto paint = openPaint({{"BRIDGE_TEST_MAP", sandbox->path("usr/lib/wine/x86_64-unix/winewayland.so")}});
        QElapsedTimer timer;
        timer.start();
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QVERIFY(timer.elapsed() < 4000);
        COMPARE_PART(logged().value(0), " driver_revision=0");
        QCOMPARE(logged().size(), 4);
    }

    void oneObserverAtATime()
    {
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'");
        const auto paint = openPaintWithDriver();
        auto previous = std::make_unique<Child>("lock", QStringList{folder(*profile) + "/monitor.lock", "exclusive"});
        QVERIFY(paint->ready && previous->ready);
        QProcess second;
        observe(second, paint->pid());
        QVERIFY(!second.waitForFinished(300));
        QVERIFY(!QFileInfo::exists(logFile(*profile)));
        previous.reset(); // The earlier one saw its window close.
        QVERIFY(ended(second));
        QCOMPARE(logged().size(), 4);
    }

    void secondObserverOfAWindow()
    {
        // Turning diagnostics off and on starts another one for the same window.
        fakeProbe("while :; do echo '12 1 1 0 10 3 0 0 0 0'; sleep 0.02; done");
        const auto paint = openPaintWithDriver();
        QProcess first, second;
        observe(first, paint->pid());
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 2, 20000);
        observe(second, paint->pid());
        QVERIFY(!second.waitForFinished(300));
        setEnabled(*profile, false);
        QVERIFY(ended(first));
        QVERIFY(ended(second));
        QCOMPARE(logged().filter("start pid=").size(), 1);
    }

    void turningOffStopsTheObserver()
    {
        fakeProbe("echo $$ > \"$HOME/probe\"; while :; do echo '12 1 1 0 10 3 0 0 0 0'; sleep 0.02; done");
        const auto paint = openPaintWithDriver();
        QProcess observer;
        observe(observer, paint->pid());
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 2, 20000);
        setEnabled(*profile, false);
        QVERIFY(ended(observer));
        QCOMPARE(logged().last(), "stop pid=" + QString::number(paint->pid()));
        QVERIFY(!QFileInfo::exists("/proc/" + readFile(sandbox->path("probe")).trimmed()));
    }

    void sampleInTwoParts()
    {
        fakeProbe("printf '12 1 1 0 10 '; sleep 0.2; echo '3 0 0 0 0'");
        const auto paint = openPaintWithDriver();
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QCOMPARE(logged().filter("responsive ").size(), 1);
    }

    void turningOffWhileTheProbeCompiles()
    {
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'", "rm \"$XDG_STATE_HOME/csp-bridge/2.0/enabled\"");
        const auto paint = openPaintWithDriver();
        const QString pid = QString::number(paint->pid());
        sandbox->write("state/csp-bridge/2.0/wintab-" + pid);
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QCOMPARE(sandbox->calls().filter(".exe.so"), QStringList());
        QCOMPARE(logged().last(), "stop pid=" + pid);
        QVERIFY(!QFileInfo::exists(counters(*profile) + "-" + pid));
    }

    void twoReleasesCompileAtOnce()
    {
        // Observers of different releases share the probe but not a lock.
        fakeProbe("echo '12 1 1 0 10 3 0 0 0 0'", ": > \"$HOME/cache/csp-bridge/$(cat \"$HOME/name\")\"");
        const QByteArray tag
            = QCryptographicHash::hash(resource("driver/probe.cpp") + "wine-11.23", QCryptographicHash::Sha256).toHex().left(16);
        sandbox->write("name", "monitor-" + tag + ".exe.so");
        const auto paint = openPaintWithDriver();
        QProcess observer;
        observe(observer, paint->pid());
        QVERIFY(ended(observer));
        QVERIFY(!logged().contains("monitor_unavailable"));
        QCOMPARE(entries(paths().cache), QStringList("monitor-" + tag + ".exe.so"));
    }
};

int main(int argc, char **argv)
{
    if (playPart(argc, argv))
        return 0;
    QCoreApplication application(argc, argv);
    DiagnosticsTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "diagnostics_test.moc"
