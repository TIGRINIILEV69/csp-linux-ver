// The launcher window and its pages, without a screen.
#include "desktop.h"
#include "diagnostics.h"
#include "fake_web.h"
#include "instance.h"
#include "library.h"
#include "pendriver.h"
#include "widgets.h"
#include "window.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QLibrary>
#include <QPointingDevice>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTabletEvent>

using namespace bridge;
using namespace test;

namespace {

constexpr char Sample[] = "clipstudio://assets.clip-studio.com/materialdownload/0,0000000000-0000-0000-0000-0000000000?test=1";
constexpr auto Yes = QMessageBox::Yes, No = QMessageBox::No, Ok = QMessageBox::Ok;

void sendPen(Pad &pad, QEvent::Type type, QPointF position, double pressure)
{
    static const QPointingDevice pen("pen", 1, QInputDevice::DeviceType::Stylus, QPointingDevice::PointerType::Pen,
                                     QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 1);
    QTabletEvent event(type, &pen, position, position, pressure, 0, 0, 0, 0, 0, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
    QApplication::sendEvent(&pad, &event);
}

int opacity(const Pad &pad, int x, int y)
{
    return pad.picture().toImage().pixelColor(x, y).alpha();
}

} // namespace

class UiTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;
    std::unique_ptr<Profile> profile;
    QStringList opened; // by QDesktopServices

    void installEverything()
    {
        sandbox->installApps(*profile);
        sandbox->fakeWine();
        for (const char *name : {"system.reg", "drive_c/wine-gecko-2.47.4-x86/xul.dll", "drive_c/wine-gecko-2.47.4-x86_64/xul.dll"})
            sandbox->write(QString(".local/share/csp-2.0/prefix/") + name);
        sandbox->installPens();
    }

    void writeLibrary(const QByteArray &brush)
    {
        sandbox->write(".local/share/csp-2.0/prefix/drive_c/users/mia/AppData/Roaming/CELSYSUserData/CELSYS/test.sut", brush);
    }

    /// Calls of Wine that change something.
    QStringList wineCalls() { return sandbox->calls().filter(QRegularExpression("^wine\\|(?!--version)")); }

    static bool click(const QWidget &window, const QString &text)
    {
        QPushButton *button = findButton(window, text);
        if (!button || !button->isEnabledTo(&window) || button->isHidden())
            return false;
        button->click();
        return true;
    }

    static bool isIdle(const Window &window) { return window.centralWidget()->isEnabled(); }

    static Combo *releases(const Window &window)
    {
        for (auto *combo : window.findChildren<Combo *>())
            if (combo->accessibleName() == "Release")
                return combo;
        return nullptr;
    }

private slots:
    /// The desktop would open these. QDesktopServices calls it because of its argument, QTest does not.
    void openUrl(const QUrl &url) { opened += url.toString(); }

    void init()
    {
        sandbox = std::make_unique<Sandbox>();
        profile = std::make_unique<Profile>("2.0");
        opened.clear();
        for (const char *scheme : {"file", "https"})
            QDesktopServices::setUrlHandler(scheme, this, "openUrl");
    }

    // Small parts

    void builtInIcons()
    {
        for (const char* name : {"home", "store", "tablet", "settings", "user", "brush", "cube", "download", "external", "refresh", "next",
                                 "back", "folder", "layers", "check", "close", "pen", "mark"}) {
            const QImage image = icon(name, "#ff0000").pixmap(22, 22).toImage();
            bool blank = true;
            for (int x = 0; x < image.width(); ++x)
                for (int y = 0; y < image.height(); ++y)
                    blank = blank && !image.pixelColor(x, y).alpha();
            QVERIFY2(!blank, name);
        }
    }

    void errorsAreShown()
    {
        QWidget parent;
        Answers answers({press(Ok), press(Ok)});
        QVERIFY(!attempt(&parent, [] { throw Error("Full disk."); }));
        QVERIFY(!attempt(&parent, [] { throw std::runtime_error("Other."); }));
        QVERIFY(attempt(&parent, [] {}));
        QCOMPARE(answers.seen, QStringList({"CSP Bridge: Full disk.", "CSP Bridge: Other."}));
    }

    void commandsCanBeCopied()
    {
        QStringList buttons;
        const Answer copy = [&](QDialog *dialog) {
            for (auto *button : dialog->findChildren<QPushButton *>())
                if (button->text().remove('&') == "Copy command")
                    button->click();
            QVERIFY(dialog->isVisible());
            for (const auto *button : dialog->findChildren<QPushButton *>())
                buttons += button->text().remove('&');
            dialog->reject();
        };
        Answers answers({copy, copy});
        QGuiApplication::clipboard()->clear();
        showProblem(nullptr, "Missing wine.");
        QCOMPARE(buttons, QStringList("OK"));
        showProblem(nullptr, "Missing wine. Run this in a terminal and try again:\nsudo apt install wine\n\nOr not.");
        QVERIFY(buttons.contains("Copied"));
        QCOMPARE(QGuiApplication::clipboard()->text(), "sudo apt install wine");
    }

    void questionsMeanNoByDefault()
    {
        Answers answers({press(Yes), press(No), pressReturn(), cancel()});
        QVERIFY(confirm(nullptr, "Title", "Really?"));
        QVERIFY(!confirm(nullptr, "Title", "Really?"));
        QVERIFY(!confirm(nullptr, "Title", "Really?"));
        QVERIFY(!confirm(nullptr, "Title", "Really?"));
        QCOMPARE(answers.seen, QStringList(4, "Title: Really?"));
    }

