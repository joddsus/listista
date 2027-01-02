#include "vfs_local.h"
#include "atomicfile.h"
#include "noreplace.h"
#include "rawname.h"
#include "rawwalk.h"
#include "winpath.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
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

#if defined(Q_OS_WIN)
// The same Recycle Bin folder rule as FileOps::trashBaseForFolder, kept local so
// tests that link vfs_local.cpp without fileops.cpp do not need its whole link
// closure. Recycle Bin payloads are hidden system files; the $I records beside
// them are metadata and not rows of their own.
bool isRecycleBinFolder(const QString &folder)
{
    if (folder.isEmpty())
        return false;
    const QFileInfo info(QDir::cleanPath(folder));
    return QFileInfo(info.absolutePath())
               .fileName()
               .compare(QStringLiteral("$Recycle.Bin"), Qt::CaseInsensitive)
        == 0;
}
#endif

// True when `b` is `a` under another case: the same directory entry, which a
// case-insensitive volume resolves to one file. Two files that are only case
// apart on a case-sensitive volume have different identities, so the identity
// check is what decides, not the spelling.
bool sameFileDifferentCase(const QString &a, const QString &b)
{
    if (QString::compare(a, b, Qt::CaseInsensitive) != 0)
        return false;
#if defined(Q_OS_WIN)
    // Windows has no inode number: the volume serial plus the file index of two
    // open handles is the same answer.
    const auto open = [](const QString &path) {
        const QString native = WinPath::extended(path);
        return ::CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), 0,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    };
    const HANDLE first = open(a);
    if (first == INVALID_HANDLE_VALUE)
        return false;
    const HANDLE second = open(b);
    if (second == INVALID_HANDLE_VALUE) {
        ::CloseHandle(first);
        return false;
    }
    BY_HANDLE_FILE_INFORMATION firstInfo{};
    BY_HANDLE_FILE_INFORMATION secondInfo{};
    const bool same = ::GetFileInformationByHandle(first, &firstInfo)
        && ::GetFileInformationByHandle(second, &secondInfo)
        && firstInfo.dwVolumeSerialNumber == secondInfo.dwVolumeSerialNumber
        && firstInfo.nFileIndexHigh == secondInfo.nFileIndexHigh
        && firstInfo.nFileIndexLow == secondInfo.nFileIndexLow;
    ::CloseHandle(first);
    ::CloseHandle(second);
    return same;
#else
    struct stat first;
    struct stat second;
    return ::lstat(QFile::encodeName(a).constData(), &first) == 0
        && ::lstat(QFile::encodeName(b).constData(), &second) == 0
        && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
#endif
}

} // namespace

bool LocalBackend::list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                        QString *error)
{
    return listWithProvisional(uri, includeHidden, entries, error,
                               std::function<void(const QVector<Entry> &)>());
}

bool LocalBackend::listNames(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                             QString *error)
{
    entries->clear();
    const QDir dir(uri.path);
    if (!dir.exists()) {
#if defined(Q_OS_UNIX)
        struct stat st;
        if (::stat(QFile::encodeName(uri.path).constData(), &st) != 0 && errno == ENAMETOOLONG) {
            if (error)
                *error = QStringLiteral("%1 is too long to open").arg(uri.path);
            return false;
        }
#endif
        if (error)
            *error = QStringLiteral("%1 does not exist").arg(uri.path);
        return false;
    }
    if (!dir.isReadable()) {
        if (error)
            *error = QStringLiteral("%1 cannot be read").arg(uri.path);
        return false;
    }

#if defined(Q_OS_UNIX)
    // The shared raw reader takes the kind from d_type when the filesystem
    // reports it and stats only a link or an unknown kind. No size or date is
    // read, so the entries keep hasSize false and an invalid date.
    QVector<RawWalk::Item> items;
    if (!RawWalk::readFolder(uri.path, includeHidden, false, &items)) {
        if (error)
            *error = QStringLiteral("%1 cannot be read").arg(uri.path);
        return false;
    }
    entries->reserve(items.size());
    for (const RawWalk::Item &item : items) {
        Entry entry;
        entry.name = item.name;
        entry.rawName = item.rawName;
        entry.isDir = item.isDir;
        entry.isSymLink = item.isSymLink;
        entry.unreadable = item.unreadable;
        entries->append(entry);
    }
    return true;
#else
    // Windows gets the attributes with the names in the one directory read,
    // so the full listing already costs no extra call per entry; drop the
    // size and date so the answer has the same shape as the Unix one.
    QVector<Entry> full;
    QString reason;
    if (!list(uri, includeHidden, &full, &reason)) {
        if (error)
            *error = reason;
        return false;
    }
    entries->reserve(full.size());
    for (Entry entry : full) {
        entry.size = 0;
        entry.hasSize = false;
        entry.modified = QDateTime();
        entries->append(entry);
    }
    return true;
#endif
}

