// Shared by the offline tests: a private home with fake programs, and stand-ins for other processes.
#pragma once

#include "pendriver.h"
#include "runtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QNetworkProxy>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstring>

#if QT_VERSION < QT_VERSION_CHECK(6, 6, 0)
namespace QTest {
/// Later versions of Qt compare these themselves.
inline bool qCompare(const QString &actual, const char *expected, const char *actualText, const char *expectedText, const char *file, int line)
{
    return qCompare(actual, QString::fromUtf8(expected), actualText, expectedText, file, line);
}
inline bool qCompare(QStringView actual, const char *expected, const char *actualText, const char *expectedText, const char *file, int line)
{
    return qCompare(actual.toString(), expected, actualText, expectedText, file, line);
}
} // namespace QTest
#endif

namespace test {

inline constexpr char Link[] = "clipstudio://assets.clip-studio.com/materialdownload/1234567,a4a182a6d7-724b-9580-ab05-5df82bb949";
inline constexpr char Query[] = "?test=hello%2Btest%3D%3D&lang=en-us";
inline constexpr char LoginSharing[] = "/?commonparametertype[]=login_sharing&login_sharing_code=sample&login_sharing_valid_seconds=60";

/// PATH of the test run. The tests themselves see only fake programs.
inline const QString SystemPath = qEnvironmentVariable("PATH");

inline const bridge::Report Silent = [](const QString &) {};

/// Text of the error that a call throws, or "no error".
template <class Work> QString problem(Work work)
{
    try {
        work();
    } catch (const bridge::Error &error) {
        return error.text();
    }
    return "no error";
}

/// QCOMPARE for a part of a text.
#define COMPARE_PART(text, part) \
    do { \
        const QString whole = (text); \
        QVERIFY2(whole.contains(part), qUtf8Printable("Found: " + whole)); \
    } while (false)

/// Names of all entries, sorted.
inline QStringList entries(const QString &folder)
{
    return QDir(folder).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

inline int mode(const QString &path)
{
    struct stat info = {};
    return stat(QFile::encodeName(path).constData(), &info) ? -1 : info.st_mode & 0777;
}

/// A temporary home. The user's folders, programs and desktop are out of reach while it exists.
class Sandbox {
public:
    Sandbox()
    {
        umask(022);
        for (const char *name : {"DATA", "CACHE", "CONFIG", "STATE"})
            qputenv(QByteArray("XDG_") + name + "_HOME", path(QString(name).toLower()).toLocal8Bit());
        qputenv("HOME", home().toLocal8Bit());
        qputenv("PATH", path("usr/bin").toLocal8Bit());
        qputenv("CSP_BRIDGE_WINE_ROOT", path("usr").toLocal8Bit());
        qputenv("CSP_BRIDGE_OS_RELEASE", path("os-release").toLocal8Bit()); // An unknown distribution
        qputenv("CSP_BRIDGE_SYSFS", path("sys").toLocal8Bit());
        qputenv("CSP_BRIDGE_LIBWACOM", path("libwacom").toLocal8Bit());
        qputenv("LC_ALL", "C.UTF-8");
        for (const char *name : {"CSP_BRIDGE_XI2", "CSP_BRIDGE_SAVE", "CSP_BRIDGE_SYSTEM_WINE", "CSP_BRIDGE_WINTAB_COUNTERS", "WINEPREFIX", "DISPLAY",
                                 "WAYLAND_DISPLAY", "BRIDGE_TEST_PART", "BRIDGE_TEST_MAP", "BRIDGE_TEST_LATE_NAME"})
            qunsetenv(name);
        QDir().mkpath(path("usr/bin"));
        // Nothing listens there. A test that forgets a fake cannot reach the internet.
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 9));
    }

    QString home() const { return folder.path(); }
    QString path(const QString &name) const { return folder.filePath(name); }