    void assetNeedsConfirmation()
    {
        installEverything();
        Answers answers({press(No), pressReturn(), press(Yes)});
        QVERIFY(!sendAsset(nullptr, *profile, Sample));
        QVERIFY(!sendAsset(nullptr, *profile, Sample));
        QCOMPARE(sandbox->calls(), QStringList());
        QVERIFY(sendAsset(nullptr, *profile, Sample));
        QTRY_COMPARE(sandbox->calls(), QStringList("wine|" + profile->studio + "|-url|" + Sample));
        QCOMPARE(answers.seen.size(), 3);
        COMPARE_PART(answers.seen[0], "Send material #0 to Clip Studio 2.0.6?");
        QVERIFY(!answers.seen[0].contains("?test=")); // It can be a login token.
    }

    void assetNeedsALinkAndAnInstallation()
    {
        Answers answers({});
        QCOMPARE(problem([&] { sendAsset(nullptr, *profile, Sample); }), "Install Clip Studio 2.0.6 on the Home tab first.");
        installEverything();
        COMPARE_PART(problem([&] { sendAsset(nullptr, *profile, "https://example.com"); }), "Only official Clip Studio Assets");
        QCOMPARE(answers.seen, QStringList());
        QCOMPARE(sandbox->calls(), QStringList());
    }

    void jobReportsItsProgress()
    {
        Job good([](const Report &report) { report("one"); report("two"); }, nullptr);
        QSignalSpy progress(&good, &Job::progress);
        good.start();
        QVERIFY(good.wait(10000));
        QTRY_COMPARE(progress.size(), 2);
        QCOMPARE(progress[0][0].toString(), "one");
        QCOMPARE(progress[1][0].toString(), "two");
        QCOMPARE(good.error, "");
        for (const auto &work : {std::function([](const Report &) { throw Error("Größe"); }),
                                 std::function([](const Report &) { throw std::runtime_error("Größe"); })}) {
            Job bad(work, nullptr);
            bad.start();
            QVERIFY(bad.wait(10000));
            QCOMPARE(bad.error, "Größe");
        }
    }

    // Tablet page

    void pad()
    {
        QLabel label;
        Pad pad(&label);
        QCOMPARE(label.text(), "Waiting for a pen");
        QTest::mouseClick(&pad, Qt::LeftButton);
        COMPARE_PART(label.text(), "Mouse input");
        sendPen(pad, QEvent::TabletMove, {5, 60}, 0); // Hovering draws nothing.
        QVERIFY(pad.picture().isNull());
        sendPen(pad, QEvent::TabletPress, {12, 20}, 0.1);
        COMPARE_PART(label.text(), "Pen pressure   10%");
        sendPen(pad, QEvent::TabletMove, {18, 20}, 0.9);
        sendPen(pad, QEvent::TabletRelease, {18, 20}, 0);
        COMPARE_PART(label.text(), "10% – 90%");
        QVERIFY(opacity(pad, 15, 20) > 0);
        QCOMPARE(opacity(pad, 60, 60), 0);
        // The next stroke does not start where the last one ended.
        sendPen(pad, QEvent::TabletPress, {80, 20}, 0.5);
        sendPen(pad, QEvent::TabletMove, {90, 20}, 0.5);
        QCOMPARE(opacity(pad, 50, 20), 0);
        QVERIFY(opacity(pad, 85, 20) > 0);

        pad.resize(pad.width() + 50, pad.height() + 50);
        pad.draw({90, 90}, {99, 90}, 0.5);
        QVERIFY2(opacity(pad, 15, 20) > 0, "Resizing keeps the strokes");
        QVERIFY(opacity(pad, 95, 90) > 0);
        QCOMPARE(pad.picture().size(), pad.size());
        const QImage painted = pad.grab().toImage();
        QCOMPARE(painted.pixelColor(95, 90), QColor("#414365"));
        pad.reset();
        QVERIFY(pad.picture().isNull());
        QCOMPARE(label.text(), "Waiting for a pen");
        QVERIFY(pad.grab().toImage() != painted);
        sendPen(pad, QEvent::TabletPress, {12, 20}, 0.4);
        sendPen(pad, QEvent::TabletRelease, {12, 20}, 0);
        COMPARE_PART(label.text(), "40% – 40%");
    }

    void tapOnThePad()
    {
        QLabel label;
        Pad pad(&label);
        sendPen(pad, QEvent::TabletPress, {30, 20}, 0.5);
        sendPen(pad, QEvent::TabletRelease, {30, 20}, 0);
        QVERIFY(opacity(pad, 30, 20) > 0);
    }

    void screenList()
    {
        const bridge::Display screen{"HDMI-A-1", "Monitor", {0, 0}, 1}, pen{"DP-2", "GS1562", {0, 0}, 2};
        const kde::Displays scales{{{"HDMI-A-1", 1}, {"DP-2", 1.35}}, {}};
        const ScreenChoices overlap = screenChoices({screen, pen}, scales);
        QCOMPARE(overlap.items, (QList<std::pair<QString, QString>>{{"HDMI-A-1  ·  100%  ·  Monitor", "HDMI-A-1"},
                                                                    {"DP-2  ·  135%  ·  GS1562", "DP-2"}}));
        QCOMPARE(overlap.warning, "HDMI-A-1 (100%) and DP-2 (135%) overlap at different scales. This can offset strokes. "
                                  "Use matching scales when mirroring or separate the screens.");
        bridge::Display apart = pen;
        apart.origin = {1920, 0};
        QCOMPARE(screenChoices({screen, apart}, scales).warning, "");
        // The same scale is fine. Without KDE it comes from Qt.
        QCOMPARE(screenChoices({screen, pen}, {{{"HDMI-A-1", 1.35}, {"DP-2", 1.35}}, {}}).warning, "");
        COMPARE_PART(screenChoices({screen, pen}, {}).warning, "DP-2 (200%) overlap");
        const ScreenChoices mirrored = screenChoices({screen}, {{}, {{"DP-2", "HDMI-A-1"}, {"DP-1", "HDMI-A-1"}, {"DP-3", "gone"}}});
        QCOMPARE(mirrored.warning, "DP-1 mirrors HDMI-A-1. Choose HDMI-A-1 for the pen on either display. "
                                   "DP-2 mirrors HDMI-A-1. Choose HDMI-A-1 for the pen on either display.");
        QCOMPARE(screenChoices({}, {}).items.size(), 0);
        QCOMPARE(screenChoices({{"DP-1", "DP-1 ", {}, 1}}, {}).items[0].first, "DP-1  ·  100%");
        QCOMPARE(screenChoices({{"DP-1", "A very long name of a monitor", {}, 1}}, {}).items[0].first,
                 "DP-1  ·  100%  ·  A very long name of ");
    }