bool LocalBackend::listWithProvisional(const VfsUri &uri, bool includeHidden,
                                       QVector<Entry> *entries, QString *error,
                                       const std::function<void(const QVector<Entry> &)> &provisional,
                                       const std::function<bool()> &cancelled)
{
    // Paths reach Qt as they are. Qt's Windows file engine builds the
    // extended-length form itself for every open, stat, rename and delete it
    // makes (QFSFileEnginePrivate::longFileName), so a folder deeper than
    // MAX_PATH needs no rewriting on this side. Only the raw Win32 calls this
    // program makes use WinPath directly.
    const QDir dir(uri.path);
    if (!dir.exists()) {
#if defined(Q_OS_UNIX)
        // An existing folder whose absolute path is longer than PATH_MAX cannot
        // be reached by the kernel at all. Saying it does not exist would send
        // the user looking for a folder that is there; `stat` gives the reason.
        struct stat st;
        if (::stat(QFile::encodeName(uri.path).constData(), &st) != 0 && errno == ENAMETOOLONG) {
            if (error)
                *error = QStringLiteral("%1 is too long to open").arg(uri.path);
            return false;
        }
#endif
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

    entries->clear();

#if defined(Q_OS_UNIX)
    // Names come from the raw directory read. QDir::entryInfoList drops a name
    // that is not valid UTF-8 (measured: two files named with 0xFF and 0xFE
    // bytes were both missing), and a file that `ls` shows must not vanish from
    // the window. Such a name decodes with the replacement character, which is
    // all a QString can hold: it can be listed and counted, but not opened or
    // renamed, because no QString path reaches its bytes.
    const QByteArray root = QFile::encodeName(uri.path);
    DIR *handle = ::opendir(root.constData());
    if (!handle) {
        if (error)
            *error = QStringLiteral("%1 cannot be read").arg(uri.path);
        return false;
    }

    // The byte names go into one flat buffer. Decoding happens as each name is
    // read, the same way the old first-row pass did, so the wait before the rows
    // is no longer than it was. A name that is not valid UTF-8 is marked here
    // and gets its escaped display form before the rows are handed over.
    QByteArray rawBlob;
    QVector<int> rawStarts;
    rawStarts.reserve(256);
    QStringList names;
    QVector<int> lossyRows;
    int scanned = 0;
    while (const dirent *item = ::readdir(handle)) {
        if ((++scanned & 0xFF) == 0 && cancelled && cancelled()) {
            ::closedir(handle);
            if (error)
                *error = QStringLiteral("Stopped");
            return false;
        }
        const char *raw = item->d_name;
        // QDir always leaves out the two dot entries.
        if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0')))
            continue;
        // On Unix Qt's Hidden filter means a name that starts with a dot.
        if (!includeHidden && raw[0] == '.')
            continue;

        // One scan for the length and for any byte above ASCII. A name of
        // plain ASCII bytes round-trips in every locale, so the UTF-8 test is
        // skipped for it.
        int length = 0;
        unsigned int high = 0;
        while (const uchar byte = uchar(raw[length])) {
            high |= byte;
            ++length;
        }
        rawStarts.append(rawBlob.size());
        rawBlob.append(raw, length + 1);
        const QString name = QFile::decodeName(raw);
        if ((high & 0x80) && RawName::isLossy(raw, length, name))
            lossyRows.append(names.size());
        names.append(name);
    }
    ::closedir(handle);

    // The row vector is reserved now that its count is known, so building the
    // rows does not move them while it grows.
    QVector<Entry> named;
    named.reserve(names.size());
    int nextLossy = 0;
    for (int row = 0; row < names.size(); ++row) {
        Entry entry;
        if (nextLossy < lossyRows.size() && lossyRows.at(nextLossy) == row) {
            entry.rawName = QByteArray(rawBlob.constData() + rawStarts.at(row));
            entry.name = RawName::display(entry.rawName);
            ++nextLossy;
        } else {
            entry.name = std::move(names[row]);
        }
        named.append(std::move(entry));
    }

    if (cancelled && cancelled()) {
        if (error)
            *error = QStringLiteral("Stopped");
        return false;
    }

    // The names are complete from this one directory read. Hand them over
    // before the metadata loop so a large folder can paint, then fill the same
    // entries: the early rows and the final rows cannot disagree, and an
    // ordinary folder does not read its directory twice.
    if (provisional)
        provisional(named);

    entries->reserve(named.size());
    QByteArray prefix = root;
    if (!prefix.endsWith('/'))
        prefix += '/';
    for (int index = 0; index < named.size(); ++index) {
        if ((index & 0x3F) == 0 && cancelled && cancelled()) {
            if (error)
                *error = QStringLiteral("Stopped");
            entries->clear();
            return false;
        }
        Entry entry = named.at(index);
        const QByteArray full = prefix + (rawBlob.constData() + rawStarts.at(index));

        struct stat link;
        const bool linkKnown = ::lstat(full.constData(), &link) == 0;

        entry.isSymLink = linkKnown && S_ISLNK(link.st_mode);

        // The target holds the kind, the size and the date of an ordinary
        // entry. A link to nothing has no target: it stays in the listing as
        // unreadable, with the link's own size and date, which is what lstat
        // and QFileInfo report for it.
        struct stat target;
        bool targetKnown = false;
        if (linkKnown) {
            target = link;
            targetKnown = true;
            if (entry.isSymLink)
                targetKnown = ::stat(full.constData(), &target) == 0;
        }

        entry.isDir = targetKnown && S_ISDIR(target.st_mode);
        entry.size = entry.isDir ? 0 : (targetKnown ? qint64(target.st_size)
                                                    : (linkKnown ? qint64(link.st_size) : 0));
        entry.hasSize = !entry.isDir;
        if (targetKnown)
            entry.modified = QDateTime::fromMSecsSinceEpoch(modifiedMs(target));
        else if (linkKnown)
            entry.modified = QDateTime::fromMSecsSinceEpoch(modifiedMs(link));
        // exists() performs the actual stat. A dangling link or an entry whose
        // metadata cannot be read stays in the listing but is explicitly
        // unreadable; this is not inferred from its name or extension.
        entry.unreadable = !targetKnown;
        entries->append(entry);
    }
#else
    // System includes entries whose target stat fails, notably dangling
    // symlinks. Without it QDir silently drops them, so they cannot be shown or
    // counted as unreadable.
    QDir::Filters filters = QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot;
    if (includeHidden)
        filters |= QDir::Hidden;
#if defined(Q_OS_WIN)
    // Recycle Bin payloads are hidden and system files. Show them in the Trash
    // view even when hidden files are off, and leave out the $I metadata files
    // so the listing shows one row per deleted item.
    const bool inRecycleBin = isRecycleBinFolder(uri.path);
    if (inRecycleBin)
        filters |= QDir::Hidden;
#endif

    // Qt gathers the name and the attributes of every entry from the same
    // directory read on Windows (FindFirstFile), so its own listing is already
    // one call per entry and is kept here.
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

    QVector<Entry> named;
    named.reserve(infos.size());
    for (const QFileInfo &info : infos) {
        const QString name = info.fileName();
        if (name == QLatin1String(".") || name == QLatin1String(".."))
            continue;
#if defined(Q_OS_WIN)
        if (inRecycleBin && name.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive))
            continue;
#endif
        Entry entry;
        entry.name = name;
        named.append(entry);
    }

    // Qt already read the attributes with the names, so this is the one
    // directory read on Windows too. Hand over the names before the metadata
    // conversion so a large folder can paint while the rows are built.
    if (provisional)
        provisional(named);

    entries->reserve(named.size());
    int namedIndex = 0;
    for (const QFileInfo &info : infos) {
        const QString name = info.fileName();
        if (name == QLatin1String(".") || name == QLatin1String(".."))
            continue;
#if defined(Q_OS_WIN)
        if (inRecycleBin && name.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive))
            continue;
#endif

        Entry entry = named.at(namedIndex++);
        entry.isSymLink = info.isSymLink();
        entry.isDir = info.isDir();
        entry.size = entry.isDir ? 0 : info.size();
        entry.hasSize = !entry.isDir;
        entry.modified = info.lastModified();
        entry.unreadable = !info.exists();
        entries->append(entry);
    }
