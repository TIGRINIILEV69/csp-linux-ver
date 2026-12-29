// Bridge's changes to Wine 11.23: pens (Wine bug 60550, lost releases), Paint's window and its save dialogue.
// A Wine that fits only gets the changed files next to links to the rest. Everybody else gets a complete private Wine.
#pragma once

#include "common.h"

#include <vector>

namespace bridge::pendriver {

inline constexpr int Revision = 14;

/// Where Wine is installed. CSP_BRIDGE_WINE_ROOT replaces /usr for tests and unpacked copies.
QString wineRoot();

/// Folder of the runner for the installed Wine, or an empty string if the changed files alone do not fit it.
QString destination();

/// Folder of the complete private Wine. It needs no other Wine and stays when the distribution updates its own.
QString completeWine();

/// The private "wine" program, of this or an earlier revision, or an empty string.
QString runner();

/// How to call "wine", "wineserver", "winepath" or "wineboot" for a prefix. Different versions cannot share one,
/// so an active complete Wine runs everything. The other runner belongs to the installed Wine.
QString program(const QString &name);

/// Whether the changed files alone are enough for the installed Wine.
bool fitsSystem();

/// Why this computer cannot have a private Wine, or an empty string.
QString unavailable();

/// Bridge builds what is missing or old without asking. An old one works in the meantime.
/// Missing can also mean that an update of the installed Wine has changed the files that the runner links to.
enum class State { Ready, Old, Missing, Off };
State state();

/// Downloads, patches and compiles Wine. Waits if another process does that already.
/// "complete" builds the private one even if the changed files would do.
void build(const Report &report, bool complete = false);

/// The same before Paint is installed, which can go on with another Wine if this fails.
void buildFirst(const Report &report);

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