    void write(const QString &name, const QByteArray &data = {}, int permissions = 0644) const
    {
        QDir().mkpath(QFileInfo(path(name)).path());
        QFile file(path(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || fchmod(file.handle(), permissions))
            qFatal("Cannot write %s", qPrintable(file.fileName()));
    }

    /// Creates the two applications of a release.
    void installApps(const bridge::Profile &profile) const
    {
        for (const QString &program : {profile.paint, profile.studio})
            write(QDir(home()).relativeFilePath(program));
    }

    /// A program that records its call and then runs some shell code.
    static QByteArray script(const QString &code)
    {
        return QString(R"sh(#!/bin/sh
PATH='%1'
input=$(readlink /proc/$$/fd/0) output=$(readlink /proc/$$/fd/1) errors=$(readlink /proc/$$/fd/2)
{ env; printf 'FOLDER=%s\nINPUT=%s\nOUTPUT=%s\nERRORS=%s\n' "$PWD" "$input" "$output" "$errors"; } > "$HOME/environment.${0##*/}"
line=$(printf '%s\037' "$0" "$@")
printf '%s\n' "$line" >> "$HOME/calls"
%2
)sh").arg(SystemPath, code).toUtf8();
    }

    /// Puts such a program in PATH.
    void fake(const QString &name, const QString &code = {}) const { write("usr/bin/" + name, script(code), 0755); }

    /// Wine with a version. "winepath" also works as a link to "wine", as in a private runner.
    void fakeWine(const QString &version = "wine-11.23", const QString &code = {}) const
    {
        const QString common = "case \"${0##*/} $1\" in winepath*) echo \"Z:$2\";; *--version) echo '" + version + "';; esac\n";
        for (const char *name : {"wine", "wineserver", "winepath"})
            fake(name, common + code);
    }

    /// A complete private Wine that runs the same fake programs, so that nothing has to be prepared for pens.
    void installPens() const
    {
        const QString folder = path("data/csp-bridge/runners/wine-11.23-r%1/").arg(bridge::pendriver::Revision);
        write(QDir(home()).relativeFilePath(folder + "lib/wine/x86_64-unix/winex11.so"));
        QDir().mkpath(folder + "bin");
        for (const char *name : {"wine", "wineserver", "winepath", "wineboot"})
            QFile::link(path("usr/bin/") + name, folder + "bin/" + name);
    }

    /// Arguments of all fake programs so far, such as "wine|reg|add".
    QStringList calls() const
    {
        QStringList result;
        for (const QStringList &call : records())
            result += QStringList(QFileInfo(call.first()).fileName() + '|' + call.mid(1).join('|'));
        return result;
    }

    /// Full path of the fake program that ran last.
    QString lastProgram() const { return records().value(records().size() - 1).value(0); }

    void forgetCalls() const { QFile::remove(path("calls")); }

    /// A variable in the last call of a fake program, or "unset".
    QString variable(const QString &program, const QString &name) const
    {
        for (const QByteArray &line : bridge::readFile(path("environment." + program)).split('\n'))
            if (line.startsWith(name.toUtf8() + '='))
                return QString::fromUtf8(line.mid(name.size() + 1));
        return "unset";
    }

private:
    QList<QStringList> records() const
    {
        QFile file(path("calls"));
        QList<QStringList> result;
        if (file.open(QIODevice::ReadOnly))
            for (const QString &line : QString::fromUtf8(file.readAll()).split("\x1f\n", Qt::SkipEmptyParts))
                result += line.split('\x1f');
        return result;
    }

    QTemporaryDir folder;
};

/// The test program also plays Paint, another Bridge that holds a lock, or an observer.
/// Call this first in main(). Returns true if the process was started for such a part.
inline bool playPart(int argc, char **argv)
{
    if (argc == 5 && !std::strcmp(argv[3], "_watch")) { // diagnostics::start() runs its own program.
        QFile file(qEnvironmentVariable("HOME") + "/watch");
        if (file.open(QIODevice::Append))
            file.write(QByteArray(argv[1]) + ' ' + argv[2] + ' ' + argv[3] + ' ' + argv[4] + '\n');
        return true;
    }
    const QByteArray part = qgetenv("BRIDGE_TEST_PART");
    if (part.isEmpty())
        return false;
    alarm(60); // In case the test dies first.
    if (part == "lock") {
        const int file = open(argv[1], O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (flock(file, (std::strcmp(argv[2], "shared") ? LOCK_EX : LOCK_SH) | LOCK_NB))
            return true;
    }
    const QByteArray mapped = qgetenv("BRIDGE_TEST_MAP"), name = qgetenv("BRIDGE_TEST_LATE_NAME");
    if (!mapped.isEmpty())
        mmap(nullptr, 1, PROT_READ, MAP_PRIVATE, open(mapped.constData(), O_RDONLY), 0);
    std::puts("ready");
    std::fflush(stdout);
    if (!name.isEmpty()) {
        usleep(300000);
        prctl(PR_SET_NAME, name.constData());
    }
    pause();
    return true;
}

/// A process that plays a part until this object goes away.
class Child {
public:
    explicit Child(const QString &part, const QStringList &arguments = {}, const QString &program = QCoreApplication::applicationFilePath(),
                   const QMap<QString, QString> &variables = {})
    {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("BRIDGE_TEST_PART", part);
        for (const auto &[name, value] : variables.asKeyValueRange())
            environment.insert(name, value);
        process.setProcessEnvironment(environment);
        process.start(program, arguments);
        ready = process.waitForStarted() && process.waitForReadyRead() && process.readLine() == "ready\n";
    }
    ~Child()
    {
        process.kill();
        process.waitForFinished();
    }
    qint64 pid() const { return process.processId(); }

    QProcess process;
    bool ready = false;
};

/// Starts a process that Linux shows under another name, with the prefix of a release.
inline std::unique_ptr<Child> startAs(const Sandbox &sandbox, const QString &name, const QString &prefix, const QStringList &arguments = {},
                                      QMap<QString, QString> variables = {})
{
    const QString program = sandbox.path("processes/" + name);
    QDir().mkpath(sandbox.path("processes"));
    QFile::link(QCoreApplication::applicationFilePath(), program);
    variables["WINEPREFIX"] = prefix;
    return std::make_unique<Child>("application", arguments, program, variables);
}

} // namespace test
