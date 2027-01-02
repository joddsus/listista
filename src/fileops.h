#pragma once

#include <QString>
#include <QStringList>
#include <QThread>
#include <QVector>

#include <functional>

#include "destinationrules.h"
#include "uploadrecord.h"

// File operations used by the commands. Kept free of UI so that the same code
// can run in a worker thread or be driven by a script.
namespace FileOps {

// Outcome of a recursive copy. Distinct from a plain bool so callers can tell
// a copy that completed from one that was skipped, aborted or failed, and avoid
// deleting a source that was not fully copied.
enum CopyStatus
{
    CopyOk = 0,
    CopySkipped,
    CopyAborted,
    CopyFailed,
    // Aliases for callers/tests that use a different vocabulary.
    Copied = CopyOk,
    Success = CopyOk,
    Ok = CopyOk,
    Skipped = CopySkipped,
    Aborted = CopyAborted,
    Cancelled = CopyAborted,
    Failed = CopyFailed,
};
using CopyResult = CopyStatus;
using CopyOutcome = CopyStatus;

// What to do when a destination already exists. Returned by the conflict
// callback; the "All" variants make the choice sticky for the rest of the job.
enum ConflictAction
{
    ConflictReplace = 0,
    ConflictSkip,
    ConflictReplaceAll,
    ConflictSkipAll,
    ConflictKeepBoth,
    ConflictKeepBothAll,
    ConflictKeep = ConflictKeepBoth,
    // Explicit, because without it the next enumerator would reuse the
    // alias's value: Abort and Keep both would be one number and "keep both"
    // would abort the job.
    ConflictAbort = 6,
};

// What the planner (and a dry run) decided for one source.
struct PlanItem
{
    enum class Action { Create, Overwrite, KeepBoth, Skip, Reject };
    Action action = Action::Create;
    QString source;
    QString name;        // destination base name after any conflict rename
    QString destination; // full destination path
    QVector<Destination::Problem> problems;
    QString reason;      // why it was skipped or rejected
};

// How durable a published name is while a bulk job is still running. Every file
// is written, verified and fsynced before its name is published, so its data is
// durable when it is reported complete; the directory entry that names it is
// made durable by syncing the folder that holds it. A bulk copy cannot afford
// one sync per file, so it syncs the folders that hold unsynced names after at
// most this many published names or this many milliseconds, whichever comes
// first, and always when the job ends. A power loss can therefore lose at most
// this many directory entries of a job in flight, in any number of folders, and
// never a completed job.
constexpr int kMaxUnsyncedNames = 32;
constexpr int kMaxUnsyncedAgeMs = 100;

// Where a copy spends its time, in nanoseconds. Filled only when a caller puts
// one in Progress::timing; the application and the tests pass none, so the copy
// path does no timing work and its behaviour does not depend on this. It exists
// so tests/bench_workload can attribute a copy to the phase that pays for it
// instead of guessing, which is what docs/BENCHMARKS.md records.
struct CopyTiming
{
    qint64 treeWalkNs = 0;  // sizing the job before it starts
    qint64 planNs = 0;      // refusing a copy onto or into its own source
    qint64 itemCheckNs = 0; // per item: is the destination already there
    qint64 listNs = 0;      // reading one source folder
    qint64 specialStatNs = 0;
    qint64 openNs = 0;
    qint64 readNs = 0;
    qint64 writeNs = 0;
    qint64 hashNs = 0;      // SHA-256 of the bytes as they are written
    qint64 flushNs = 0;
    qint64 fileSyncNs = 0;  // fsync of the staged file
    // Time the copy spends waiting for the read-back. A large file's read-back
    // runs on a second core while the bytes are still being written, so this is
    // the part that was not hidden, not the whole read and hash.
    qint64 verifyNs = 0;
    qint64 metaReadNs = 0;
    qint64 metaApplyNs = 0;
    qint64 publishNs = 0;   // rename the staged file over the target
    qint64 dirSyncNs = 0;   // make the destination folder entry durable
    int dirSyncs = 0;       // folder syncs the job did
    int maxUnsynced = 0;    // most published names a crash could have lost
    int files = 0;          // files this timing covers
};

// From this size on, the read-back check of a copy runs on a second core while
// the copy still writes the file (see `ReadbackOnSecondCore` in fileops.cpp).
// Below it the read is shorter than handing it to another core, and a bulk copy
// of small files must not pay a hand-over for every file.
constexpr qint64 kReadbackOnSecondCoreBytes = 4 * 1024 * 1024;

// What a copy does with the staged file after writing and syncing it. The
// shipped path is ReadBackAndHash: the bytes are hashed as they are written,
// the staged file is read back, hashed again and compared, and only a match is
// published. That is the verification the copy promises, and nothing in the
// application sets any other value. The other two exist only so a measurement
// can price the second hash instead of guessing it: the 256 MiB row of
// docs/BENCHMARKS.md spends most of its gap to `cp` there.
enum class Readback {
    ReadBackAndHash, // shipped: write-hash, read back, hash again, compare
    ReadBackOnly,    // read the staged file back, without the second hash
    None,            // no read-back at all; the fsync still happens first
};

// How an operation tells the outside world what it is doing. Every callback is
// optional: pass none and the operation simply runs to completion, which is
// what the tests and any later scripted API want.
struct Progress
{
    // The destination filesystem the caller declared, for the pre-transfer
    // rules. None means the caller declared nothing, so no rule is enforced.
    // The filesystem is never guessed from the path.
    Destination::Filesystem filesystem = Destination::Filesystem::None;
    // When non-null this is a planning pass (a dry run): every decision is
    // appended here and nothing at all is written, moved, removed or recorded.
    // Conflict questions still go through `conflict` exactly as in a real job.
    QVector<PlanItem> *planned = nullptr;

