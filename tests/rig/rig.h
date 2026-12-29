// Simulated pen display: a tiny Wayland compositor, real Xwayland, real Wine.
//
// Nothing here touches the desktop session. The compositor uses a private
// XDG_RUNTIME_DIR, Xwayland picks its own display number and Wine gets its own
// prefix. See docs/TESTING.md.
#pragma once

#include "common.h"

#include <QProcess>
#include <QTemporaryDir>

#include <optional>

namespace rig {

// Linux input codes
inline constexpr int Left = 0x110, Right = 0x111, SideButton = 0x14c;

/// This file marks a CELSYS folder in a Wine prefix as one of the tests.
inline constexpr char FakeMark[] = "made-by-csp-bridge-tests";

/// A helper program with line-based input and output. It stops together with this object.
class Process {
public:
    explicit Process(const QStringList &arguments, const QProcessEnvironment &environment,
                     const QString &errorFile = QProcess::nullDevice());
    ~Process();

    void send(const QString &line);

    /// All lines up to and including one that starts with an expected answer. Throws bridge::Error if none comes.
    QStringList until(const QStringList &answers, int seconds = 30);

private:
    QProcess child;
};

/// What the tests of one run share: the private runner in BRIDGE_RIG_WINE and a Wine prefix.
/// BRIDGE_RIG_PREFIX reuses a prefix. Otherwise a temporary one is created. Wine stops together with this object.
class Session {
public:
    Session();
    ~Session();

    void stopWine() const;

    const QString wine;
    QString prefix;

private:
    const QTemporaryDir folder;
    bridge::FileLock lock;
};

struct Options {
    bool workaround = true;  // CSP_BRIDGE_XI2
    bool windowed = false;  // use the Paint 2.0 title bar workaround
    bool desktop = false;   // use Paint’s main window class and common Save As dialogue
    bool ownFrame = false;  // draw the title bar and the frame in the client area, as Paint does
    bool application = true; // start the test application
};

/// One display, one window manager and the test application.
///
/// Only the constructor throws. If a helper stops answering later, the current test fails and the rig ignores the
/// rest of it. So a test needs no error handling and still cannot pass.
class Rig {
public:
    Rig(const QString &wine, const QString &prefix, const Options &options = {});

    /// Sends compositor commands in one flush, like one frame of a real compositor.
    void send(const QStringList &commands);

    /// Sends a command to the window manager and returns its answer.
    QString manage(const QString &command);
    void waitForManager(const QString &answer, int seconds);
    void focus(const QString &window);

    /// Sends a command to the application and waits until it is done.
    void tell(const QString &command);
    /// The same without waiting. Use waitForApplication("done") later.
    void post(const QString &command);
    QStringList waitForApplication(const QString &answer, int seconds = 30);

    /// What the application received since the previous call. The last line is its state.
    QStringList log();

    // Whole gestures, with the event order KWin and Mutter use.
    void hover(int x, int y, const QString &tool = "pen");
    void press(int x, int y, int pressure = 30000, const QString &tool = "pen");
    void stroke(int x, int y, int pressure = 30000, const QString &tool = "pen");
    void lift(const QString &tool = "pen");
    void leave(const QString &tool = "pen");
    void tap(int x, int y, const QString &tool = "pen");
    void sideButton(bool down);
    /// The pen lies on the tablet at this place and reports small movements, while the other commands run in between.
    void rest(int x, int y, const QStringList &others = {}, int reports = 60);
    void move(int x, int y);
    void click(int x, int y, int button = Left);

    /// For other programs on this display.
    QProcessEnvironment environment;
    /// The latest log, to explain a failed test.
    QStringList received;

private:
    QStringList ask(Process &process, const QString &command, const QStringList &answers, int seconds = 30);

    // In the order in which they start. They stop in reverse.
    const QTemporaryDir folder;
    std::optional<Process> compositor, server, manager, application;
};

} // namespace rig
