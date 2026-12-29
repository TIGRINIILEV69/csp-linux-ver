#include "desktop.h"

#include "runtime.h"
#include "system.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace bridge {

namespace {

constexpr char PaintEntry[] = "csp-bridge-paint.desktop";
constexpr char DirectPaintEntry[] = "csp-paint-2.desktop";

struct Entry {
    QString file, name, arguments, extra;
    QString icon = "csp-bridge";
};

QString applications()
{
    return paths().data + "/applications";
}

void write(const Entry &entry, const QString &program)
{
    replaceFile(applications() + "/" + entry.file,
                QString("[Desktop Entry]\nType=Application\nTerminal=false\nName=%1\nIcon=%2\nExec=%3 %4\n%5\n")
                    .arg(entry.name, entry.icon, program, entry.arguments, entry.extra).toUtf8(), 0644);
}

/// Desktop caches. Missing tools and failures only delay the entries.
void refreshMenus()
{
    for (const QStringList &tool : {QStringList{"update-desktop-database", applications()}, {"kbuildsycoca6", "--noincremental"}}) {
        if (which(tool.first()).isEmpty())
            continue;
        try {
            command(tool, {.folder = {}, .seconds = 30});
        } catch (const Error &) {
        }
    }
}

void saveDefault(const QString &type, const QString &handler)
{
    command({"xdg-mime", "default", handler, type});
    if (defaultHandler(type) != handler)
        throw Error("Select CSP Bridge as your default handler for " + type + " in system settings.");
}

void requireXdg()
{
    if (which("xdg-mime").isEmpty())
        throw Error("Bridge needs xdg-utils for browser links and drawing files. " + installHint(Packages::DesktopTools));
}

/// Copies this program and its store module to the user's data folder.
QString installProgram()
{
    const QString folder = paths().root, target = folder + "/csp-bridge";
    const QString source = QCoreApplication::applicationFilePath();
    if (QFileInfo(source).canonicalFilePath() != QFileInfo(target).canonicalFilePath()) {
        makeFolder(folder);
        const QString module = "/csp-bridge-web.so", built = QFileInfo(source).path() + module;
        if (QFileInfo::exists(built))
            replaceFile(folder + module, readFile(built), 0755);
        else
            QFile::remove(folder + module);
        replaceFile(target, readFile(source), 0755);
    }
    const QString icons = paths().data + "/icons/hicolor/scalable/apps";
    makeFolder(icons);
    replaceFile(icons + "/csp-bridge.svg", resource("mark.svg"), 0644);
    return target;
}

/// Menu entries for the 2.0 apps with their own icons.
void writeDirectShortcuts(const QString &program)
{
    const Profile profile("2.0");
    const QString folder = QFileInfo(profile.prefix).path();
    const QString paintIcon = folder + "/CLIPStudioPaint.png", studioIcon = folder + "/CLIPStudio.png";
    for (const QString &file : {profile.paint, profile.studio, paintIcon, studioIcon})
        if (!QFileInfo(file).isFile())
            throw Error("Missing " + file);
    makeFolder(applications());
    write({DirectPaintEntry, "CLIP STUDIO PAINT 2.0", "paint %f",
           QString("Comment=Draw and paint with Clip Studio Paint 2.0.6\nStartupWMClass=clipstudiopaint.exe\n"
                   "Categories=Graphics;2DGraphics;RasterGraphics;\nKeywords=CSP;Drawing;Illustration;\nMimeType=%1;").arg(ClipType),
           paintIcon}, program + " --version 2.0");
    write({"csp-studio-2.desktop", "CLIP STUDIO 2.0", "studio",
           "Comment=Manage Clip Studio materials and account\nStartupWMClass=clipstudio.exe\n"
           "Categories=Graphics;2DGraphics;\nKeywords=CELSYS;Materials;", studioIcon}, program + " --version 2.0");
}

/// Up to 0.1.6 Bridge was a Python archive. The entries for the 2.0 apps started it through a script.
void replacePythonVersion(const QString &program)
{
    QFile entry(applications() + "/" + DirectPaintEntry);
    if (entry.open(QIODevice::ReadOnly) && entry.readAll().contains("/launch-csp")) {
        try {
            writeDirectShortcuts(program);
        } catch (const Error &) { // The 2.0 installation is gone, so these entries did not work before either.
        }
    }
    QFile::remove(paths().root + "/csp-bridge.pyz");
}

} // namespace

QString defaultHandler(const QString &type)
{
    return command({"xdg-mime", "query", "default", type}, {.folder = {}, .seconds = 10});
}

QString quoteExec(const QString &path)
{
    // Desktop Entry quoting is distinct from shell quoting.
    if (path.contains('\n') || path.contains('\r'))
        throw Error("A launcher path contains a line break.");
    QString text;
    for (const QChar c : path) {
        if (c == '%')
            text += '%';
        else if (c == '\\' || c == '"' || c == '$' || c == '`')
            text += '\\';
        text += c;
    }
    return '"' + text.replace("\\", "\\\\") + '"';
}

