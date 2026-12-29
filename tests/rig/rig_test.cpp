// Pen and mouse behaviour of the real private driver, seen from a Windows application.
//
// Opt-in, because it needs a built driver:
//
//     BRIDGE_RIG_WINE=~/.local/share/csp-bridge/runners/<name>/bin/wine rig_test
//
// "rig_test LostRelease" runs one class, "rig_test silentLoss" one test. Other
// arguments are those of Qt Test.
//
// BRIDGE_RIG_PREFIX reuses a Wine prefix. Otherwise a temporary one is created.
// BRIDGE_RIG_SEEDS sets how many random sessions to play, 3 by default, and
// BRIDGE_RIG_FIRST_SEED where to start. BRIDGE_RIG_LOG prints the log of the
// launcher test.
#include "rig.h"

#include "pendriver.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTest>

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <random>

namespace {

std::unique_ptr<rig::Session> session;

const QString Released = "left=0 right=0";

struct Packet {
    qint64 buttons, pressure, x, y, cursor, status;
};
constexpr qint64 QueueError = 2; // TPS_QUEUE_ERR

QString firstWord(const QString &line)
{
    return line.section(' ', 0, 0);
}

QStringList clicks(const QStringList &log)
{
    QStringList result;
    for (const QString &line : log)
        if (QStringList{"down", "up", "rdown", "rup"}.contains(firstWord(line)))
            result += line;
    return result;
}

/// Only what happened, not where.
QStringList actions(const QStringList &log)
{
    QStringList result;
    for (const QString &line : clicks(log))
        result += firstWord(line);
    return result;
}

/// The log of one complete click.
QStringList clickAt(int x, int y, const QString &window = "canvas")
{
    return {QString("down %1 %2 %3").arg(window).arg(x).arg(y), QString("up %1 %2 %3").arg(window).arg(x).arg(y)};
}

/// The Wintab packets of one window.
QList<Packet> packets(const QStringList &log, const QString &window = "canvas")
{
    QList<Packet> result;
    for (const QString &line : log) {
        if (!line.startsWith("packet " + window + ' '))
            continue;
        const QStringList words = line.split(' ');
        const auto number = [&](int index) { return words.value(index).toLongLong(); };
        result += {number(2), number(3), number(4), number(5), number(6), number(7)};
    }
    return result;
}

/// The different pressures while only the tip was down.
QSet<qint64> pressures(const QStringList &log, const QString &window = "canvas")
{
    QSet<qint64> result;
    for (const Packet &packet : packets(log, window))
        if (packet.buttons == 1)
            result += packet.pressure;
    return result;
}

/// The latest packet ends a contact: no button and no pressure.
bool endsReleased(const QList<Packet> &list)
{
    return !list.isEmpty() && !list.last().buttons && !list.last().pressure;
}

/// Pointer moves the application would treat as a drag.
QStringList held(const QStringList &log)
{
    QStringList result;
    for (const QString &line : log)
        if (line.startsWith("move") && !line.endsWith(" 0"))
            result += line;
    return result;
}

/// What Wintab says about the pen, and whether packets came while it was away.
QStringList presence(const QStringList &log)
{
    QStringList result;
    for (const QString &line : log) {
        if (line.startsWith("pen "))
            result += line;
        else if (line.startsWith("packet") && !result.isEmpty() && result.last().startsWith("pen out"))
            result += "packet without a pen";
    }
    return result;
}

/// Which mouse buttons the application believes to be down at the end.
QString buttons(const QStringList &log)
{
    return log.isEmpty() ? QString() : log.last().section(' ', 1, 2);
}

} // namespace

/// Gives each test its own display and application.
class RigTest : public QObject {
    Q_OBJECT

protected:
    explicit RigTest(const rig::Options &options = {}) : options(options) {}

    /// Starts the rig, or fails the test.
    bool start(const QString &prefix)
    {
        try {
            r = std::make_unique<rig::Rig>(session->wine, prefix, options);
        } catch (const bridge::Error &error) {
            QTest::qFail(error.what(), __FILE__, __LINE__);
        }
        return !QTest::currentTestFailed();
    }

    /// Runs before each test.
    virtual void prepare()
    {
        if (!start(session->prefix))
            return;
        r->focus("canvas");
        r->send({"ptr enter 300 300"});
        r->log();
    }

    /// Runs after each test.
    virtual void finish()
    {
        if (QTest::currentTestFailed() && r)
            qInfo("The application received:\n%s", qUtf8Printable(r->received.join('\n')));
        r.reset();
    }

    std::unique_ptr<rig::Rig> r;

private:
    const rig::Options options;

private slots:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("BRIDGE_RIG_WINE"))
            QSKIP("Set BRIDGE_RIG_WINE to a private runner");
        if (bridge::which("Xwayland").isEmpty())
            QSKIP("Missing Xwayland");
        try {
            if (!session)
                session = std::make_unique<rig::Session>();
        } catch (const bridge::Error &error) {
            QFAIL(error.what());
        }
    }

    void init() { prepare(); }
    void cleanup() { finish(); }
    void cleanupTestCase() { r.reset(); }
};

/// Things that must keep working exactly once.
class Ordinary : public RigTest {
    Q_OBJECT

private slots:
    void mouseAndPenTakeTurns()
    {
        QStringList expected;
        for (int x = 200; x < 300; x += 10) {
            r->click(x, 300);
            r->hover(x, 400);
            r->tap(x, 400);
            r->leave();
            expected += clickAt(x, 300) + clickAt(x, 400);
        }
        const QStringList log = r->log();
        QCOMPARE(clicks(log), expected);
        QCOMPARE(buttons(log), Released);
    }

    void strokeHasPressureAndOneClick()
    {
        QSet<qint64> expected;
        r->hover(300, 300);
        r->press(300, 300, 1000);
        for (int i = 1; i < 60; ++i) {
            r->stroke(300 + i, 300 + i, 1000 * i);
            expected += 1000 * i;
        }
        r->lift();
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 359 359"}));
        QVERIFY(pressures(log).contains(expected));
        QVERIFY(endsReleased(packets(log)));
        QCOMPARE(buttons(log), Released);
    }

