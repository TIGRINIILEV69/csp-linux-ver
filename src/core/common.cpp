#include "common.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace bridge {

namespace {

constexpr qint64 OutputLimit = 65536;

std::optional<QProcessEnvironment> savedEnvironment;

QString folder(const char *variable, const QString &fallback)
{
    const QString value = qEnvironmentVariable(variable);
    return value.isEmpty() ? QDir::homePath() + fallback : value;
}

/// Runs in a new process. QProcess can close our files itself, but Qt 6.4 has no such option, and 6.8 then hides that a
/// program did not start.
void keepFiles()
{
    syscall(SYS_close_range, 3, ~0U, 4 /* CLOSE_RANGE_CLOEXEC */);
}

/// The end of a file. Long logs have their reason there.
QString tail(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    file.seek(std::max<qint64>(0, file.size() - OutputLimit));
    return QString::fromUtf8(file.readAll()).trimmed();
}

} // namespace

Paths paths()
{
    const QString data = folder("XDG_DATA_HOME", "/.local/share");
    return {QDir::homePath(), data, data + "/csp-bridge", folder("XDG_CACHE_HOME", "/.cache") + "/csp-bridge",
            folder("XDG_CONFIG_HOME", "/.config") + "/csp-bridge", folder("XDG_STATE_HOME", "/.local/state") + "/csp-bridge"};
}

QProcessEnvironment programEnvironment()
{
    return savedEnvironment.value_or(QProcessEnvironment::systemEnvironment());
}

void saveEnvironment()
{
    savedEnvironment = QProcessEnvironment::systemEnvironment();
}

void isolate(QProcess &process)
{
    process.setChildProcessModifier(keepFiles);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
}

void stopIfCancelled()
{
    if (QThread::currentThread()->isInterruptionRequested())
        throw Error("Cancelled.");
}

QString command(const QStringList &arguments, const CommandOptions &options)
{
    const QString name = QFileInfo(arguments.first()).fileName();
    // Wine background services can inherit a pipe and keep it open after the
    // installer exits. Regular temporary files have no such wait.
    QTemporaryFile output, errors;
    if (!output.open() || !errors.open())
        throw Error("Cannot create a temporary file. Check the free space in " + QDir::tempPath() + ".");
    QProcess process;
    isolate(process);
    if (options.background)
        process.setChildProcessModifier([] {
            keepFiles();
            setpriority(PRIO_PROCESS, 0, 10);
        });
    process.setProgram(arguments.first());
    process.setArguments(arguments.mid(1));
    process.setProcessEnvironment(options.environment);
    process.setWorkingDirectory(options.folder);
    process.setStandardOutputFile(output.fileName());
    process.setStandardErrorFile(errors.fileName());
    process.start();
    if (!process.waitForStarted())
        throw Error("Cannot run " + name + ". " + process.errorString());
    QFile log(output.fileName());
    const bool counting = options.progress && log.open(QIODevice::ReadOnly);
    qint64 lines = 0;
    const auto count = [&] {
        for (QByteArray part; counting && !(part = log.read(1 << 20)).isEmpty();)
            lines += part.count('\n');
        if (counting)
            options.progress(lines);
    };
    QElapsedTimer clock;
    clock.start();
    while (!process.waitForFinished(1000)) {
        if (clock.elapsed() >= options.seconds * 1000LL) {
            process.kill();
            process.waitForFinished();
            throw Error(name + " timed out. Check for an open dialogue.");
        }
        if (QThread::currentThread()->isInterruptionRequested()) {
            process.terminate(); // make ends its compilers.
            if (!process.waitForFinished(10000))
                process.kill();
            process.waitForFinished();
            stopIfCancelled();
        }
        count();
    }
    count();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
        QString text = tail(errors.fileName());
        if (text.isEmpty())
            text = tail(output.fileName());
        // make and configure end with a summary. The cause comes earlier.
        static const QRegularExpression cause("^.*\\berror: .*$", QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch found = cause.match(text);
        const QString reason = (found.hasMatch() ? found.captured() : text.section('\n', -1)).trimmed().left(250);
        throw Error(QString("%1 exited with code %2. %3")
                        .arg(name)
                        .arg(process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1)
                        .arg(reason.isEmpty() ? "Check your installation and try again." : reason));
    }
    QFile file(output.fileName());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(OutputLimit)).trimmed() : QString();
}

QString which(const QString &program)
{
    return QStandardPaths::findExecutable(program);
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error("Cannot read " + path + ". " + file.errorString());
    return file.readAll();
}

void replaceFile(const QString &path, const QByteArray &data, int mode)
{
    QSaveFile file(path);
    // commit() would undo fchmod(). Qt keeps the octal digits of a mode in four bits each.
    const auto permissions = QFile::Permissions::fromInt((mode & 0700) << 6 | (mode & 0070) << 1 | (mode & 0007));
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(permissions) || file.write(data) != data.size()
        || !file.commit())
        throw Error("Cannot write " + path + ". " + file.errorString());
}

void makeFolder(const QString &path, bool isPrivate)
{
    if (QFileInfo(path).isDir())
        return;
    const auto permissions = isPrivate ? QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner : QFile::Permissions();
    const QString parent = QFileInfo(path).path();
    if (parent != path)
        makeFolder(parent);
    if (!(isPrivate ? QDir().mkdir(path, permissions) : QDir().mkdir(path)) && !QFileInfo(path).isDir())
        throw Error("Cannot create the folder " + path + ".");
}

QByteArray sha256(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result().toHex() : QByteArray();
}

QByteArray resource(const QString &name)
{
    return readFile(":/" + name);
}

QStringList resources(const QString &folder)
{
    return QDir(":/" + folder).entryList(QDir::Files, QDir::Name);
}

FileLock FileLock::tryLock(const QString &path, Mode mode)
{
    FileLock lock;
    lock.descriptor = open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (lock.descriptor < 0)
        throw Error("Cannot open " + path + ". " + qt_error_string());
    if (flock(lock.descriptor, (mode == Exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        close(lock.descriptor);
        lock.descriptor = -1;
    }
    return lock;
}

FileLock::FileLock(FileLock &&other) noexcept : descriptor(std::exchange(other.descriptor, -1)) {}

FileLock &FileLock::operator=(FileLock &&other) noexcept
{
    std::swap(descriptor, other.descriptor);
    return *this;
}

FileLock::~FileLock()
{
    if (descriptor >= 0)
        close(descriptor);
}

QByteArray processFile(qint64 pid, const char *name)
{
    QFile file(QString("/proc/%1/%2").arg(pid).arg(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QList<qint64> processes()
{
    QList<qint64> result;
    for (const QString &name : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false;
        const qint64 pid = name.toLongLong(&number);
        if (number)
            result.append(pid);
    }
    return result;
}

} // namespace bridge
