// Opt-in local Paint telemetry. The observer never sits in Paint's I/O path.
#pragma once

#include "runtime.h"

#include <QFile>

#include <optional>
#include <utility>
#include <vector>

namespace bridge::diagnostics {

QString folder(const Profile &profile);
QString logFile(const Profile &profile);
QString counters(const Profile &profile);
bool enabled(const Profile &profile);
/// Also starts observers for windows that are already open.
void setEnabled(const Profile &profile, bool on);
bool isPaint(const Profile &profile, qint64 pid);
/// Starts an observer process if logging is on. Never fails a launch.
void start(const Profile &profile, qint64 pid);
/// The observer process.
void watch(const Profile &profile, qint64 pid);

/// Named numbers in log order.
class Sample {
public:
    void set(const QByteArray &name, qint64 value);
    std::optional<qint64> find(const QByteArray &name) const;
    qint64 value(const QByteArray &name, qint64 fallback = 0) const { return find(name).value_or(fallback); }
    QByteArray text() const;

private:
    std::vector<std::pair<QByteArray, qint64>> fields;
};

/// Numbers of the driver, in the order of `enum bridge_counter` in wintab_shared.h.
extern const std::vector<QByteArray> DriverFields;

/// File name of the compiled probe, which changes with its source.
QString probeName();
/// Compiles it in a folder.
void buildProbe(const QString &folder, const QStringList &compiler, const QStringList &libraries, const CommandOptions &options);

/// One line of the probe. Anything else, such as Wine's own output, gives nothing.
std::optional<Sample> parseSample(const QByteArray &line);
/// One word for the state of a sample.
QByteArray summary(const Sample &sample, int driverRevision = 0);
std::optional<std::vector<quint32>> readCounters(const QString &path);
/// Revision of the mapped driver from its line in /proc/PID/maps. 0 is system Wine.
int driverRevision(const QByteArray &line);

/// A size-limited log with two backups, private to the user.
class Log {
public:
    explicit Log(const QString &path, qint64 limit = 512 * 1024);
    void write(const QByteArray &message);

private:
    void rotate();
    QFile file;
    qint64 limit;
};

} // namespace bridge::diagnostics
