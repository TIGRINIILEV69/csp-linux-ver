// Menu entries, the handlers of links and drawings, and the installed copy of the program.
#include "desktop.h"
#include "support.h"

#include <QStandardPaths>
#include <QXmlStreamReader>

using namespace bridge;
using namespace test;

namespace {

constexpr char Links[] = "x-scheme-handler/clipstudio";
constexpr char Drawings[] = "application/x-wine-extension-clip";

/// Splits an Exec key by the rules of the Desktop Entry Specification: first the escapes of any string, then the quotes.
QStringList decodeExec(const QString &value)
{
    QString text;
    for (qsizetype i = 0; i < value.size(); ++i)
        text += value[i] == '\\' ? value[++i] : value[i];
    QStringList result;
    QString word;
    bool quoted = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == '"')
            quoted = !quoted;
        else if (quoted && (text[i] == '\\' || text[i] == '%'))
            word += text[++i];
        else if (!quoted && text[i] == ' ')
            result += std::exchange(word, {});
        else
            word += text[i];
    }
    result += word;
    result.removeAll("");
    return result;
}

} // namespace

class DesktopTest : public QObject {
    Q_OBJECT

    std::unique_ptr<Sandbox> sandbox;

    QString read(const QString &path) { return QString::fromUtf8(readFile(path)); }
    QString entry(const QString &name) { return read(paths().data + "/applications/" + name); }

    /// Keeps the default handlers in files.
    void fakeXdgMime()
    {
        sandbox->fake("xdg-mime",
                      "file=\"$HOME/default.${3##*/}\"\n"
                      "case $1 in query) cat \"$file\" 2> /dev/null;; default) printf '%s\\n' \"$2\" > \"$file\";; esac\nexit 0");
    }
    void setDefault(const QString &type, const QString &handler)
    {
        if (!handler.isEmpty())
            sandbox->write("default." + type.section('/', -1), handler.toUtf8() + '\n');
    }

private slots:
    void init()
    {
        sandbox = std::make_unique<Sandbox>();
        fakeXdgMime();
    }

