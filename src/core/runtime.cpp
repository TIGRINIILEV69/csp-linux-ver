#include "runtime.h"

#include "diagnostics.h"
#include "pendriver.h"
#include "system.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>

#include <algorithm>

namespace bridge {

namespace {

constexpr char Installer206[] = "eda9635af9308ea38a2287d4936d360b0e2222aeaac41c1807c43c2b682a3c4c";
constexpr qint64 GiB = 1024LL * 1024 * 1024;
constexpr char Overrides[] = "winemenubuilder.exe,mscoree=;concrt140,msvcp140,msvcp140_1,msvcp140_2,"
                             "msvcp140_atomic_wait,msvcp140_codecvt_ids,vcruntime140,vcruntime140_1=n,b";
struct Gecko {
    const char *arch, *bits, *folder, *sha256;
};
constexpr Gecko GeckoPackages[] = {
    {"x86", "32", "syswow64", "26cecc47706b091908f7f814bddb074c61beb8063318e9efc5a7f789857793d6"},
    {"x86_64", "64", "system32", "e590b7d988a32d6aa4cf1d8aa3aa3d33766fdd4cf4c89c2dcc2095ecb28d066f"},
};

const Release *findRelease(const QString &version)
{
    for (const Release &release : Releases)
        if (version == QLatin1String(release.version))
            return &release;
    return nullptr;
}

/// Lower-case last part of a Unix or Windows path.
QByteArray baseName(const QByteArray &path)
{
    return path.mid(std::max(path.lastIndexOf('/'), path.lastIndexOf('\\')) + 1).toLower();
}

bool isClipStudio(const QByteArray &name)
{
    return name.startsWith("clipstudio") || name.startsWith("csp_") || name.startsWith("setup.exe");
}

} // namespace

QString selectedRelease()
{
    QFile file(paths().config + "/active");
    if (file.open(QIODevice::ReadOnly)) {
        const QString version = QString::fromUtf8(file.readAll()).trimmed();
        if (findRelease(version))
            return version;
    }
    for (const Release &release : Releases)
        if (Profile(release.version).ready())
            return release.version;
    return "2.0";
}

void selectRelease(const QString &version)
{
    if (!findRelease(version))
        throw Error("Unknown Clip Studio release");
    makeFolder(paths().config, true);
    replaceFile(paths().config + "/active", version.toUtf8());
}

QString fetch(const QUrl &url, const QByteArray &digest, const Report &report)
{
    const QString name = url.fileName();
    const QString target = paths().cache + "/" + name;
    makeFolder(paths().cache, true);
    if (!digest.isEmpty() && sha256(target) == digest)
        return target;
    report("Downloading " + name);

    QSaveFile file(target); // Discarded unless committed.
    if (!file.open(QIODevice::WriteOnly))
        throw Error("Cannot write " + target + ". " + file.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QNetworkAccessManager network;
    QNetworkRequest request(url);
    // The vendors serve these files directly. A redirect would hide a change of address.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setTransferTimeout(60000);
    const std::unique_ptr<QNetworkReply> reply(network.get(request));

    QString problem, progress;
    qint64 size = 0, received = 0;
    const auto read = [&] {
        size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        const QByteArray data = reply->readAll();
        received += data.size();
        hash.addData(data);
        if (received > 2 * GiB)
            problem = "Unexpected installer size.";
        else if (file.write(data) != data.size())
            problem = "Cannot write " + target + ". " + file.errorString();
        if (!problem.isEmpty()) {
            reply->abort();
            return;
        }
        const QString now = size > 0 ? QString("%1%").arg(100 * received / size) : QString("%1 MiB").arg(received >> 20);
        if (now != progress)
            report("Downloading " + name + "  ·  " + now);
        progress = now;
    };
    QEventLoop loop;
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, read);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer patrol;
    QObject::connect(&patrol, &QTimer::timeout, &loop, [&] {
        if (QThread::currentThread()->isInterruptionRequested())
            reply->abort();
    });
    patrol.start(250);
    if (!reply->isFinished())
        loop.exec();
    stopIfCancelled();
    if (problem.isEmpty() && reply->bytesAvailable())
        read();

    if (!problem.isEmpty())
        throw Error(problem);
    if (reply->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid())
        throw Error("The vendor changed its download address. Check the official downloads page.");
    if ((size > 0 && received != size) || (reply->error() == QNetworkReply::NoError && !digest.isEmpty() && hash.result().toHex() != digest))
        throw Error("Download verification failed for " + name + ".");
    if (reply->error() != QNetworkReply::NoError)
        throw Error("Cannot download " + name + ". " + reply->errorString());
    if (!file.commit())
        throw Error("Cannot write " + target + ". " + file.errorString());
    return target;
}

Profile::Profile(const QString &version) : version(version)
{
    const Release *known = findRelease(version);
    if (!known)
        throw Error("Unknown Clip Studio release");
    release = known->number;
    // Adopt the original 2.0 installation without moving or copying it.
    prefix = version == "2.0" ? paths().home + "/.local/share/csp-2.0/prefix" : paths().root + "/prefixes/" + version;
    drive = prefix + "/drive_c";
    const QString base = drive + "/Program Files/CELSYS/CLIP STUDIO 1.5";
    paint = base + "/CLIP STUDIO PAINT/CLIPStudioPaint.exe";
    studio = base + "/CLIP STUDIO/CLIPStudio.exe";
    backups = paths().root + "/backups/" + version;
    marker = prefix + "/.bridge-installing";
}

bool Profile::ready() const
{
    return QFileInfo(paint).isFile() && QFileInfo(studio).isFile() && !QFileInfo::exists(marker);
}

QProcessEnvironment Profile::environment() const
{
    QProcessEnvironment result = programEnvironment();
    result.insert("WINEPREFIX", prefix);
    result.insert("WINEDLLOVERRIDES", Overrides);
    result.insert("WINEDEBUG", "-all");
    return result;
}

void Profile::requireWine() const
{
    for (const char *tool : {"wine", "wineserver", "winepath"})
        if (which(pendriver::program(tool)).isEmpty())
            throw Error(QString("Missing %1. %2").arg(tool, installHint(Packages::Wine)));
}

void Profile::requireSameWine() const
{
    const QString server = pendriver::program("wineserver");
    const bool own = server != "wineserver";
    const QByteArray expected = "WINEPREFIX=" + QFile::encodeName(prefix);
    for (const qint64 pid : processes()) {
        if (!processFile(pid, "comm").startsWith("wineserver") || !processFile(pid, "environ").split('\0').contains(expected))
            continue;
        const QString program = QFile::symLinkTarget(QString("/proc/%1/exe").arg(pid));
        if (own ? program != QFileInfo(server).canonicalFilePath() : program.startsWith(QFileInfo(paths().root).canonicalFilePath() + "/runners/wine-"))
            throw Error("Bridge has updated its Wine. Close Paint and Clip Studio, wait a few seconds and start them again.");
    }
}

qint64 Profile::start(const QString &action, const QString &argument) const
{
    makeFolder(paths().config, true);
    const FileLock lock = FileLock::tryLock(paths().config + "/" + version + ".lock", FileLock::Shared);
    if (!lock)
        throw Error("This installation is busy. Please try again shortly.");
    if (action == "asset")
        materialId(argument);
    else if (action != "paint" && action != "studio")
        throw Error("Unknown application");
    if (!ready())
        throw Error("Install Clip Studio " + release + " first.");
    requireWine();
    requireSameWine();

    const bool isPaint = action == "paint";
    const QString program = isPaint ? paint : studio;
    const QString runner = isPaint ? pendriver::runner() : QString();
    QStringList arguments{program};
    if (action == "asset") {
        arguments += {"-url", argument};
    } else if (isPaint && !argument.isEmpty()) {
        const QString drawing = QFileInfo(argument).canonicalFilePath();
        if (drawing.isEmpty())
            throw Error("Cannot find " + argument + ".");
        const QString winepath = runner.isEmpty() ? pendriver::program("winepath") : QFileInfo(runner).path() + "/winepath";
        arguments += command({winepath, "-w", drawing}, {.environment = environment(), .folder = {}});
    }
    // No shell, no URL in diagnostic files, no inherited terminal.
    QProcessEnvironment variables = environment();
    if (!runner.isEmpty() && !variables.contains("CSP_BRIDGE_XI2"))
        variables.insert("CSP_BRIDGE_XI2", "1");
    if (isPaint && !runner.isEmpty() && variables.value("CSP_BRIDGE_SAVE") != "0")
        variables.insert("CSP_BRIDGE_SAVE", "1");
    else
        variables.remove("CSP_BRIDGE_SAVE");
    const bool windowed = isPaint && version == "2.0" && !runner.isEmpty()
                          && variables.value("CSP_BRIDGE_WINDOWED") != "0";
    if (windowed)
        variables.insert("CSP_BRIDGE_WINDOWED", "1");
    else
        variables.remove("CSP_BRIDGE_WINDOWED");
    const QString helper = QFileInfo(runner).path() + "/paint-window.exe.so";
    const bool restore = windowed && QFileInfo(helper).isFile()
                         && std::ranges::none_of(processes(), [&](qint64 id) { return diagnostics::isPaint(*this, id); });
    const bool logging = isPaint && diagnostics::enabled(*this);
    if (logging && !runner.isEmpty())
        variables.insert("CSP_BRIDGE_WINTAB_COUNTERS", diagnostics::counters(*this));

    QProcess process;
    isolate(process);
    process.setProgram(runner.isEmpty() ? pendriver::program("wine") : runner);
    process.setArguments(arguments);
    process.setWorkingDirectory(QFileInfo(program).path());
    process.setProcessEnvironment(variables);
    qint64 pid = 0;
    if (!process.startDetached(&pid))
        throw Error("Cannot start Wine. " + process.errorString());
    if (restore) {
        QProcess window;
        isolate(window);
        window.setProcessEnvironment(environment());
        window.setProgram(runner);
        window.setArguments({helper, "--windowed"});
        window.startDetached();
    }
    if (logging)
        diagnostics::start(*this, pid);
    return pid;
}

bool Profile::running() const
{
    const QByteArray expected = "WINEPREFIX=" + QFile::encodeName(prefix);
    for (const qint64 pid : processes()) {
        // A new process is called "wine" for half a second or more. Its arguments
        // name the application until Wine clears them, so look at both.
        const QByteArray name = processFile(pid, "comm").trimmed().toLower();
        bool match = isClipStudio(name);
        if (!match && name.startsWith("wine"))
            for (const QByteArray &argument : processFile(pid, "cmdline").split('\0').mid(0, 2))
                match = match || isClipStudio(baseName(argument));
        if (match && processFile(pid, "environ").split('\0').contains(expected))
            return true;
    }
    return false;
}

FileLock Profile::maintenance() const
{
    makeFolder(paths().config, true);
    FileLock lock = FileLock::tryLock(paths().config + "/" + version + ".lock", FileLock::Exclusive);
    if (!lock)
        throw Error("This installation is busy. Please try again shortly.");
    if (running())
        throw Error("Close Paint and Clip Studio before changing this installation.");
    return lock;
}

void Profile::install(const Report &report, const QString &localInstaller) const
{
    requireWine();
    const FileLock lock = maintenance();
    if (ready())
        throw Error("Already installed. Use Repair instead.");
    makeFolder(prefix, true);
    // A finished installer can be followed by a failed configuration. Do not run it twice.
    const bool installed = QFileInfo(marker).isFile() && readFile(marker) == "installed"
                           && QFileInfo(paint).isFile() && QFileInfo(studio).isFile();
    if (installed)
        configureHtml(report);
    else
        runInstaller(report, localInstaller);
    configure(report);
}

void Profile::repair(const Report &report) const
{
    requireWine();
    const FileLock lock = maintenance();
    if (!ready())
        throw Error("Finish installation before repairing it.");
    configureHtml(report);
    configure(report);
}

void Profile::runInstaller(const Report &report, const QString &localInstaller) const
{
    if (QStorageInfo(prefix).bytesAvailable() < 4 * GiB)
        throw Error("Free at least 4 GiB before installation.");
    const QString code = QString(release).remove('.');
    const QString name = "CSP_" + code + "w_setup.exe";
    QString installer;
    if (localInstaller.isEmpty()) {
        installer = fetch(QUrl("https://vd.clipstudio.net/clipcontent/paint/app/" + code + "/" + name),
                          code == "206" ? Installer206 : QByteArray(), report);
    } else {
        installer = QFileInfo(localInstaller).canonicalFilePath();
        if (installer.isEmpty())
            throw Error("Cannot find " + localInstaller + ".");
        if (QFileInfo(installer).fileName().compare(name, Qt::CaseInsensitive))
            throw Error("Select " + name + " for this profile.");
    }
    replaceFile(marker, "installing");
    if (!QFileInfo::exists(prefix + "/system.reg")) {
        report("Creating a separate Wine environment");
        QProcessEnvironment first = environment();
        first.insert("WINEDLLOVERRIDES", "winemenubuilder.exe,mscoree,mshtml=");
        command({pendriver::program("wineboot"), "-i"}, {.environment = first, .folder = {}, .seconds = 180});
    }
    configureHtml(report);
    report("Installing Clip Studio " + release + " and its bundled components");
    QStringList arguments{pendriver::program("wine"), installer};
    if (version == "2.0")
        arguments += {"/L1033", "/S", "/v/qn REBOOT=ReallySuppress"};
    command(arguments, {.environment = environment(), .folder = {}, .seconds = 1800});
    replaceFile(marker, "installed");
}

void Profile::configure(const Report &report) const
{
    if (!QFileInfo(paint).isFile() || !QFileInfo(studio).isFile())
        throw Error("Setup did not finish. Use the default installation folder and retry.");
    report("Applying application compatibility settings");
    for (const QString &program : {paint, studio})
        command({pendriver::program("wine"), "reg", "add", "HKCU\\Software\\Wine\\AppDefaults\\" + QFileInfo(program).fileName(), "/v", "Version",
                 "/t", "REG_SZ", "/d", "win81", "/f"}, {.environment = environment(), .folder = {}});
    // Wine keeps the registry in memory until its last program has ended. Paint crashes without these settings.
    try {
        command({pendriver::program("wineserver"), "-w"}, {.environment = environment(), .folder = {}, .seconds = 30});
    } catch (const Error &) { // Something else still runs there. Wine saves its registry from time to time as well.
    }
    QFile::remove(marker);
    selectRelease(version);
    report("Clip Studio " + release + " is ready");
}

void Profile::configureHtml(const Report &report) const
{
    const CommandOptions options{.environment = environment(), .folder = {}};
    const QString wine = pendriver::program("wine");
    const QString shared = wine == "wine" ? pendriver::wineRoot() : QFileInfo(wine).path() + "/..";
    for (const Gecko &gecko : GeckoPackages) {
        const QString tag = QString("wine-gecko-2.47.4-") + gecko.arch;
        if (QFileInfo::exists(drive + "/" + tag + "/xul.dll")) {
            command({wine, "reg", "add", "HKLM\\Software\\Wine\\MSHTML\\2.47.4", "/v", "GeckoPath", "/d", "C:\\" + tag, "/f",
                     QString("/reg:") + gecko.bits}, options);
        } else if (!QFileInfo::exists(shared + "/share/wine/gecko/" + tag + "/xul.dll")) {
            const QString package = fetch(QUrl("https://dl.winehq.org/wine/wine-gecko/2.47.4/" + tag + ".msi"), gecko.sha256, report);
            report(QString("Installing Wine Gecko (%1)").arg(gecko.arch));
            command({wine, "msiexec", "/i", package, "/qn"}, {.environment = environment(), .folder = {}, .seconds = 240});
        }
        report(QString("Registering HTML support (%1)").arg(gecko.arch));
        command({wine, QString("C:\\windows\\%1\\regsvr32.exe").arg(gecko.folder), "/s", "mshtml.dll"}, options);
    }
}

} // namespace bridge
