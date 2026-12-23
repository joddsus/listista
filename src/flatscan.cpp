#include "flatscan.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QObject>

#include "rawname.h"

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <sys/stat.h>
#elif defined(Q_OS_WIN)
#include "winpath.h"
#endif

namespace FlatScan {

#if defined(Q_OS_UNIX)
namespace {

qint64 modifiedMs(const struct ::stat &st)
{
#if defined(Q_OS_MACOS)
    const qint64 nsec = qint64(st.st_mtimespec.tv_nsec);
#else
    const qint64 nsec = qint64(st.st_mtim.tv_nsec);
#endif
    return qint64(st.st_mtime) * 1000 + nsec / 1000000;
}

// Walks one folder with raw reads. `dirRel` is the relative path bytes from the
// scanned root, and `dirRelName` the same path in display form. A name whose
// bytes are not valid UTF-8 gets its escaped display form and keeps the exact
// relative bytes in `rawName`, so Flat View shows the entry and can open it the
// way the ordinary folder view does. Links are listed but never followed, and a
// folder that cannot be read is skipped, which is what QDirIterator did.
void walkUnix(const QByteArray &dirFull, const QByteArray &dirRel, const QString &dirRelName,
              bool ancestorLossy, bool showHidden, int maxEntries, QVector<Entry> *entries)
{
    DIR *handle = ::opendir(dirFull.constData());
    if (!handle)
        return;

    while (const dirent *item = ::readdir(handle)) {
        if (entries->size() >= maxEntries)
            break;

        const char *raw = item->d_name;
        if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0')))
            continue;
        // On Unix Qt's Hidden filter means a name that starts with a dot.
        if (!showHidden && raw[0] == '.')
            continue;

        const QByteArray rawLeaf(raw);
        const QString decodedLeaf = QFile::decodeName(rawLeaf);
        const bool leafLossy = RawName::isLossy(rawLeaf, decodedLeaf);
        const bool lossy = ancestorLossy || leafLossy;

        const QByteArray relRaw = dirRel.isEmpty() ? rawLeaf : dirRel + '/' + rawLeaf;
        const QByteArray full = RawName::path(dirFull, rawLeaf);

        Entry entry;
        if (lossy) {
            entry.rawName = relRaw;
            entry.name = RawName::display(relRaw);
        } else if (dirRelName.isEmpty()) {
            entry.name = decodedLeaf;
        } else {
            entry.name = dirRelName + QLatin1Char('/') + decodedLeaf;
        }

        struct stat link;
        const bool linkKnown = ::lstat(full.constData(), &link) == 0;
        entry.isSymLink = linkKnown && S_ISLNK(link.st_mode);

        struct stat target;
        bool targetKnown = false;
        if (linkKnown) {
            target = link;
            targetKnown = true;
            if (entry.isSymLink)
                targetKnown = ::stat(full.constData(), &target) == 0;
        }

        entry.isDir = targetKnown && S_ISDIR(target.st_mode);
        entry.size = entry.isDir
            ? 0
            : (targetKnown ? qint64(target.st_size) : (linkKnown ? qint64(link.st_size) : 0));
        entry.hasSize = !entry.isDir;
        if (targetKnown)
            entry.modified = QDateTime::fromMSecsSinceEpoch(modifiedMs(target));
        else if (linkKnown)
            entry.modified = QDateTime::fromMSecsSinceEpoch(modifiedMs(link));
        entry.unreadable = !targetKnown;
        entries->append(entry);

        // Descend only into a real folder. A link to a folder is one row, so a
        // link loop cannot make Flat View walk forever.
        if (linkKnown && S_ISDIR(link.st_mode) && !S_ISLNK(link.st_mode)
            && entries->size() < maxEntries) {
            const QString relName = lossy ? RawName::display(relRaw)
                                          : (dirRelName.isEmpty()
                                                 ? decodedLeaf
                                                 : dirRelName + QLatin1Char('/') + decodedLeaf);
            walkUnix(full, relRaw, relName, lossy, showHidden, maxEntries, entries);
        }
    }
    ::closedir(handle);
}

} // namespace
#endif

QVector<Entry> scanLocal(const QString &root, bool showHidden, QString *error, int maxEntries)
{
    QVector<Entry> entries;
    if (!QFileInfo(root).isDir()) {
        if (error)
            *error = QObject::tr("Flat View works in a local folder.");
        return entries;
    }

#if defined(Q_OS_UNIX)
    // A folder that cannot be read must not look like an empty one. The same
    // check the local backend makes for an ordinary listing.
    const QByteArray rootRaw = QFile::encodeName(root);
    DIR *handle = ::opendir(rootRaw.constData());
    if (!handle) {
        if (error)
            *error = QObject::tr("%1 cannot be read").arg(root);
        return entries;
    }
    ::closedir(handle);

    walkUnix(rootRaw, QByteArray(), QString(), false, showHidden, maxEntries, &entries);
#else
    // A folder that cannot be read must not look like an empty one: QDirIterator
    // yields nothing and no error for it, so ask before scanning. This matches
    // the local backend's rule for an ordinary listing.
#if defined(Q_OS_WIN)
    if (!WinPath::folderCanBeRead(root)) {
        if (error)
            *error = QObject::tr("%1 cannot be read").arg(root);
        return entries;
    }
#endif

    QDir::Filters filters = QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot;
    if (showHidden)
        filters |= QDir::Hidden;

    QDir base(root);
    QDirIterator it(root, filters, QDirIterator::Subdirectories);
    while (it.hasNext() && entries.size() < maxEntries) {
        it.next();
        const QFileInfo info = it.fileInfo();
        const QString relative = base.relativeFilePath(info.absoluteFilePath());
        if (relative.isEmpty() || relative == QLatin1String("."))
            continue;

        Entry entry;
        entry.name = QDir::fromNativeSeparators(relative);
        entry.size = info.isDir() ? 0 : info.size();
        entry.hasSize = !info.isDir();
        entry.modified = info.lastModified();
        entry.isDir = info.isDir();
        entry.isSymLink = info.isSymLink();
        entry.unreadable = !info.exists();
        entries.append(entry);
    }
#endif

    return entries;
}

} // namespace FlatScan