    void barrelButtonRightClick()
    {
        r->hover(300, 300);
        r->sideButton(true);
        r->sideButton(false);
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"rdown canvas 301 300", "rup canvas 301 300"}));
        const QList<Packet> list = packets(log);
        QVERIFY(std::any_of(list.begin(), list.end(), [](const Packet &packet) { return packet.buttons == 4; }));
        QCOMPARE(buttons(log), Released);
    }

    /// A pressure curve can map a light touch to zero while the tip is down.
    void dragAtZeroPressureIsNotCutShort()
    {
        r->hover(300, 300);
        r->press(300, 300, 0);
        for (int i = 1; i < 40; ++i)
            r->stroke(300 + i, 300, 0);
        QCOMPARE(clicks(r->log()), QStringList("down canvas 300 300"));
        r->lift();
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList("up canvas 339 300"));
        QCOMPARE(buttons(log), Released);
    }

    void bumpingTheMouseWhileDrawing()
    {
        QSet<qint64> expected;
        r->hover(300, 300);
        r->press(300, 300);
        for (int i = 1; i < 30; ++i) {
            r->stroke(300 + 2 * i, 300, 20000 + i);
            r->move(500 + i, 500);
            expected += 20000 + i;
        }
        r->lift();
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 358 300"}));
        QVERIFY(pressures(log).contains(expected));
        QCOMPARE(buttons(log), Released);
    }

    /// The X server hides the press, because the pen holds that button. The release must not come alone.
    void mousePressWhileDrawing()
    {
        r->hover(300, 300);
        r->press(300, 300);
        r->stroke(310, 310);
        r->send({"ptr motion 500 500", QString("ptr button %1 1").arg(rig::Left)});
        QTest::qWait(10);
        r->stroke(320, 320);
        r->lift();
        QTest::qWait(10);
        r->send({QString("ptr button %1 0").arg(rig::Left)});
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 320 320"}));
        QCOMPARE(buttons(log), Released);
        r->click(500, 500);
        QCOMPARE(clicks(r->log()), clickAt(500, 500));
    }

    /// KWin refocuses before it sends the release: out, in, up.
    void popupUnderThePen()
    {
        r->tell("popup on press");
        r->hover(300, 300);
        r->press(300, 300);
        QTest::qWait(200);
        r->send({"pen out", "pen frame", "pen in", "pen frame", "pen up", "pen pressure 0", "pen frame"});
        const QStringList log = r->log();
        QCOMPARE(actions(log), QStringList({"down", "up"}));
        QCOMPARE(buttons(log), Released);
    }
};

/// From the pen to the mouse and back. A desktop has a cursor for each of them, but the X server has one pointer.
class Switching : public RigTest {
    Q_OBJECT

    static QStringList moves(const QStringList &log)
    {
        QStringList result = log.filter(QRegularExpression("^move "));
        result.removeDuplicates();
        return result;
    }

private slots:
    void applicationHearsThatThePenLeft()
    {
        for (int round = 0; round < 3; ++round) {
            r->hover(300, 300);
            r->tap(300, 300);
            r->hover(320, 300);
            QCOMPARE(presence(r->log()), QStringList("pen in canvas"));
            r->leave();
            QCOMPARE(presence(r->log()), QStringList("pen out canvas"));
            r->click(500, 500);
            const QStringList log = r->log();
            QCOMPARE(presence(log), QStringList());
            QCOMPARE(clicks(log), clickAt(500, 500));
        }
    }

    /// The pen may leave without a sign. Then the application has to know before it sees the mouse.
    void mouseMovesAfterASilentPen()
    {
        r->hover(300, 300);
        r->tap(300, 300);
        QTest::qWait(100);
        QCOMPARE(presence(r->log()), QStringList("pen in canvas"));
        r->move(500, 500);
        const QStringList log = r->log();
        QCOMPARE(presence(log), QStringList("pen out canvas"));
        QVERIFY(log.indexOf("pen out canvas") < log.indexOf("move canvas 500 500 0"));
    }

    void penTurnedOver()
    {
        r->hover(300, 300);
        r->hover(300, 300, "eraser");
        r->tap(300, 300, "eraser");
        const QStringList log = r->log();
        QCOMPARE(presence(log), QStringList({"pen in canvas", "pen out canvas", "pen in canvas"}));
        QVERIFY(endsReleased(packets(log)));
    }

    /// The X pointer is still where the pen was.
    void clickWithoutMovingTheMouse()
    {
        r->tell("palette 700 200 300 300");
        for (const auto &[place, window] : {std::pair{QPoint(500, 500), "canvas"}, {QPoint(800, 300), "palette"}}) {
            r->move(place.x(), place.y());
            r->hover(300, 300);
            r->tap(300, 300);
            r->leave();
            r->log();
            r->send({QString("ptr button %1 1").arg(rig::Left)});
            QTest::qWait(20);
            r->send({QString("ptr button %1 0").arg(rig::Left)});
            QCOMPARE(clicks(r->log()), clickAt(place.x(), place.y(), window));
        }
    }

    void clickInAnotherApplicationWithoutMoving()
    {
        r->manage("foreign 400 300 200 200");
        r->focus("canvas");
        r->move(450, 350);
        r->hover(300, 300);
        r->tap(300, 300);
        r->leave();
        r->log();
        for (int i = 0; i < 2; ++i) {
            r->send({QString("ptr button %1 1").arg(rig::Left)});
            QTest::qWait(20);
            r->send({QString("ptr button %1 0").arg(rig::Left)});
        }
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList());
        QCOMPARE(buttons(log), Released);
    }

    void penRestsOnTheTabletWhileTheMouseWorks()
    {
        r->tell("palette 700 200 300 300");
        r->hover(300, 300);
        r->tap(300, 300);
        r->rest(300, 300);
        r->log();

        r->rest(300, 300, {"ptr motion 750 300", "ptr motion 800 300"});
        QStringList log = r->log();
        QCOMPARE(presence(log), QStringList("pen out canvas"));
        QCOMPARE(moves(log).last(), "move palette 800 300 0");

        const QString press = QString("ptr button %1 1").arg(rig::Left), release = QString("ptr button %1 0").arg(rig::Left);
        r->rest(300, 300, {press, "", release}, 10);
        QCOMPARE(clicks(r->log()), clickAt(800, 300, "palette"));

        r->rest(300, 300, {"ptr motion 500 500"}, 5);
        r->log();
        r->rest(300, 300, {press, "ptr motion 510 500", "ptr motion 520 500", "ptr motion 530 500", release}, 10);
        log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 500 500", "up canvas 530 500"}));
        QCOMPARE(held(log), QStringList({"move canvas 510 500 1", "move canvas 520 500 1", "move canvas 530 500 1"}));
        QCOMPARE(presence(log), QStringList());

        r->rest(300, 300, {"ptr motion 800 300"}, 5);
        r->log();
        QTest::qWait(150); // Wine then asks the driver for the pointer.
        r->rest(300, 300, {}, 5);
        r->post("cursor");
        QCOMPARE(r->waitForApplication("cursor").last(), "cursor 800 300");
        r->waitForApplication("done");
        r->send({"ptr wheel 1"});
        QCOMPARE(r->log().filter("wheel"), QStringList("wheel palette 800 300 -1"));
    }

    /// Only the pen counts then. The X server hides such a press, because the pen holds that button.
    void mouseButtonWhileDrawing()
    {
        r->move(500, 500);
        r->hover(300, 300);
        r->press(300, 300);
        r->stroke(310, 310);
        r->send({QString("ptr button %1 1").arg(rig::Left)});
        r->stroke(320, 320);
        r->send({QString("ptr button %1 0").arg(rig::Left)});
        r->stroke(330, 330);
        r->lift();
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 330 330"}));
        QCOMPARE(buttons(log), Released);
    }

    void penIsPickedUpAgain()
    {
        r->hover(300, 300);
        r->rest(300, 300);
        r->rest(300, 300, {"ptr motion 500 500"}, 5);
        r->log();
        r->tap(301, 300); // Touching is enough,
        QStringList log = r->log();
        QCOMPARE(clicks(log), clickAt(301, 300));
        QCOMPARE(presence(log), QStringList("pen in canvas"));
        QVERIFY(pressures(log).contains(30000));
        r->rest(300, 300);
        r->rest(300, 300, {"ptr motion 500 500"}, 5);
        r->log();
        r->hover(400, 400); // and so is moving it.
        log = r->log();
        QCOMPARE(presence(log), QStringList("pen in canvas"));
        QCOMPARE(moves(log).last(), "move canvas 401 400 0");
    }

    /// The table shakes. The pen is in a hand and stays in charge.
    void bumpingTheMouseWhileHovering()
    {
        r->hover(300, 300);
        r->log();
        for (int i = 1; i <= 40; ++i) {
            r->stroke(300 + 5 * i, 300, 0);
            r->move(500 + i % 2, 500);
        }
        const QStringList log = r->log();
        QCOMPARE(presence(log), QStringList());
        QCOMPARE(packets(log).size(), 40);
    }
};

