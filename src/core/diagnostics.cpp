#include "diagnostics.h"

#include "pendriver.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace bridge::diagnostics {

namespace {

const std::vector<QByteArray> ProbeFields{"reply_ms", "enabled", "focused", "focus_changes", "pen_id", "subscriptions",
                                          "motion", "pressure_samples", "peak", "redraw"};
/// A sample is worth a line if one of these changed.
const std::vector<QByteArray> Events{"motion", "focus_changes", "wine_motion", "pointer_down", "pointer_up",
                                     "recovered_down", "recovered_up", "lost_release", "mouse_recovered", "mouse_placed"};

using Signature = std::array<qint64, 3>;

void detach(const QString &program, const QStringList &arguments)
{
    QProcess process;
    isolate(process);
    process.setProcessEnvironment(programEnvironment());
    process.setProgram(program);
    process.setArguments(arguments);
    process.startDetached(); // Launching Paint must still succeed if monitoring is unavailable.
}

/// The probe of the private Wine, or one for the installed Wine that is compiled once.
QString probeProgram()
{
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        throw Error("no_display");
    const QString own = QFileInfo(pendriver::runner()).path() + "/" + probeName();
    if (QFileInfo(own).isFile())
        return own;
    if (which("wineg++").isEmpty())
        throw Error("no_tools");
    const QByteArray version = command({"wine", "--version"}).toUtf8();
    const QByteArray tag = QCryptographicHash::hash(resource("driver/probe.cpp") + version, QCryptographicHash::Sha256).toHex().left(16);
    const QString target = paths().cache + "/monitor-" + tag + ".exe.so";
    if (QFileInfo(target).isFile())
        return target;
    makeFolder(paths().cache, true);
    const QTemporaryDir work(paths().cache + "/probe-XXXXXX");
    try {
        buildProbe(work.path(), {"wineg++"}, {"-luser32"}, {.folder = work.path(), .seconds = 30});
    } catch (const Error &) { // The compiler's text can name folders. They stay out of the log.
        throw Error("compiler_failed");
    }
    // Unlike QFile::rename() this replaces the same probe from the observer of another release.
    if (std::rename(QFile::encodeName(work.filePath(probeName())).constData(), QFile::encodeName(target).constData()))
        throw Error("no_probe");
    return target;
}

void addResources(Sample &sample, qint64 pid)
{
    for (const QByteArray &line : processFile(pid, "status").split('\n'))
        for (const char *key : {"VmRSS", "Threads"})
            if (line.startsWith(QByteArray(key) + ':'))
                sample.set(key, line.simplified().split(' ').value(1).toLongLong());
}

/// Revision of the driver that Paint has loaded.
int loadedRevision(qint64 pid)
{
    // A newly spawned Wine loader can have its final process name before
    // winex11 is mapped. Wait in the observer only, never on the GUI thread.
    for (int attempt = 0; attempt < 50; ++attempt) {
        const QByteArray maps = processFile(pid, "maps");
        for (const QByteArray &line : maps.split('\n'))
            if (line.endsWith("/winex11.so"))
                return driverRevision(line);
        if (maps.isEmpty() || maps.contains("/winewayland.so")) // Gone, or it needs no driver.
            break;
        QThread::msleep(100);
    }
    return 0;
}

void observe(const Profile &profile, qint64 pid, Log &log)
{
    const QString counterFile = counters(profile) + "-" + QString::number(pid);
    const auto end = qScopeGuard([&] {
        QFile::remove(counterFile);
        log.write("stop pid=" + QByteArray::number(pid));
    });
    QProcess helper;
    try {
        const QString runner = pendriver::runner();
        const int revision = loadedRevision(pid);
        log.write("start pid=" + QByteArray::number(pid) + " release=" + profile.release.toUtf8()
                  + " driver_revision=" + QByteArray::number(revision));
        const QString probe = probeProgram();
        if (!isPaint(profile, pid) || !enabled(profile))
            return;
        isolate(helper);
        helper.setStandardOutputFile({});
        helper.setProcessEnvironment(profile.environment());
        helper.start(runner.isEmpty() ? QString("wine") : runner, {probe, QString::number(pid)});
        if (!helper.waitForStarted())
            throw Error("no_start");

        std::vector<quint32> previous;
        std::optional<Signature> last;
        QByteArray lastState;
        QElapsedTimer sinceSample, sinceLine;
        sinceSample.start();
        while (enabled(profile) && isPaint(profile, pid)) {
            if (!helper.canReadLine()) {
                if (helper.waitForReadyRead(1000))
                    continue;
                if (helper.state() == QProcess::NotRunning) {
                    log.write("monitor_exited");
                    break;
                }
                if (sinceSample.elapsed() > 10000) {
                    log.write("monitor_timeout");
                    break;
                }
                continue;
            }
            std::optional<Sample> sample = parseSample(helper.readLine(256));
            if (!sample)
                continue;
            sinceSample.restart();
            const auto current = readCounters(counterFile);
            for (size_t i = 0; current && i < current->size(); ++i) // Unsigned, so a wrapped counter still works.
                sample->set(DriverFields[i], (*current)[i] - (i < previous.size() ? previous[i] : 0));
            previous = current.value_or(std::vector<quint32>());
            const QByteArray state = summary(*sample, revision);
            const Signature signature{sample->value("pen_id"), sample->value("subscriptions"), sample->value("enabled")};
            if (signature != last || state != lastState || sample->value("reply_ms") > 100 || sinceLine.elapsed() >= 30000
                || std::any_of(Events.begin(), Events.end(), [&](const QByteArray &name) { return sample->value(name) != 0; })) {
                addResources(*sample, pid);
                log.write(state + ' ' + sample->text());
                last = signature;
                lastState = state;
                sinceLine.start();
            }
        }
    } catch (const Error &error) {
        const QByteArray reason = error.what();
        log.write("monitor_unavailable reason=" + (reason.contains(' ') ? "failed" : reason));
    }
    if (helper.state() != QProcess::NotRunning) {
        helper.terminate();
        if (!helper.waitForFinished(2000)) {
            helper.kill();
            helper.waitForFinished();
        }
    }
}

} // namespace

