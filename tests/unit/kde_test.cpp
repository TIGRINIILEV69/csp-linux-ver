// Displays and pens of KDE Plasma, with a pretended KWin on a private D-Bus. Run it with "dbus-run-session --".
#include "kde.h"
#include "tablet.h"
#include "widgets.h"

#include <QDBusConnection>
#include <QScreen>

using namespace bridge;
using namespace test;

namespace {

constexpr char Devices[] = "/org/kde/KWin/InputDevice/";

const QByteArray Outputs = R"({"outputs": [
    {"id": 1, "name": "HDMI-A-1", "enabled": true, "scale": 1, "replicationSource": 0},
    {"id": 2, "name": "DP-2", "enabled": true, "scale": 1.35, "replicationSource": 0}]})";

} // namespace

/// Looks like the object of the same name in KWin.
class InputDevice : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KWin.InputDevice")
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(bool tabletTool MEMBER tabletTool CONSTANT)
    Q_PROPERTY(QString outputName READ outputName WRITE setOutputName)

public:
    InputDevice(const QString &name, bool tabletTool, const QString &output = {}) : name(name), tabletTool(tabletTool), output(output) {}
    QString outputName() const { return output; }
    void setOutputName(const QString &value)
    {
        if (name != "Stubborn Pen")
            output = value;
    }

private:
    QString name;
    bool tabletTool;
    QString output;
};

namespace {

/// The other process. It has a mouse, three pens and a tablet without a name.
int playKWin(int argc, char **argv)
{
    alarm(60);
    QCoreApplication application(argc, argv);
    InputDevice mouse("Mouse", false), pen("Kamvas Pen", true, "HDMI-A-1"), odd("Mia's \"Pen\" <2> & é", true), nameless("", true),
        stubborn("Stubborn Pen", true);
    QDBusConnection bus = QDBusConnection::sessionBus();
    for (const auto &[id, device] :
         {std::pair{"event3", &mouse}, {"event5", &pen}, {"event12", &odd}, {"event13", &nameless}, {"event14", &stubborn}})
        if (!bus.registerObject(QString(Devices) + id, device, QDBusConnection::ExportAllProperties))
            return 1;
    if (!bus.registerService("org.kde.KWin"))
        return 1;
    std::puts("ready");
    std::fflush(stdout);
    return QCoreApplication::exec();
}

} // namespace

class KdeTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;
    std::unique_ptr<Child> kwin;
    const kde::Pen kamvas{"Kamvas Pen", QString(Devices) + "event5", "HDMI-A-1"};
    const kde::Pen odd{"Mia's \"Pen\" <2> & é", QString(Devices) + "event12", ""};
    const kde::Pen stubborn{"Stubborn Pen", QString(Devices) + "event14", ""};

    void startKWin()
    {
        kwin = std::make_unique<Child>("kwin");
        QVERIFY(kwin->ready);
    }

    static bool contains(const QList<kde::Pen> &pens, const QString &name, const QString &output)
    {
        return std::ranges::any_of(pens, [&](const kde::Pen &pen) { return pen.name == name && pen.output == output; });
    }

