// Local snapshots of Paint settings and materials. No Wine registry or account folders.
#pragma once

#include "runtime.h"

namespace bridge {

/// The CELSYSUserData folder of a prefix.
QString userData(const Profile &profile);
void backupLibrary(const Profile &profile, const Report &report);
/// Replaces the library with a snapshot, after taking another one.
void restoreLibrary(const Profile &profile, const QString &name, const Report &report);
/// Names of the usable snapshots, newest first.
QStringList libraryBackups(const Profile &profile);

} // namespace bridge