const std::vector<QByteArray> DriverFields{
    "wine_motion", "wine_pressure", "tip_down", "tip_up", "wintab_reads", "wintab_attach", "pointer_down", "pointer_up",
    "recovered_down", "recovered_up", "other_window_pressure", "lost_release", "mouse_recovered",
    "pen_in", "pen_out", "mouse_placed"};

QString folder(const Profile &profile)
{
    return paths().state + "/" + profile.version;
}

QString logFile(const Profile &profile)
{
    return folder(profile) + "/paint.log";
}

QString counters(const Profile &profile)
{
    return folder(profile) + "/wintab";
}

bool enabled(const Profile &profile)
{
    return QFileInfo(folder(profile) + "/enabled").isFile();
}

void setEnabled(const Profile &profile, bool on)
{
    const QString marker = folder(profile) + "/enabled";
    if (!on) {
        if (QFileInfo::exists(marker) && !QFile::remove(marker))
            throw Error("Cannot remove " + marker + ".");
        return;
    }
    makeFolder(folder(profile), true);
    replaceFile(marker, {});
    for (const qint64 pid : processes())
        if (isPaint(profile, pid))
            start(profile, pid);
}

bool isPaint(const Profile &profile, qint64 pid)
{
    return processFile(pid, "comm").trimmed().toLower() == "clipstudiopaint"
           && processFile(pid, "environ").split('\0').contains("WINEPREFIX=" + QFile::encodeName(profile.prefix));
}

void start(const Profile &profile, qint64 pid)
{
    if (enabled(profile))
        detach(QCoreApplication::applicationFilePath(), {"--version", profile.version, "_watch", QString::number(pid)});
}

void watch(const Profile &profile, qint64 pid)
{
    umask(077);
    // Wine may still be starting its loader when the launcher returns.
    for (int attempt = 0; !isPaint(profile, pid); ++attempt) {
        if (attempt == 50 || !enabled(profile) || !QFileInfo::exists("/proc/" + QString::number(pid)))
            return;
        QThread::msleep(100);
    }
    // A previous observer can take up to a second to see Paint close.
    FileLock lock;
    for (int attempt = 0; enabled(profile) && !(lock = FileLock::tryLock(folder(profile) + "/monitor.lock", FileLock::Exclusive)); ++attempt) {
        if (attempt == 25)
            return;
        QThread::msleep(100);
    }
    if (!isPaint(profile, pid) || !enabled(profile))
        return;
    Log log(logFile(profile));
    observe(profile, pid, log);
}

void Sample::set(const QByteArray &name, qint64 value)
{
    for (auto &field : fields)
        if (field.first == name) {
            field.second = value;
            return;
        }
    fields.emplace_back(name, value);
}