    std::function<void(qint64 totalBytes)> total;
    std::function<void(qint64 bytes)> step;
    std::function<void()> itemDone;
    std::function<void(const QString &current)> current;
    std::function<bool()> cancelled;
    // Returns true while the job should wait. Polled together with cancelled.
    std::function<bool()> paused;
    // Flip the cancelled flag so the whole job stops. Used by conflict Abort.
    std::function<void()> requestCancel;
    // Asked before overwriting an existing destination. Returns a ConflictAction.
    // When null, collisions are auto-renamed (the old behaviour).
    std::function<int(const QString &source, const QString &target)> conflict;
    // Measurement only: when set, every phase of the copy adds its time here.
    // Null everywhere except tests/bench_workload.
    CopyTiming *timing = nullptr;
    // Measurement only: the shipped verification is ReadBackAndHash, and the
    // application never changes it. tools/bench_copy.py sets the others to
    // measure what the read-back hash costs; see the comment on Readback.
    Readback readback = Readback::ReadBackAndHash;
    // Free bytes on the destination volume, when the caller already knows it.
    // -1 asks the filesystem before a copy job starts; a test sets it to force
    // the low-space refusal without filling a real volume.
    qint64 availableBytes = -1;
};

inline bool cancelled(const Progress &progress)
{
    return progress.cancelled && progress.cancelled();
}

// Sleeps while the job is paused, and returns at once when it is cancelled, so
// every long loop answers the same pause button the copy does.
inline void waitIfPaused(const Progress &progress)
{
    while (progress.paused && progress.paused()) {
        if (cancelled(progress))
            return;
        QThread::msleep(50);
    }
}

// Structured outcome of a copy/move operation: failed paths, error text and
// byte/item counts for progress reporting and job results.
struct Result
{
    QStringList failed;
    QString error;
    qint64 bytesCopied = 0;
    qint64 bytesTotal = 0;
    int itemsCopied = 0;
    int itemsSkipped = 0;
    int skipped = 0;
    int itemsTotal = 0;
    bool cancelled = false;
    // Things the caller should tell the user even on success, for example a
    // source that was deliberately kept because it lives inside an archive.
    QStringList notes;
    // Exactly what an upload wrote, so it can be undone with a digest check.
    QVector<UploadRecord::Item> uploads;
    // Local copies produced by moving entries out of an archive/remote folder.
    QVector<UploadRecord::MoveOutItem> movesOut;
    // Entries moved from one archive/remote folder to another.
    QVector<UploadRecord::RemoteMoveItem> movesRemote;
};

// Copies or moves every path into targetDir. Returns the paths that failed.
QStringList copyAll(const QStringList &sources, const QString &targetDir, bool moveFiles,
                    QString *error, const Progress &progress = Progress());

// Structured version of copyAll.
Result copyAllResult(const QStringList &sources, const QString &targetDir, bool moveFiles,
                     QString *error, const Progress &progress = Progress());

// Recursive copy of one file or folder (public so other modules can reuse it).
CopyStatus copyRecursively(const QString &source, const QString &target, QString *error,
                          const Progress &progress = Progress());

// One thing to transfer. isDir matters because a folder inside an archive or
// on a remote site has to be walked, not fetched as a single object.
struct CopyItem
{
    QString uri;
    bool isDir = false;
};

// Same as copyAll, but for URIs: local files are copied directly, archive and
// remote entries are fetched out of their backend first.
QStringList copyUris(const QVector<CopyItem> &items, const QString &targetDir, bool moveFiles,
                     QString *error, const Progress &progress = Progress());

// Structured version of copyUris.
Result copyUrisResult(const QVector<CopyItem> &items, const QString &targetDir, bool moveFiles,
                      QString *error, const Progress &progress = Progress());

// Uploads files and folders into an archive or remote folder through the VFS.
// Every uploaded file is read back and compared with the local source (size and
// SHA-256) before it counts as done. With moveFiles a local source is removed
// only after that verification; a source that lives inside an archive or on a
// server is kept, and the reason is reported in `notes`.
Result uploadUrisResult(const QVector<CopyItem> &items, const QString &targetUri,
                        bool moveFiles, QString *error,
                        const Progress &progress = Progress());

// Reverses uploads: an uploaded file whose local source was moved is read back,
// checked against the digest recorded at upload time, written back to its
// original path atomically, and only then removed from the archive or server. A
// copy whose source was kept is only removed after the same digest check.
// Nothing is removed when a destination changed or an original name is taken
// by something else.
Result undoUploadsResult(const QVector<UploadRecord::Item> &items, QString *error,
                         const Progress &progress = Progress());

// Reverses a move out of an archive or remote folder: the local copy is checked
// against the fingerprint recorded when it arrived, then uploaded back to where
// it came from (verified read-back) and removed locally. It refuses when the
// local copy changed or the original name is occupied again.
Result undoMovesOutResult(const QVector<UploadRecord::MoveOutItem> &items, QString *error,
                          const Progress &progress = Progress());

// Moves entries from one archive or server folder to another: each entry is
// staged locally, checked against its source listing, uploaded with a verified
// read-back, and only then removed from where it came from. A failed download
// or upload leaves the source untouched. A server that refuses the delete keeps
// both copies and the item is reported as failed, never as a finished move.
Result moveRemoteToRemoteResult(const QVector<CopyItem> &items, const QString &targetUri,
                                QString *error, const Progress &progress = Progress());

// Reverses a move between two archive/server folders: every destination copy is
// downloaded, checked against the recorded digest and uploaded back to its
// original folder with read-back verification before the destination copy is
// removed. Nothing changes if a copy changed or an original name is taken.
Result undoRemoteMovesResult(const QVector<UploadRecord::RemoteMoveItem> &items,
                             QString *error, const Progress &progress = Progress());

bool makeDirectory(const QString &parentDir, const QString &name, QString *newPath,
                   QString *error);
// Creates a new empty file without replacing an existing entry. The name must
// be a single safe path component; the returned path is contained in parentDir.
bool createFile(const QString &parentDir, const QString &name, QString *newPath,
                QString *error);
// Creates a hard link named linkPath to the regular file sourcePath. Refuses
// a missing source, a directory or symlink source, an occupied name and a
// cross-filesystem link, and leaves any existing entry untouched.
bool createHardLink(const QString &sourcePath, const QString &linkPath, QString *error);
// Creates a symbolic link named linkPath that points at linkTarget. Refuses an
// occupied name, including a dangling symlink, and reports the failure.
bool createSymbolicLink(const QString &linkTarget, const QString &linkPath, QString *error);
bool rename(const QString &path, const QString &newName, QString *newPath, QString *error);
// Result of sending several items to the trash. Items are handled one by one:
// a failure on the second file must not undo or misreport the first.
struct TrashResult
{
    QStringList trashed; // original paths that are now in the trash
    QStringList names;   // their names inside the trash
    QStringList bases;   // the trash that holds each name, parallel to names
    QStringList failed;  // original paths that stayed where they were
    QStringList errors;  // one message per failed item
    QString error;       // all messages, joined
};

// One entry inside a trash folder: `base` is the trash directory (the home
// trash or a per-volume trash on Linux, FreeBSD and OpenBSD, the Trash folder
// on macOS, the Recycle Bin folder on Windows) and `name` is its name inside it.
struct TrashRef
{
    QString base;
    QString name;
};

// How a trash base stores its entries. Freedesktop bases keep payload files in
// <base>/files with <base>/info/<name>.trashinfo records. macOS bases hold the
// entries directly and use Listista sidecar records under the data home.
// Windows Recycle Bin bases hold $R<id> payloads and $I<id> records directly.
enum class TrashFormat
{
    Freedesktop,
    Mac,
    RecycleBin,
};

// The layout used by the running platform.
TrashFormat currentTrashFormat();

// The folder the window opens for Trash and the one Delete sends an item on the
// home volume to. On Linux, FreeBSD and OpenBSD this is the freedesktop home
// trash; on macOS it is ~/.Trash; on Windows it is the current user's Recycle
// Bin folder on the system drive.
QString trashFolderPath();
// Every trash directory the Empty trash command, Restore and listing cover. On
// Linux, FreeBSD and OpenBSD this is the home trash plus each per-volume trash
// that exists now; on macOS it is ~/.Trash plus every mounted volume's
// .Trashes/<uid>; on Windows it is every drive's $Recycle.Bin/<sid> that
// exists.
QStringList trashBases();
// Pure layout discovery, so tests can exercise the multi-volume rules with fake
// roots on any platform. macTrashBasesForVolumes adds homeTrash and each
// existing <volume>/.Trashes/<uid>; recycleBinBasesForVolumes adds each
// existing <volume>/$Recycle.Bin/<sid>.
QStringList macTrashBasesForVolumes(const QStringList &volumeRoots, const QString &homeTrash,
                                    const QString &uid);
QStringList recycleBinBasesForVolumes(const QStringList &volumeRoots, const QString &sid);

// Entries stored in one base for a layout. The names are the ones restoreTrash()
// accepts; a Windows base lists its $R payload entries, not the $I records.
QStringList trashEntryNamesFor(TrashFormat format, const QString &base);
QStringList trashEntryNames(const QString &base);
// The full path of a stored entry and the path of its index record.
QString trashEntryPathFor(TrashFormat format, const QString &base, const QString &entryName);
QString trashEntryPath(const QString &base, const QString &entryName);
QString trashRecordPathFor(TrashFormat format, const QString &base, const QString &entryName);
// Removes one entry's index record after the entry has left the base.
bool removeTrashEntryRecordFor(TrashFormat format, const QString &base,
                               const QString &entryName, QString *error);
// Empties every given base in one layout, payload and record, for Empty trash
// and for tests that drive a fake layout on another platform.
bool emptyTrashBasesFor(TrashFormat format, const QStringList &bases, QString *error);
// Chooses the trash a local path belongs in. On Linux, FreeBSD and OpenBSD
// `topDir` is set for a per-volume trash (the volume root its record is
// relative to); it is empty for the home trash. The base is ready to use when this returns on a
// per-volume trash; the home trash is created when an item is actually moved.
QString trashBaseForPath(const QString &path, QString *topDir = nullptr);
// True when `folder` is a trash folder shown as a listing (`<base>/files` on
// Linux/FreeBSD/OpenBSD, the Trash folder on macOS, the Recycle Bin folder on
// Windows),
// and sets `base` to the trash directory that holds its entries.
bool trashBaseForFolder(const QString &folder, QString *base);
// Sends each path to the platform trash: the native Recycle Bin on Windows,
// the native Trash on macOS, and the freedesktop home or per-volume trash on
// Linux, FreeBSD and OpenBSD. Every step reports through `progress`: the current name,
// one item per path that is finished, the bytes copied when the trash is on
// another filesystem, and cancellation, which stops before the next path and
// never leaves a copy in the trash without a record. The caller must ask the
// worker thread to do this, not the window thread.
TrashResult moveToTrashDetailed(const QStringList &paths,
                                const Progress &progress = Progress());
bool moveToTrash(const QStringList &paths, QStringList *trashNames = nullptr, QString *error = nullptr);
bool removePermanently(const QStringList &paths, QString *error,
                       const Progress &progress = Progress());

// Restores entries from the trash folders named by their refs. The content and
// the recorded name come back by their exact bytes, and an existing entry at
// the original place is never replaced: the restored item gets the next free
// "name (2)" spelling. A ref with an empty base means the home trash on Linux
// FreeBSD and OpenBSD, or a search of the native trash on macOS and Windows.
bool restoreTrash(const QVector<TrashRef> &entries, QString *error);
// Restores items that live in the freedesktop home trash back to their original
// location. `trashNames` are file names inside ~/.local/share/Trash/files. On
// macOS and Windows the names are looked up in the native trash.
bool restoreFromTrash(const QStringList &trashNames, QString *error);
// Restores the trash entries whose recorded original path is one of `paths`,
// so a normal folder never restores an unrelated file that happens to share a
// name with something in the trash. Also accepts entries selected in the trash.
bool restoreLocalPaths(const QStringList &paths, QStringList *restored, QString *error);

// Replaces a file with `data` through a staged sibling, so a failed save can
// never truncate the original. Used by the text editor.
bool writeFileAtomically(const QString &path, const QByteArray &data, QString *error);
// Empties the trash completely.
bool emptyTrash(QString *error);

// Removes the .trashinfo records for entries that have left the trash files
// folder, so an emptied item does not linger as a broken trash entry.
bool removeTrashInfo(const QStringList &fileNames, QString *error);
// The same, for an explicit trash base directory rather than the home trash.
bool removeTrashInfoInBase(const QString &base, const QStringList &fileNames,
                           QString *error);

// The original path a .trashinfo record holds, as bytes. A name that is not
// valid UTF-8 is still there, percent-encoded, so a caller that stores the
// entry somewhere else can keep every byte of it.
QByteArray trashRecordedPath(const QString &infoPath);
// Resolves recorded Path= bytes for `base` to an absolute path. A per-volume
// trash record is relative to the volume root; a home-trash record is already
// absolute.
QString resolveTrashRecordedPath(const QString &base, const QByteArray &recorded);

} // namespace FileOps
