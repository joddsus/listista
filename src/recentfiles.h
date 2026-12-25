#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// "Recently modified": the files under a folder that changed in the last days,
// newest first. Kept free of widgets and of the application's own settings so
// the walk can run on a worker thread, in a test or from a script.
//
// The scan is bounded three ways — a time budget, a maximum number of rows and
// a cancellation poll — and it reports which bound it hit, so an incomplete
// list is never presented as the true newest files.
namespace RecentFiles {

struct Query
{
    // Absolute path of the folder to walk. Nothing outside it is read.
    QString root;
    // Only files modified at or after this moment. An invalid value keeps
    // every file, whatever its age.
    QDateTime modifiedAfter;
    // Newest entries kept. Older matches are dropped and `truncated` is set.
    int maximumEntries = 200;
    // Hidden folders (a leading dot on Unix, the hidden attribute on Windows)
    // are not entered unless this is set, which keeps caches, configuration
    // and version-control trees out of the list by default.
    bool includeHidden = false;
    // Absolute folders that are never entered, for the application's own
    // configuration, cache and data trees.
    QStringList excludedPaths;
    // Stop after this many milliseconds and say so. Zero means no limit.
    int timeBudgetMs = 2000;
};

struct Entry
{
    // Display paths. A name that is not valid UTF-8 keeps its escaped display
    // form here (bytes such as 0xFF become \xFF), so two different names never
    // look the same.
    QString path;  // absolute local path
    QString name;  // file name without its folder
    QString folder; // the folder that holds it, absolute
    qint64 bytes = 0;
    QDateTime modified;
    // Exact absolute bytes when the file's name, or a folder above it, has no
    // QString form; empty otherwise. A caller opens or reveals the file by
    // these bytes, because no QString path reaches it.
    QByteArray rawPath;
};

struct Result
{
    QVector<Entry> entries; // newest first, then by path
    int scannedFolders = 0;
    int scannedFiles = 0;
    bool cancelled = false;
    bool truncated = false;       // more matches than `maximumEntries`
    bool budgetExhausted = false;
    QStringList unreadableFolders;
};

struct Callbacks
{
    // Return true to stop. Polled for every folder and every entry.
    std::function<bool()> cancelled;
    // Called with the folder the walk is reading, for a progress line.
    std::function<void(const QString &)> current;
};

// Walks `query.root` synchronously. Only regular files are reported: folders,
// symbolic links, sockets and devices are never listed, and links are not
// followed.
Result scan(const Query &query, const Callbacks &callbacks = Callbacks());

// The moment `days` days before `now`. A non-positive day count yields an
// invalid QDateTime, which means "no cutoff".
QDateTime cutoff(int days, const QDateTime &now);

// Whole seconds from `modified` to `now`, never negative.
qint64 ageSeconds(const QDateTime &modified, const QDateTime &now);

// The sentence shown above the list. It names every reason the list may be
// short — cancellation, the row limit, the time budget, unreadable folders —
// instead of leaving the reader to guess.
QString summary(const Result &result);

} // namespace RecentFiles