    void quotedPaths_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("quoted");
        QTest::newRow("plain") << "/opt/csp-bridge" << "\"/opt/csp-bridge\"";
        QTest::newRow("space") << "/my apps/x" << "\"/my apps/x\"";
        QTest::newRow("quote") << "/a\"b" << "\"/a\\\\\"b\"";
        QTest::newRow("dollar") << "/a$b" << "\"/a\\\\$b\"";
        QTest::newRow("backtick") << "/a`b" << "\"/a\\\\`b\"";
        QTest::newRow("backslash") << "/a\\b" << "\"/a\\\\\\\\b\"";
        QTest::newRow("percent") << "/a%f" << "\"/a%%f\"";
        QTest::newRow("all") << "/Mia's \"$%f` \\n é" << "\"/Mia's \\\\\"\\\\$%%f\\\\` \\\\\\\\n é\"";
    }
    void quotedPaths()
    {
        QFETCH(QString, path);
        QTEST(quoteExec(path), "quoted");
        QCOMPARE(decodeExec(quoteExec(path) + " --dialog"), QStringList({path, "--dialog"}));
    }

    void lineBreaksAreRefused()
    {
        for (const char *path : {"/a\nb", "/a\rb"})
            QCOMPARE(problem([&] { quoteExec(path); }), "A launcher path contains a line break.");
    }

    void menuEntries()
    {
        QCOMPARE(registerDesktop(), "Browser downloads enabled");
        const QString start = '"' + sandbox->path("data/csp-bridge/csp-bridge") + "\" --dialog";
        QCOMPARE(entries(sandbox->path("data/applications")),
                 QStringList({"csp-bridge-assets.desktop", "csp-bridge-paint.desktop", "csp-bridge.desktop"}));
        QCOMPARE(entry("csp-bridge.desktop"),
                 "[Desktop Entry]\nType=Application\nTerminal=false\nName=CSP Bridge\nIcon=csp-bridge\nExec=" + start
                     + " \nCategories=Graphics;2DGraphics;\nKeywords=Paint;CELSYS;Brushes;Assets;\nStartupWMClass=csp-bridge\n"
                       "Actions=Assets;Paint;\n\n[Desktop Action Assets]\nName=Browse Clip Studio Assets\nExec="
                     + start + " assets\n\n[Desktop Action Paint]\nName=Launch Paint\nExec=" + start + " paint\n");
        QCOMPARE(entry("csp-bridge-assets.desktop"),
                 "[Desktop Entry]\nType=Application\nTerminal=false\nName=CSP Bridge • Clip Studio Assets\nIcon=csp-bridge\nExec=" + start
                     + " asset %u\nNoDisplay=true\nMimeType=x-scheme-handler/clipstudio;\n");
        QCOMPARE(entry("csp-bridge-paint.desktop"),
                 "[Desktop Entry]\nType=Application\nTerminal=false\nName=Paint with CSP Bridge\nIcon=csp-bridge\nExec=" + start
                     + " paint %f\nNoDisplay=true\nMimeType=application/x-wine-extension-clip;\n");
        QCOMPARE(readFile(sandbox->path("data/icons/hicolor/scalable/apps/csp-bridge.svg")), resource("mark.svg"));
        for (const char *name : {"applications/csp-bridge.desktop", "icons/hicolor/scalable/apps/csp-bridge.svg"})
            QCOMPARE(mode(sandbox->path("data/") + name), 0644);
    }

    void entriesAreValid_data()
    {
        QTest::addColumn<QString>("folder");
        QTest::newRow("usual") << "data";
        QTest::newRow("odd") << "my \"data\" $HOME %f %1 `x` \\n";
    }
    void entriesAreValid()
    {
        QFETCH(QString, folder);
        const Profile profile("2.0");
        sandbox->installApps(profile);
        for (const char *name : {"CLIPStudioPaint.png", "CLIPStudio.png"})
            sandbox->write(QString(".local/share/csp-2.0/") + name);
        qputenv("XDG_DATA_HOME", sandbox->path(folder).toUtf8());
        registerDesktop();
        addDirectShortcuts();
        const QString paintClass = "StartupWMClass=clipstudiopaint.exe";
        QVERIFY(entry("csp-paint-2.desktop").contains(paintClass));
        QVERIFY(!entry("csp-bridge-paint.desktop").contains(paintClass));
        const QDir applications(sandbox->path(folder) + "/applications");
        QCOMPARE(applications.entryList(QDir::Files).size(), 5);
        const QString validator = QStandardPaths::findExecutable("desktop-file-validate", SystemPath.split(':'));
        int commands = 0;
        for (const QFileInfo &file : applications.entryInfoList(QDir::Files)) {
            for (const QString &line : read(file.filePath()).split('\n'))
                if (line.startsWith("Exec=")) {
                    ++commands;
                    QCOMPARE(decodeExec(line.mid(5)).mid(0, 2),
                             QStringList({sandbox->path(folder) + "/csp-bridge/csp-bridge", "--dialog"}));
                }
            if (!validator.isEmpty())
                QCOMPARE(problem([&] { command({validator, "--no-hints", file.filePath()}); }), "no error");
        }
        QCOMPARE(commands, 7);
        if (validator.isEmpty())
            QSKIP("Install desktop-file-utils to validate the entries.");
    }

    void linkHandler_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<bool>("replace");
        QTest::addColumn<bool>("taken");
        QTest::addColumn<QString>("saved");
        QTest::newRow("none") << "" << false << true << "";
        QTest::newRow("Wine") << "wine-protocol-clipstudio.desktop" << false << true << "wine-protocol-clipstudio.desktop";
        QTest::newRow("Bridge") << "csp-bridge-assets.desktop" << false << true << "";
        QTest::newRow("Bridge again") << "csp-bridge-assets.desktop" << true << true << "";
        QTest::newRow("custom") << "custom.desktop" << false << false << "";
        QTest::newRow("custom replaced") << "custom.desktop" << true << true << "custom.desktop";
    }
    void linkHandler()
    {
        QFETCH(QString, before);
        QFETCH(bool, replace);
        QFETCH(bool, taken);
        QFETCH(QString, saved);
        setDefault(Links, before);
        QCOMPARE(defaultHandler(AssetsScheme), before);
        QCOMPARE(registerDesktop(replace),
                 taken ? "Browser downloads enabled" : "Kept your existing browser handler. Change it in the Assets tab if needed.");
        QCOMPARE(defaultHandler(AssetsScheme), taken ? "csp-bridge-assets.desktop" : before);
        const QString file = sandbox->path("config/csp-bridge/previous-handler");
        QCOMPARE(QFileInfo::exists(file) ? read(file) : QString(), saved);
        QCOMPARE(sandbox->calls().contains(QString("xdg-mime|default|csp-bridge-assets.desktop|") + Links), taken);
        QCOMPARE(entries(sandbox->path("data/applications")).size(), 3);
    }

    void drawingHandler_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("saved");
        const QString own = "csp-bridge-paint.desktop";
        QTest::newRow("none") << "" << own << "";
        QTest::newRow("Wine") << "wine-extension-clip.desktop" << own << "wine-extension-clip.desktop";
        QTest::newRow("direct shortcut") << "csp-paint-2.desktop" << own << "csp-paint-2.desktop";
        QTest::newRow("viewer") << "viewer.desktop" << "viewer.desktop" << "";
        QTest::newRow("Bridge") << own << own << "";
    }
    void drawingHandler()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(QString, saved);
        setDefault(Drawings, before);
        setDefault(Links, "custom.desktop");
        registerDesktop();
        QCOMPARE(defaultHandler(ClipType), after);
        const QString file = sandbox->path("config/csp-bridge/previous-clip-handler");
        QCOMPARE(QFileInfo::exists(file) ? read(file) : QString(), saved);
    }

    void handlerThatDoesNotStick()
    {
        sandbox->fake("xdg-mime", "[ $1 = default ] || echo other.desktop");
        QCOMPARE(problem([] { registerDesktop(true); }),
                 "Select CSP Bridge as your default handler for x-scheme-handler/clipstudio in system settings.");
    }

    void unknownHandlerIsNotReplaced()
    {
        // "No answer" must not look like "no handler".
        sandbox->fake("xdg-mime", "exit 4");
        const QString error = "xdg-mime exited with code 4. Check your installation and try again.";
        QCOMPARE(problem([] { defaultHandler(AssetsScheme); }), error);
        QCOMPARE(problem([] { registerDesktop(); }), error);
        QVERIFY(!sandbox->calls().join('\n').contains("xdg-mime|default"));
        QVERIFY(!QFileInfo::exists(sandbox->path("data")));
    }

    void missingXdgUtils()
    {
        QFile::remove(sandbox->path("usr/bin/xdg-mime"));
        QCOMPARE(problem([] { registerDesktop(); }), "Bridge needs xdg-utils for browser links and drawing files. Install xdg-utils using your distribution’s package manager.");
        QCOMPARE(problem([] { addDirectShortcuts(); }), "Bridge needs xdg-utils for browser links and drawing files. Install xdg-utils using your distribution’s package manager.");
        QVERIFY(!QFileInfo::exists(sandbox->path("data")));
    }

    void removal_data()
    {
        QTest::addColumn<QString>("links");
        QTest::addColumn<QString>("drawings");
        QTest::newRow("nothing before") << "" << "";
        QTest::newRow("Wine's entries") << "wine-protocol-clipstudio.desktop" << "wine-extension-clip.desktop";
    }
    void removal()
    {
        QFETCH(QString, links);
        QFETCH(QString, drawings);
        setDefault(Links, links);
        setDefault(Drawings, drawings);
        const Profile old("2.0"), next("4.0");
        sandbox->installApps(next);
        registerDesktop();
        for (const char *file : {"runners/wine-11.23-r14/bin/wine", "backups/4.0/a/x"})
            sandbox->write(QString("data/csp-bridge/") + file);
        sandbox->write("cache/csp-bridge/wine-11.23.tar.xz");
        sandbox->write("data/applications/csp-paint-2.desktop", "Exec=/other/tool"); // Someone else made this one.
        selectRelease("4.0");

        QCOMPARE(unregisterDesktop(), "CSP Bridge was removed. These folders with your data remain:\n" + next.prefix + '\n'
                                          + sandbox->path("data/csp-bridge/backups"));
        QVERIFY(next.ready());
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList({"backups", "prefixes"}));
        QCOMPARE(entries(sandbox->path("data/applications")), QStringList("csp-paint-2.desktop"));
        QCOMPARE(entries(sandbox->path("data/icons/hicolor/scalable/apps")), QStringList());
        QCOMPARE(entries(sandbox->path("data/mime/packages")), QStringList());
        QVERIFY(!QFileInfo::exists(sandbox->path("cache/csp-bridge")));
        QCOMPARE(defaultHandler(Links), links.isEmpty() ? QString("csp-bridge-assets.desktop") : links); // A name without a file is ignored.
        QCOMPARE(defaultHandler(Drawings), drawings.isEmpty() ? QString("csp-bridge-paint.desktop") : drawings);
        QCOMPARE(unregisterDesktop().section('\n', 0, 0), "CSP Bridge was removed. These folders with your data remain:"); // Twice is fine.
    }

    void removalKeepsALaterChoice()
    {
        setDefault(Links, "wine-protocol-clipstudio.desktop");
        registerDesktop();
        setDefault(Links, "browser.desktop");
        QCOMPARE(unregisterDesktop(), "CSP Bridge was removed.");
        QCOMPARE(defaultHandler(Links), "browser.desktop");
    }

    void removalWaitsForPaint()
    {
        registerDesktop();
        const auto paint = startAs(*sandbox, "CLIPStudioPaint.exe", Profile("3.0").prefix);
        QVERIFY(paint->ready);
        QCOMPARE(problem([] { unregisterDesktop(); }), "Close Paint and Clip Studio before removing Bridge.");
        QVERIFY(QFileInfo::exists(sandbox->path("data/csp-bridge/csp-bridge")));
    }

    void drawingType()
    {
        sandbox->fake("update-mime-database");
        registerDesktop();
        const QString file = sandbox->path("data/mime/packages/csp-bridge.xml");
        QXmlStreamReader xml(readFile(file));
        QVERIFY(xml.readNextStartElement() && xml.name() == u"mime-info");
        QCOMPARE(xml.namespaceUri(), "http://www.freedesktop.org/standards/shared-mime-info");
        QVERIFY(xml.readNextStartElement() && xml.name() == u"mime-type");
        QCOMPARE(xml.attributes().value("type"), Drawings);
        QVERIFY(xml.readNextStartElement() && xml.name() == u"comment");
        QCOMPARE(xml.readElementText(), "Clip Studio Paint drawing");
        QVERIFY(xml.readNextStartElement() && xml.name() == u"glob");
        QCOMPARE(xml.attributes().value("pattern"), "*.clip");
        while (!xml.atEnd())
            xml.readNext();
        QVERIFY(!xml.hasError());
        QVERIFY(sandbox->calls().contains("update-mime-database|" + sandbox->path("data/mime")));
    }

    void drawingTypeOfWineIsEnough()
    {
        sandbox->fake("update-mime-database");
        sandbox->write("data/mime/packages/x-wine-extension-clip.xml", "<mime-info/>");
        registerDesktop();
        QCOMPARE(entries(sandbox->path("data/mime/packages")), QStringList("x-wine-extension-clip.xml"));
        QVERIFY(sandbox->calls().filter("update-mime-database").isEmpty());
    }

    void menusAreRefreshed()
    {
        // A broken cache tool only delays the entries.
        sandbox->fake("update-desktop-database", "exit 1");
        sandbox->fake("kbuildsycoca6");
        QCOMPARE(registerDesktop(), "Browser downloads enabled");
        const QStringList calls = sandbox->calls();
        const qsizetype refreshed = calls.indexOf("update-desktop-database|" + sandbox->path("data/applications"));
        QVERIFY(refreshed >= 0);
        QCOMPARE(calls.value(refreshed + 1), "kbuildsycoca6|--noincremental");
        QVERIFY(calls.indexOf(QString("xdg-mime|default|csp-bridge-assets.desktop|") + Links) > refreshed);
    }

    void installedProgram()
    {
        registerDesktop();
        const QString installed = sandbox->path("data/csp-bridge/csp-bridge");
        QCOMPARE(sha256(installed), sha256(QCoreApplication::applicationFilePath()));
        QCOMPARE(mode(installed), 0755);
        // A store module of an earlier version must not stay next to a program without one.
        sandbox->write("data/csp-bridge/csp-bridge-web.so", "old");
        registerDesktop();
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList("csp-bridge"));
    }

    void upgradeFromThePythonVersion_data()
    {
        QTest::addColumn<QString>("entryBefore");
        QTest::addColumn<bool>("installed");
        QTest::addColumn<bool>("replaced");
        const QString old = "[Desktop Entry]\nExec=\"/home/me/.local/share/csp-2.0/launch-csp\" paint %f\n";
        QTest::newRow("shortcuts of the old script") << old << true << true;
        QTest::newRow("without the 2.0 apps") << old << false << false;
        QTest::newRow("own entry of the user") << "[Desktop Entry]\nExec=my-paint %f\n" << true << false;
        QTest::newRow("no shortcuts") << "" << true << false;
    }
    void upgradeFromThePythonVersion()
    {
        QFETCH(QString, entryBefore);
        QFETCH(bool, installed);
        QFETCH(bool, replaced);
        if (installed)
            sandbox->installApps(Profile("2.0"));
        for (const char *name : {"CLIPStudioPaint.png", "CLIPStudio.png"})
            sandbox->write(QString(".local/share/csp-2.0/") + name);
        if (!entryBefore.isEmpty())
            sandbox->write("data/applications/csp-paint-2.desktop", entryBefore.toUtf8());
        sandbox->write("data/csp-bridge/csp-bridge.pyz", "old");
        sandbox->write("data/csp-bridge/backups/2.0/one/CELSYS/test.sut", "keep");
        registerDesktop();
        QCOMPARE(entries(sandbox->path("data/csp-bridge")), QStringList({"backups", "csp-bridge"}));
        const QString file = sandbox->path("data/applications/csp-paint-2.desktop");
        const QString after = QFileInfo::exists(file) ? read(file) : QString();
        if (replaced)
            COMPARE_PART(after, "\nExec=\"" + sandbox->path("data/csp-bridge/csp-bridge") + "\" --dialog --version 2.0 paint %f\n");
        else
            QCOMPARE(after, entryBefore);
        QCOMPARE(QFileInfo::exists(sandbox->path("data/applications/csp-studio-2.desktop")), replaced);
    }

    void directShortcuts_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("none") << "" << "csp-paint-2.desktop";
        QTest::newRow("Wine") << "wine-extension-clip.desktop" << "csp-paint-2.desktop";
        QTest::newRow("viewer") << "viewer.desktop" << "viewer.desktop";
        QTest::newRow("Bridge") << "csp-bridge-paint.desktop" << "csp-bridge-paint.desktop";
    }
    void directShortcuts()
    {
        QFETCH(QString, before);
        setDefault(Drawings, before);
        const Profile profile("2.0");
        QCOMPARE(problem([] { addDirectShortcuts(); }), "Missing " + profile.paint);
        sandbox->installApps(profile);
        const QString folder = sandbox->path(".local/share/csp-2.0");
        QCOMPARE(problem([] { addDirectShortcuts(); }), "Missing " + folder + "/CLIPStudioPaint.png");
        QVERIFY(!QFileInfo::exists(sandbox->path("data/applications")));
        for (const char *name : {"CLIPStudioPaint.png", "CLIPStudio.png"})
            sandbox->write(QString(".local/share/csp-2.0/") + name);
        QCOMPARE(addDirectShortcuts(), "Added CLIP STUDIO PAINT 2.0 and CLIP STUDIO 2.0 to the application menu.");
        QTEST(defaultHandler(ClipType), "after");
        QCOMPARE(entries(sandbox->path("data/applications")), QStringList({"csp-paint-2.desktop", "csp-studio-2.desktop"}));
        const QString start = "\nExec=\"" + sandbox->path("data/csp-bridge/csp-bridge") + "\" --dialog --version 2.0 ";
        COMPARE_PART(entry("csp-paint-2.desktop"),
                     "\nName=CLIP STUDIO PAINT 2.0\nIcon=" + folder + "/CLIPStudioPaint.png" + start + "paint %f\n");
        COMPARE_PART(entry("csp-paint-2.desktop"), QString("\nMimeType=") + Drawings + ";\n");
        COMPARE_PART(entry("csp-studio-2.desktop"), "\nName=CLIP STUDIO 2.0\nIcon=" + folder + "/CLIPStudio.png" + start + "studio\n");
        QVERIFY(!entry("csp-studio-2.desktop").contains("MimeType"));
    }
};

int main(int argc, char **argv)
{
    if (playPart(argc, argv))
        return 0;
    QCoreApplication application(argc, argv);
    DesktopTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "desktop_test.moc"
