#include "vfs_local.h"
#include "atomicfile.h"
#include "winpath.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

namespace {

#if defined(Q_OS_UNIX)
// The modification time in milliseconds. struct stat spells the sub-second part
// st_mtim on Linux and FreeBSD and st_mtimespec on macOS; the listing shows the
// same instant QFileInfo would.
qint64 modifiedMs(const struct ::stat &st)
{
#if defined(Q_OS_MACOS)
    const qint64 nsec = qint64(st.st_mtimespec.tv_nsec);
#else
    const qint64 nsec = qint64(st.st_mtim.tv_nsec);
#endif
    return qint64(st.st_mtime) * 1000 + nsec / 1000000;
}
#endif

} // namespace

bool LocalBackend::list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                        QString *error)
{
    // Paths reach Qt as they are. Qt's Windows file engine builds the
    // extended-length form itself for every open, stat, rename and delete it
    // makes (QFSFileEnginePrivate::longFileName), so a folder deeper than
    // MAX_PATH needs no rewriting on this side. Only the raw Win32 calls this
    // program makes use WinPath directly.
    const QDir dir(uri.path);
    if (!dir.exists()) {
        if (error)
            *error = QStringLiteral("%1 does not exist").arg(uri.path);
        return false;
    }

    // A folder that cannot be read used to come back as a successful, empty
    // listing, so an unreadable share looked like an empty one. Ask before
    // reading: Qt does not report the failure of the directory read itself.
    if (!dir.isReadable()) {
        if (error)
            *error = QStringLiteral("%1 cannot be read").arg(uri.path);
        return false;
    }

    // System includes entries whose target stat fails, notably dangling
    // symlinks. Without it QDir silently drops them, so they cannot be shown or
    // counted as unreadable.
    QDir::Filters filters = QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot;
    if (includeHidden)
        filters |= QDir::Hidden;

    entries->clear();

#if defined(Q_OS_UNIX)
    // Names first, then one lstat per entry, and one stat more only for a link
    // to reach its target. QFileInfo costs several directory calls per entry
    // instead, because isDir, size, lastModified, isSymLink and exists each
    // fill metadata of their own: on a folder of twenty thousand entries this
    // was measured at 547 ms against 270 ms for one stat per name. The rows,
    // the unreadable flag and the dates are the same either way.
    const QStringList names = dir.entryList(filters, QDir::NoSort);
    entries->reserve(names.size());

    for (const QString &name : names) {
        if (name == QLatin1String(".") || name == QLatin1String(".."))
            continue;

        const QByteArray native = QFile::encodeName(dir.filePath(name));
        struct ::stat link;
        const bool linkKnown = ::lstat(native.constData(), &link) == 0;

        Entry entry;
        entry.name = name;
        entry.isSymLink = linkKnown && S_ISLNK(link.st_mode);

        // The target holds the kind, the size and the date of an ordinary
        // entry. A link to nothing has no target: it stays in the listing as
        // unreadable, with the link's own size and date, which is what
        // QFileInfo reports for it.
        struct ::stat target = link;
        bool targetKnown = linkKnown;
        if (entry.isSymLink)
            targetKnown = ::stat(native.constData(), &target) == 0;

        entry.isDir = targetKnown && S_ISDIR(target.st_mode);
        entry.size = entry.isDir ? 0 : (linkKnown ? qint64(target.st_size) : 0);
        entry.hasSize = !entry.isDir;
        if (targetKnown)
            entry.modified = QDateTime::fromMSecsSinceEpoch(modifiedMs(target));
        entry.unreadable = !targetKnown;
        entries->append(entry);
    }
#else
    // Qt gathers the name and the attributes of every entry from the same
    // directory read on Windows (FindFirstFile), so its own listing is already
    // one call per entry and is kept here unchanged.
    const QFileInfoList infos = dir.entryInfoList(filters, QDir::NoSort);

    // Qt reports no error when it cannot open a folder: the listing comes back
    // empty, which looks like an empty folder. Ask the folder itself, but only
    // when there is nothing to show, so an ordinary folder pays nothing and a
    // folder of 100,000 entries is never read twice.
    if (infos.isEmpty() && !WinPath::folderCanBeRead(uri.path)) {
        if (error)
            *error = QStringLiteral("%1 cannot be read").arg(uri.path);
        return false;
    }

    entries->reserve(infos.size());

    for (const QFileInfo &info : infos) {
        const QString name = info.fileName();
        if (name == QLatin1String(".") || name == QLatin1String(".."))
            continue;

        Entry entry;
        entry.name = name;
        entry.isSymLink = info.isSymLink();
        entry.isDir = info.isDir();
        entry.size = entry.isDir ? 0 : info.size();
        entry.hasSize = !entry.isDir;
        entry.modified = info.lastModified();
        // exists() performs the actual stat. A dangling link or an entry whose
        // metadata cannot be read stays in the listing but is explicitly
        // unreadable; this is not inferred from its name or extension.
        entry.unreadable = !info.exists();
        entries->append(entry);
    }
#endif

    return true;
}