    void connectedTabletsAreListed()
    {
        Tablet page;
        page.refresh();
        const auto devices = [&] {
            for (const auto *label : page.findChildren<QLabel *>())
                if (label->accessibleName() == "Connected tablets")
                    return label->text();
            return QString();
        };
        COMPARE_PART(devices(), "No tablet found.");
        const QString device = "sys/class/input/event5/device/";
        sandbox->write(device + "id/vendor", "056a\n");
        sandbox->write(device + "id/product", "0001\n");
        sandbox->write(device + "name", "Wacom Test Pen\n");
        sandbox->write(device + "capabilities/key", "1c01 0 0 0 0 0\n");
        sandbox->write(device + "capabilities/abs", "1000003\n");
        QVERIFY(click(page, "Refresh devices"));
        QCOMPARE(devices(), "Wacom Test  ·  pressure");
    }

    /// The picture keeps its proportions, fills the banner and shows its right side.
    void bannerIsNotStretched_data()
    {
        QTest::addColumn<QSizeF>("area");
        QTest::newRow("small") << QSizeF(650, 240);
        QTest::newRow("wide") << QSizeF(1640, 380);
        QTest::newRow("tall") << QSizeF(400, 900);
        QTest::newRow("same shape") << QSizeF(1200, 500);
    }
    void bannerIsNotStretched()
    {
        QFETCH(QSizeF, area);
        const QSizeF picture(1200, 500);
        const QRectF place = Banner::placement(picture, area);
        QVERIFY(std::abs(place.width() / place.height() - picture.width() / picture.height()) < 0.001);
        QVERIFY(place.contains(QRectF({0, 0}, area)));
        QVERIFY(std::abs(place.width() - area.width()) < 0.01 || std::abs(place.height() - area.height()) < 0.01); // No larger than needed.
        QVERIFY(std::abs(place.right() - area.width()) < 0.01);
    }