/// The pen changes surface while down. Compositors then send no release to Xwayland,
/// whose button 1 stays pressed and hides every mouse click.
class LostRelease : public RigTest {
    Q_OBJECT

    void lose()
    {
        r->hover(300, 300);
        r->press(300, 300);
        r->stroke(310, 310);
        r->leave();
    }

private slots:
    void mouseWorksAfterThePen()
    {
        lose();
        QTest::qWait(200);
        r->log();
        QVERIFY2(r->manage("mask") == "mask 1", "Xwayland changed. This workaround may be obsolete.");
        for (const int x : {500, 510, 520})
            r->click(x, 500);
        const QStringList log = r->log();
        QCOMPARE(clicks(log).filter(" 500"), clickAt(500, 500) + clickAt(510, 500) + clickAt(520, 500));
        QCOMPARE(buttons(log), Released);
    }

    /// The recovery must not turn someone else's click into one on the canvas.
    void mouseClickInAnotherApplication()
    {
        lose();
        QTest::qWait(200);
        r->manage("foreign 400 300 200 200");
        r->focus("canvas");
        r->move(390, 350);
        r->log();
        r->click(450, 350);
        r->click(1500, 900);
        QCOMPARE(clicks(r->log()), QStringList());
    }

    /// The application was busy during the loss, the mouse click and the next stroke.
    void queuedEvents()
    {
        r->hover(300, 300);
        r->log();
        r->post("block 600");
        QTest::qWait(50);
        r->press(300, 300);
        r->leave();
        QTest::qWait(50);
        r->click(500, 500);
        QTest::qWait(50);
        r->hover(600, 400);
        r->press(600, 400);
        r->lift();
        r->waitForApplication("done");
        const QStringList log = r->log();
        QStringList downs = clicks(log);
        downs.removeIf([](const QString &line) { return !line.startsWith("down"); });
        QCOMPARE(downs, QStringList({"down canvas 300 300", "down canvas 500 500", "down canvas 600 400"}));
        QCOMPARE(clicks(log).size(), 6);
        QCOMPARE(buttons(log), Released);
    }

    /// A stroke that ends on a title bar: no release and no notice.
    void releaseConsumedWithoutLeaving()
    {
        r->hover(300, 300);
        r->press(300, 300);
        r->stroke(310, 310);
        QTest::qWait(100);
        for (int i = 0; i < 20; ++i)
            r->stroke(400 + i, 400, 0);
        r->log();
        for (int i = 0; i < 5; ++i)
            r->stroke(430 + i, 430, 0);
        const QStringList log = r->log();
        QCOMPARE(held(log), QStringList());
        QCOMPARE(buttons(log), Released);
        r->click(500, 500);
        QCOMPARE(clicks(r->log()), clickAt(500, 500));
    }

    /// The pen went out of range after that. The mouse is the first sign of life.
    void silentLoss()
    {
        r->hover(300, 300);
        r->press(300, 300);
        QTest::qWait(400);
        r->log();
        r->move(499, 500);
        r->click(500, 500);
        const QStringList log = r->log(), all = clicks(log);
        QCOMPARE(all.mid(all.size() - 2), clickAt(500, 500));
        QCOMPARE(buttons(log), Released);
    }

    void lateReleaseIsNotASecondOne()
    {
        lose();
        QTest::qWait(200);
        r->log();
        r->send({"pen in", "pen frame"});
        r->send({"pen up", "pen frame"});
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList());
        QCOMPARE(r->manage("mask"), "mask 0");
        r->click(500, 500);
        r->tap(520, 500);
        QCOMPARE(clicks(r->log()), clickAt(500, 500) + clickAt(520, 500));
    }

    void mouseReachesTheWindowUnderIt()
    {
        r->tell("palette 1000 200 200 300");
        r->focus("canvas");
        lose();
        QTest::qWait(200);
        r->move(1050, 250);
        r->click(1060, 260);
        const QStringList log = r->log();
        QCOMPARE(clicks(log).filter("palette"), clickAt(1060, 260, "palette"));
        QCOMPARE(buttons(log), Released);
    }

    void hoverDoesNotDrag()
    {
        lose();
        r->log();
        QTest::qWait(200);
        r->hover(400, 400);
        QTest::qWait(200);
        for (int i = 0; i < 10; ++i)
            r->stroke(410 + i, 410, 0);
        r->log();
        for (int i = 0; i < 10; ++i)
            r->stroke(430 + i, 430, 0);
        const QStringList log = r->log();
        QCOMPARE(held(log), QStringList());
        const QList<Packet> list = packets(log);
        QVERIFY(!list.isEmpty());
        QVERIFY(std::none_of(list.begin(), list.end(), [](const Packet &packet) { return packet.buttons; }));
        QCOMPARE(buttons(log), Released);
    }

    void firstTapAfterReturn()
    {
        lose();
        QTest::qWait(200);
        r->hover(400, 400);
        QTest::qWait(100);
        r->stroke(401, 401, 0);
        r->log();
        for (const int x : {500, 520}) {
            r->press(x, 500, 20000);
            r->stroke(x + 10, 500, 25000);
            r->lift();
        }
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 500 500", "up canvas 510 500", "down canvas 520 500", "up canvas 530 500"}));
        QList<qint64> strokes;
        for (const Packet &packet : packets(log))
            if (packet.pressure == 25000)
                strokes += packet.buttons;
        QCOMPARE(strokes, QList<qint64>({1, 1}));
        QCOMPARE(buttons(log), Released);
    }

    /// Wine polls the X button state until the release. It never came.
    void windowMoveEnds()
    {
        r->tell("drag moves");
        r->hover(300, 300);
        r->press(300, 300);
        r->waitForManager("moveresize", 5);
        r->leave();
        QTest::qWait(200);
        r->send({"ptr enter 500 500"});
        r->move(510, 510);
        QVERIFY(r->waitForApplication("move finished", 5).filter("move finished").size() == 1);
        r->click(520, 520);
        QCOMPARE(buttons(r->log()), Released);
    }

    void lostBarrelButton()
    {
        r->hover(300, 300);
        r->sideButton(true);
        r->leave();
        QTest::qWait(200);
        r->log();
        r->click(500, 500, rig::Right);
        const QStringList log = r->log();
        QCOMPARE(clicks(log).filter(" 500"), QStringList({"rdown canvas 500 500", "rup canvas 500 500"}));
        QCOMPARE(buttons(log), Released);
    }
};