std::optional<qint64> Sample::find(const QByteArray &name) const
{
    for (const auto &field : fields)
        if (field.first == name)
            return field.second;
    return std::nullopt;
}

QByteArray Sample::text() const
{
    QByteArray result;
    for (const auto &[name, value] : fields)
        result += (result.isEmpty() ? "" : " ") + name + '=' + QByteArray::number(value);
    return result;
}

QString probeName()
{
    const QByteArray hash = QCryptographicHash::hash(resource("driver/probe.cpp"), QCryptographicHash::Sha256).toHex();
    return "monitor-" + hash.left(16) + ".exe.so";
}

void buildProbe(const QString &folder, const QStringList &compiler, const QStringList &libraries, const CommandOptions &options)
{
    replaceFile(folder + "/probe.cpp", resource("driver/probe.cpp"));
    command(compiler + QStringList{"-m64", "-O2", "-w", "probe.cpp", "-o", "monitor.exe", "-lXdamage", "-lXi", "-lX11"} + libraries, options);
    if (!QFile::rename(folder + "/monitor.exe.so", folder + "/" + probeName()))
        throw Error("Cannot rename the probe.");
}

std::optional<Sample> parseSample(const QByteArray &line)
{
    // Discard ALL incidental Wine/terminal output. No window titles or paths.
    const QList<QByteArray> words = line.simplified().split(' ');
    if (words.size() != qsizetype(ProbeFields.size()))
        return std::nullopt;
    Sample sample;
    for (qsizetype i = 0; i < words.size(); ++i) {
        bool number = false;
        const qint64 value = words[i].toLongLong(&number);
        if (!number || value < -2 || value > 1LL << 31)
            return std::nullopt;
        sample.set(ProbeFields[i], value);
    }
    return sample;
}

QByteArray summary(const Sample &sample, int driverRevision)
{
    const qint64 pressure = sample.value("pressure_samples");
    if (sample.value("reply_ms") == -2)
        return "window_timeout";
    if (sample.value("reply_ms") == -1)
        return "no_window";
    if (!sample.value("focused"))
        return "background";
    if (sample.value("pen_id") < 0)
        return "no_stylus";
    if (pressure && driverRevision < 3 && sample.value("subscriptions") == 0)
        return "pressure_without_subscription";
    if (pressure && sample.find("wine_pressure") == 0)
        return sample.value("other_window_pressure") >= pressure ? "other_window_input" : "pressure_missing_in_wine";
    if (pressure && sample.value("redraw") == 0)
        return "pressure_without_redraw";
    return sample.value("motion") ? "pen_activity" : "responsive";
}

std::optional<std::vector<quint32>> readCounters(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray data = file.read(4 * DriverFields.size() + 1);
    const size_t count = data.size() / 4;
    // Sizes written by the driver revisions so far.
    if (data.size() % 4
        || !(count == 6 || count == 8 || count == 10 || count == 11 || count == 13 || count == DriverFields.size()))
        return std::nullopt;
    std::vector<quint32> values(count);
    std::memcpy(values.data(), data.constData(), data.size());
    return values;
}

int driverRevision(const QByteArray &line)
{
    if (!line.contains("/csp-bridge/runners/"))
        return 0;
    static const QRegularExpression name("/(?:wintab|wine)-[0-9.]+-r([0-9]+)[-/]");
    const auto match = name.match(QString::fromUtf8(line));
    return match.hasMatch() ? match.captured(1).toInt() : 1;
}

Log::Log(const QString &path, qint64 limit) : file(path), limit(limit)
{
    makeFolder(QFileInfo(path).path(), true);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append) || fchmod(file.handle(), 0600))
        throw Error("Cannot write " + path + ". " + file.errorString());
}

void Log::write(const QByteArray &message)
{
    char time[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(time, sizeof(time), "%Y-%m-%dT%H:%M:%S%z", std::localtime(&now));
    const QByteArray line = QByteArray(time) + ' ' + message + '\n';
    if (file.size() + line.size() >= limit)
        rotate();
    file.write(line);
    file.flush();
}

void Log::rotate()
{
    const QString path = file.fileName();
    file.close();
    QFile::remove(path + ".2");
    QFile::rename(path + ".1", path + ".2");
    QFile::rename(path, path + ".1");
    file.setFileName(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        fchmod(file.handle(), 0600);
}

} // namespace bridge::diagnostics
