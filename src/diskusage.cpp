#include "diskusage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <algorithm>

#include "format.h"
#include "rawwalk.h"

namespace {

struct Totals
{
    qint64 bytes = 0;
    int files = 0;
    int folders = 0;
};

struct Context
{
    bool includeHidden = true;
    int largestCount = 50;
    DiskUsage::Callbacks callbacks;
    DiskUsage::Result result;
    int visited = 0;

    bool stopped()
    {
        if (result.cancelled || result.truncated)
            return true;
        if (callbacks.cancelled && callbacks.cancelled()) {
            result.cancelled = true;
            return true;
        }
        return false;
    }

    // True when the entry budget is spent. The caller records the stop and
    // treats the totals as partial.
    bool atBudgetLimit() const
    {
        return callbacks.maxEntries > 0 && visited >= callbacks.maxEntries;
    }

    void current(const QString &path)
    {
        if (callbacks.current)
            callbacks.current(path);
    }

    // Keeps the largest entries sorted by bytes descending, then path, so the
    // result is deterministic and memory stays bounded on a huge tree.
    void keepLargest(const DiskUsage::Item &item)
    {
        if (largestCount <= 0)
            return;
        const auto before = [](const DiskUsage::Item &other, const DiskUsage::Item &value) {
            if (other.bytes != value.bytes)
                return other.bytes > value.bytes;
            return other.relativePath < value.relativePath;
        };
        auto at = std::lower_bound(result.largest.begin(), result.largest.end(), item, before);
        const int index = int(at - result.largest.begin());
        if (index >= largestCount)
            return;
        result.largest.insert(index, item);
        if (result.largest.size() > largestCount)
            result.largest.removeLast();
    }
};

// Reads one folder and fills the totals for its subtree. Returns false only
// when the folder itself could not be read; the caller records the difference
// between the root (an error) and a subfolder (an unreadable folder).
bool scanFolder(const QString &dirDisplay, const QByteArray &dirRaw, const QString &relPath,
                bool isRoot, Context &ctx, Totals *totalsOut)
{
    if (ctx.stopped())
        return false;
    if (ctx.atBudgetLimit()) {
        ctx.result.truncated = true;
        return false;
    }

    ctx.current(relPath.isEmpty() ? dirDisplay : relPath);

    QVector<RawWalk::Item> items;
    if (!RawWalk::readFolderBytes(dirRaw, ctx.includeHidden, true, &items)) {
        if (!ctx.stopped()) {
            if (isRoot) {
                ctx.result.error = QObject::tr("%1 cannot be read").arg(dirDisplay);
            } else {
                ctx.result.unreadableFolders.append(relPath);
            }
        }
        return false;
    }

    Totals totals;
    for (const RawWalk::Item &item : items) {
        if (ctx.stopped())
            return false;
        if (ctx.atBudgetLimit()) {
            ctx.result.truncated = true;
            return false;
        }
        ++ctx.visited;

        const QString rel = relPath.isEmpty() ? item.name : relPath + QLatin1Char('/') + item.name;
        ctx.current(rel);

        // A link is one entry and is never followed. This is what makes a link
        // back to an ancestor harmless instead of an endless recursion.
        if (item.isSymLink) {
            ++ctx.result.symlinksSkipped;
            continue;
        }

        if (item.isDir) {
            const QString childDisplay = dirDisplay.endsWith(QLatin1Char('/'))
                ? dirDisplay + item.name
                : dirDisplay + QLatin1Char('/') + item.name;
            const QByteArray childRaw = item.rawFullPath.isEmpty()
                ? QFile::encodeName(childDisplay)
                : item.rawFullPath;
            Totals child;
            if (!scanFolder(childDisplay, childRaw, rel, false, ctx, &child)) {
                if (ctx.stopped())
                    return false;
                child = Totals();
                // The child folder itself is still counted below.
                DiskUsage::FolderSize entry;
                entry.relativePath = rel;
                entry.unreadable = true;
                if (isRoot)
                    ctx.result.children.append(entry);
                ++totals.folders;
                DiskUsage::Item folderItem;
                folderItem.relativePath = rel;
                folderItem.bytes = 0;
                folderItem.isDir = true;
                ctx.keepLargest(folderItem);
                continue;
            }

            totals.bytes += child.bytes;
            totals.files += child.files;
            totals.folders += 1 + child.folders;

            if (isRoot) {
                DiskUsage::FolderSize entry;
                entry.relativePath = rel;
                entry.bytes = child.bytes;
                entry.files = child.files;
                entry.folders = child.folders;
                ctx.result.children.append(entry);
            }
            DiskUsage::Item folderItem;
            folderItem.relativePath = rel;
            folderItem.bytes = child.bytes;
            folderItem.isDir = true;
            ctx.keepLargest(folderItem);
            continue;
        }

        if (item.unreadable) {
            // The entry disappeared between the directory read and its stat,
            // or its metadata could not be obtained. Count it and move on.
            ++ctx.result.unreadableEntries;
            continue;
        }

        if (!item.isFile)
            continue; // a special entry: socket, FIFO or device

        totals.bytes += item.size;
        ++totals.files;
        DiskUsage::Item fileItem;
        fileItem.relativePath = rel;
        fileItem.bytes = item.size;
        fileItem.isDir = false;
        ctx.keepLargest(fileItem);
    }

    *totalsOut = totals;
    return true;
}

} // namespace