/// The mirror image: the mouse left with its button down.
/// The application first gets the release it is still waiting for.
class StuckMouse : public RigTest {
    Q_OBJECT

    void prepare() override
    {
        RigTest::prepare();
        if (QTest::currentTestFailed())
            return;
        r->send({"ptr motion 300 300", QString("ptr button %1 1").arg(rig::Left)});
        QTest::qWait(20);
        r->send({"ptr leave"});
        r->log();
    }

private slots:
    void penClick()
    {
        r->hover(400, 400);
        r->tap(400, 400);
        r->tap(420, 420);
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList("up canvas 400 400") + clickAt(400, 400) + clickAt(420, 420));
        QCOMPARE(buttons(log), Released);
        // Xwayland releases the forgotten button when the pointer returns. That is old news.
        r->send({"ptr enter 500 500"});
        r->click(510, 510);
        QCOMPARE(clicks(r->log()), clickAt(510, 510));
    }

    void penPressesAPaletteButtonOverTheCanvas()
    {
        r->tell("palette 500 200 200 300");
        r->focus("canvas");
        r->log();
        r->hover(550, 250);
        r->tap(550, 250);
        QCOMPARE(clicks(r->log()), QStringList("up canvas 550 250") + clickAt(550, 250, "palette"));
    }
};

// A compositor can ignore a delegated move. Verify that Paint can still move
// itself, that the drag ends, and that clicks work without changing devices.
class TitleBar : public RigTest {
    Q_OBJECT
public:
    TitleBar() : RigTest({.windowed = true}) {}

private slots:
    void clickAfterPen()
    {
        r->hover(520, 400);
        r->tap(520, 400);
        r->leave();
        r->log();
        r->tell("drag moves");
        r->click(310, 310);
        QVERIFY(!r->waitForApplication("move finished", 5).isEmpty());
        r->log();
        r->click(400, 400);
        const auto log = r->log();
        QCOMPARE(clicks(log), clickAt(400, 400));
        QCOMPARE(buttons(log), Released);
    }

    void drag_data()
    {
        QTest::addColumn<bool>("pen");
        QTest::addColumn<int>("x");
        QTest::newRow("mouse") << false << 380;
        QTest::newRow("pen") << true << 380;
        QTest::newRow("mouse past left edge") << false << 50;
        QTest::newRow("pen past left edge") << true << 50;
    }

    void drag()
    {
        QFETCH(bool, pen);
        QFETCH(int, x);
        r->tell("drag moves");
        if (pen) {
            r->hover(300, 300);
            r->press(300, 300);
        } else {
            r->move(300, 300);
            r->send({"ptr button 272 1"});
        }
        QTest::qWait(100);
        if (pen)
            r->stroke(x, 340);
        else
            r->move(x, 340);
        QTest::qWait(100);
        if (pen)
            r->lift();
        else
            r->send({"ptr button 272 0"});
        const auto result = r->waitForApplication("move finished", 5);
        QVERIFY(!result.isEmpty());
        const QString position = QString("%1 140").arg(x - 200);
        QCOMPARE(result.last(), "move finished " + position);
        if (x < 200)
            r->waitForManager("position " + position, 5);
        QCOMPARE(r->manage("at canvas " + position), "ok");
        r->log();
        if (pen)
            r->tap(450, 450);
        else
            r->click(450, 450);
        const auto log = r->log();
        QCOMPARE(clicks(log), clickAt(450, 450));
        QCOMPARE(buttons(log), Released);
    }
};

class Desktop : public RigTest {
    Q_OBJECT
public:
    Desktop() : RigTest({.windowed = true, .desktop = true}) {}

private:
    QString drag(int from, int x, int y, bool pen = false)
    {
        r->tell("drag moves");
        if (pen) {
            r->hover(from, 300);
            r->press(from, 300);
        } else {
            r->move(from, 300);
            r->send({"ptr button 272 1"});
        }
        QTest::qWait(100);
        if (pen)
            r->stroke(x, y);
        else
            r->move(x, y);
        QTest::qWait(100);
        if (pen)
            r->lift();
        else
            r->send({"ptr button 272 0"});
        r->waitForApplication("move finished", 5);
        QTest::qWait(150);
        r->post("geometry");
        const QStringList answer = r->waitForApplication("geometry", 5);
        r->waitForApplication("done");
        return answer.isEmpty() ? QString() : answer.last();
    }

private slots:
    void tileAndRestore()
    {
        QCOMPARE(drag(300, 0, 400), "geometry 0 0 960 1050 zoomed=0");
        QCOMPARE(drag(350, 1919, 400), "geometry 960 0 960 1050 zoomed=0");
        QVERIFY(drag(1200, 800, 400).endsWith("800 600 zoomed=0"));
        QCOMPARE(buttons(r->log()), Released);
    }

    void penTile()
    {
        QCOMPARE(drag(300, 1919, 510, true), "geometry 960 0 960 1050 zoomed=0");
        QCOMPARE(buttons(r->log()), Released);
    }