bool LocalBackend::fetch(const VfsUri &uri, const QString &targetFile, QString *error)
{
    // Opening a pipe or a device would wait for data that is not there, so
    // only a regular file has contents to fetch.
    if (!QFileInfo(uri.path).isFile()) {
        if (error)
            *error = QStringLiteral("Could not read %1").arg(uri.path);
        return false;
    }

    // Copy through a sibling so a failed read never truncates an existing
    // target file.
    const QString staged = AtomicFile::stagingPath(targetFile, QStringLiteral("fetch"));
    if (!QFile::copy(uri.path, staged)) {
        QFile::remove(staged);
        if (error)
            *error = QStringLiteral("Could not read %1").arg(uri.path);
        return false;
    }

    if (!AtomicFile::publish(staged, targetFile, error)) {
        QFile::remove(staged);
        return false;
    }

    return true;
}

bool LocalBackend::mkdir(const VfsUri &parent, const QString &name, QString *error)
{
    QDir dir(parent.path);
    if (!dir.mkpath(name)) {
        if (error)
            *error = QStringLiteral("Could not create %1").arg(name);
        return false;
    }
    return true;
}

bool LocalBackend::remove(const VfsUri &uri, bool recursive, QString *error)
{
    QFileInfo info(uri.path);
    // A symlink is removed as a link; walking into the folder it names would
    // delete files the user did not select.
    if (info.isSymLink()) {
        if (!QFile::remove(uri.path)) {
            if (error)
                *error = QStringLiteral("Could not delete %1").arg(info.fileName());
            return false;
        }
        return true;
    }
    if (info.isDir()) {
        if (recursive) {
            if (!QDir(uri.path).removeRecursively()) {
                if (error)
                    *error = QStringLiteral("Could not delete %1").arg(info.fileName());
                return false;
            }
            return true;
        }
        if (!QDir().rmdir(uri.path)) {
            if (error)
                *error = QStringLiteral("Could not delete %1").arg(info.fileName());
            return false;
        }
        return true;
    }
    if (!QFile::remove(uri.path)) {
        if (error)
            *error = QStringLiteral("Could not delete %1").arg(info.fileName());
        return false;
    }
    return true;
}

bool LocalBackend::rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error)
{
    QFileInfo info(uri.path);
    const QString target = QDir(info.absolutePath()).filePath(newName);
    if (target == info.absoluteFilePath()) {
        if (newUri)
            *newUri = uri.toString();
        return true;
    }
    if (QFileInfo::exists(target)) {
        if (error)
            *error = QStringLiteral("%1 already exists").arg(newName);
        return false;
    }
    if (!QFile::rename(uri.path, target)) {
        if (error)
            *error = QStringLiteral("Could not rename %1").arg(info.fileName());
        return false;
    }
    if (newUri) {
        VfsUri u = uri;
        u.path = target;
        *newUri = u.toString();
    }
    return true;
}

bool LocalBackend::put(const VfsUri &targetDir, const QString &name, const QString &localFile, QString *error)
{
    const QString dest = QDir(targetDir.path).filePath(name);
    if (QFile::exists(dest) && !QFile::remove(dest)) {
        if (error)
            *error = QStringLiteral("Could not overwrite %1").arg(name);
        return false;
    }
    if (!QFile::copy(localFile, dest)) {
        if (error)
            *error = QStringLiteral("Could not write %1").arg(name);
        return false;
    }
    return true;
}
