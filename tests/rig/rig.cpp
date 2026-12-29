#include "rig.h"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTest>
#include <QThread>

#include <algorithm>

using bridge::Error;

namespace rig {

namespace {

constexpr char Tools[] = RIG_TOOLS "/";

QString temporary(const QString &name)
{
    return QDir::tempPath() + "/" + name + "-XXXXXX";
}

/// Nothing of the user's session, so that a test cannot reach it.
QProcessEnvironment cleanEnvironment(const QString &home)
{
    QProcessEnvironment result;
    result.insert("PATH", qEnvironmentVariable("PATH"));
    result.insert("HOME", home);
    result.insert("LANG", "C.UTF-8");
    return result;
}

void addWine(QProcessEnvironment &environment, const QString &prefix)
{
    environment.insert("WINEPREFIX", prefix);
    environment.insert("WINEDEBUG", "-all");
    environment.insert("WINEDLLOVERRIDES", "winemenubuilder.exe,mscoree,mshtml=");
}

} // namespace

Process::Process(const QStringList &arguments, const QProcessEnvironment &environment, const QString &errorFile)
{
    child.setProcessEnvironment(environment);
    child.setStandardErrorFile(errorFile);
    child.start(arguments.first(), arguments.mid(1));
    if (!child.waitForStarted())
        throw Error("Cannot start " + arguments.first() + ". " + child.errorString());
}

Process::~Process()
{
    child.terminate();
    if (!child.waitForFinished(5000)) {
        child.kill();
        child.waitForFinished();
    }
}

void Process::send(const QString &line)
{
    child.write(line.toUtf8() + '\n');
    child.waitForBytesWritten();
}

QStringList Process::until(const QStringList &answers, int seconds)
{
    const QDeadlineTimer end(seconds * 1000);
    QStringList seen;
    for (;;) {
        while (!child.canReadLine())
            if (!child.waitForReadyRead(int(end.remainingTime())))
                throw Error(QString("No \"%1\" from %2. It sent: %3")
                                .arg(answers.join("\" or \""), child.program(), seen.mid(seen.size() - 20).join(" | ")));
        seen += QString::fromUtf8(child.readLine()).trimmed();
        if (std::any_of(answers.begin(), answers.end(), [&](const QString &answer) { return seen.last().startsWith(answer); }))
            return seen;
    }
}

Session::Session()
    : wine(QFileInfo(qEnvironmentVariable("BRIDGE_RIG_WINE")).absoluteFilePath()),
      prefix(qEnvironmentVariable("BRIDGE_RIG_PREFIX")), folder(temporary("csp-rig-prefix"))
{
    if (!folder.isValid())
        throw Error("Cannot create a temporary folder. " + folder.errorString());
    if (prefix.isEmpty()) {
        prefix = folder.filePath("prefix");
        QProcessEnvironment environment = cleanEnvironment(folder.path());
        addWine(environment, prefix);
        // Wine keeps the desktop that it creates here for some seconds. It has no display, and an application that
        // joins it hangs.
        const auto stop = qScopeGuard([this] { stopWine(); });
        bridge::command({wine, "wineboot", "-i"}, {.environment = environment, .folder = {}, .seconds = 180});
    }
    // The tests stop Wine and delete the fake Paint. That must never happen to a real one.
    const QString apps = prefix + "/drive_c/Program Files/CELSYS";
    if (QFileInfo::exists(apps) && !QFileInfo::exists(apps + "/" + FakeMark))
        throw Error("BRIDGE_RIG_PREFIX has Clip Studio in it. Use a prefix that is only for tests.");
    // A prefix has one desktop. Test programs that run at the same time have to take turns with it.
    while (!(lock = bridge::FileLock::tryLock(prefix + "/.rig.lock", bridge::FileLock::Exclusive)))
        QThread::msleep(100);
}

Session::~Session()
{
    if (lock)
        stopWine();
}

void Session::stopWine() const
{
    QProcessEnvironment environment = cleanEnvironment(folder.path());
    addWine(environment, prefix);
    QProcess process;
    process.setProcessEnvironment(environment);
    process.start(QFileInfo(wine).path() + "/wineserver", {"-k"});
    process.waitForFinished();
}

Rig::Rig(const QString &wine, const QString &prefix, const Options &options) : folder(temporary("csp-rig"))
{
    if (!folder.isValid())
        throw Error("Cannot create a temporary folder. " + folder.errorString());
    environment = cleanEnvironment(folder.path());
    environment.insert("XDG_RUNTIME_DIR", folder.path());
    compositor.emplace(QStringList{Tools + QString("compositor"), "rig"}, environment);
    compositor->until({"ready"});

    QProcessEnvironment wayland = environment;
    wayland.insert("WAYLAND_DISPLAY", "rig");
    const QString errors = folder.filePath("xwayland.log");
    server.emplace(QStringList{"Xwayland", "-displayfd", "1", "-shm", "-geometry", "1920x1080", "-noreset", "-ac"}, wayland, errors);
    try {
        environment.insert("DISPLAY", ":" + server->until({""}).last());
    } catch (const Error &) {
        throw Error("Xwayland did not start: " + QString::fromUtf8(bridge::readFile(errors)).right(500));
    }
    manager.emplace(QStringList{Tools + QString("wm")}, environment);
    manager->until({"ready"});

    addWine(environment, prefix);
    environment.insert("CSP_BRIDGE_XI2", options.workaround ? "1" : "0");
    if (options.windowed)
        environment.insert("CSP_BRIDGE_WINDOWED", "1");
    if (options.ownFrame)
        environment.insert("RIG_OWN_FRAME", "1");
    if (options.desktop) {
        manage("panel"); // Wine reads the work area when it starts.
        environment.insert("CSP_BRIDGE_SAVE", "1");
    }
    if (!options.application)
        return;
    application.emplace(QStringList{wine, Tools + QString("canvas.exe.so")}, environment);
    application->until({"ready"}, 60);
    send({"sleep 100"});
    log();
}

QStringList Rig::ask(Process &process, const QString &command, const QStringList &answers, int seconds)
{
    if (QTest::currentTestFailed())
        return {};
    try {
        if (!command.isEmpty())
            process.send(command);
        return process.until(answers, seconds);
    } catch (const Error &error) {
        QTest::qFail(error.what(), __FILE__, __LINE__);
        return {};
    }
}

void Rig::send(const QStringList &commands)
{
    const QString line = commands.join("; ");
    if (ask(*compositor, line, {"ok", "error"}).contains("error"))
        QTest::qFail(qPrintable("The compositor rejected " + line), __FILE__, __LINE__);
}

QString Rig::manage(const QString &command)
{
    const QStringList lines = ask(*manager, command, {"ok", "error", "mask", "look"});
    return lines.isEmpty() ? QString() : lines.last();
}

void Rig::waitForManager(const QString &answer, int seconds)
{
    ask(*manager, {}, {answer}, seconds);
}

void Rig::focus(const QString &window)
{
    if (manage("focus " + window) == "error")
        QTest::qFail(qPrintable("No window " + window), __FILE__, __LINE__);
    QTest::qWait(150);
}

void Rig::tell(const QString &command)
{
    ask(*application, command, {"done"});
}

void Rig::post(const QString &command)
{
    application->send(command);
}

QStringList Rig::waitForApplication(const QString &answer, int seconds)
{
    return ask(*application, {}, {answer}, seconds);
}

QStringList Rig::log()
{
    QTest::qWait(120);
    received = ask(*application, "state", {"state"});
    waitForApplication("done");
    received.removeAll("done");
    return received;
}

// QTest::qWait() runs the event loop. That also empties the pipes of the helpers, so they never block on their output.

void Rig::hover(int x, int y, const QString &tool)
{
    send({tool + " in", tool + QString(" motion %1 %2").arg(x).arg(y), tool + " tilt 12 -7", tool + " frame"});
    send({tool + QString(" motion %1 %2").arg(x + 1).arg(y), tool + " frame"});
    QTest::qWait(10);
}

void Rig::press(int x, int y, int pressure, const QString &tool)
{
    send({tool + QString(" motion %1 %2").arg(x).arg(y), tool + " down", tool + QString(" pressure %1").arg(pressure), tool + " frame"});
}

void Rig::stroke(int x, int y, int pressure, const QString &tool)
{
    send({tool + QString(" motion %1 %2").arg(x).arg(y), tool + QString(" pressure %1").arg(pressure), tool + " frame"});
    QTest::qWait(8);
}

void Rig::lift(const QString &tool)
{
    send({tool + " up", tool + " pressure 0", tool + " frame"});
}

void Rig::leave(const QString &tool)
{
    send({tool + " out", tool + " frame"});
}

void Rig::tap(int x, int y, const QString &tool)
{
    press(x, y, 30000, tool);
    lift(tool);
}

void Rig::sideButton(bool down)
{
    send({QString("pen button %1 %2").arg(SideButton).arg(int(down)), "pen frame"});
}

void Rig::rest(int x, int y, const QStringList &others, int reports)
{
    for (int i = 0; i < qMax(reports, int(others.size())); ++i) {
        send({QString("pen motion %1 %2").arg(x + i % 3).arg(y + i % 2), "pen frame"});
        QTest::qWait(4);
        if (!others.value(i).isEmpty())
            send({others[i]});
    }
}

void Rig::move(int x, int y)
{
    send({QString("ptr motion %1 %2").arg(x).arg(y)});
}

void Rig::click(int x, int y, int button)
{
    move(x, y);
    send({QString("ptr button %1 1").arg(button)});
    send({QString("ptr button %1 0").arg(button)});
}

} // namespace rig
