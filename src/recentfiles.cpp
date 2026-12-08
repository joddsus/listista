#include "recentfiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFileInfoList>

#include <algorithm>

namespace RecentFiles {
namespace {

struct Candidate
{
    QString path;
    QString name;
    QString folder;
    qint64 bytes;
    QDateTime modified;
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

    QDir::Filters filters = QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    if (query.includeHidden)
        filters |= QDir::Hidden;

    const int maximum = qMax(1, query.maximumEntries);
    QVector<Candidate> kept;
    kept.reserve(qMin(maximum, 256));

    QStringList pending;
    pending.append(root);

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

        const QString folder = pending.takeLast();
        if (isExcluded(folder, query.excludedPaths))
            continue;

        const QDir dir(folder);
        const QFileInfoList entries = dir.entryInfoList(filters, QDir::NoSort);
        if (entries.isEmpty()) {
            // An empty folder and a folder that refuses to be listed look the
            // same through entryInfoList; only the permission says which it is.
            if (!dir.isReadable())
                result.unreadableFolders.append(folder);
            else
                ++result.scannedFolders;
            continue;
        }
        ++result.scannedFolders;
        if (callbacks.current)
            callbacks.current(folder);

        for (const QFileInfo &info : entries) {
            if (callbacks.cancelled && callbacks.cancelled()) {
                result.cancelled = true;
                stopped = true;
                break;
            }
            if (info.isDir()) {
                pending.append(info.absoluteFilePath());
                continue;
            }
            // Regular files only. A link, socket or device was not modified by
            // anything this list could open, so it is not a recent file.
            if (!info.isFile())
                continue;
            ++result.scannedFiles;

            const QDateTime modified = info.lastModified();
            if (!modified.isValid())
                continue;
            if (query.modifiedAfter.isValid() && modified < query.modifiedAfter)
                continue;

            Candidate candidate{info.absoluteFilePath(), info.fileName(), folder,
                                info.size(), modified};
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