    void accountPages()
    {
        installEverything();
        Window window(*profile);
        QVERIFY(click(window, "Account"));
        for (const auto &[text, address] : {std::pair{"Account settings", accountPage()}, {"My profile", profilePage()},
                                            {"My downloads", assetsPage("download-list")}, {"Sign-in help", helpPage(SignInHelp)},
                                            {"About devices", helpPage(DeviceHelp)}}) {
            opened.clear();
            QWidget *page = window.findChild<QStackedWidget *>()->currentWidget();
            QVERIFY2(click(*page, text), text);
            QCOMPARE(opened, QStringList(address));
        }
        QVERIFY(click(window, "Sign in to Clip Studio"));
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->studio));
        const Window empty(Profile("3.0"));
        QVERIFY(!findButton(empty, "Sign in to Clip Studio")->isEnabled());
    }

    void removingBridge()
    {
        installEverything();
        sandbox->write("data/csp-bridge/csp-bridge");
        Window window(*profile);
        window.showTab(Window::Installation);
        Answers answers({press(No), press(Yes), press(Ok)});
        QVERIFY(click(window, "Remove CSP Bridge"));
        QVERIFY(QFileInfo::exists(sandbox->path("data/csp-bridge/csp-bridge")));
        QVERIFY(click(window, "Remove CSP Bridge"));
        QVERIFY(!QFileInfo::exists(sandbox->path("data/csp-bridge/csp-bridge")));
        COMPARE_PART(answers.seen.value(2), "These folders with your data remain:\n" + profile->prefix);
        QVERIFY(profile->ready());
    }

    // Window

    void tabs()
    {
        installEverything();
        Window window(*profile);
        QCOMPARE(labelText(window, "title"), "Home");
        const auto *stack = window.findChild<QStackedWidget *>();
        const QStringList names{"Home", "Clip Studio Assets", "Downloads", "Drawing tablet", "Account", "Installation"};
        for (const int tab : {0, 1, 2, 3, 4, 5, 1, 0}) {
            QVERIFY(click(window, names[tab]));
            QCOMPARE(labelText(window, "title"), names[tab]);
            QCOMPARE(stack->currentIndex(), tab);
            QCOMPARE(stack->count(), 6);
            for (int i = 0; i < names.size(); ++i)
                QCOMPARE(findButton(window, names[i])->isChecked(), i == tab);
            window.grab(); // Also paints the banner, combo boxes and the pad.
        }
        QCOMPARE(window.findChildren<Store *>().size(), 1);
    }

    void forwardAssets()
    {
        Instance running, second;
        QVERIFY(!running.forward("home", "2.0"));
        QSignalSpy activation(&running, &Instance::activate);
        QVERIFY(second.forward("assets", "4.0"));
        QTRY_COMPARE(activation.size(), 1);
        QCOMPARE(activation.first(), QVariantList({true, "4.0"}));
    }

    void localAndOnlineDownloads()
    {
        installEverything();
        writeLibrary("sample");
        const QString file = userData(*profile) + "/CELSYS/CLIPStudioCommon/MaterialDB/CatalogMaterial.cmdb";
        QVERIFY(QDir().mkpath(QFileInfo(file).path()));
        QVERIFY(!QFileInfo::exists(file));
        Window window(*profile);
        QVERIFY(click(window, "View downloads"));
        QCOMPARE(labelText(window, "title"), "Downloads");
        QVERIFY(!QFileInfo::exists(file));
        QVERIFY(opened.isEmpty());
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "test");
            db.setDatabaseName(file);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("CREATE TABLE MaterialModifier(_PW_ID INTEGER, MaterialName TEXT)"));
            QVERIFY(query.exec("CREATE TABLE CatalogMetaData(ModifierID INTEGER, Downloaded INTEGER, DownloadNotYet INTEGER)"));
            QVERIFY(query.exec("INSERT INTO MaterialModifier VALUES (1,'Bundled'), (2,'Brush'), (3,'Pending')"));
            QVERIFY(query.exec("INSERT INTO CatalogMetaData VALUES (1,0,0), (2,1,0), (3,1,1)"));
        }
        QSqlDatabase::removeDatabase("test");
        const auto before = readFile(file);
        QCOMPARE(localDownloads(*profile).names, QStringList({"Brush"}));
        QCOMPARE(localDownloads(*profile).incomplete, 1);
        window.showTab(Window::DownloadsTab);
        auto *list = window.findChild<QListWidget *>();
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), "Brush");
        QCOMPARE(readFile(file), before);
        QVERIFY(click(window, "My downloads online"));
        QCOMPARE(opened, QStringList({"https://assets.clip-studio.com/en-us/download-list"}));
        releases(window)->setCurrentIndex(0);
        QCOMPARE(list->count(), 0);
    }

    void installationState_data()
    {
        QTest::addColumn<bool>("installed");
        QTest::newRow("installed") << true;
        QTest::newRow("not installed") << false;
    }
    void installationState()
    {
        QFETCH(bool, installed);
        sandbox->fakeWine();
        if (installed)
            sandbox->installApps(*profile);
        Window window(*profile);
        QCOMPARE(labelText(window, "badge"), installed ? "Installed" : "Setup needed");
        QCOMPARE(labelText(window, "intro"), "Version 2.0.6   /   Windows via Wine");
        QVERIFY(findButton(window, installed ? "Launch Paint" : "Install Paint"));
        QCOMPARE(findButton(window, "Open file")->isHidden(), !installed);
        QCOMPARE(findButton(window, "Install")->isHidden(), installed);
        QCOMPARE(findButton(window, "Choose installer")->isHidden(), installed);
        QCOMPARE(findButton(window, "Repair")->isHidden(), !installed);
        QCOMPARE(findButton(window, "Open Clip Studio")->isEnabled(), installed);
        QVERIFY(findButton(window, "Back up now")->isEnabled());
        const QString location = QString("wine-11.23   ·   ") + (installed ? "Installed" : "Setup needed") + '\n' + profile->prefix;
        QVERIFY(std::ranges::any_of(window.findChildren<QLabel *>(), [&](const QLabel *label) { return label->text() == location; }));
        QVERIFY(findButton(window, "Start diagnostics"));
    }

    void stateOfWine()
    {
        const auto location = [](const Window &window) {
            for (const auto *label : window.findChildren<QLabel *>())
                if (label->text().contains("   ·   "))
                    return label->text().section("   ·   ", 0, 0);
            return QString();
        };
        QCOMPARE(location(Window(*profile)), "Wine missing");
        sandbox->fake("wine", "exit 1");
        QCOMPARE(location(Window(*profile)), "Wine unavailable");
        installWineTree();
        installRunner(6);
        const Window window(Profile("3.0"));
        QCOMPARE(location(window), "wine-11.23");
        QCOMPARE(labelText(window, "intro"), "Version 3.0.8   /   Experimental");
    }

    void changeOfTheRelease()
    {
        installEverything();
        sandbox->installApps(Profile("4.0"));
        Window window(*profile);
        Combo *combo = releases(window);
        QStringList names;
        for (int i = 0; i < combo->count(); ++i)
            names += combo->itemText(i);
        QCOMPARE(names, QStringList({"Ver. 1.13.2", "Ver. 2.0.6", "Ver. 3.0.8", "Ver. 4.0.10", "Ver. 5.0.4"}));
        QCOMPARE(combo->currentData().toString(), "2.0");
        combo->setCurrentIndex(3);
        QCOMPARE(selectedRelease(), "4.0");
        QCOMPARE(labelText(window, "badge"), "Installed");
        QVERIFY(window.findChild<QLabel *>("notice")->isHidden());
        combo->setCurrentIndex(2);
        QCOMPARE(selectedRelease(), "4.0"); // Menu entries keep using an installed one.
        QCOMPARE(labelText(window, "badge"), "Setup needed");
        COMPARE_PART(notice(window), "Install this release to use it");
        QVERIFY(QFile::remove(sandbox->path("config/csp-bridge/active")));
        QVERIFY(QDir().rmdir(sandbox->path("config/csp-bridge")));
        sandbox->write("config/csp-bridge", "in the way");
        Answers answers({press(Ok)});
        combo->setCurrentIndex(1);
        COMPARE_PART(answers.seen.value(0), "CSP Bridge: Cannot ");
    }

    void fileDialogKeepsDesktopColors()
    {
        installEverything();
        const QPalette original = QApplication::palette();
        const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
        QPalette dark = original;
        dark.setColor(QPalette::Base, QColor("#151719"));
        dark.setColor(QPalette::AlternateBase, QColor("#202326"));
        dark.setColor(QPalette::Text, Qt::white);
        dark.setColor(QPalette::Highlight, QColor("#184054"));
        dark.setColor(QPalette::HighlightedText, Qt::white);
        QApplication::setPalette(dark);

        Window window(*profile);
        window.show();
        QCOMPARE(window.centralWidget()->palette().color(QPalette::Window), QColor("#f7f7f5"));
        Answers answers({[&](QDialog *dialog) {
            const auto close = qScopeGuard([&] { dialog->reject(); });
            QVERIFY(qobject_cast<QFileDialog *>(dialog));
            const auto views = dialog->findChildren<QAbstractItemView *>();
            QVERIFY(!views.isEmpty());
            for (auto *view : views)
                for (auto role : {QPalette::Base, QPalette::AlternateBase, QPalette::Text, QPalette::Highlight, QPalette::HighlightedText})
                    QCOMPARE(view->palette().color(role), dark.color(role));
        }});
        QVERIFY(click(window, "Open file"));
        QCOMPARE(answers.seen, QStringList("Open in Paint"));
    }

    void launch()
    {
        installEverything();
        sandbox->write("my cat.clip");
        const QString drawing = QFileInfo(sandbox->path("my cat.clip")).canonicalFilePath();
        Window window(*profile);
        QVERIFY(click(window, "Launch Paint"));
        QCOMPARE(notice(window), "Opening Paint…");
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->paint));
        QVERIFY(click(window, "Open Clip Studio"));
        QCOMPARE(notice(window), "Opening Clip Studio…");
        QTRY_COMPARE(wineCalls().size(), 2);
        QCOMPARE(wineCalls().last(), "wine|" + profile->studio);
        Answers answers({cancel(), chooseFile(sandbox->path("my cat.clip"))});
        QVERIFY(click(window, "Open file"));
        QVERIFY(click(window, "Open file"));
        QCOMPARE(answers.seen, QStringList(2, "Open in Paint"));
        QTRY_COMPARE(wineCalls().size(), 3);
        QCOMPARE(wineCalls().last(), "wine|" + profile->paint + "|Z:" + drawing);
    }

    void failedLaunch()
    {
        installEverything();
        Window window(*profile);
        const FileLock lock = profile->maintenance();
        Answers answers({press(Ok)});
        QVERIFY(click(window, "Launch Paint"));
        QCOMPARE(answers.seen, QStringList("CSP Bridge: This installation is busy. Please try again shortly."));
        QVERIFY(window.findChild<QLabel *>("notice")->text().isEmpty());
        QCOMPARE(wineCalls(), QStringList());
    }

    void jobInTheWindow()
    {
        installEverything();
        writeLibrary("first");
        Window window(*profile);
        window.show();
        QVERIFY(click(window, "Back up now"));
        QVERIFY(!isIdle(window));
        QTRY_VERIFY(isIdle(window));
        QCOMPARE(notice(window), "Library backed up");
        QCOMPARE(libraryBackups(*profile).size(), 1);
        // An error stays readable in the window.
        QVERIFY(QDir(userData(*profile)).removeRecursively());
        QVERIFY(click(window, "Back up now"));
        QTRY_VERIFY(isIdle(window));
        QCOMPARE(notice(window), "Open Paint once and close it to initialise your material library.");
        QVERIFY(std::ranges::all_of(window.findChildren<QProgressBar *>(), [](const QProgressBar *bar) { return bar->isHidden(); }));
        QVERIFY(window.close());
    }

    void closingWaitsForAJob()
    {
        installEverything();
        sandbox->fakeWine("wine-11.23",
                          "case $1 in reg) while [ -d \"$HOME\" ] && [ ! -e \"$HOME/continue\" ]; do sleep 0.02; done;; esac");
        Window window(*profile);
        window.show();
        Answers answers({press(No), press(Yes)});
        QVERIFY(click(window, "Repair"));
        QVERIFY(isIdle(window));
        QVERIFY(click(window, "Repair"));
        QVERIFY(!isIdle(window));
        QTRY_COMPARE(wineCalls().size(), 1);
        QVERIFY(!window.close());
        QVERIFY(window.isVisible());
        QCOMPARE(notice(window), "Wait for the current operation to finish before closing.");
        QVERIFY(!click(window, "Back up now")); // Nothing else can start.
        QVERIFY(std::ranges::any_of(window.findChildren<QProgressBar *>(), [](const QProgressBar *bar) { return !bar->isHidden(); }));
        sandbox->write("continue");
        QTRY_VERIFY(isIdle(window));
        QCOMPARE(notice(window), "Clip Studio 2.0.6 is ready");
        QCOMPARE(answers.seen.size(), 2);
        QVERIFY(window.close());
    }

    void installFromTheWindow()
    {
        installEverything();
        for (const QString &program : {profile->paint, profile->studio})
            QVERIFY(QFile::remove(program));
        sandbox->fakeWine("wine-11.23",
                          "case $1 in *setup.exe) for name in 'CLIP STUDIO PAINT/CLIPStudioPaint' 'CLIP STUDIO/CLIPStudio'; do\n"
                          ": > \"$WINEPREFIX/drive_c/Program Files/CELSYS/CLIP STUDIO 1.5/$name.exe\"; done;; esac");
        const QString installer = sandbox->path("Downloads/CSP_206w_setup.exe");
        sandbox->write("Downloads/CSP_206w_setup.exe");
        Window window(*profile);
        Answers answers({press(No), cancel(), chooseFile(installer), press(No), chooseFile(installer), press(Yes)});
        QVERIFY(click(window, "Install Paint"));
        COMPARE_PART(answers.seen.value(0), "Install Clip Studio: Download the Windows installer directly from CELSYS?");
        COMPARE_PART(answers.seen.value(0), "Allow at least 4 GiB.");
        QVERIFY(!answers.seen.value(0).contains("Experimental"));
        for (int i = 0; i < 2; ++i)
            QVERIFY(click(window, "Choose installer"));
        QVERIFY(isIdle(window));
        QCOMPARE(wineCalls(), QStringList());
        QVERIFY(click(window, "Choose installer"));
        COMPARE_PART(answers.seen.value(5), "Install Clip Studio: Run " + installer + "?");
        QTRY_VERIFY(isIdle(window));
        QCOMPARE(notice(window), "Clip Studio 2.0.6 is ready");
        QVERIFY(profile->ready());
        QCOMPARE(labelText(window, "badge"), "Installed");
        QVERIFY(findButton(window, "Launch Paint"));
        QCOMPARE(answers.seen.size(), 6);
    }

    void otherReleasesAreExperimental()
    {
        Window window(Profile("3.0"));
        Answers answers({press(No)});
        QVERIFY(click(window, "Install"));
        COMPARE_PART(answers.seen.value(0), "Experimental release. Complete the installer with the default folder.");
        QVERIFY(isIdle(window));
    }

    void restoreFromTheWindow()
    {
        installEverything();
        writeLibrary("mine");
        Window window(*profile);
        QVERIFY(click(window, "Restore backup"));
        QCOMPARE(notice(window), "No backups for this version yet.");
        for (const char *name : {"2026-01-01", "2026-02-02"})
            sandbox->write(QString("data/csp-bridge/backups/2.0/%1/CELSYS/test.sut").arg(name), name);
        Answers answers({cancel(), chooseItem("2026-01-01"), press(No), chooseItem("2026-01-01"), press(Yes)});
        const QString brush = userData(*profile) + "/CELSYS/test.sut";
        for (int i = 0; i < 2; ++i) {
            QVERIFY(click(window, "Restore backup"));
            QVERIFY(isIdle(window));
            QCOMPARE(readFile(brush), "mine");
        }
        QVERIFY(click(window, "Restore backup"));
        QTRY_VERIFY(isIdle(window));
        QCOMPARE(notice(window), "Restored library. Previous data saved as a new backup.");
        QCOMPARE(readFile(brush), "2026-01-01");
        QCOMPARE(answers.seen.size(), 5);
    }

    void diagnosticsButton()
    {
        Window window(*profile);
        QVERIFY(click(window, "Open log"));
        QCOMPARE(notice(window), "Start diagnostics and open Paint to create a local log.");
        QVERIFY(click(window, "Start diagnostics"));
        QVERIFY(diagnostics::enabled(*profile));
        COMPARE_PART(notice(window), "Diagnostics enabled for Paint.");
        QVERIFY(click(window, "Stop diagnostics"));
        QVERIFY(!diagnostics::enabled(*profile));
        COMPARE_PART(notice(window), "Diagnostics stopped.");
        sandbox->write("state/csp-bridge/2.0/paint.log");
        QVERIFY(click(window, "Open log"));
        QCOMPARE(opened, QStringList("file://" + diagnostics::logFile(*profile)));
        // A folder that cannot be made is an error, not a state.
        QVERIFY(QDir(sandbox->path("state")).removeRecursively());
        sandbox->write("state");
        Answers answers({press(Ok)});
        QVERIFY(click(window, "Start diagnostics"));
        COMPARE_PART(answers.seen.value(0), "CSP Bridge: Cannot create the folder ");
        QVERIFY(findButton(window, "Start diagnostics"));
    }

    void folders()
    {
        Window window(*profile);
        QVERIFY(click(window, "Open folder"));
        QCOMPARE(notice(window), "Install this release to create its folder.");
        QVERIFY(click(window, "Show backups"));
        QCOMPARE(notice(window), "No backups for this version yet.");
        QCOMPARE(opened, QStringList());
        makeFolder(profile->prefix);
        makeFolder(profile->backups);
        QVERIFY(click(window, "Open folder"));
        QVERIFY(click(window, "Show backups"));
        QCOMPARE(opened, QStringList({"file://" + profile->prefix, "file://" + profile->backups}));
    }

    void desktopIntegration()
    {
        Window window(*profile);
        window.showTab(Window::Assets);
        Answers answers({press(No), press(Yes), press(Ok), press(Yes), press(No), press(Yes)});
        QVERIFY(click(window, "Install desktop shortcuts"));
        QCOMPARE(answers.seen.size(), 1);
        QVERIFY(click(window, "Install desktop shortcuts"));
        QCOMPARE(answers.seen.value(2), "CSP Bridge: " "Bridge needs xdg-utils for browser links and drawing files. Install xdg-utils using your distribution’s package manager.");
        sandbox->fake("xdg-mime",
                      "case $1 in query) cat \"$HOME/${3##*/}\" 2> /dev/null;; default) echo \"$2\" > \"$HOME/${3##*/}\";; esac; exit 0");
        sandbox->write("clipstudio", "custom.desktop\n");
        QVERIFY(click(window, "Install desktop shortcuts"));
        COMPARE_PART(notice(window), "Kept your existing browser handler.");
        QVERIFY(click(window, "Browser link"));
        QCOMPARE(readFile(sandbox->path("clipstudio")), "custom.desktop\n");
        QVERIFY(click(window, "Browser link"));
        COMPARE_PART(answers.seen.value(5), "This replaces your default clipstudio:// handler.");
        QCOMPARE(notice(window), "Browser downloads enabled");
        QCOMPARE(readFile(sandbox->path("clipstudio")), "csp-bridge-assets.desktop\n");
    }

    // Pens

    static QString pens(const Window &window)
    {
        for (const auto *label : window.findChildren<QLabel *>())
            if (label->accessibleName() == "Pen support")
                return label->text();
        return "no label";
    }

    void pensAreReady()
    {
        installEverything();
        Window window(*profile);
        window.preparePens();
        QCOMPARE(pens(window), "Pen support for Paint is ready.");
        for (const auto *button : window.findChildren<QPushButton *>()) // There is nothing to switch on.
            QVERIFY(!button->text().contains("pen", Qt::CaseInsensitive) || button->text().contains("Open"));
        QVERIFY(QDir(sandbox->path("data/csp-bridge/runners")).removeRecursively());
        QCOMPARE(pens(Window(*profile)), "Bridge sets up pen support when you install or launch Paint.");
    }

    /// Bridge prepares them on its own. Only a problem needs the user.
    void pensCannotBePrepared()
    {
        installEverything();
        QVERIFY(QDir(sandbox->path("data/csp-bridge/runners")).removeRecursively());
        sandbox->write("os-release", "ID=debian\n");
        Window window(*profile);
        Answers answers({press(Ok), [](QDialog *dialog) {
            for (auto *button : dialog->findChildren<QPushButton *>())
                if (button->text().remove('&') == "Start without pens")
                    button->click();
        }});
        window.preparePens(); // As at the start of Bridge.
        QTRY_COMPARE(notice(window), "Pen support is not ready. Missing build tools: gcc, g++, make, bison, flex, pkg-config, tar, xz, strip, "
                                     "MinGW-w64. See Drawing tablet.");
        COMPARE_PART(pens(window), "\nsudo apt install build-essential ");
        QCOMPARE(answers.seen, QStringList());
        QVERIFY(isIdle(window));

        QVERIFY(click(window, "Launch Paint"));
        QTRY_COMPARE(answers.seen.size(), 1);
        COMPARE_PART(answers.seen[0], "CSP Bridge: Pen support is not ready. Missing build tools: ");
        COMPARE_PART(answers.seen[0], "Then launch Paint again.");
        QTRY_VERIFY(!QApplication::activeModalWidget());
        QCOMPARE(wineCalls(), QStringList());
        QVERIFY(click(window, "Launch Paint"));
        QTRY_COMPARE(answers.seen.size(), 2);
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->paint));
    }

    /// Another process does the work here.
    void paintWaitsForItsPens()
    {
        installEverything();
        QVERIFY(QDir(sandbox->path("data/csp-bridge/runners")).removeRecursively());
        sandbox->write("cat.clip");
        makeFolder(paths().config);
        auto other = std::make_unique<Child>("lock", QStringList{paths().config + "/pens.lock", "exclusive"});
        QVERIFY(other->ready);
        Window window(*profile);
        window.startPaint(sandbox->path("cat.clip"));
        QCOMPARE(notice(window), "Paint starts as soon as pen support is ready.");
        QTRY_COMPARE(pens(window), "Bridge prepares pen support for Paint. Waiting for pen support, which is already being built");
        QVERIFY(isIdle(window)); // Everything else works.
        QVERIFY(click(window, "Open Clip Studio"));
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->studio));
        sandbox->installPens();
        other.reset();
        QTRY_COMPARE(wineCalls().size(), 2);
        QCOMPARE(wineCalls().last(), "wine|" + profile->paint + "|Z:" + QFileInfo(sandbox->path("cat.clip")).canonicalFilePath());
        QCOMPARE(pens(window), "Pen support for Paint is ready.");
    }

    void anOldDriverWorksInTheMeantime()
    {
        installEverything();
        const QString runners = sandbox->path("data/csp-bridge/runners/wine-11.23-r");
        QVERIFY(QDir().rename(runners + QString::number(pendriver::Revision), runners + QString::number(pendriver::Revision - 1)));
        makeFolder(paths().config);
        const Child other("lock", {paths().config + "/pens.lock", "exclusive"});
        QVERIFY(other.ready);
        Window window(*profile);
        window.show();
        window.preparePens();
        QVERIFY(click(window, "Launch Paint"));
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->paint));
        // Closing asks, because the work starts over next time.
        Answers answers({press(No), press(Yes)});
        QVERIFY(!window.close());
        QVERIFY(window.isVisible());
        QVERIFY(window.close());
        COMPARE_PART(answers.seen.value(0), "Close CSP Bridge?: Bridge is still preparing pen support.");
    }

    void linkFromTheStore()
    {
        installEverything();
        Window window(*profile);
        window.showTab(Window::Assets);
        auto *store = window.findChild<Store *>();
        Answers answers({press(No), press(Yes), press(Ok)});
        emit store->materialChosen(Sample);
        QCOMPARE(wineCalls(), QStringList());
        COMPARE_PART(storeNotes(*store), "Sign in to Assets");
        emit store->materialChosen(Sample);
        QTRY_COMPARE(wineCalls(), QStringList("wine|" + profile->studio + "|-url|" + Sample));
        COMPARE_PART(storeNotes(*store), "Request sent to Clip Studio.");
        emit store->materialChosen("clipstudio://bad");
        COMPARE_PART(answers.seen.value(2), "Only official Clip Studio Assets material download links are supported.");
    }

    // Store page. The module stays loaded, so the test without it comes first.

    void storeWithoutABrowser()
    {
        QVERIFY(!createWebView({}));
        Window window(*profile);
        QVERIFY(click(window, "Browse brushes"));
        QCOMPARE(labelText(window, "title"), "Clip Studio Assets");
        auto *store = window.findChild<Store *>();
        QVERIFY(std::ranges::any_of(store->findChildren<QLabel *>(),
                                    [](const QLabel *label) { return label->text().startsWith("Qt WebEngine is unavailable."); }));
        QVERIFY(store->findChild<QProgressBar *>()->isHidden());
        QCOMPARE(opened, QStringList("https://assets.clip-studio.com/en-us/search?type=brush&order=dl"));
        QVERIFY(click(*store, "Sign in / My downloads"));
        QCOMPARE(opened.last(), "https://assets.clip-studio.com/en-us/download-list");
    }

    void categories_data()
    {
        QTest::addColumn<QString>("category");
        QTest::addColumn<QString>("address");
        QTest::newRow("start") << "" << "";
        QTest::newRow("all") << "All materials" << "";
        QTest::newRow("brushes") << "Brushes" << "search?type=brush&order=dl";
        QTest::newRow("models") << "3D models" << "search?type=other_3dmodel%2C3dhead%2C3dhand&order=dl";
        QTest::newRow("poses") << "Poses" << "search?type=pose&order=dl";
        QTest::newRow("downloads") << "My downloads" << "download-list";
    }
    void categories()
    {
        QFETCH(QString, category);
        QFETCH(QString, address);
        FakeWeb *web = loadFakeWeb();
        QVERIFY(web);
        Store store;
        store.open(category);
        const QString page = "https://assets.clip-studio.com/en-us/" + address;
        QCOMPARE(web->open, 0);
        QCOMPARE(opened, category.isEmpty() ? QStringList() : QStringList(page));
        opened.clear();
        QVERIFY(click(store, "Browse inside Bridge"));
        QCOMPARE(web->calls, QStringList("load " + page));
        QCOMPARE(store.findChild<Combo *>()->currentText(), category.isEmpty() ? "All materials" : category);
        store.open(); // Back on the tab, the page is still there.
        QCOMPARE(web->calls.size(), 1);
        QVERIFY(click(store, "Open in browser"));
        QCOMPARE(opened, QStringList(page));
    }

    void storeWithABrowser()
    {
        FakeWeb *web = loadFakeWeb();
        QVERIFY(web);
        QCOMPARE(web->prepared, 1);
        auto store = std::make_unique<Store>();
        QCOMPARE(web->open, 0);
        QVERIFY(click(*store, "Browse inside Bridge"));
        QCOMPARE(web->open, 1);
        web->calls.clear();
        for (const char *name : {"Back", "Forward", "Reload"})
            QVERIFY(click(*store, name));
        QCOMPARE(web->calls, QStringList({"back", "forward", "reload"}));
        auto *combo = store->findChild<Combo *>();
        combo->setCurrentIndex(3);
        emit combo->activated(3);
        COMPARE_PART(web->calls.last(), "search?type=pose&order=dl");

        QSignalSpy links(store.get(), &Store::materialChosen);
        web->events.link(Sample);
        QCOMPARE(links.size(), 1);
        QCOMPARE(links[0][0].toString(), Sample);

        const auto *progress = store->findChild<QProgressBar *>();
        QVERIFY(progress->isHidden());
        web->events.progress(0);
        QVERIFY(!progress->isHidden());
        web->events.progress(40);
        QCOMPARE(progress->value(), 40);
        web->events.progress(-1);
        QVERIFY(progress->isHidden());

        web->events.problem("Something happened.");
        QCOMPARE(storeNotes(*store), "Something happened.");
        web->events.loaded(false);
        COMPARE_PART(storeNotes(*store), "Could not load Assets.");
        web->events.loaded(true);
        COMPARE_PART(storeNotes(*store), "Sign in to Assets and Clip Studio with the same account.");

        // Only catalogue pages without an account are worth opening elsewhere.
        const QString detail = "https://assets.clip-studio.com/en-us/detail?id=1702962";
        for (const QString &address :
             {detail + "&code=secret#secret", QString("https://accounts.clip-studio.com/login?token=1"), QString("https://assets.clip-studio.com/en-us/login"),
              QString("https://example.com/detail"), QString("http://assets.clip-studio.com/en-us/search")})
            web->events.address(QUrl(address));
        QVERIFY(click(*store, "Open in browser"));
        QCOMPARE(opened, QStringList(detail));

        QVERIFY(click(*store, "Close embedded shop"));
        QCOMPARE(web->open, 0);
        QVERIFY(click(*store, "Browse Assets"));
        QCOMPARE(opened.last(), assetsPage());
        store.reset();
        QCOMPARE(web->open, 0);
    }

