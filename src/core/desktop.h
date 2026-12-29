// User-scoped desktop entries, including CELSYS's browser callback.
#pragma once

#include "common.h"

namespace bridge {

inline constexpr char AssetsScheme[] = "x-scheme-handler/clipstudio";
inline constexpr char AssetsHandler[] = "csp-bridge-assets.desktop";
inline constexpr char ClipType[] = "application/x-wine-extension-clip";

/// Desktop file that opens a MIME type, or an empty string if there is none.
/// Throws Error if that is unknown, so nobody takes over a type by mistake.
QString defaultHandler(const QString &type);

/// Quotes a path for the Exec key of a desktop entry.
QString quoteExec(const QString &path);

/// Copies the program to the user's data folder, adds menu entries and connects links and drawings.
/// Someone else's link handler is replaced only if asked. Returns a message.
QString registerDesktop(bool replaceHandler = false);

/// Adds separate menu entries for the 2.0 Paint and companion app. Returns a message.
QString addDirectShortcuts();

/// Removes the launcher, its entries, its Wine and the cache, and restores the previous handlers.
/// Prefixes, backups and settings stay. Returns a message for the user.
QString unregisterDesktop();

} // namespace bridge