    void maximizeAndRestore()
    {
        const auto result = drag(300, 800, 0);
        QVERIFY2(result.endsWith("zoomed=1"), qPrintable(result));
        QVERIFY(drag(500, 700, 500).endsWith("800 600 zoomed=0"));
        QCOMPARE(buttons(r->log()), Released);
    }

    void saveAs()
    {
        r->post("save dialog");
        const auto result = r->waitForApplication("done", 10);
        QVERIFY2(result.contains("save 1040 690 details=1 path=C:\\windows\\system32 parent=C:\\windows"), qPrintable(result.join('\n')));
        QVERIFY(result.contains("cancelled=1"));
        r->post("save dialog accept");
        const auto second = r->waitForApplication("done", 10);
        QVERIFY2(second.join('\n').contains("save 1120 720 details=1"), qPrintable(second.join('\n')));
        QVERIFY2(second.contains("selected=1"), qPrintable(second.join('\n')));
    }
};

/// Paint draws its own frame. Nothing of the desktop may show at the edges, whoever changes the size.
class Frame : public RigTest {
    Q_OBJECT
public:
    Frame() : RigTest({.windowed = true, .desktop = true, .ownFrame = true}) {}

private:
    QString client()
    {
        r->post("client");
        const QStringList answer = r->waitForApplication("client", 5);
        r->waitForApplication("done");
        return answer.isEmpty() ? QString() : answer.last();
    }

/// The window on the X server and what Paint believes.
#define COMPARE_FRAME(window, inside) \
    do { \
        QTRY_COMPARE(r->manage("look canvas"), "look " window " shape none"); \
        QTRY_COMPARE(client(), "client " inside); \
    } while (false)

private slots:
    void maximizedFillsTheWorkArea()
    {
        QCOMPARE(r->manage("panel"), "ok");
        COMPARE_FRAME("100 100 800 600", "100 100 800 600");
        r->tell("maximize");
        COMPARE_FRAME("0 0 1920 1050", "0 0 1920 1050");
        r->tell("restore");
        COMPARE_FRAME("100 100 800 600", "100 100 800 600");
    }

    void fullScreenOfAMaximizedWindow()
    {
        QCOMPARE(r->manage("panel"), "ok");
        r->tell("maximize");
        COMPARE_FRAME("0 0 1920 1050", "0 0 1920 1050");
        QCOMPARE(r->manage("fullscreen canvas 1"), "ok");
        COMPARE_FRAME("0 0 1920 1080", "0 0 1920 1080");
        QCOMPARE(r->manage("fullscreen canvas 0"), "ok");
        COMPARE_FRAME("0 0 1920 1050", "0 0 1920 1050");
    }

    /// Here Paint keeps its frame, which then lies outside the screen.
    void fullScreenOfAFloatingWindow()
    {
        QCOMPARE(r->manage("panel"), "ok");
        QCOMPARE(r->manage("fullscreen canvas 1"), "ok");
        COMPARE_FRAME("0 0 1920 1080", "-4 -4 1928 1088");
        QCOMPARE(r->manage("fullscreen canvas 0"), "ok");
        COMPARE_FRAME("100 100 800 600", "100 100 800 600");
    }

    /// The picture starts at the hidden border, so the pointer has to as well.
    void clicksAreInPlace()
    {
        QCOMPARE(r->manage("panel"), "ok");
        r->tell("maximize");
        COMPARE_FRAME("0 0 1920 1050", "0 0 1920 1050");
        r->focus("canvas");
        r->log();
        r->click(1, 1);
        r->hover(1918, 1048);
        r->tap(1918, 1048);
        const QStringList log = r->log();
        QCOMPARE(clicks(log), clickAt(1, 1) + clickAt(1918, 1048));
        QCOMPARE(buttons(log), Released);
    }
};

class Windows : public RigTest {
    Q_OBJECT

private slots:
    /// The first stroke after a palette click lost its pressure.
    void strokeRightAfterAPalette()
    {
        r->tell("palette 1000 200 200 300");
        r->focus("palette");
        r->hover(300, 300);
        r->press(300, 300, 20000);
        r->stroke(310, 310, 21000);
        r->focus("canvas");
        r->stroke(320, 320, 22000);
        r->lift();
        const QStringList log = r->log();
        QVERIFY(pressures(log).contains(QSet<qint64>{20000, 21000, 22000}));
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 320 320"}));
    }

    void strokeThatActivatesTheApplication()
    {
        r->manage("foreign 1200 700 100 100");
        r->focus("foreign");
        const QStringList before = r->log();
        QVERIFY(!before.isEmpty() && !before.last().contains("foreground=canvas"));
        r->hover(300, 300);
        r->press(300, 300, 20000);
        r->focus("canvas");
        r->stroke(310, 310, 21000);
        r->stroke(320, 320, 22000);
        r->lift();
        const QStringList log = r->log();
        QList<qint64> strokes;
        for (const Packet &packet : packets(log))
            if (packet.pressure == 21000 || packet.pressure == 22000)
                strokes += packet.buttons;
        QCOMPARE(strokes.mid(0, 2), QList<qint64>({1, 1}));
        QVERIFY(endsReleased(packets(log)));
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 320 320"}));
    }

    void palettePressSendsNoPacketsToTheCanvas()
    {
        r->tell("palette 300 300 200 300");
        r->focus("palette");
        r->log();
        r->hover(350, 350);
        r->tap(350, 350);
        const QStringList log = r->log();
        QCOMPARE(clicks(log), clickAt(350, 350, "palette"));
        QCOMPARE(packets(log).size(), 0);
    }

    void disabledCanvasGetsNoPackets()
    {
        r->tell("palette 1000 200 200 300");
        r->focus("palette");
        r->tell("disable");
        r->log();
        r->hover(300, 300);
        r->tap(300, 300);
        QCOMPARE(packets(r->log()).size(), 0);
    }

    void secondContextDoesNotStealThePen()
    {
        r->tell("palette 1000 200 200 300");
        r->tell("context palette");
        for (const auto &[window, x] : {std::pair{"canvas", 300}, {"palette", 1050}, {"canvas", 400}}) {
            r->focus(window);
            r->log();
            r->hover(x, 300);
            r->press(x, 300, 23000);
            r->lift();
            QVERIFY2(pressures(r->log(), window).contains(23000), window);
        }
        r->tell("close palette");
        r->focus("canvas");
        r->log();
        r->press(500, 300, 24000);
        r->lift();
        QVERIFY(pressures(r->log()).contains(24000));
    }

    /// An always-on-top reference viewer covers part of the canvas.
    void noClickThroughAnotherApplication()
    {
        r->manage("foreign 400 300 200 200");
        r->focus("canvas");
        r->log();
        r->hover(450, 350);
        r->tap(450, 350);
        r->tap(460, 360);
        QCOMPARE(clicks(r->log()), QStringList());
        r->manage("hide");
        r->tap(470, 370);
        QCOMPARE(clicks(r->log()), clickAt(470, 370));
    }
};

