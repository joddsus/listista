#include "flatscan.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QObject>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#elif defined(Q_OS_WIN)
#include "winpath.h"
#endif

namespace FlatScan {

QVector<Entry> scanLocal(const QString &root, bool showHidden, QString *error, int maxEntries)
{
    QVector<Entry> entries;
    if (!QFileInfo(root).isDir()) {
        if (error)
            *error = QObject::tr("Flat View works in a local folder.");
        return entries;
    }

    // A folder that cannot be read must not look like an empty one: QDirIterator
    // yields nothing and no error for it, so ask before scanning. This matches
    // the local backend's rule for an ordinary listing.
#if defined(Q_OS_UNIX)
    DIR *handle = ::opendir(QFile::encodeName(root).constData());
    if (!handle) {
        if (error)
            *error = QObject::tr("%1 cannot be read").arg(root);
        return entries;
    }
    ::closedir(handle);
#elif defined(Q_OS_WIN)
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

    return entries;
}

} // namespace FlatScan
