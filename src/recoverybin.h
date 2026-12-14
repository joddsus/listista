#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include "fileops.h"

// A recovery bin for operations that would otherwise destroy data for good.
//
// Listista cannot bring back a file it unlinked: the bytes are gone. Instead of
// pretending otherwise, a "permanent" delete first moves the entry into a
// private, per-session folder under the user's data directory (a rename when the
// filesystem allows it, a verified copy otherwise) and records where it came
// from, so Undo can put it back and "Empty deleted files" can really free the
// space. Nothing is destroyed until that command runs.
//
// The module is widget-free so the whole path can be tested without a GUI.
namespace RecoveryBin {

struct Item
{
    QString originalPath; // where the entry lived, or the folder it lived in
    QByteArray rawName;   // its leaf bytes when they are not valid UTF-8
    QString storedPath;   // where the bin keeps it
    QString binRoot;      // the bin folder this item belongs to
    // The entry's shape when it was taken: names, types, sizes, timestamps and
    // link text. It is built without reading file contents, so taking a large
    // folder is still a rename rather than a full read. Undo refuses a copy
    // whose shape changed; a rewrite that keeps every one of those values would
    // not be noticed, which is documented in docs/SAFETY_FIXES.md.
    QString fingerprint;
    bool storedByCopy = false; // the bin is on another filesystem
};

struct TakeResult
{
    QVector<Item> stored; // entries that really left their folder
    QStringList failed;   // paths that stayed where they were
    QStringList errors;   // one message per failed path
    QString error;        // all messages, joined
    bool cancelled = false;
};

// One entry as the bin can show it in a list. The undo journal is session-only,
// so a browse dialog reads this instead: everything it needs is stored next to
// the entry, which is what makes the bin usable after a restart.
struct StoredEntry
{
    Item item;
    QString name;        // the original leaf name, or the stored one when unknown
    qint64 bytes = 0;
    bool restorable = false;
    QString problem;     // why it cannot be restored, when it cannot
};

// The folder that holds every session bin, and this process's own bin inside it.
QString baseRoot();
QString sessionRoot();

// Everything the bin holds, newest folder first. With an empty `root` this
// walks every session bin under baseRoot(), so entries deleted before a restart
// are listed too; passing a folder lists just that one.
QVector<StoredEntry> list(const QString &root = QString());

// Moves each local path into `root`. Everything is checked first: a missing or
// unreadable path, a path inside the bin itself, or a bin that cannot be
// created refuses the whole call and leaves every entry untouched.
TakeResult take(const QStringList &paths, const QString &root,
                const FileOps::Progress &progress = FileOps::Progress());

// One entry whose leaf has no QString form. `folder` is the ordinary folder the
// name belongs in and `name` is its exact leaf bytes. `sourcePath` is where the
// entry is now, when that is not `folder`/`name`: an entry taken out of the
// trash lives under the trash's stored name, while the name to record and
// restore is the original one.
struct RawEntry
{
    QString folder;
    QByteArray name;
    QString sourcePath;
};

// The same take, for entries whose own name is not valid UTF-8. The bytes go
// into the record beside the stored entry, so a restore puts the same name back
// instead of one built from replacement characters.
TakeResult takeRaw(const QVector<RawEntry> &entries, const QString &root,
                   const FileOps::Progress &progress = FileOps::Progress());

// Puts one entry back where it came from. Idempotent: an entry that is already
// back (and still matches its fingerprint) counts as success, so a retried undo
// does not get stuck on the items a previous attempt restored.
bool restore(const Item &item, QString *error,
             const FileOps::Progress &progress = FileOps::Progress());

// Deletes one stored entry (and its record) for good. Missing already counts as
// done so a retried purge cannot fail, and a path outside the entry's own bin
// folder is refused instead of followed.
bool purgeEntry(const Item &item, QString *error);

// What a batch of restores or purges did. `done` counts entries that fully
// succeeded, not attempts, and `failed` holds one path per entry left behind
// with the matching message in `problems`, so a job report can show what stayed
// in the bin. `error` is those problems joined, with `errorPrefix` in front.
struct BatchResult
{
    int done = 0;
    QStringList failed;
    QStringList problems;
    QString error;
};

// Restores each item, deepest path first so a nested entry never lands before
// the folder that holds it, stopping when progress.cancelled(). This is the one
// restore batch (undo and the Deleted files dialog both use it) and it owns the
// item accounting: the progress object hears about each entry exactly once.
// `errorPrefix` heads `error` when something was left behind, which is what a
// journal undo needs to say which operation failed.
BatchResult restoreEach(const QVector<Item> &items,
                        const FileOps::Progress &progress = FileOps::Progress(),
                        const QString &errorPrefix = QString());

// Deletes each item for good, stopping when progress.cancelled(). Shares the
// same loop and accounting as restoreEach().
BatchResult purgeEach(const QVector<Item> &items,
                      const FileOps::Progress &progress = FileOps::Progress());

// Deletes everything the bin holds, across all sessions, one whole entry at a
// time: a cancelled purge leaves entries that are complete, never half of one,
// and every removed entry takes its record with it. Stops when
// progress.cancelled(), and `entriesRemoved` counts the entries that fully went.
// Like every other long call here, it belongs on a worker thread.
bool purge(QString *error, int *entriesRemoved = nullptr,
           const FileOps::Progress &progress = FileOps::Progress());

// What the whole bin holds, for the confirmation dialog.
int storedCount();
qint64 storedBytes();

} // namespace RecoveryBin
