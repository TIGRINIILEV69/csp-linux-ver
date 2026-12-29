// Command line of CSP Bridge.
#include "desktop.h"
#include "diagnostics.h"
#include "library.h"
#include "pendriver.h"
#include "window.h"

#include <QCommandLineParser>
#include <QCoreApplication>

#include <unistd.h>

#include <cstdio>
#include <cstring>

using namespace bridge;

namespace {

constexpr char Help[] = R"(CSP Bridge )" BRIDGE_VERSION R"( • Clip Studio Paint for Linux

Usage: csp-bridge [options] [action] [argument]

  home                  open the launcher (default)
  assets                open the launcher on the Assets page
  paint [drawing]       start Clip Studio Paint
  studio                start the companion app
  asset <link>          send a clipstudio:// link to the companion app
  install [installer]   install the selected release
  repair                restore its compatibility settings
  backup                copy the settings and materials
  register              install the launcher and its menu entries
  unregister            remove the launcher, its menu entries and its Wine, but no data of Paint
  shortcuts             add separate menu entries for the 2.0 apps
  pen-fix               build the Wine that pens need, which also happens on its own
  diagnostics [on|off]  record local pen and response statistics
  status                show the current setup

Options:
  --version <release>   Wine installation to use: 1.0, 2.0, 3.0, 4.0 or 5.0
  --replace-handler     let "register" replace another handler of clipstudio:// links
  --dialog              show errors in a window, for desktop entries
  -h, --help            show this text
)";

const QStringList Actions{"home", "paint", "studio", "assets", "asset", "install", "repair", "backup",
                          "register", "unregister", "shortcuts", "status", "pen-fix", "diagnostics", "_watch"};

struct Arguments {
    QString action, argument, version;
    bool replaceHandler, dialog;
};

int usageError(const QString &text)
{
    std::fprintf(stderr, "csp-bridge: %s\nTry csp-bridge --help.\n", qUtf8Printable(text));
    return 2;
}

bool lineIsOpen = false;

/// Progress stays on one line of a terminal.
void print(const QString &text)
{
    const bool progress = isatty(STDOUT_FILENO) && text.contains("  ·  ");
    std::printf("%s%s%s", lineIsOpen ? "\r\033[K" : "", qUtf8Printable(text), progress ? "" : "\n");
    std::fflush(stdout);
    lineIsOpen = progress;
}

bool hasDisplay()
{
    for (const char *variable : {"WAYLAND_DISPLAY", "DISPLAY", "QT_QPA_PLATFORM"})
        if (!qEnvironmentVariableIsEmpty(variable))
            return true;
    return false;
}

int execute(const Arguments &arguments, int &argc, char **argv)
{
    const QString &action = arguments.action, &argument = arguments.argument;
    const Profile profile(arguments.version.isEmpty() ? selectedRelease() : arguments.version);
    if (action == "asset")
        materialId(argument);
    const bool pensMissing = action == "paint" && profile.ready() && pendriver::state() == pendriver::State::Missing;
    if (action == "home" || action == "assets" || action == "asset" || (pensMissing && arguments.dialog && hasDisplay())) {
        if (!hasDisplay())
            throw Error("The window needs a graphical session. See csp-bridge --help for terminal commands.");
        return runInterface(profile, action, argument);
    }

    const QCoreApplication application(argc, argv);
    if (action == "_watch") {
        diagnostics::watch(profile, argument.toLongLong());
    } else if (action == "diagnostics") {
        if (!argument.isEmpty())
            diagnostics::setEnabled(profile, argument == "on");
        print(diagnostics::enabled(profile) ? "Diagnostics on" : "Diagnostics off");
        print("Local log " + diagnostics::logFile(profile));
    } else if (action == "register") {
        print(registerDesktop(arguments.replaceHandler));
    } else if (action == "unregister") {
        print(unregisterDesktop());
    } else if (action == "shortcuts") {
        print(addDirectShortcuts());
    } else if (action == "install") {
        pendriver::buildFirst(print);
        profile.install(print, argument);
    } else if (action == "repair") {
        profile.repair(print);
    } else if (action == "backup") {
        backupLibrary(profile, print);
    } else if (action == "pen-fix") {
        pendriver::build(print, argument == "complete");
    } else if (action == "status") {
        const auto text = [](const QString &value, const char *none) { return value.isEmpty() ? QString(none) : value; };
        print("Release " + profile.release + (profile.ready() ? " Installed yes" : " Installed no"));
        print("Wine prefix " + profile.prefix);
        QString handler;
        try {
            handler = defaultHandler(AssetsScheme);
        } catch (const Error &) {
            handler = "unknown";
        }
        print("Assets handler " + text(handler, "none"));
        print("Paint runner " + text(pendriver::runner(), "system Wine"));
    } else {
        if (pensMissing)
            pendriver::build(print);
        profile.start(action, argument);
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QStringList words;
    for (int i = 0; i < argc; ++i) {
        words += QString::fromLocal8Bit(argv[i]);
        // The desktop journal can attach /proc/self/cmdline to a warning.
        // Keep login-sharing codes out of that metadata while the prompt is open.
        if (words.last().startsWith("clipstudio://")) {
            if (char *query = std::strchr(argv[i], '?'))
                std::memset(query, 0, std::strlen(query));
        }
    }
    QCommandLineParser parser;
    parser.addOptions({{{"h", "help"}, ""}, {"version", "", "release"}, {"replace-handler", ""}, {"dialog", ""}});
    if (!parser.parse(words))
        return usageError(parser.errorText());
    if (parser.isSet("help")) {
        std::fputs(Help, stdout);
        return 0;
    }
    const QStringList positional = parser.positionalArguments();
    const Arguments arguments{positional.value(0, "home"), positional.value(1), parser.value("version"),
                              parser.isSet("replace-handler"), parser.isSet("dialog")};
    if (positional.size() > 2 || !Actions.contains(arguments.action)) {
        if (!positional.filter("clipstudio://").isEmpty())
            return usageError("Invalid arguments for a Clip Studio link.");
        return usageError("Unknown arguments: " + positional.join(' '));
    }
    if (arguments.action == "diagnostics" && !QStringList{"", "on", "off"}.contains(arguments.argument))
        return usageError("Use diagnostics on or diagnostics off.");
    if (arguments.action == "pen-fix" && !QStringList{"", "complete"}.contains(arguments.argument))
        return usageError("Use pen-fix or pen-fix complete.");
    if (parser.isSet("version")
        && std::none_of(std::begin(Releases), std::end(Releases), [&](const Release &r) { return arguments.version == QLatin1String(r.version); }))
        return usageError("Unknown release " + arguments.version + ".");

    saveEnvironment();
    QString problem;
    try {
        return execute(arguments, argc, argv);
    } catch (const std::exception &error) {
        problem = QString::fromUtf8(error.what());
    }
    if (lineIsOpen)
        std::puts("");
    std::fprintf(stderr, "CSP Bridge: %s\n", qUtf8Printable(problem));
    if (arguments.dialog && hasDisplay())
        showError(problem);
    return 1;
}