QString registerDesktop(bool replaceHandler)
{
    requireXdg();
    const QString oldLinks = defaultHandler(AssetsScheme), oldDrawings = defaultHandler(ClipType);
    const QString config = paths().config;
    makeFolder(config, true);
    makeFolder(applications());
    const QString program = quoteExec(installProgram()) + " --dialog";
    write({"csp-bridge.desktop", "CSP Bridge", "",
           QString("Categories=Graphics;2DGraphics;\nKeywords=Paint;CELSYS;Brushes;Assets;\n"
                   "StartupWMClass=csp-bridge\nActions=Assets;Paint;\n"
                   "\n[Desktop Action Assets]\nName=Browse Clip Studio Assets\nExec=%1 assets\n"
                   "\n[Desktop Action Paint]\nName=Launch Paint\nExec=%1 paint").arg(program)}, program);
    write({AssetsHandler, "CSP Bridge • Clip Studio Assets", "asset %u",
           QString("NoDisplay=true\nMimeType=%1;").arg(AssetsScheme)}, program);
    // The hidden file handler must not compete with Paint's own menu entry
    // for the running window. Without a shortcut Wine supplies its icon.
    write({PaintEntry, "Paint with CSP Bridge", "paint %f",
           QString("NoDisplay=true\nMimeType=%1;").arg(ClipType)}, program);
    replacePythonVersion(program);

    const QString types = paths().data + "/mime/packages";
    makeFolder(types);
    if (QDir(types).entryList({"*wine-extension-clip.xml"}).isEmpty()) {
        replaceFile(types + "/csp-bridge.xml",
                    QString("<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">"
                            "<mime-type type=\"%1\"><comment>Clip Studio Paint drawing</comment>"
                            "<glob pattern=\"*.clip\"/></mime-type></mime-info>\n").arg(ClipType).toUtf8(), 0644);
        if (!which("update-mime-database").isEmpty())
            command({"update-mime-database", QFileInfo(types).path()});
    }
    refreshMenus();

    if (QStringList{"", "wine-extension-clip.desktop", DirectPaintEntry}.contains(oldDrawings)) {
        if (!oldDrawings.isEmpty())
            replaceFile(config + "/previous-clip-handler", oldDrawings.toUtf8());
        saveDefault(ClipType, PaintEntry);
    }
    if (replaceHandler || QStringList{"", AssetsHandler, "wine-protocol-clipstudio.desktop"}.contains(oldLinks)) {
        if (!oldLinks.isEmpty() && oldLinks != AssetsHandler)
            replaceFile(config + "/previous-handler", oldLinks.toUtf8());
        saveDefault(AssetsScheme, AssetsHandler);
        return "Browser downloads enabled";
    }
    return "Kept your existing browser handler. Change it in the Assets tab if needed.";
}

QString addDirectShortcuts()
{
    requireXdg();
    writeDirectShortcuts(quoteExec(installProgram()) + " --dialog");
    refreshMenus();
    // This desktop already has a .clip type from Wine. Preserve other viewer choices.
    if (QStringList{"", "wine-extension-clip.desktop"}.contains(defaultHandler(ClipType)))
        saveDefault(ClipType, DirectPaintEntry);
    return "Added CLIP STUDIO PAINT 2.0 and CLIP STUDIO 2.0 to the application menu.";
}

QString unregisterDesktop()
{
    const Paths folders = paths();
    for (const Release &release : Releases)
        if (Profile(release.version).running())
            throw Error("Close Paint and Clip Studio before removing Bridge.");

    // First the handlers, or the desktop would choose one on its own.
    for (const auto &[type, own, saved] : {std::tuple{AssetsScheme, QStringList{AssetsHandler}, "/previous-handler"},
                                           {ClipType, QStringList{PaintEntry, DirectPaintEntry}, "/previous-clip-handler"}}) {
        QFile file(folders.config + saved);
        const QString previous = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
        if (!previous.isEmpty() && !own.contains(previous) && !which("xdg-mime").isEmpty() && own.contains(defaultHandler(type)))
            try {
                saveDefault(type, previous);
            } catch (const Error &) { // That program can be gone too.
            }
        file.remove();
    }
    for (const char *entry : {"csp-bridge.desktop", AssetsHandler, PaintEntry, DirectPaintEntry, "csp-studio-2.desktop"}) {
        QFile file(applications() + "/" + entry);
        // The 2.0 entries can be older than Bridge.
        if (file.open(QIODevice::ReadOnly) && file.readAll().contains("/csp-bridge"))
            file.remove();
    }
    QFile::remove(folders.data + "/mime/packages/csp-bridge.xml");
    QFile::remove(folders.data + "/icons/hicolor/scalable/apps/csp-bridge.svg");
    if (!which("update-mime-database").isEmpty() && QFileInfo(folders.data + "/mime").isDir())
        command({"update-mime-database", folders.data + "/mime"});
    refreshMenus();

    QDir(folders.root + "/runners").removeRecursively();
    QDir(folders.cache).removeRecursively();
    QFile::remove(folders.root + "/csp-bridge-web.so");
    QFile::remove(folders.root + "/csp-bridge");
    QStringList kept;
    for (const Release &release : Releases)
        if (const Profile profile(release.version); QFileInfo(profile.prefix).isDir())
            kept += profile.prefix;
    if (QFileInfo(folders.root + "/backups").isDir())
        kept += folders.root + "/backups";
    return kept.isEmpty() ? QString("CSP Bridge was removed.")
                          : "CSP Bridge was removed. These folders with your data remain:\n" + kept.join('\n');
}

} // namespace bridge