private:
    static QString notice(const Window &window)
    {
        // The tablet page has another label of this style.
        QString text = "no notice";
        for (const auto *label : window.findChildren<QLabel *>("notice"))
            if (!label->isHidden())
                text = label->text();
        return text;
    }

    static QString storeNotes(const Store &store)
    {
        for (const auto *label : store.findChildren<QLabel *>("sub"))
            if (label->wordWrap())
                return label->text();
        return "no notes";
    }

    static FakeWeb *loadFakeWeb()
    {
        prepareWebView();
        prepareWebView(); // The second call must do nothing.
        const auto get = reinterpret_cast<FakeWeb* (*)()>(
            QLibrary(QCoreApplication::applicationDirPath() + "/csp-bridge-web.so").resolve("fake_web"));
        FakeWeb *web = get ? get() : nullptr;
        if (web)
            web->calls.clear();
        return web;
    }

    void installWineTree()
    {
        sandbox->fakeWine();
        for (const char *name : {"x86_64-unix/wine", "x86_64-unix/wine-preloader", "x86_64-unix/ntdll.so", "x86_64-unix/win32u.so",
                                 "x86_64-unix/winex11.so", "x86_64-windows/winex11.drv"})
            sandbox->write(QString("usr/lib/wine/") + name);
    }

    void installRunner(int revision)
    {
        const QString target
            = QDir(sandbox->home()).relativeFilePath(pendriver::destination()).replace(QString("-r%1-").arg(pendriver::Revision), QString("-r%1-").arg(revision));
        sandbox->write(target + "/lib/wine/x86_64-unix/winex11.so");
        sandbox->write(target + "/bin/wine", Sandbox::script("echo wine-11.23"), 0755);
    }
};

int main(int argc, char **argv)
{
    if (playPart(argc, argv))
        return 0;
    const Sandbox session;
    hideDesktop(session);
    QApplication application(argc, argv);
    UiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "ui_test.moc"
