// One Wine prefix per perpetual release. Independent of the interface and usable from a terminal.
#pragma once

#include "common.h"
#include "links.h"

#include <QUrl>

namespace bridge {

struct Release {
    const char *version; // "2.0", names folders
    const char *number;  // "2.0.6"
};
/// In the order in which an installed one is preferred.
inline constexpr Release Releases[] = {{"2.0", "2.0.6"}, {"1.0", "1.13.2"}, {"3.0", "3.0.8"}, {"4.0", "4.0.10"}, {"5.0", "5.0.4"}};

/// The release used by the menu, browser links and drawing files.
QString selectedRelease();
void selectRelease(const QString &version);

/// Downloads to the cache and returns the file. A digest makes an earlier download reusable.
QString fetch(const QUrl &url, const QByteArray &sha256, const Report &report);

class Profile {
public:
    /// Throws Error for an unknown release.
    explicit Profile(const QString &version);

    QString version, release;
    QString prefix, drive, paint, studio, backups, marker;

    bool ready() const;
    QProcessEnvironment environment() const;

    /// Starts "paint" (with an optional drawing), "studio" or "asset" (with a link). Returns the process id.
    qint64 start(const QString &action, const QString &argument = {}) const;

    /// Whether Paint, Clip Studio or an installer uses this prefix.
    bool running() const;

    /// Keeps launches out while the prefix changes. Throws Error if it is in use.
    [[nodiscard]] FileLock maintenance() const;

    void install(const Report &report, const QString &localInstaller = {}) const;
    void repair(const Report &report) const;

private:
    void requireWine() const;
    /// Different versions of Wine cannot use a prefix at the same time.
    void requireSameWine() const;
    void runInstaller(const Report &report, const QString &localInstaller) const;
    void configure(const Report &report) const;
    void configureHtml(const Report &report) const;
};

} // namespace bridge