private slots:
    void initTestCase()
    {
        // Never on the user's bus, where a real KWin could change a real pen. Linux cuts names after 15 characters.
        if (processFile(getppid(), "comm") != "dbus-run-sessio\n")
            QSKIP("Run this with \"dbus-run-session --\".");
        QVERIFY(QDBusConnection::sessionBus().isConnected());
    }

    void init()
    {
        kwin.reset();
        sandbox = std::make_unique<Sandbox>();
        qputenv("WAYLAND_DISPLAY", "wayland-test");
    }

    void cleanupTestCase() { kwin.reset(); }

    void pens()
    {
        startKWin();
        QList<kde::Pen> found = kde::pens();
        std::ranges::sort(found, {}, &kde::Pen::name);
        QCOMPARE(found, (QList<kde::Pen>{kamvas, odd, stubborn}));
        qunsetenv("WAYLAND_DISPLAY"); // KWin on X11 cannot map pens.
        QCOMPARE(kde::pens(), QList<kde::Pen>());
    }

    void otherDesktops()
    {
        QCOMPARE(kde::pens(), QList<kde::Pen>());
        QCOMPARE(problem([&] { kde::mapPen(kamvas, ""); }), "The pen changed. Refresh the tablet list.");
        QVERIFY(kde::displays().scales.isEmpty());
    }

    void mapping_data()
    {
        QTest::addColumn<QString>("output");
        QTest::newRow("other screen") << "DP-2";
        QTest::newRow("same screen") << "HDMI-A-1";
        QTest::newRow("all") << "";
    }
    void mapping()
    {
        QFETCH(QString, output);
        startKWin();
        kde::mapPen(kamvas, output);
        QVERIFY(contains(kde::pens(), "Kamvas Pen", output));
        QVERIFY(contains(kde::pens(), odd.name, "")); // The others stay.
    }

    void refusedMapping_data()
    {
        QTest::addColumn<int>("pen");
        QTest::addColumn<QString>("output");
        QTest::addColumn<QString>("error");
        QTest::newRow("other name") << 0 << "DP-2" << "The pen changed. Refresh the tablet list.";
        QTest::newRow("other place") << 1 << "DP-2" << "The pen changed. Refresh the tablet list.";
        QTest::newRow("no screen") << 2 << "DP-9" << "The screen disconnected. Refresh the tablet list.";
        QTest::newRow("ignored by KDE") << 3 << "DP-2" << "KDE did not apply that mapping. Open Tablet settings.";
    }
    void refusedMapping()
    {
        QFETCH(int, pen);
        QFETCH(QString, output);
        startKWin();
        const kde::Pen pens[] = {{"Other Pen", kamvas.path, ""}, {kamvas.name, stubborn.path, ""}, kamvas, stubborn};
        QTEST(problem([&] { kde::mapPen(pens[pen], output); }), "error");
        QVERIFY(contains(kde::pens(), "Kamvas Pen", "HDMI-A-1"));
    }

    void parsedDisplays_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QHash<QString, double>>("scales");
        QTest::addColumn<QHash<QString, QString>>("mirrors");
        using Scales = QHash<QString, double>;
        using Mirrors = QHash<QString, QString>;
        QTest::newRow("two") << Outputs << Scales{{"HDMI-A-1", 1}, {"DP-2", 1.35}} << Mirrors();
        QTest::newRow("mirror") << QByteArray(Outputs).replace("1.35, \"replicationSource\": 0", "1.35, \"replicationSource\": 1")
                                << Scales{{"HDMI-A-1", 1}, {"DP-2", 1.35}} << Mirrors{{"DP-2", "HDMI-A-1"}};
        QTest::newRow("mirror listed first") << QByteArray(Outputs).replace("\"scale\": 1, \"replicationSource\": 0",
                                                                            "\"scale\": 1, \"replicationSource\": 2")
                                             << Scales{{"HDMI-A-1", 1}, {"DP-2", 1.35}} << Mirrors{{"HDMI-A-1", "DP-2"}};
        QTest::newRow("mirror of nothing") << QByteArray(Outputs).replace("1.35, \"replicationSource\": 0",
                                                                          "1.35, \"replicationSource\": 7")
                                           << Scales{{"HDMI-A-1", 1}, {"DP-2", 1.35}} << Mirrors();
        QTest::newRow("turned off") << QByteArray(Outputs).replace("\"HDMI-A-1\", \"enabled\": true", "\"HDMI-A-1\", \"enabled\": false")
                                                          .replace("1.35, \"replicationSource\": 0", "1.35, \"replicationSource\": 1")
                                    << Scales{{"DP-2", 1.35}} << Mirrors();
        QTest::newRow("no scale") << QByteArray(R"({"outputs": [{"id": 1, "name": "DP-1", "enabled": true}]})") << Scales() << Mirrors();
        QTest::newRow("other content") << QByteArray(R"({"outputs": "none"})") << Scales() << Mirrors();
        QTest::newRow("no JSON") << QByteArray("Error") << Scales() << Mirrors();
    }
    void parsedDisplays()
    {
        QFETCH(QByteArray, json);
        const kde::Displays displays = kde::parseDisplays(json);
        QTEST(displays.scales, "scales");
        QTEST(displays.mirrors, "mirrors");
    }

    void displaysOfTheSystem()
    {
        sandbox->fake("kscreen-doctor", "cat \"$HOME/outputs\"");
        sandbox->write("outputs", Outputs);
        QCOMPARE(kde::displays().scales.value("DP-2"), 1.35);
        QCOMPARE(sandbox->calls(), QStringList("kscreen-doctor|-j"));
        qunsetenv("WAYLAND_DISPLAY");
        QVERIFY(kde::displays().scales.isEmpty());
        qputenv("WAYLAND_DISPLAY", "wayland-test");
        sandbox->fake("kscreen-doctor", "exit 1");
        QVERIFY(kde::displays().scales.isEmpty());
    }

    void tabletPage()
    {
        startKWin();
        sandbox->fake("kscreen-doctor", "cat \"$HOME/outputs\"");
        sandbox->write("outputs", Outputs);
        Tablet page;
        page.refresh();
        const QList<Combo *> combos = page.findChildren<Combo *>();
        QCOMPARE(combos.size(), 2);
        Combo *pen = combos[0], *screen = combos[1];
        QPushButton *apply = findButton(page, "Apply");
        const auto choose = [&](Combo *combo, const QString &text) {
            for (int i = 0; i < combo->count(); ++i)
                if (combo->itemText(i).startsWith(text))
                    combo->setCurrentIndex(i);
        };
        QCOMPARE(pen->count(), 3);
        QCOMPARE(screen->count(), 3);
        QVERIFY(apply->isEnabled());
        choose(pen, odd.name);
        QCOMPARE(screen->currentText(), "Automatic");
        choose(pen, "Kamvas");
        QCOMPARE(screen->currentText(), "HDMI-A-1  ·  100%");

        Answers answers({press(QMessageBox::No), press(QMessageBox::Yes), press(QMessageBox::Yes), press(QMessageBox::Ok)});
        apply->click(); // Nothing changed, so there is no question.
        QCOMPARE(answers.seen, QStringList());
        choose(screen, "DP-2");
        QCOMPARE(screen->currentText(), "DP-2  ·  135%");
        apply->click();
        QCOMPARE(answers.seen, QStringList("Change pen mapping?: Map Kamvas Pen to DP-2 in KDE? To undo, select HDMI-A-1 again."));
        QVERIFY(contains(kde::pens(), "Kamvas Pen", "HDMI-A-1"));
        choose(pen, "Kamvas");
        choose(screen, "DP-2");
        apply->click();
        QVERIFY(contains(kde::pens(), "Kamvas Pen", "DP-2"));
        // An error of KDE is shown, and the page returns to the facts.
        choose(pen, "Stubborn");
        QCOMPARE(screen->currentText(), "Automatic");
        choose(screen, "DP-2");
        apply->click();
        QCOMPARE(answers.seen.last(), "CSP Bridge: KDE did not apply that mapping. Open Tablet settings.");
        choose(pen, "Stubborn");
        QCOMPARE(screen->currentText(), "Automatic");

        kwin.reset();
        findButton(page, "Refresh devices")->click();
        QVERIFY(!apply->isVisibleTo(&page));
    }

    void systemSettings()
    {
        Tablet plain;
        for (const auto *button : plain.findChildren<QPushButton *>())
            QVERIFY(!button->text().contains("Tablet settings"));
        for (const char *program : {"kcmshell6", "gnome-control-center", "cinnamon-settings"})
            sandbox->fake(program);
        const auto forget = qScopeGuard([] { qunsetenv("XDG_CURRENT_DESKTOP"); });
        for (const auto &[desktop, tablet, displays] :
             {std::tuple{"KDE", "kcmshell6|kcm_tablet", "kcmshell6|kcm_kscreen"},
              {"ubuntu:GNOME", "gnome-control-center|wacom", "gnome-control-center|display"},
              {"X-Cinnamon", "cinnamon-settings|wacom", "cinnamon-settings|display"}}) {
            qputenv("XDG_CURRENT_DESKTOP", desktop);
            Tablet page;
            for (const auto &[text, call] : {std::pair{"Tablet settings", tablet}, {"Display scaling", displays}}) {
                sandbox->forgetCalls();
                findButton(page, text)->click();
                QTRY_COMPARE(sandbox->calls(), QStringList(call));
            }
        }
        qputenv("XDG_CURRENT_DESKTOP", "sway");
        QVERIFY(settingsPages().isEmpty());
    }
};

int main(int argc, char **argv)
{
    if (qgetenv("BRIDGE_TEST_PART") == "kwin")
        return playKWin(argc, argv);
    const Sandbox session;
    hideDesktop(session);
    // The offscreen platform takes its screens from a file.
    session.write("screens.json", R"({"screens": [
        {"name": "HDMI-A-1", "x": 0, "y": 0, "width": 1920, "height": 1080, "logicalDpi": 96, "logicalBaseDpi": 96, "dpr": 1},
        {"name": "DP-2", "x": 1920, "y": 0, "width": 1422, "height": 800, "logicalDpi": 96, "logicalBaseDpi": 96, "dpr": 2}]})");
    qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" + session.path("screens.json").toLocal8Bit());
    QApplication application(argc, argv);
    KdeTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "kde_test.moc"