class Busy : public RigTest {
    Q_OBJECT

private slots:
    /// Wine then handles raw pen events long before the ordinary clicks.
    void tapsWhileOnlyKeysArePolled()
    {
        QStringList expected;
        r->hover(300, 300);
        r->log();
        r->post("keys only 400");
        QTest::qWait(50);
        for (const int x : {300, 320, 340, 360}) {
            r->tap(x, 300);
            QTest::qWait(30);
            expected += clickAt(x, 300);
        }
        r->waitForApplication("done");
        const QStringList log = r->log();
        QCOMPARE(clicks(log), expected);
        QCOMPARE(buttons(log), Released);
    }

    void tapsWhileTheApplicationIsBlocked()
    {
        QStringList expected;
        r->hover(300, 300);
        r->log();
        r->post("block 400");
        QTest::qWait(50);
        for (const int x : {300, 320, 340, 360}) {
            r->tap(x, 300);
            r->click(x, 350);
            expected += clickAt(x, 300) + clickAt(x, 350);
        }
        r->waitForApplication("done");
        const QStringList log = r->log();
        QCOMPARE(clicks(log), expected);
        QCOMPARE(buttons(log), Released);
    }
};

class Eraser : public RigTest {
    Q_OBJECT

private slots:
    void eraserAndPen()
    {
        for (const auto &[tool, status] : {std::pair{"pen", 0}, {"eraser", 16}, {"pen", 0}}) {
            r->hover(300, 300, tool);
            r->press(300, 300, 20000, tool);
            r->stroke(310, 310, 21000, tool);
            r->lift(tool);
            r->leave(tool);
            const QStringList log = r->log();
            QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 310 310"}));
            QList<Packet> hits = packets(log);
            hits.removeIf([](const Packet &packet) { return packet.pressure != 21000; });
            QVERIFY2(!hits.isEmpty(), tool);
            QCOMPARE(hits.first().buttons, 1);
            QCOMPARE(hits.first().status & 16, status);
            QCOMPARE(buttons(log), Released);
        }
    }

    void eraserTapKeepsTheLostReleaseOfThePen()
    {
        r->hover(300, 300);
        r->press(300, 300);
        r->leave();
        QTest::qWait(100);
        r->hover(400, 400, "eraser");
        r->tap(400, 400, "eraser");
        r->leave("eraser");
        r->send({"pen in", "pen up", "pen frame"});
        const QStringList log = r->log();
        QCOMPARE(clicks(log), clickAt(300, 300) + clickAt(400, 400));
        QCOMPARE(buttons(log), Released);
    }

    /// One hand holds one pen. Turning it over ends the stroke.
    void eraserWhileThePenSeemsDown()
    {
        r->hover(300, 300);
        r->press(300, 300);
        r->stroke(310, 310);
        r->hover(400, 400, "eraser");
        r->tap(400, 400, "eraser");
        const QStringList log = r->log();
        QCOMPARE(actions(log), QStringList({"down", "up", "down", "up"}));
        QCOMPARE(buttons(log), Released);
    }

    void eraserWithoutARelease()
    {
        r->hover(300, 300, "eraser");
        r->press(300, 300, 20000, "eraser");
        r->leave("eraser");
        QTest::qWait(200);
        r->hover(400, 400);
        r->log();
        r->tap(420, 420);
        const QStringList log = r->log(), all = clicks(log);
        QCOMPARE(all.mid(all.size() - 2), clickAt(420, 420));
        QCOMPARE(buttons(log), Released);
    }
};

/// CSP_BRIDGE_XI2=0 turns the workaround off.
class OriginalPath : public RigTest {
    Q_OBJECT

public:
    OriginalPath() : RigTest({.workaround = false}) {}

private slots:
    void strokeAndClick()
    {
        r->hover(300, 300);
        r->press(300, 300, 20000);
        r->stroke(310, 310, 21000);
        r->lift();
        r->click(500, 500);
        const QStringList log = r->log();
        QCOMPARE(clicks(log), QStringList({"down canvas 300 300", "up canvas 310 310"}) + clickAt(500, 500));
        const QList<Packet> list = packets(log);
        QVERIFY(std::any_of(list.begin(), list.end(), [](const Packet &packet) { return packet.pressure == 21000; }));
    }
};

/// Bridge starts "Paint" with the private driver, and the observer writes the log.
class Launcher : public RigTest {
    Q_OBJECT

public:
    Launcher() : RigTest({.application = false}) {}

private:
    struct Result {
        int code;
        QString output, errors;
    };

    static Result bridge(const QProcessEnvironment &environment, const QStringList &arguments)
    {
        QProcess process;
        process.setProcessEnvironment(environment);
        process.start(BRIDGE_PROGRAM, arguments);
        if (!process.waitForFinished(60000))
            return {-1, {}, process.errorString()};
        return {process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1, process.readAllStandardOutput(),
                process.readAllStandardError()};
    }

    /// Sum of a counter over all lines of the log.
    static int total(const QString &log, const QString &counter)
    {
        int result = 0;
        const QRegularExpression pattern("\\b" + counter + "=(\\d+)");
        for (const QRegularExpressionMatch &match : pattern.globalMatch(log))
            result += match.captured(1).toInt();
        return result;
    }

    void prepare() override {} // The test needs its own home folder first.

private slots:
    void launchAndDiagnostics_data()
    {
        QTest::addColumn<QString>("frame");
        QTest::newRow("monitor") << "monitor";
        QTest::newRow("delayed workspace above panel") << "work";
        QTest::newRow("workspace with resize borders") << "borders";
    }