namespace DiskUsage {

Result scan(const QString &root, bool includeHidden, int largestCount,
            const Callbacks &callbacks)
{
    Context ctx;
    ctx.includeHidden = includeHidden;
    ctx.largestCount = largestCount < 0 ? 0 : largestCount;
    ctx.callbacks = callbacks;
    ctx.result.root = root;

    if (root.isEmpty()) {
        ctx.result.error = QObject::tr("No folder to measure.");
        return ctx.result;
    }
    if (!QFileInfo(root).isDir()) {
        ctx.result.error = QObject::tr("%1 is not a folder.").arg(root);
        return ctx.result;
    }

    Totals totals;
    if (!scanFolder(root, QFile::encodeName(root), QString(), true, ctx, &totals)) {
        ctx.result.entriesVisited = ctx.visited;
        if (!ctx.result.cancelled && !ctx.result.truncated && ctx.result.error.isEmpty())
            ctx.result.error = QObject::tr("%1 cannot be read").arg(root);
        return ctx.result;
    }

    ctx.result.entriesVisited = ctx.visited;
    ctx.result.totalBytes = totals.bytes;
    ctx.result.files = totals.files;
    ctx.result.folders = totals.folders;

    std::sort(ctx.result.children.begin(), ctx.result.children.end(),
              [](const FolderSize &a, const FolderSize &b) {
                  if (a.bytes != b.bytes)
                      return a.bytes > b.bytes;
                  if (a.unreadable != b.unreadable)
                      return !a.unreadable;
                  return a.relativePath < b.relativePath;
              });
    return ctx.result;
}

QString summary(const Result &result)
{
    if (!result.error.isEmpty())
        return result.error;

    QStringList parts;
    parts.append(QObject::tr("Total: %1 in %2 and %3")
                     .arg(humanSize(result.totalBytes), fileCount(result.files),
                          folderCount(result.folders)));
    if (result.symlinksSkipped > 0)
        parts.append(QObject::tr("%1 skipped").arg(symlinkCount(result.symlinksSkipped)));
    if (result.unreadableEntries > 0)
        parts.append(unreadableCount(result.unreadableEntries));
    if (!result.unreadableFolders.isEmpty())
        parts.append(QObject::tr("%1 that could not be read")
                         .arg(folderCount(int(result.unreadableFolders.size()))));
    if (result.cancelled)
        parts.append(QObject::tr("Cancelled"));
    if (result.truncated)
        parts.append(QObject::tr("Stopped at the size limit"));
    return parts.join(QStringLiteral(" · "));
}

} // namespace DiskUsage
