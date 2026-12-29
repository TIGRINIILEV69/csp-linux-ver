// Shared basics: errors, folders, files and external commands.
#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>
#include <stdexcept>

class QProcess;

namespace bridge {

/// A problem the user can read and act on.
class Error : public std::runtime_error {
public:
    explicit Error(const QString &text) : std::runtime_error(text.toStdString()) {}
    QString text() const { return QString::fromUtf8(what()); }
};

/// Receives progress messages of a long operation.
using Report = std::function<void(const QString &)>;

/// The user's folders. Read from the environment at each call, so tests can redirect them.
struct Paths {
    QString home;
    QString data;   // XDG data folder
    QString root;   // installed launcher, runners, prefixes and backups
    QString cache;
    QString config;
    QString state;
};
Paths paths();

/// The variables for other programs. The embedded browser adds its own to ours, so main() saves them first.
QProcessEnvironment programEnvironment();
void saveEnvironment();

struct CommandOptions {
    QProcessEnvironment environment = programEnvironment();
    QString folder;
    int seconds = 60;
    bool background = false; // Leaves the processor to other programs.
    /// Receives the number of lines in the output so far, about once a second and at the end.
    std::function<void(qint64 lines)> progress = {};
};

/// Throws Error if QThread::requestInterruption() was called for this thread.
void stopIfCancelled();

/// Runs a program and returns up to 64 KiB of its trimmed output.
/// Throws Error if it is missing, fails, takes too long or is cancelled.
QString command(const QStringList &arguments, const CommandOptions &options = {});

/// Connects a process to nothing and keeps our open files from it. The embedded browser has many.
void isolate(QProcess &process);

/// Full path of a program in PATH, or an empty string.
QString which(const QString &program);

/// Whole content of a file. Throws Error if it cannot be read.
QByteArray readFile(const QString &path);

/// Writes a file completely or leaves the old one.
void replaceFile(const QString &path, const QByteArray &data, int mode = 0600);

/// Creates a folder and its parents. New ones are private to the user if asked.
void makeFolder(const QString &path, bool isPrivate = false);

/// Lower-case SHA-256 of a file, or an empty array if it cannot be read.
QByteArray sha256(const QString &path);

/// A file built into the program, such as "mark.svg" or "driver/probe.cpp".
QByteArray resource(const QString &name);
QStringList resources(const QString &folder);

/// Holds an flock(2) on a file. Older versions of Bridge use the same files.
class FileLock {
public:
    enum Mode { Shared, Exclusive };
    /// Returns an unlocked object if someone else has the lock.
    static FileLock tryLock(const QString &path, Mode mode);
    FileLock() = default;
    FileLock(FileLock &&other) noexcept;
    FileLock &operator=(FileLock &&other) noexcept;
    ~FileLock();
    explicit operator bool() const { return descriptor >= 0; }

private:
    int descriptor = -1;
};

/// Fields of a running process. Empty if it is gone or belongs to someone else.
QByteArray processFile(qint64 pid, const char *name);
QList<qint64> processes();

} // namespace bridge