    void launchAndDiagnostics()
    {
        QFETCH(QString, frame);
        const QTemporaryDir home(QDir::tempPath() + "/csp-rig-home-XXXXXX");
        const QString data = home.filePath(".local/share"), prefix = data + "/csp-2.0/prefix", runners = data + "/csp-bridge/runners";
        QVERIFY(home.isValid() && QDir().mkpath(data + "/csp-2.0") && QDir().mkpath(runners));
        QVERIFY(QFile::link(session->prefix, prefix));
        // The launcher uses a private runner only with the Wine it was made from. The runner links to that Wine's server.
        const QString runner = QDir(QFileInfo(session->wine).path() + "/..").canonicalPath();
        const QString installed = QFileInfo(QFileInfo(runner + "/bin/wineserver").canonicalPath()).path();
        const QString used = runners + "/" + QFileInfo(runner).fileName();
        QVERIFY(QFile::link(runner, used));

        if (!start(prefix))
            return;
        QProcessEnvironment environment = r->environment;
        environment.insert("HOME", home.path());
        environment.insert("PATH", installed + "/bin:" + environment.value("PATH"));
        environment.insert("CSP_BRIDGE_WINE_ROOT", installed);
        environment.insert("RIG_KEEP", "1");
        const bool windowHelper = QFileInfo::exists(runner + "/bin/paint-window.exe.so");
        if (frame != "monitor")
            QCOMPARE(r->manage("panel"), "ok");
        if (windowHelper)
            environment.insert("RIG_FULLSCREEN", frame);
        environment.remove("CSP_BRIDGE_XI2");
        const auto run = [&](const QStringList &arguments) { return bridge(environment, arguments); };

        const QString base = prefix + "/drive_c/Program Files/CELSYS";
        QDir(base).removeRecursively(); // An interrupted run can leave it behind in BRIDGE_RIG_PREFIX.
        const auto uninstall = qScopeGuard([&] {
            session->stopWine();
            QDir(base).removeRecursively();
        });
        const QString found = run({"status"}).output;
        QVERIFY2(found.contains("Paint runner " + used + "/bin/wine\n"), qPrintable(found));
        QVERIFY(run({"paint"}).errors.contains("first")); // Install Clip Studio first
        const QString paint = base + "/CLIP STUDIO 1.5/CLIP STUDIO PAINT", studio = base + "/CLIP STUDIO 1.5/CLIP STUDIO";
        QVERIFY(QDir().mkpath(base) && QFile(base + "/" + rig::FakeMark).open(QIODevice::WriteOnly));
        QVERIFY(QDir().mkpath(paint) && QDir().mkpath(studio));
        QVERIFY(QFile(studio + "/CLIPStudio.exe").open(QIODevice::WriteOnly));
        try {
            // The test application as a real Windows program, under Paint's name.
            bridge::command({"wineg++", "-b", "x86_64-windows", "-std=c++20", "-O1", RIG_CANVAS, "-o",
                             paint + "/CLIPStudioPaint.exe", "-luser32", "-lgdi32", "-lcomdlg32"});
        } catch (const bridge::Error &) {
            QSKIP("wineg++ cannot build Windows programs here");
        }
        QVERIFY(run({"diagnostics", "on"}).output.contains("Diagnostics on"));
        QCOMPARE(run({"paint"}).code, 0);
        QVERIFY(run({"backup"}).errors.contains("Close Paint")); // still starting

        const auto log = [&] {
            QFile file(home.filePath(".local/state/csp-bridge/2.0/paint.log"));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        for (const QDeadlineTimer end(30000); !end.hasExpired() && !log().contains("reply_ms");)
            QTest::qWait(200);
        if (windowHelper)
            QTRY_COMPARE_WITH_TIMEOUT(r->manage("focus filled"), "ok", 5000);
        if (windowHelper && frame == "monitor") {
            QCOMPARE(r->manage("unmanaged proxy"), "ok");
            QCOMPARE(r->manage("transient dialog filled"), "ok");
            QCOMPARE(r->manage("skip menu"), "ok");
            QCOMPARE(r->manage("switchable dialog"), "ok");
        }
        r->focus(windowHelper ? "filled" : "canvas");
        r->hover(300, 300);
        const QRegularExpression lost("lost_release=[1-9]");
        for (const QDeadlineTimer end(20000); !end.hasExpired() && !log().contains(lost);) {
            r->press(300, 300);
            for (int i = 0; i < 20; ++i)
                r->stroke(300 + i, 300);
            r->lift();
            r->press(300, 300);
            r->leave();
            QTest::qWait(500);
            r->hover(300, 300);
        }
        // The observer counts what the X server reports, the driver what reaches Wintab. The pen rests now, so the
        // next sample completes both.
        QTRY_VERIFY_WITH_TIMEOUT(total(log(), "pressure_samples") == total(log(), "wine_pressure"), 10000);
        const QString text = log();
        if (!qEnvironmentVariableIsEmpty("BRIDGE_RIG_LOG"))
            qInfo("%s", qUtf8Printable(text));
        QVERIFY(text.contains(QString(" driver_revision=%1\n").arg(bridge::pendriver::Revision)));
        QVERIFY(text.contains(QRegularExpression("pen_activity .* pressure_samples=[1-9]")));
        QVERIFY(text.contains(QRegularExpression("wine_pressure=[1-9]")));
        QVERIFY(text.contains(lost));
        QVERIFY(!text.contains("pressure_missing"));
        QVERIFY(!text.contains("monitor_unavailable"));
        QVERIFY(run({"diagnostics", "off"}).output.contains("Diagnostics off"));
        QTRY_VERIFY(log().contains("stop pid=")); // The observer ends as well.
    }
};

/// Any mix of input must leave no button behind and both devices working.
class Random : public RigTest {
    Q_OBJECT

    /// Random numbers that are the same everywhere. The C++ standard fixes the output of std::mt19937, but not that of
    /// its distributions. So below(n) is simply the next 32-bit number modulo n.
    class Dice {
    public:
        explicit Dice(uint seed) : engine(seed) {}
        int below(int limit) { return int(engine() % uint(limit)); }

    private:
        std::mt19937 engine;
    };

    static constexpr int Actions = 40;
    QStringList played;