#endif

    return true;
}

bool LocalBackend::fetch(const VfsUri &uri, const QString &targetFile, QString *error)
{
    return fetchWithReplace(uri, targetFile, error, false);
}

bool LocalBackend::fetchWithReplace(const VfsUri &uri, const QString &targetFile,
                                    QString *error, bool replaceExisting)
{
    // Opening a pipe or a device would wait for data that is not there, so
    // only a regular file has contents to fetch.
    if (!QFileInfo(uri.path).isFile()) {
        if (error)
            *error = QStringLiteral("Could not read %1").arg(uri.path);
        return false;
    }

#if defined(Q_OS_UNIX)
    // The verified byte copy stages, checks and publishes atomically and keeps
    // sparse holes; it also refuses when the destination volume has no room.
    // A source read through a link still fetches the file the link names.
    const QString canonical = QFileInfo(uri.path).canonicalFilePath();
    const QString source = canonical.isEmpty() ? uri.path : canonical;
    FileOps::Progress progress;
    QString copyError;
    if (!RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(targetFile), progress,
                            &copyError, nullptr, replaceExisting)) {
        if (error)
            *error = copyError.isEmpty() ? QStringLiteral("Could not read %1").arg(uri.path)
                                         : copyError;
        return false;
    }
    return true;
#else
    // Copy through a sibling so a failed read never truncates an existing
    // target file.
    const QString staged = AtomicFile::stagingPath(targetFile, QStringLiteral("fetch"));
    if (!QFile::copy(uri.path, staged)) {
        QFile::remove(staged);
        if (error)
            *error = QStringLiteral("Could not read %1").arg(uri.path);
        return false;
    }

    if (!AtomicFile::publish(staged, targetFile, error, false, true, replaceExisting)) {
        QFile::remove(staged);
        return false;
    }

    return true;
