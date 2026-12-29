#include "system.h"

#include "common.h"

#include <QFile>
#include <QHash>

namespace bridge {

namespace {

/// Package names from the file that ./install reads as well.
QString packageNames(const char *family, const char *part)
{
    const QString start = QString("%1 %2 ").arg(family, part);
    for (const QString &line : QString::fromUtf8(resource("packages")).split('\n'))
        if (line.startsWith(start))
            return line.mid(start.size());
    return {};
}

} // namespace

System currentSystem()
{
    QFile file(qEnvironmentVariable("CSP_BRIDGE_OS_RELEASE", "/etc/os-release"));
    QHash<QString, QString> values;
    if (file.open(QIODevice::ReadOnly))
        for (const QString &line : QString::fromUtf8(file.readAll()).split('\n'))
            if (const qsizetype sign = line.indexOf('='); sign > 0) {
                QString value = line.mid(sign + 1).trimmed();
                if (value.size() > 1 && (value.startsWith('"') || value.startsWith('\'')) && value.back() == value.front())
                    value = value.mid(1, value.size() - 2);
                values[line.left(sign).trimmed()] = value;
            }

    System result;
    result.name = values.value("PRETTY_NAME", values.value("NAME", "this system"));
    const QStringList names = (values["ID"] + ' ' + values["ID_LIKE"]).toLower().split(' ', Qt::SkipEmptyParts);
    for (const QString &name : names) {
        if (name == "arch" || name == "cachyos")
            result.family = System::Arch;
        else if (name == "debian" || name == "ubuntu")
            result.family = System::Debian;
        else if (name == "fedora")
            result.family = System::Fedora;
        else if (name.contains("suse"))
            result.family = System::Suse;
        else
            continue;
        break;
    }
    // Set by rpm-ostree and bootc images only.
    result.image = !values["OSTREE_VERSION"].isEmpty();
    return result;
}

QString installCommand(Packages packages, const System &system)
{
    const char *part = packages == Packages::Wine ? "wine" : packages == Packages::Pens ? "pens" : "desktop";
    switch (system.family) {
    case System::Arch:
        return "sudo pacman -S --needed " + packageNames("arch", part);
    case System::Debian:
        // The installers of CELSYS are 32-bit programs.
        return QString(packages == Packages::Wine ? "sudo dpkg --add-architecture i386 && sudo apt update && " : "") + "sudo apt install "
               + packageNames("debian", part);
    case System::Fedora:
        return (system.image ? "rpm-ostree install " : "sudo dnf install ") + packageNames("fedora", part);
    case System::Suse:
        return "sudo zypper install " + packageNames("suse", part);
    case System::Other:
        break;
    }
    return {};
}

QString installHint(Packages packages, const System &system)
{
    const QString command = installCommand(packages, system);
    if (!command.isEmpty())
        return "Run this in a terminal and try again:\n" + command;
    switch (packages) {
    case Packages::Wine:
        return "Install Wine with support for 32-bit programs using your distribution’s package manager.";
    case Packages::Pens:
        return "Install a C++ compiler, MinGW-w64 for 32 and 64 bits and the development files Wine needs. "
               "The installation guide has a list.";
    default:
        return "Install xdg-utils using your distribution’s package manager.";
    }
}

} // namespace bridge
