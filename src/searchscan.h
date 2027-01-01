#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

#include <functional>

#include <QVector>

// A recursive search over a local folder tree or over a VFS location (archive,
// FTP/SFTP/SMB). Kept free of widgets so the same scan can run in a worker
// thread, in a test or from a script. Name, extension, size and date filters
// match Listi's search; content search is a local-only addition of the Qt port.
namespace SearchScan {

struct Query
{
    // How `nameContains` is matched against the entry name. All three modes
    // ignore case; Glob must match the whole name, Regex may match any part.
    enum class NameMatch { Contains, Glob, Regex };
    NameMatch nameMatch = NameMatch::Contains;
    QString nameContains;      // plain text, glob pattern or regular expression
    QString extension;         // without the dot; empty means any
    qint64 minBytes = 0;       // 0 = no lower bound
    qint64 maxBytes = -1;      // < 0 = no upper bound
    QDateTime modifiedAfter;   // invalid = no date filter
    bool includeFolders = false;
    bool includeHidden = false;
    // When true and nameContains is set, a regular text file also matches when
    // its contents contain the text. Binary files are never read for content.
    bool searchContents = false;
    qint64 maxContentBytes = 2 * 1024 * 1024;
    int maximumResults = 5000;
};

struct Result
{
    // Local scans return absolute paths; a VFS scan returns full entry URIs.
    QStringList matches;
    // Exact path bytes for each entry in `matches`, in the same order, on a
    // local Unix scan. Empty for a VFS entry. A name that is not valid UTF-8
    // can only be opened through these bytes.
    QVector<QByteArray> rawMatches;
    // True for each entry in `matches` that is a folder, in the same order.
    QVector<bool> matchIsDir;
    // Metadata for each entry in `matches`, in the same order: the file size
    // in bytes (-1 for a folder or when the backend did not report one) and
    // the modification time (invalid when it is unknown). Stored here while
    // the scan runs, so the result list never stats files on the UI thread.
    QVector<qint64> matchSizes;
    QVector<QDateTime> matchModified;
    QStringList unreadableFolders;
    int scannedEntries = 0;
    int contentFilesRead = 0;
    bool cancelled = false;
    bool truncated = false;
    // A VFS scan cannot read file contents, so it says so instead of quietly
    // matching only names.
    bool contentSearchSkipped = false;
};

struct Callbacks
{
    // Return true to stop. Polled for every entry, so a huge folder answers a
    // cancel promptly.
    std::function<bool()> cancelled;
    // Called with the entry the scan is looking at, for a progress line.
    std::function<void(const QString &)> current;
    // Called with the new match count whenever an entry is added.
    std::function<void(int)> matched;
};

// Checks a query before a scan starts, so an invalid regular expression or
// glob is reported while the criteria dialog is still open. Sets `error` and
// returns false for a pattern that cannot run; other queries always pass.
bool validateNamePattern(const Query &query, QString *error = nullptr);

// Runs the scan synchronously. The caller is responsible for putting it on a
// worker thread when the tree can be large.
Result run(const QString &root, const Query &query, const Callbacks &callbacks = Callbacks());

// The same filters over a VFS URI (an archive folder or a remote folder).
// Folders that cannot be listed are reported in `unreadableFolders` and the
// scan continues elsewhere; `matches` holds full entry URIs. Digital content
// is not downloaded, so `query.searchContents` cannot be honoured and
// `contentSearchSkipped` is set.
Result runVfs(const QString &rootUri, const Query &query,
              const Callbacks &callbacks = Callbacks());

// True when `path` is a readable text file no larger than `maxBytes` whose
// contents contain `needle` (case-insensitive). Sets `error` when the file
// could not be read. Binary files (a NUL byte in the first 8 KB) return false
// with an empty error.
bool contentMatches(const QString &path, const QString &needle, qint64 maxBytes,
                    QString *error = nullptr);

// The sentence shown above a result list, so limit, cancellation, completion,
// skipped content search and unreadable folders are never confused with one
// another.
QString summary(const Result &result);

} // namespace SearchScan
