#include "library.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

#include <sys/xattr.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace bridge {

namespace {

fs::path native(const QString &path)
{
    return QFile::encodeName(path).toStdString();
}

/// Wine keeps the hidden and system flags in extended attributes. Not every file system has them.
void copyAttributes(const fs::path &source, const fs::path &target)
{
    char names[4096], value[4096];
    const ssize_t size = listxattr(source.c_str(), names, sizeof(names));
    for (const char *name = names; name < names + size; name += strlen(name) + 1) {
        const ssize_t length = getxattr(source.c_str(), name, value, sizeof(value));
        if (length >= 0 && !strncmp(name, "user.", 5))
            setxattr(target.c_str(), name, value, length, 0);
    }
}

/// Copies files, folders and their times. Skips links, which can point outside the library.
void copyFolder(const fs::path &source, const fs::path &target)
{
    fs::create_directory(target);
    for (const fs::directory_entry &entry : fs::directory_iterator(source)) {
        const fs::path copy = target / entry.path().filename();
        if (entry.is_symlink())
            continue;
        if (entry.is_directory())
            copyFolder(entry.path(), copy);
        else if (entry.is_regular_file()) {
            fs::copy_file(entry.path(), copy);
            copyAttributes(entry.path(), copy);
            fs::last_write_time(copy, entry.last_write_time());
        }
    }
    copyAttributes(source, target);
    fs::permissions(target, fs::status(source).permissions()); // Last, because a read-only folder takes no files.
    fs::last_write_time(target, fs::last_write_time(source));
}

/// A temporary folder next to the final place, so the result can be renamed.
/// QTemporaryDir would leave files behind whose names are not UTF-8.
class WorkFolder {
public:
    explicit WorkFolder(const QString &parent) : path(native(parent + "/.bridge-XXXXXX").string())
    {
        if (!mkdtemp(path.data()))
            throw Error("Cannot write to " + parent + ". " + qt_error_string());
    }
    ~WorkFolder()
    {
        std::error_code ignored;
        for (auto entry = fs::recursive_directory_iterator(path, ignored); entry != fs::recursive_directory_iterator(); entry.increment(ignored))
            if (entry->is_directory(ignored) && !entry->is_symlink(ignored))
                fs::permissions(entry->path(), fs::perms::owner_all, fs::perm_options::add, ignored);
        fs::remove_all(path, ignored);
    }
    Q_DISABLE_COPY_MOVE(WorkFolder)
    fs::path file(const char *name) const { return fs::path(path) / name; }

private:
    std::string path;
};

template <class Work> void files(Work work)
{
    try {
        work();
    } catch (const fs::filesystem_error &error) {
        throw Error(QString("Copying failed. %1").arg(error.what()));
    }
}

void snapshot(const Profile &profile, const Report &report)
{
    using namespace std::chrono;
    const QString source = userData(profile);
    makeFolder(profile.backups, true);
    const auto micros = duration_cast<microseconds>(system_clock::now().time_since_epoch()).count();
    const QString name = QDateTime::fromMSecsSinceEpoch(micros / 1000).toString("yyyy-MM-dd_HH-mm-ss-")
                         + QString("%1").arg(micros % 1000000, 6, 10, QChar('0'));
    const WorkFolder work(profile.backups);
    report("Copying brushes, materials and Paint settings");
    files([&] {
        copyFolder(native(source), work.file("library"));
        fs::rename(work.file("library"), native(profile.backups + "/" + name));
    });
}

} // namespace

QString userData(const Profile &profile)
{
    const QString users = profile.drive + "/users";
    const QString root = QFileInfo(users).canonicalFilePath() + "/";
    QStringList matches, names;
    // Wine can use a different user name from the current Linux session.
    for (const QString &name : QDir(users).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
        const QFileInfo folder(users + "/" + name + "/AppData/Roaming/CELSYSUserData");
        if (folder.isDir() && folder.canonicalFilePath().startsWith(root)) {
            matches += folder.filePath();
            names += name;
        }
    }
    if (matches.isEmpty())
        throw Error("Open Paint once and close it to initialise your material library.");
    if (matches.size() > 1)
        throw Error(QString("Found libraries of several Wine users (%1). Move all but one out of %2.").arg(names.join(", "), users));
    return matches.first();
}

Downloads localDownloads(const Profile &profile)
{
    const QString file = userData(profile) + "/CELSYS/CLIPStudioCommon/MaterialDB/CatalogMaterial.cmdb";
    if (!QFileInfo(file).isFile())
        throw Error("No local catalogue found. Open Clip Studio and check Manage materials.");
    const QString connection = QUuid::createUuid().toString();
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
    db.setDatabaseName(file);
    db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=100");
    if (!db.open())
        throw Error("Cannot read the material catalogue. Check the Qt SQLite plugin and file permissions.");
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.exec("SELECT m.MaterialName, c.DownloadNotYet FROM MaterialModifier m "
                    "JOIN CatalogMetaData c ON c.ModifierID = m._PW_ID "
                    "WHERE c.Downloaded <> 0 OR c.DownloadNotYet <> 0 ORDER BY m._PW_ID DESC"))
        throw Error("Cannot read this catalogue. Check Data Transfers and Manage materials in Clip Studio.");
    Downloads result;
    while (query.next()) {
        if (query.value(1).toBool())
            ++result.incomplete;
        else
            result.names += query.value(0).toString();
    }
    if (query.lastError().isValid())
        throw Error("Could not finish reading the material catalogue. Try Refresh.");
    return result;
}

void backupLibrary(const Profile &profile, const Report &report)
{
    const FileLock lock = profile.maintenance();
    snapshot(profile, report);
    report("Library backed up");
}

QStringList libraryBackups(const Profile &profile)
{
    QStringList result = QDir(profile.backups).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    result.removeIf([&](const QString &name) { return !QFileInfo(profile.backups + "/" + name + "/CELSYS").isDir(); });
    return result;
}

void restoreLibrary(const Profile &profile, const QString &name, const Report &report)
{
    const FileLock lock = profile.maintenance();
    const QFileInfo source(profile.backups + "/" + name), content(source.filePath() + "/CELSYS");
    if (name.isEmpty() || name.contains('/') || name == "." || name == ".." || source.isSymLink() || content.isSymLink()
        || !content.isDir())
        throw Error("Choose a valid backup for this release.");
    const QString target = userData(profile);
    if (QFileInfo(target).isSymLink())
        throw Error("Cannot replace a linked library.");
    snapshot(profile, report);
    report("Restoring material library");
    const WorkFolder work(QFileInfo(target).path());
    const fs::path fresh = work.file("new"), old = work.file("old");
    files([&] {
        copyFolder(native(source.filePath()), fresh);
        fs::rename(native(target), old);
        try {
            fs::rename(fresh, native(target));
        } catch (...) {
            fs::rename(old, native(target));
            throw;
        }
    });
    report("Restored library. Previous data saved as a new backup.");
}

} // namespace bridge
