// Private Wine 11.23 X11 driver for Wine bug 60550 and lost pen releases, on x86-64 Arch layouts.
#pragma once

#include "common.h"

#include <vector>

namespace bridge::pendriver {

inline constexpr int Revision = 13;

/// Where Wine is installed. CSP_BRIDGE_WINE_ROOT replaces /usr for tests and unpacked copies.
QString wineRoot();

/// Folder of the runner for the installed Wine, or an empty string if it cannot have one.
QString destination();

/// The private "wine" program, of this or an earlier revision, or an empty string.
QString runner();

/// Why the installed Wine cannot use this driver, or an empty string.
QString unavailable();

/// Downloads, patches and compiles the driver.
void build(const Report &report);

/// Installs winex11.so and its sibling win32u.so and comdlg32.dll alongside links to system Wine.
void installDriver(const QString &driver, const QString &destination);

/// Adds the files in driver/ to an unpacked Wine source.
void patch(const QString &source);
void patchDesktop(const QString &source);

struct Change {
    QString before, after;
    int count = 1;
};
/// Replaces exact snippets. Changes nothing and throws Error if one occurs an unexpected number of times.
void edit(const QString &path, const std::vector<Change> &changes);

} // namespace bridge::pendriver
