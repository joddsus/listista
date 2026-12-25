#include "recentfiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <algorithm>

#include "rawname.h"
#include "rawwalk.h"

namespace RecentFiles {
namespace {

struct Candidate
{
    QString path;
    QString name;
    QString folder;
    qint64 bytes;
    QDateTime modified;
    QByteArray rawPath;
};

// A total order: newest first, and two files of the same age by path, so the
// list never shuffles between two scans of an unchanged folder.
bool newerFirst(const Candidate &a, const Candidate &b)
{
    if (a.modified != b.modified)
        return a.modified > b.modified;
    return a.path < b.path;
}

Qt::CaseSensitivity pathCase()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

// True when `folder` is one of the excluded trees. Compared by whole path
// components, so excluding "/home/me/work" does not hide "/home/me/workshop".
bool isExcluded(const QString &folder, const QStringList &excludedPaths)
{
    if (excludedPaths.isEmpty())
        return false;

    const QString clean = QDir::cleanPath(folder);
    const Qt::CaseSensitivity cs = pathCase();
    for (const QString &path : excludedPaths) {
        if (path.isEmpty())
            continue;
        const QString other = QDir::cleanPath(QDir(path).absolutePath());
        if (other.isEmpty() || other == QLatin1String("/"))
            continue;
        if (clean.compare(other, cs) == 0)
            return true;
        if (clean.startsWith(other + QLatin1Char('/'), cs))
            return true;
    }
    return false;
}

} // namespace

QDateTime cutoff(int days, const QDateTime &now)
{
    if (days <= 0 || !now.isValid())
        return QDateTime();
    return now.addDays(-days);
}

qint64 ageSeconds(const QDateTime &modified, const QDateTime &now)
{
    if (!modified.isValid() || !now.isValid())
        return 0;
    const qint64 seconds = modified.secsTo(now);
    return seconds < 0 ? 0 : seconds;
}

Result scan(const Query &query, const Callbacks &callbacks)
{
    Result result;

    const QFileInfo rootInfo(query.root);
    if (query.root.isEmpty() || !rootInfo.isDir())
        return result;
    const QString root = rootInfo.absoluteFilePath();

    QElapsedTimer clock;
    clock.start();

    const int maximum = qMax(1, query.maximumEntries);
    QVector<Candidate> kept;
    kept.reserve(qMin(maximum, 256));

    // A folder the walk has yet to read. A folder whose own name is not valid
    // UTF-8 has no QString path, so the walk carries the exact bytes and the
    // escaped display form separately, the same way the shared raw reader does.
    struct Pending
    {
        QByteArray rawPath;
        QString displayPath;
        bool lossy = false;
    };
    QVector<Pending> pending;
    pending.append(Pending{QFile::encodeName(root), root, false});

    bool stopped = false;
    while (!pending.isEmpty() && !stopped) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            result.cancelled = true;
            break;
        }
        if (query.timeBudgetMs > 0 && clock.elapsed() > query.timeBudgetMs) {
            result.budgetExhausted = true;
            break;
        }

        const Pending folder = pending.takeLast();
        if (isExcluded(folder.displayPath, query.excludedPaths))
            continue;

        // The shared raw reader, so a file whose name is not valid UTF-8 is
        // found and reported with its exact bytes instead of being dropped by
        // Qt's reader with the rest of the unseen entries.
        QVector<RawWalk::Item> entries;
        if (!RawWalk::readFolderBytes(folder.rawPath, query.includeHidden, true, &entries)) {
            result.unreadableFolders.append(folder.displayPath);
            continue;
        }
        ++result.scannedFolders;
        if (callbacks.current)
            callbacks.current(folder.displayPath);

        for (const RawWalk::Item &item : entries) {
            if (callbacks.cancelled && callbacks.cancelled()) {
                result.cancelled = true;
                stopped = true;
                break;
            }
            // A link is never followed and is not a file this list could open,
            // which is the same rule the Qt reader applied before.
            if (item.isSymLink)
                continue;
            const bool lossy = folder.lossy || !item.rawName.isEmpty();
            // The full display path of a lossy name is escaped as a whole, so
            // its leaf has the same spelling the full path shows.
            const QString displayPath = lossy
                ? RawName::display(item.rawFullPath)
                : folder.displayPath + QLatin1Char('/') + item.name;
            if (item.isDir) {
                pending.append(Pending{item.rawFullPath, displayPath, lossy});
                continue;
            }
            // Regular files only. A socket or device was not modified by
            // anything this list could open, so it is not a recent file.
            if (!item.isFile || !item.hasMetadata)
                continue;
            ++result.scannedFiles;

            const QDateTime modified = item.modified;
            if (!modified.isValid())
                continue;
            if (query.modifiedAfter.isValid() && modified < query.modifiedAfter)
                continue;

            const QString name = lossy
                ? displayPath.section(QLatin1Char('/'), -1)
                : item.name;
            Candidate candidate{displayPath, name, folder.displayPath, item.size, modified,
                                lossy ? item.rawFullPath : QByteArray()};
            if (kept.size() < maximum) {
                kept.append(candidate);
                continue;
            }

            // Keep the newest `maximum`: replace the oldest kept entry only
            // when this one is newer, and remember that something was dropped.
            result.truncated = true;
            int oldest = 0;
            for (int i = 1; i < kept.size(); ++i) {
                if (newerFirst(kept.at(oldest), kept.at(i)))
                    oldest = i;
            }
            if (newerFirst(candidate, kept.at(oldest)))
                kept[oldest] = candidate;
        }
    }

    std::sort(kept.begin(), kept.end(), newerFirst);
    result.entries.reserve(kept.size());
    for (const Candidate &candidate : kept) {
        Entry entry;
        entry.path = candidate.path;
        entry.name = candidate.name;
        entry.folder = candidate.folder;
        entry.bytes = candidate.bytes;
        entry.modified = candidate.modified;
        entry.rawPath = candidate.rawPath;
        result.entries.append(entry);
    }
    return result;
}

QString summary(const Result &result)
{
    const auto translate = [](const char *text) {
        return QCoreApplication::translate("RecentFiles", text);
    };

    if (result.cancelled)
        return translate("Stopped. The list is incomplete.");

    QString text = result.entries.size() == 1
        ? translate("1 file, newest first.")
        : translate("%1 files, newest first.").arg(result.entries.size());

    if (result.truncated) {
        text += QLatin1Char(' ');
        text += translate("Only the newest %1 are shown.").arg(result.entries.size());
    }
    if (result.budgetExhausted) {
        text += QLatin1Char(' ');
        text += translate("Stopped after the time limit; folders not read are not in the list.");
    }
    if (!result.unreadableFolders.isEmpty()) {
        text += QLatin1Char(' ');
        text += result.unreadableFolders.size() == 1
            ? translate("1 folder could not be read.")
            : translate("%1 folders could not be read.")
                  .arg(result.unreadableFolders.size());
    }
    return text;
}

} // namespace RecentFiles