#endif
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
    // On a case-insensitive volume the new name exists because it is the source
    // spelled differently. That is a rename, not a collision.
    if (sameFileDifferentCase(uri.path, target)) {
        // Some systems refuse to move a file onto a name that "exists" because
        // it is the same file in another case. A temporary name in the same
        // folder turns the case change into two ordinary renames.
        bool renamed = QFile::rename(uri.path, target);
        if (!renamed) {
            const QString staged = AtomicFile::stagingPath(target, QStringLiteral("case"));
            if (QFile::rename(uri.path, staged)) {
                if (QFile::rename(staged, target))
                    renamed = true;
                else
                    QFile::rename(staged, uri.path); // put the old name back
            }
        }
        if (!renamed) {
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
    if (QFileInfo::exists(target)) {
        if (error)
            *error = QStringLiteral("%1 already exists").arg(newName);
        return false;
    }
    if (!NoReplace::rename(uri.path, target)) {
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

bool LocalBackend::put(const VfsUri &targetDir, const QString &name, const QString &localFile,
                       QString *error)
{
    return putWithReplace(targetDir, name, localFile, error, true);
}

bool LocalBackend::putWithReplace(const VfsUri &targetDir, const QString &name,
                                  const QString &localFile, QString *error,
                                  bool replaceExisting)
{
    const QString dest = QDir(targetDir.path).filePath(name);
#if defined(Q_OS_UNIX)
    // The same verified, sparse-capable copy the other local paths use, with
    // staging and atomic publish inside it.
    const QString canonical = QFileInfo(localFile).canonicalFilePath();
    const QString source = canonical.isEmpty() ? localFile : canonical;
    FileOps::Progress progress;
    QString copyError;
    if (!RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(dest), progress,
                            &copyError, nullptr, replaceExisting)) {
        if (error)
            *error = copyError.isEmpty() ? QStringLiteral("Could not write %1").arg(name)
                                         : copyError;
        return false;
    }
    return true;
#else
    // The copy lands beside the target first and is published only when it is
    // complete. Removing the old file first, as this used to, lost the saved
    // version whenever the copy failed halfway.
    const QString staged = AtomicFile::stagingPath(dest, QStringLiteral("put"));
    if (!QFile::copy(localFile, staged)) {
        QFile::remove(staged);
        if (error)
            *error = QStringLiteral("Could not write %1").arg(name);
        return false;
    }
    if (!AtomicFile::publish(staged, dest, error, false, true, replaceExisting)) {
        QFile::remove(staged);
        return false;
    }
    return true;
#endif
}
