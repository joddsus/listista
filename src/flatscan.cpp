#include "flatscan.h"

#include <QFileInfo>
#include <QObject>

#include "rawwalk.h"

namespace FlatScan {

QVector<Entry> scanLocal(const QString &root, bool showHidden, QString *error, int maxEntries)
{
    QVector<Entry> entries;
    if (!QFileInfo(root).isDir()) {
        if (error)
            *error = QObject::tr("Flat View works in a local folder.");
        return entries;
    }

    RawWalk::Options options;
    options.includeHidden = showHidden;
    options.wantMetadata = true;
    options.maxEntries = maxEntries;
    if (!RawWalk::walk(
            root, options,
            [&entries](const RawWalk::Item &item) {
                Entry entry;
                entry.name = item.relativePath;
                entry.rawName = item.rawRelativePath;
                entry.size = item.size;
                entry.hasSize = !item.isDir;
                entry.modified = item.modified;
                entry.isDir = item.isDir;
                entry.isSymLink = item.isSymLink;
                entry.unreadable = item.unreadable;
                entries.append(entry);
                return true;
            },
            error, nullptr)) {
        return QVector<Entry>();
    }
    return entries;
}

} // namespace FlatScan
