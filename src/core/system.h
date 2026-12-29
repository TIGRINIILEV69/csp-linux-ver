// The Linux distribution, to tell the user which packages are missing.
#pragma once

#include <QString>
#include <QStringList>

namespace bridge {

struct System {
    enum Family { Arch, Debian, Fedora, Suse, Other };
    QString name; // "Linux Mint 22"
    Family family = Other;
    bool image = false; // Fedora Atomic and its relatives add packages to an image.
};

/// Reads os-release(5). CSP_BRIDGE_OS_RELEASE replaces /etc/os-release for tests.
System currentSystem();

/// Wine with 32-bit programs, everything to build the changed Wine for pens, or xdg-mime.
enum class Packages { Wine, Pens, DesktopTools };

/// A command for a terminal, or an empty string for an unknown distribution.
QString installCommand(Packages packages, const System &system = currentSystem());

/// A sentence for an error message: how to get these packages.
QString installHint(Packages packages, const System &system = currentSystem());

} // namespace bridge
