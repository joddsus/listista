#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// Measures how much space a local folder tree uses. It builds on the shared
// raw walker so names that are not valid UTF-8 are read correctly and symbolic
// links are never followed into a cycle. Kept free of widgets: the UI runs it
// on a worker thread, and the rules can be tested against temporary trees.
namespace DiskUsage {

struct FolderSize
{
    // Path relative to the scanned root, with '/' separators.
    QString relativePath;
    // Recursive byte total of regular files under this folder.
    qint64 bytes = 0;
    int files = 0;
    // Folders below this one; the folder itself is not counted.
    int folders = 0;
    // True when this folder itself could not be opened.
    bool unreadable = false;
};

struct Item
{
    QString relativePath;
    qint64 bytes = 0;
    bool isDir = false;
};

struct Result
{
    QString root;
    qint64 totalBytes = 0;
    int files = 0;
    // Folders below the root; the root itself is not counted.
    int folders = 0;
    // Links are counted as entries and skipped, so they add no bytes and no
    // cycle. Special files (sockets, devices) are ignored the same way.
    int symlinksSkipped = 0;
    // Entries whose metadata could not be read, including files that vanished
    // between the folder read and the stat.
    int unreadableEntries = 0;
    // Folders below the root that could not be opened, as relative paths.
    QStringList unreadableFolders;
    // Direct child folders of the root with their recursive sizes, largest
    // first. Empty folders and unreadable folders are included.
    QVector<FolderSize> children;
    // Largest regular files and folders anywhere below the root, largest
    // first. A folder's bytes are its recursive total. At most `largestCount`
    // entries are kept.
    QVector<Item> largest;
    // True when the cancellation callback stopped the scan. Partial totals
    // must not be shown as if they were complete.
    bool cancelled = false;
    // True when the callback's maxEntries limit stopped the scan. Like a
    // cancelled scan, the totals are partial and must not be shown as final.
    bool truncated = false;
    // Directory entries the walk looked at, so a caller sharing one budget
    // across several scans knows how much it spent.
    int entriesVisited = 0;
    // Set when the root itself is missing or cannot be read.
    QString error;
};

struct Callbacks
{
    // Return true to stop. Polled before each folder and each entry.
    std::function<bool()> cancelled;
    // Called with the current folder or entry, for a progress line.
    std::function<void(const QString &)> current;
    // Stop after this many directory entries when positive; 0 means no limit.
    // A capped scan sets Result::truncated and its totals are partial.
    int maxEntries = 0;
};

// Scans `root` recursively and returns the total bytes, per-folder recursive
// sizes and the largest items. Hidden entries are included by default so the
// total is the real folder size. Symbolic links are skipped rather than
// followed, which also makes a link cycle harmless. An unreadable subfolder is
// reported and the rest of the tree is still measured. With
// Callbacks::maxEntries the walk stops at that many entries and marks the
// result truncated.
Result scan(const QString &root, bool includeHidden = true, int largestCount = 50,
            const Callbacks &callbacks = Callbacks());

// One sentence describing a result, used by the dialog and the tests.
QString summary(const Result &result);

} // namespace DiskUsage