    /// Returns all places where a button was pressed or a stroke went.
    QList<QPoint> play(Dice &dice)
    {
        enum { Tap, Stroke, Click, RightClick, Barrel, Lose, LoseBarrel, EraserTap, Leave, Focus, Block, MouseLeaves, Bump, Rest, Parked, Count };
        static constexpr const char *Names[] = {"tap", "stroke", "click", "right click", "barrel", "lose", "lose barrel", "eraser tap",
                                                "leave", "focus", "block", "mouse leaves", "bump", "rest", "parked"};
        QList<QPoint> places;
        played.clear();
        for (int step = 0; step < Actions; ++step) {
            const int action = dice.below(Count), x = 120 + dice.below(760), y = 120 + dice.below(560);
            played += QString("%1 %2 %3").arg(Names[action]).arg(x).arg(y);
            if (action != Rest && action != Parked) // The pen only hovers there. No click may go to it.
                places += {x, y};
            switch (action) {
            case Tap:
            case EraserTap: {
                const QString tool = action == Tap ? "pen" : "eraser";
                r->hover(x, y, tool);
                r->tap(x, y, tool);
                break;
            }
            case Stroke:
            case Bump:
            case Lose:
                r->hover(x, y);
                r->press(x, y);
                for (int i = 0, length = dice.below(8); i < length; ++i) {
                    r->stroke(x + i, y, 20000);
                    places += {x + i, y}; // A pen that stays down can touch again where it rests.
                    if (action == Bump)
                        r->move(x, y + i);
                }
                if (action != Lose) {
                    r->lift();
                } else if (dice.below(10) < 7) {
                    r->leave();
                    QTest::qWait(std::array{0, 50, 300}[dice.below(3)]);
                }
                break;
            case Click:
            case RightClick:
                r->click(x, y, action == Click ? rig::Left : rig::Right);
                break;
            case Barrel:
            case LoseBarrel:
                r->hover(x, y);
                r->sideButton(true);
                if (action == Barrel)
                    r->sideButton(false);
                else
                    r->leave();
                break;
            case Leave:
                r->send({"pen up", "pen out", "pen frame"});
                break;
            case Focus:
                r->manage(std::array{"focus canvas", "focus palette", "focus none"}[dice.below(3)]);
                break;
            case Block:
                r->post("block 60");
                break;
            case MouseLeaves:
                r->send({QString("ptr motion %1 %2").arg(x).arg(y), QString("ptr button %1 1").arg(rig::Left)});
                QTest::qWait(10); // Xwayland drops a press that it handles together with the leave.
                r->send({"ptr leave"});
                r->hover(x, y);
                r->tap(x, y);
                r->send({QString("ptr enter %1 %2").arg(x).arg(y)});
                break;
            case Rest:
            case Parked: {
                const QPoint mouse(120 + dice.below(760), 120 + dice.below(560));
                const QString motion = QString("ptr motion %1 %2").arg(mouse.x()).arg(mouse.y());
                const QString press = QString("ptr button %1 1").arg(rig::Left), release = QString("ptr button %1 0").arg(rig::Left);
                places += mouse;
                r->lift(); // An earlier step can have left it down.
                if (action == Rest) {
                    r->hover(x, y);
                    r->rest(x, y);
                    r->rest(x, y, {motion, "", press, "", release}, 8);
                } else {
                    r->send({motion});
                    r->hover(x, y);
                    r->leave();
                    r->send({press});
                    QTest::qWait(dice.below(20));
                    r->send({release});
                }
                break;
            }
            }
        }
        return places;
    }

    // Sessions share one display, so each one starts with what the previous one left behind.
    void prepare() override
    {
        if (!r)
            RigTest::prepare();
    }

    void finish() override
    {
        if (!QTest::currentTestFailed())
            return;
        qInfo("The session was:\n%s", qUtf8Printable(played.join('\n')));
        RigTest::finish();
    }

private slots:
    void randomSessions_data()
    {
        const uint first = qEnvironmentVariableIntValue("BRIDGE_RIG_FIRST_SEED");
        const uint count = qEnvironmentVariable("BRIDGE_RIG_SEEDS", "3").toUInt();
        QTest::addColumn<uint>("seed");
        for (uint seed = first; seed < first + count; ++seed)
            QTest::addRow("seed %u", seed) << seed;
    }

    void randomSessions()
    {
        QFETCH(const uint, seed);
        Dice dice(seed);
        r->tell("palette 700 200 300 300");
        r->log();
        const QList<QPoint> places = play(dice);

        // Put both devices down properly, then use each once.
        for (const QString &tool : QStringList{"pen", "eraser"})
            r->send({tool + " in", tool + " up", tool + QString(" button %1 0").arg(rig::SideButton), tool + " frame",
                     tool + " out", tool + " frame"});
        r->send({"ptr enter 300 300"});
        QTest::qWait(300);
        r->focus("canvas");
        QStringList log = r->log();
        QCOMPARE(buttons(log), Released);
        QCOMPARE(r->manage("mask"), "mask 0");

        // Every click is one that was made, where it was made, and each press ends.
        for (const auto &[press, release] : {std::pair{"down", "up"}, {"rdown", "rup"}}) {
            int presses = 0;
            for (const QString &line : clicks(log)) {
                if (firstWord(line) != press)
                    continue;
                ++presses;
                const int x = line.section(' ', 2, 2).toInt(), y = line.section(' ', 3, 3).toInt();
                const auto near = [&](const QPoint &place) { return qAbs(x - place.x()) < 3 && qAbs(y - place.y()) < 2; };
                QVERIFY2(std::any_of(places.begin(), places.end(), near), qPrintable("Nobody made this click: " + line));
            }
            QVERIFY(presses <= Actions);
            QCOMPARE(presses, actions(log).count(release));
        }
        // The application always knows whether the pen is there.
        const QStringList pen = presence(log);
        QVERIFY(!pen.contains("packet without a pen"));
        for (int i = 1; i < pen.size(); ++i)
            QVERIFY(pen[i] != pen[i - 1]);

        // Wine drops the newest packets while the queue is full and says so in the next one. A blocked
        // application can lose the end of a stroke this way. The next stroke shows that this does not last.
        QVERIFY(!packets(log).isEmpty());
        if (!(packets(log).last().status & QueueError))
            QCOMPARE(packets(log).last().buttons, 0);
        r->click(300, 300);
        r->hover(400, 400);
        r->press(400, 400, 22222);
        r->lift();
        log = r->log();
        QCOMPARE(clicks(log), clickAt(300, 300) + clickAt(400, 400));
        QVERIFY(pressures(log).contains(22222));
        QCOMPARE(packets(log).last().buttons, 0);
        r->tell("close palette");
    }
};

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    QStringList arguments = application.arguments();
    QString wanted = arguments.value(1);
    if (wanted.startsWith('-'))
        wanted.clear();

    Ordinary ordinary;
    Switching switching;
    LostRelease lostRelease;
    StuckMouse stuckMouse;
    TitleBar titleBar;
    Desktop desktop;
    Frame frame;
    Windows windows;
    Busy busy;
    Eraser eraser;
    OriginalPath originalPath;
    Launcher launcher;
    Random random;
    int failed = 0;
    bool known = false;
    for (RigTest *test : std::initializer_list<RigTest *>{&ordinary, &switching, &lostRelease, &stuckMouse, &titleBar, &desktop, &frame, &windows, &busy, &eraser,
                                                          &originalPath, &launcher, &random}) {
        const QMetaObject *type = test->metaObject();
        const bool isClass = wanted == QLatin1String(type->className());
        if (!wanted.isEmpty() && !isClass && type->indexOfSlot(qPrintable(wanted.section(':', 0, 0) + "()")) < 0)
            continue;
        known = true;
        QStringList rest = arguments;
        if (isClass)
            rest.removeAt(1);
        failed += QTest::qExec(test, rest);
    }
    session.reset();
    if (!known)
        std::fprintf(stderr, "There is no test or class called %s.\n", qPrintable(wanted));
    return failed || !known;
}

#include "rig_test.moc"
