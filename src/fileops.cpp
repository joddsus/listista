#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0601
#endif

#include "filehash.h"
#include "fileops.h"
#include "atomicfile.h"
#include "noreplace.h"
#include "pathsafety.h"
#include "rawname.h"
#include "rawwalk.h"
#include "transferplan.h"
#include "treesnapshot.h"
#include "vfs.h"
#include "winpath.h"

#if defined(Q_OS_MACOS)
#include "native_trash_mac.h"
#endif

#if defined(Q_OS_WIN)
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <sddl.h>
#ifndef FOFX_RECYCLEONDELETE
#define FOFX_RECYCLEONDELETE 0x00080000
#endif
#ifndef FOFX_EARLYFAILURE
#define FOFX_EARLYFAILURE 0x00100000
#endif
#ifndef TSF_DELETE_RECYCLE_IF_POSSIBLE
#define TSF_DELETE_RECYCLE_IF_POSSIBLE 0x00000080
#endif
#endif

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QUrl>
#include <QWaitCondition>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <QUuid>

#include <algorithm>
#include <memory>

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
#include <sys/xattr.h>
#endif

#if defined(Q_OS_FREEBSD)
#include <sys/extattr.h>
#endif

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#endif

// Linux gives every extended-attribute call an l* spelling that does not follow
// a symlink; macOS has no l* functions and takes XATTR_NOFOLLOW as an option
// with an extra position argument instead. FreeBSD has a namespace-based API,
// and its user namespace is where the "user.*" names live. Windows has no such
// namespace at all, so the attribute list stays empty and nothing is copied
// there.
#if defined(Q_OS_LINUX)
#define LISTISTA_XATTR_LINUX 1
#elif defined(Q_OS_MACOS)
#define LISTISTA_XATTR_MACOS 1
#elif defined(Q_OS_FREEBSD)
#define LISTISTA_XATTR_EXTATTR 1
#endif

// Does this system let a copy read and write user-defined extended attributes?
// A system that does not cannot preserve them, and cannot even tell whether the
// source had any, so its jobs say that once instead of leaving the loss silent.
#if defined(LISTISTA_XATTR_LINUX) || defined(LISTISTA_XATTR_MACOS) \
    || defined(LISTISTA_XATTR_EXTATTR)
constexpr bool kXattrsSupported = true;
#else
constexpr bool kXattrsSupported = false;
#endif

// One note per job where the platform has no user-attribute API. Only Unix is
// named: Windows has no "user.*" namespace to lose, and its own file
// attributes are set with the permissions a copy already carries over.
void noteMissingXattrSupport(FileOps::Result &result)
{
#if defined(Q_OS_UNIX)
    if constexpr (!kXattrsSupported) {
        const QString note = QObject::tr("Extended attributes are not copied on this system.");
        if (!result.notes.contains(note))
            result.notes.append(note);
    }
#else
    Q_UNUSED(result)
#endif
}

namespace {

// A path in the temporary folder that does not exist yet, removed when it goes
// out of scope. Handing a writer a file that already exists looks harmless and
// is not: on Windows replacing an existing temporary file fails with "access
// denied", which turned every read-back verification into a failed upload. The
// writers here all create their file themselves, atomically, so an absent name
// is the shape they want.
class ScratchFile
{
public:
    explicit ScratchFile(const QString &tag)
        : m_path(QDir(QDir::tempPath())
                     .filePath(QStringLiteral("listista-%1-%2")
                                   .arg(tag, QUuid::createUuid().toString(QUuid::WithoutBraces))))
    {
    }
    ~ScratchFile() { QFile::remove(m_path); }
    ScratchFile(const ScratchFile &) = delete;
    ScratchFile &operator=(const ScratchFile &) = delete;

    const QString &path() const { return m_path; }

private:
    QString m_path;
};


// 256 KB per read keeps the progress smooth on a slow disk without drowning
// the UI thread in updates.
constexpr qint64 kCopyChunk = 256 * 1024;

// Adds the time one phase takes to a counter. A null slot is every caller
// except tests/bench_workload, and then this is one pointer test per phase.
class TimedPhase
{
public:
    explicit TimedPhase(qint64 *slot)
        : m_slot(slot)
    {
        if (m_slot)
            m_clock.start();
    }
    ~TimedPhase()
    {
        if (m_slot)
            *m_slot += m_clock.nsecsElapsed();
    }
    TimedPhase(const TimedPhase &) = delete;
    TimedPhase &operator=(const TimedPhase &) = delete;

private:
    qint64 *m_slot;
    QElapsedTimer m_clock;
};

bool cancelledNow(const FileOps::Progress &progress)
{
    return progress.cancelled && progress.cancelled();
}

// An entry that cannot be stat'ed, notably a dangling symlink, still owns its
// name. A plain exists() follows the link, so it would miss it and let a later
// rename quietly replace the link. One lstat answers both questions on Unix;
// the Qt pair below asks the filesystem twice for every copied file.
bool entryExists(const QString &path)
{
#if defined(Q_OS_UNIX)
    struct ::stat info;
    return ::lstat(QFile::encodeName(path).constData(), &info) == 0;
#else
    return QFileInfo::exists(path) || QFileInfo(path).isSymLink();
#endif
}

// Bytes that a copy is about to move, so the progress bar can start out honest
// instead of creeping up on its own. The raw walker counts a child whose name
// has no QString form too, so the total is not lower than what the copy moves.
qint64 treeBytes(const QString &path)
{
    const RawWalk::Stat root = RawWalk::statPath(QFile::encodeName(path));
    if (!root.ok || root.isSymLink || !root.isDir)
        return root.isDir ? 0 : root.size;

    qint64 total = 0;
    RawWalk::Options options;
    options.includeHidden = true;
    options.wantMetadata = true;
    RawWalk::walk(path, options, [&total](const RawWalk::Item &item) {
        if (item.isFile)
            total += item.size;
        return true;
    });
    return total;
}

// Bytes the destination volume has to hold for these sources. A sparse file
// is copied sparse, so it needs its allocated blocks, not its logical size.
// Elsewhere the logical size is the only answer there is.
qint64 neededTreeBytes(const QString &path)
{
#if defined(Q_OS_UNIX)
    const RawWalk::Stat root = RawWalk::statPath(QFile::encodeName(path));
    if (!root.ok || root.isSymLink || !root.isDir)
        return (root.ok && root.isFile && !root.isSymLink) ? root.allocated : 0;

    qint64 total = 0;
    RawWalk::Options options;
    options.includeHidden = true;
    options.wantMetadata = true;
    RawWalk::walk(path, options, [&total](const RawWalk::Item &item) {
        if (item.isFile && !item.isSymLink)
            total += item.allocated;
        return true;
    });
    return total;
#else
    return treeBytes(path);
#endif
}

// The source file's own times and mode, taken from the stat the copy already
// makes to learn its identity. -1 means the copy has no such stat.
struct SourceTimes
{
    qint64 modifiedNs = -1;
    qint64 accessedNs = -1;
    // The mode word of the same stat. QFileInfo::permissions() asks the
    // filesystem again even when its metadata is already loaded (6.8 us on an
    // open file here, 12% of a 20,000-file copy), and the answer is already in
    // this stat.
    qint32 mode = -1;
};

// Metadata that a copy has to carry over. Only the portable "user." extended
// attributes are copied; system and security namespaces belong to the system.
struct FileMetadata
{
    QFile::Permissions permissions;
    QDateTime modified;
    QDateTime accessed;
    // The same two times as the source's own stat reports them, in nanoseconds
    // since the epoch, when the copy already has that stat. Reading and
    // applying a time through QDateTime converts it to and from the local zone
    // twice per file, which a bulk copy of 5,000 files paid 80 times a second
    // for. -1 means the copy has no stat and the dates above are used.
    qint64 modifiedNs = -1;
    qint64 accessedNs = -1;
    // The mode word from the same stat, when the copy has one. -1 means the
    // permissions below were asked for through QFileInfo.
    qint32 rawMode = -1;
    QVector<QPair<QByteArray, QByteArray>> xattrs;
};

// `descriptor` is the source of a copy, already open: asking the descriptor
// costs less than asking the path, because the path does not have to be looked
// up again for every file of a bulk job.
QVector<QPair<QByteArray, QByteArray>> readUserXattrs(const QString &path, int descriptor = -1)
{
    QVector<QPair<QByteArray, QByteArray>> result;
#if defined(LISTISTA_XATTR_LINUX)
    const QByteArray native = QFile::encodeName(path);
    const ssize_t size = descriptor >= 0 ? ::flistxattr(descriptor, nullptr, 0)
                                         : ::llistxattr(native.constData(), nullptr, 0);
    if (size <= 0)
        return result;

    QByteArray names;
    names.resize(int(size));
    const ssize_t read = descriptor >= 0
        ? ::flistxattr(descriptor, names.data(), size_t(size))
        : ::llistxattr(native.constData(), names.data(), size_t(size));
    if (read <= 0)
        return result;

    int offset = 0;
    while (offset < read) {
        const QByteArray name = names.mid(offset, int(qstrlen(names.constData() + offset)));
        offset += name.size() + 1;
        if (!name.startsWith("user."))
            continue;

        const ssize_t valueSize = descriptor >= 0
            ? ::fgetxattr(descriptor, name.constData(), nullptr, 0)
            : ::lgetxattr(native.constData(), name.constData(), nullptr, 0);
        if (valueSize < 0)
            continue;
        QByteArray value;
        value.resize(int(valueSize));
        if (valueSize > 0) {
            const ssize_t got = descriptor >= 0
                ? ::fgetxattr(descriptor, name.constData(), value.data(), size_t(valueSize))
                : ::lgetxattr(native.constData(), name.constData(), value.data(), size_t(valueSize));
            if (got != valueSize) {
                continue;
            }
        }
        result.append(qMakePair(name, value));
    }
#elif defined(LISTISTA_XATTR_MACOS)
    // macOS has no "user." namespace; its attributes are system ones
    // (com.apple.*) and belong to the system, so nothing is copied and the
    // list does not need to be read at all.
    Q_UNUSED(path)
#elif defined(LISTISTA_XATTR_EXTATTR)
    // FreeBSD lists the names in the user namespace as length-prefixed strings
    // without the namespace prefix. The "user." prefix is added here so a
    // stored name is the same one Linux reports, and the metadata comparison
    // compares like with like on every platform.
    const QByteArray native = QFile::encodeName(path);
    const ssize_t size = ::extattr_list_link(native.constData(), EXTATTR_NAMESPACE_USER,
                                            nullptr, 0);
    if (size <= 0)
        return result;

    QByteArray names;
    names.resize(int(size));
    const ssize_t read = ::extattr_list_link(native.constData(), EXTATTR_NAMESPACE_USER,
                                             names.data(), size_t(size));
    if (read <= 0)
        return result;

    int offset = 0;
    while (offset < read) {
        const int length = static_cast<unsigned char>(names.at(offset));
        ++offset;
        if (length <= 0 || offset + length > read)
            break;
        const QByteArray name = names.mid(offset, length);
        offset += length;

        const ssize_t valueSize = ::extattr_get_link(native.constData(),
                                                    EXTATTR_NAMESPACE_USER,
                                                    name.constData(), nullptr, 0);
        if (valueSize < 0)
            continue;
        QByteArray value;
        value.resize(int(valueSize));
        if (valueSize > 0
            && ::extattr_get_link(native.constData(), EXTATTR_NAMESPACE_USER,
                                  name.constData(), value.data(), size_t(valueSize))
                   != valueSize) {
            continue;
        }
        result.append(qMakePair(QByteArray("user.") + name, value));
    }
#else
    Q_UNUSED(path)
#endif
    return result;
}

// `known` is the source info a copy already has: the same stat, so a bulk copy
// of 5,000 files does not ask the filesystem about each one twice.
FileMetadata readMetadata(const QString &path, const QFileInfo *known = nullptr,
                          int descriptor = -1, const SourceTimes *times = nullptr)
{
    FileMetadata metadata;
    const QFileInfo info = known ? *known : QFileInfo(path);
    // One stat answers the mode, the times and the identity of a copied file,
    // so QFileInfo is only asked when the copy has no stat of its own (a folder,
    // or a platform whose identity call reports no mode).
    if (times && times->mode >= 0) {
        metadata.rawMode = times->mode;
    } else {
        metadata.permissions = info.permissions();
#if defined(Q_OS_UNIX)
        // Qt's Permissions cannot name setuid, setgid or the sticky bit, so a
        // folder copied without a stat of its own asks the filesystem for the
        // whole mode word. One call per folder, not per file.
        struct stat stored = {};
        if (::lstat(QFile::encodeName(path).constData(), &stored) == 0)
            metadata.rawMode = qint32(stored.st_mode);
#endif
    }
    if (times && times->modifiedNs >= 0)
        metadata.modifiedNs = times->modifiedNs;
    else
        metadata.modified = info.lastModified();
    if (times && times->accessedNs >= 0)
        metadata.accessedNs = times->accessedNs;
    else
        metadata.accessed = info.lastRead();
    metadata.xattrs = readUserXattrs(path, descriptor);
    return metadata;
}

// Attributes first: they need a writable file, which may stop being the case
// once a read-only mode has been applied.
void applyXattrs(const QString &path, const FileMetadata &metadata)
{
    for (const auto &attribute : metadata.xattrs) {
#if defined(LISTISTA_XATTR_LINUX)
        ::lsetxattr(QFile::encodeName(path).constData(), attribute.first.constData(),
                    attribute.second.constData(), size_t(attribute.second.size()), 0);
#elif defined(LISTISTA_XATTR_MACOS)
        ::setxattr(QFile::encodeName(path).constData(), attribute.first.constData(),
                   attribute.second.constData(), size_t(attribute.second.size()), 0,
                   XATTR_NOFOLLOW);
#elif defined(LISTISTA_XATTR_EXTATTR)
        // The namespace argument carries the "user." part on FreeBSD, so the
        // platform-neutral stored name has to lose it here.
        if (attribute.first.startsWith("user.")) {
            const QByteArray bare = attribute.first.mid(5);
            ::extattr_set_link(QFile::encodeName(path).constData(), EXTATTR_NAMESPACE_USER,
                               bare.constData(), attribute.second.constData(),
                               size_t(attribute.second.size()));
        }
#endif
    }
}

#if defined(Q_OS_UNIX)
// The same user attributes, read and written through exact bytes, for a file
// or folder that sits below a name with no QString form.
QVector<QPair<QByteArray, QByteArray>> readUserXattrsRaw(const QByteArray &native)
{
    QVector<QPair<QByteArray, QByteArray>> result;
#if defined(LISTISTA_XATTR_LINUX)
    const ssize_t size = ::llistxattr(native.constData(), nullptr, 0);
    if (size <= 0)
        return result;
    QByteArray names;
    names.resize(int(size));
    const ssize_t read = ::llistxattr(native.constData(), names.data(), size_t(size));
    if (read <= 0)
        return result;
    int offset = 0;
    while (offset < read) {
        const QByteArray name = names.mid(offset, int(qstrlen(names.constData() + offset)));
        offset += name.size() + 1;
        if (!name.startsWith("user."))
            continue;
        const ssize_t valueSize = ::lgetxattr(native.constData(), name.constData(), nullptr, 0);
        if (valueSize < 0)
            continue;
        QByteArray value;
        value.resize(int(valueSize));
        if (valueSize > 0
            && ::lgetxattr(native.constData(), name.constData(), value.data(), size_t(valueSize))
                   != valueSize) {
            continue;
        }
        result.append(qMakePair(name, value));
    }
#elif defined(LISTISTA_XATTR_EXTATTR)
    const ssize_t size
        = ::extattr_list_link(native.constData(), EXTATTR_NAMESPACE_USER, nullptr, 0);
    if (size <= 0)
        return result;
    QByteArray names;
    names.resize(int(size));
    const ssize_t read = ::extattr_list_link(native.constData(), EXTATTR_NAMESPACE_USER,
                                             names.data(), size_t(size));
    if (read <= 0)
        return result;
    int offset = 0;
    while (offset < read) {
        const int length = static_cast<unsigned char>(names.at(offset));
        ++offset;
        if (length <= 0 || offset + length > read)
            break;
        const QByteArray name = names.mid(offset, length);
        offset += length;
        const ssize_t valueSize = ::extattr_get_link(native.constData(), EXTATTR_NAMESPACE_USER,
                                                    name.constData(), nullptr, 0);
        if (valueSize < 0)
            continue;
        QByteArray value;
        value.resize(int(valueSize));
        if (valueSize > 0
            && ::extattr_get_link(native.constData(), EXTATTR_NAMESPACE_USER, name.constData(),
                                  value.data(), size_t(valueSize))
                   != valueSize) {
            continue;
        }
        result.append(qMakePair(QByteArray("user.") + name, value));
    }
#else
    Q_UNUSED(native)
#endif
    return result;
}

void applyXattrsRaw(const QByteArray &native,
                    const QVector<QPair<QByteArray, QByteArray>> &xattrs)
{
#if defined(LISTISTA_XATTR_LINUX)
    for (const auto &attribute : xattrs) {
        ::lsetxattr(native.constData(), attribute.first.constData(),
                    attribute.second.constData(), size_t(attribute.second.size()), 0);
    }
#elif defined(LISTISTA_XATTR_EXTATTR)
    for (const auto &attribute : xattrs) {
        if (!attribute.first.startsWith("user."))
            continue;
        const QByteArray bare = attribute.first.mid(5);
        ::extattr_set_link(native.constData(), EXTATTR_NAMESPACE_USER, bare.constData(),
                           attribute.second.constData(), size_t(attribute.second.size()));
    }
#else
    Q_UNUSED(native)
    Q_UNUSED(xattrs)
#endif
}

// A copied file can carry a read-only mode, which refuses a user-attribute
// write from its owner. Add the owner write bit for the write and put the
// mode back; chmod does not change the modification time the copy restored.
void applyXattrsRawKeepingMode(const QByteArray &target,
                               const QVector<QPair<QByteArray, QByteArray>> &xattrs,
                               mode_t mode)
{
    if (xattrs.isEmpty())
        return;
    const bool writable = (mode & S_IWUSR) != 0;
    if (!writable)
        ::chmod(target.constData(), mode | S_IWUSR);
    applyXattrsRaw(target, xattrs);
    if (!writable)
        ::chmod(target.constData(), mode);
}
#endif

void applyMetadata(const QString &path, const FileMetadata &metadata)
{
    applyXattrs(path, metadata);

    QFile device(path);
    if (device.open(QIODevice::ReadWrite)) {
        if (metadata.modified.isValid())
            device.setFileTime(metadata.modified, QFileDevice::FileModificationTime);
        if (metadata.accessed.isValid())
            device.setFileTime(metadata.accessed, QFileDevice::FileAccessTime);
        device.close();
    }

#if defined(Q_OS_UNIX)
    // The stored mode word carries setuid, setgid and the sticky bit, which
    // QFile::Permissions cannot express; a folder copied with 01777 must not
    // land as 0777. The permissions are the fallback when the mode is unknown.
    if (metadata.rawMode >= 0
        && ::chmod(QFile::encodeName(path).constData(), mode_t(metadata.rawMode & 07777)) == 0) {
        return;
    }
#endif
    QFile::setPermissions(path, metadata.permissions);
}

#if defined(Q_OS_UNIX)
// QFile::setPermissions asks about the file by its path, which the filesystem
// has to look up again. A staged copy is still open, so its mode can go in
// through the descriptor it already has.
mode_t modeFromPermissions(QFile::Permissions permissions)
{
    mode_t mode = 0;
    if (permissions & QFile::ReadOwner)
        mode |= S_IRUSR;
    if (permissions & QFile::WriteOwner)
        mode |= S_IWUSR;
    if (permissions & QFile::ExeOwner)
        mode |= S_IXUSR;
    if (permissions & QFile::ReadGroup)
        mode |= S_IRGRP;
    if (permissions & QFile::WriteGroup)
        mode |= S_IWGRP;
    if (permissions & QFile::ExeGroup)
        mode |= S_IXGRP;
    if (permissions & QFile::ReadOther)
        mode |= S_IROTH;
    if (permissions & QFile::WriteOther)
        mode |= S_IWOTH;
    if (permissions & QFile::ExeOther)
        mode |= S_IXOTH;
    return mode;
}
#endif

// The same, through the descriptor a copy still has open, so the staged file
// is not opened and closed a second time only to carry its times over, and the
// access and modification times go in one call instead of two.
void applyMetadataToDevice(QFile &device, const QString &path, const FileMetadata &metadata)
{
    applyXattrs(path, metadata);
#if defined(Q_OS_UNIX)
    const int descriptor = device.handle();
    if (descriptor >= 0) {
        bool anyTime = false;
        const auto toTimespec = [&anyTime](qint64 ns, const QDateTime &value,
                                           struct timespec *out) {
            if (ns >= 0) {
                out->tv_sec = time_t(ns / 1000000000LL);
                out->tv_nsec = long(ns % 1000000000LL);
                anyTime = true;
                return;
            }
            if (!value.isValid()) {
                out->tv_sec = 0;
                out->tv_nsec = UTIME_OMIT;
                return;
            }
            const qint64 ms = value.toMSecsSinceEpoch();
            out->tv_sec = time_t(ms / 1000);
            out->tv_nsec = long((ms % 1000) * 1000000);
            if (out->tv_nsec < 0) {
                out->tv_sec -= 1;
                out->tv_nsec += 1000000000;
            }
            anyTime = true;
        };
        struct timespec times[2];
        toTimespec(metadata.accessedNs, metadata.accessed, &times[0]);
        toTimespec(metadata.modifiedNs, metadata.modified, &times[1]);
        if (anyTime)
            ::futimens(descriptor, times);
        // The same bits QFile::setPermissions would set: the read, write and
        // execute flags of the owner, the group and the others.
        // The whole mode word, not only its low nine bits: setuid, setgid and
        // the sticky bit are part of what a copy has to keep, and both `cp -a`
        // and `rsync -a` keep them. QFile::Permissions cannot name them, which
        // is why the stored mode is used when it is known.
        const mode_t mode = metadata.rawMode >= 0 ? mode_t(metadata.rawMode & 07777)
                                                  : modeFromPermissions(metadata.permissions);
        ::fchmod(descriptor, mode);
        return;
    }
#else
    if (metadata.modified.isValid())
        device.setFileTime(metadata.modified, QFileDevice::FileModificationTime);
    if (metadata.accessed.isValid())
        device.setFileTime(metadata.accessed, QFileDevice::FileAccessTime);
#endif
    QFile::setPermissions(path, metadata.permissions);
}

// Differences in the metadata a copy is expected to preserve. Directories are
// only compared on their extended attributes: a folder that already existed is
// deliberately merged into, and taking over its mode or timestamp would change
// the user's own folder.
QStringList metadataDifferences(const QString &source, const QString &target)
{
    const QFileInfo sourceInfo(source);
    if (sourceInfo.isSymLink())
        return QStringList();

    QStringList differences;
    const bool isDirectory = sourceInfo.isDir();

    const QVector<QPair<QByteArray, QByteArray>> sourceAttributes = readUserXattrs(source);
    const QVector<QPair<QByteArray, QByteArray>> targetAttributes = readUserXattrs(target);
    QHash<QByteArray, QByteArray> targetMap;
    for (const auto &attribute : targetAttributes)
        targetMap.insert(attribute.first, attribute.second);
    for (const auto &attribute : sourceAttributes) {
        if (!targetMap.contains(attribute.first) || targetMap.value(attribute.first) != attribute.second) {
            differences.append(QObject::tr("the metadata \"%1\" was not preserved on %2")
                                   .arg(QString::fromUtf8(attribute.first),
                                        QFileInfo(target).fileName()));
        }
    }

    if (!isDirectory) {
        const QFileInfo targetInfo(target);
        if ((sourceInfo.permissions() & QFileDevice::ReadOwner) != 0
            && targetInfo.permissions() != sourceInfo.permissions()) {
            differences.append(QObject::tr("the permissions of %1 were not preserved")
                                   .arg(QFileInfo(target).fileName()));
        }
        if (sourceInfo.lastModified().isValid() && targetInfo.lastModified().isValid()
            && sourceInfo.lastModified().toSecsSinceEpoch()
                   != targetInfo.lastModified().toSecsSinceEpoch()) {
            differences.append(QObject::tr("the timestamp of %1 was not preserved")
                                   .arg(QFileInfo(target).fileName()));
        }
    }

    return differences;
}

// The destination folders whose entry still needs a directory sync.
//
// Every file is written, verified and fsynced before its name is published, so
// its data is durable when it is reported complete. The name is not: a rename
// only makes the directory entry durable when the folder itself is synced. A
// sync after every file costs one flush per file, which is what a bulk copy of
// many small files cannot afford; a sync only at the end of the job leaves the
// whole job's names exposed, so a machine that loses power can lose the names
// of files that were reported complete.
//
// So the job keeps a count of published names that no folder sync covers yet,
// and syncs every folder that holds one as soon as that count reaches
// kMaxPending or the oldest of them is kMaxAgeMs old, whichever comes first. It
// also always syncs when the job ends. The bound is for the whole job, not for
// one folder: a power loss can lose at most kMaxPending directory entries, in
// any number of folders, and never their data, never a file that was not
// reported complete, and never a finished job. The cost is one flush per
// kMaxPending files instead of one per file. Both numbers are measured:
// tests/bench_workload prints them and tests/test_fileops holds the bound.
struct DirectorySyncBatch
{
    static constexpr int kMaxPending = FileOps::kMaxUnsyncedNames;
    static constexpr int kMaxAgeMs = FileOps::kMaxUnsyncedAgeMs;

    QHash<QString, int> folders;  // folder -> names published into it, not synced
    int pending = 0;              // names published but not yet covered by a sync
    qint64 oldestMs = -1;         // when the oldest of them was published
    QElapsedTimer clock;

    void add(const QString &filePath, FileOps::CopyTiming *timing)
    {
        if (!clock.isValid())
            clock.start();
        ++folders[QFileInfo(filePath).absolutePath()];
        ++pending;
        if (oldestMs < 0)
            oldestMs = clock.elapsed();
        if (timing && pending > timing->maxUnsynced)
            timing->maxUnsynced = pending;
        if (pending >= kMaxPending || clock.elapsed() - oldestMs >= kMaxAgeMs)
            flush(timing);
    }

    void flush(FileOps::CopyTiming *timing)
    {
        if (folders.isEmpty())
            return;
        const QStringList names = folders.keys();
        for (const QString &folder : names) {
            {
                TimedPhase phase(timing ? &timing->dirSyncNs : nullptr);
                AtomicFile::syncDirectory(folder);
            }
            if (timing)
                ++timing->dirSyncs;
        }
        folders.clear();
        pending = 0;
        oldestMs = -1;
        clock.invalidate();
    }
};

// Syncs what a job published on every way out of it, including a job that
// stopped early: the files it already renamed are complete and must stay named.
class DirectorySyncGuard
{
public:
    DirectorySyncGuard(DirectorySyncBatch *batch, FileOps::CopyTiming *timing)
        : m_batch(batch)
        , m_timing(timing)
    {
    }
    ~DirectorySyncGuard() { m_batch->flush(m_timing); }
    DirectorySyncGuard(const DirectorySyncGuard &) = delete;
    DirectorySyncGuard &operator=(const DirectorySyncGuard &) = delete;

private:
    DirectorySyncBatch *m_batch;
    FileOps::CopyTiming *m_timing;
};

// The identity of one source file on its filesystem. Two names with the same
// identity are one file with two names, so one copy plus a hard link gives both
// names in the destination.
struct SourceInode
{
    quint64 device = 0;
    quint64 inode = 0;
};

bool operator==(const SourceInode &a, const SourceInode &b)
{
    return a.device == b.device && a.inode == b.inode;
}

inline size_t qHash(const SourceInode &key, size_t seed = 0)
{
    return ::qHash(key.device, seed) ^ ::qHash(key.inode, seed + 1);
}

// What one copy job shares across its files: the folder syncs it still owes,
// and the first destination of every source inode that has more than one name.
struct CopyJob
{
    DirectorySyncBatch dirSync;
    QHash<SourceInode, QString> hardLinks;
    // First destination of a source file seen below a byte-only folder name;
    // kept as bytes because that target has no QString form.
    QHash<SourceInode, QByteArray> rawHardLinks;
};

#if defined(Q_OS_WIN)
// What Windows knows about one file, from a handle to it.
bool fileInformation(HANDLE handle, BY_HANDLE_FILE_INFORMATION *info)
{
    if (handle == INVALID_HANDLE_VALUE || handle == nullptr)
        return false;
    *info = BY_HANDLE_FILE_INFORMATION{};
    return ::GetFileInformationByHandle(handle, info) != 0;
}

// The same answer from the name, for a handle that will not give it. This is
// the call the tests use, so a file it can identify is identified here too.
bool fileInformationOfPath(const QString &path, BY_HANDLE_FILE_INFORMATION *info)
{
    const QString native = WinPath::extended(path);
    const HANDLE handle = ::CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()),
                                        FILE_READ_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING,
                                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                                        nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    const bool ok = fileInformation(handle, info);
    ::CloseHandle(handle);
    return ok;
}

// The identity of the source file, when it has more than one name.
bool sourceInodeOf(const QFile &file, SourceInode *identity, SourceTimes *times = nullptr)
{
    // Windows reports the times through the file information below; the copy
    // reads them from QFileInfo there.
    Q_UNUSED(times)
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!fileInformation(reinterpret_cast<HANDLE>(file.handle()), &info)
        && !fileInformationOfPath(file.fileName(), &info)) {
        return false;
    }
    if (info.nNumberOfLinks < 2)
        return false;
    identity->device = quint64(info.dwVolumeSerialNumber);
    identity->inode = (quint64(info.nFileIndexHigh) << 32) | quint64(info.nFileIndexLow);
    return true;
}

bool makeHardLinkOnce(const QString &existing, const QString &linkPath)
{
    return ::CreateHardLinkW(reinterpret_cast<const wchar_t *>(linkPath.utf16()),
                             reinterpret_cast<const wchar_t *>(existing.utf16()), nullptr) != 0;
}

bool makeHardLink(const QString &existing, const QString &linkPath)
{
    if (makeHardLinkOnce(WinPath::extended(existing), WinPath::extended(linkPath)))
        return true;
    // The long-path form reaches a name past MAX_PATH; the plain one is what
    // some builds accept, so it is tried when the first call refuses.
    return makeHardLinkOnce(QDir::toNativeSeparators(existing),
                            QDir::toNativeSeparators(linkPath));
}
#else
// Same answer from the descriptor the copy opened: one fstat, no path lookup.
// The same stat also carries the file's times, so the metadata step does not
// have to ask for them again.
bool sourceInodeOf(const QFile &file, SourceInode *identity, SourceTimes *times = nullptr)
{
    struct ::stat info = {};
    const int descriptor = file.handle();
    if (descriptor < 0 || ::fstat(descriptor, &info) != 0)
        return false;
    if (times) {
        times->mode = qint32(info.st_mode);
        // macOS spells the same two fields st_mtimespec and st_atimespec.
#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
        times->modifiedNs
            = qint64(info.st_mtimespec.tv_sec) * 1000000000LL + qint64(info.st_mtimespec.tv_nsec);
        times->accessedNs
            = qint64(info.st_atimespec.tv_sec) * 1000000000LL + qint64(info.st_atimespec.tv_nsec);
#else
        times->modifiedNs
            = qint64(info.st_mtim.tv_sec) * 1000000000LL + qint64(info.st_mtim.tv_nsec);
        times->accessedNs
            = qint64(info.st_atim.tv_sec) * 1000000000LL + qint64(info.st_atim.tv_nsec);
#endif
    }
    if (info.st_nlink < 2)
        return false;
    identity->device = quint64(info.st_dev);
    identity->inode = quint64(info.st_ino);
    return true;
}

bool makeHardLink(const QString &existing, const QString &linkPath)
{
    return ::link(QFile::encodeName(existing).constData(),
                  QFile::encodeName(linkPath).constData()) == 0;
}
#endif

// The read-back hashes of one large file, on a second core.
//
// A 256 MiB copy spends about 310 ms writing the staged file and another 220 ms
// reading it back and hashing it, and the two touch different bytes: a chunk
// that has been written can be read back while the copy writes the next one.
// So the copy queues each chunk here as it writes it, and joins the worker
// before the fsync instead of reading the whole file back afterwards. The
// hashes are unchanged: the write-time digest covers the bytes written, this
// one covers the bytes a reader gets back, and the file is published only when
// they match. The read is the same one the inline path does, through a second
// handle the worker opens itself, so the copy's descriptor never moves between
// threads.
//
// Small files keep the inline read-back: a wake-up and a wait per 1 KiB file
// costs more than the read it removes, and that path is already faster than cp.
class ReadbackOnSecondCore : public QThread
{
public:
    ReadbackOnSecondCore()
    {
        m_buffer.resize(int(kCopyChunk));
        start();
    }

    ~ReadbackOnSecondCore() override
    {
        {
            QMutexLocker locker(&m_mutex);
            m_stop = true;
            m_work.wakeAll();
        }
        wait();
    }

    // Starts one file. `hash` is false only for the benchmark's read-without-
    // hash mode, which then differs from the shipped check by the hash alone.
    void beginFile(const QString &path, bool hash)
    {
        QMutexLocker locker(&m_mutex);
        m_queue.clear();
        m_pending = 0;
        m_path = path;
        m_hash = hash;
        m_readOk = true;
        m_digest.clear();
        m_hashObject.reset();
    }

    // One chunk the copy has finished writing, in the order it was written.
    void queueChunk(qint64 offset, qint64 length)
    {
        QMutexLocker locker(&m_mutex);
        if (!m_readOk)
            return;
        m_queue.append(Chunk{offset, length});
        ++m_pending;
        m_work.wakeAll();
    }

    // Waits until every queued chunk has been read and hashed. Returns the
    // digest as hex (empty when hashing is off or a read failed) and sets
    // `readOk` when every read delivered all the bytes asked for. The staged
    // file is closed before this returns: Windows will not rename or remove a
    // file another handle still has open.
    QString finishFile(bool *readOk)
    {
        QMutexLocker locker(&m_mutex);
        while (m_pending > 0)
            m_idle.wait(&m_mutex);
        if (readOk)
            *readOk = m_readOk;
        const QString digest = m_readOk ? m_digest : QString();
        if (m_open) {
            m_release = true;
            m_work.wakeAll();
            while (m_release)
                m_idle.wait(&m_mutex);
        }
        return digest;
    }

protected:
    void run() override;

private:
    struct Chunk
    {
        qint64 offset;
        qint64 length;
    };

    QMutex m_mutex;
    QWaitCondition m_work;
    QWaitCondition m_idle;
    QVector<Chunk> m_queue;
    int m_pending = 0;
    QString m_path;
    bool m_hash = true;
    bool m_readOk = true;
    bool m_stop = false;
    bool m_release = false; // the worker must close the staged file
    bool m_open = false;    // the worker holds the staged file open
    QString m_digest;
    QCryptographicHash m_hashObject{QCryptographicHash::Sha256};
    QByteArray m_buffer;
};

void ReadbackOnSecondCore::run()
{
    QFile file;
    QString opened;
    forever
    {
        Chunk chunk;
        QString path;
        bool hash = false;
        {
            QMutexLocker locker(&m_mutex);
            while (m_queue.isEmpty() && !m_stop && !m_release)
                m_work.wait(&m_mutex);
            if (m_stop)
                return;
            if (m_release) {
                if (file.isOpen())
                    file.close();
                opened.clear();
                m_open = false;
                m_release = false;
                m_idle.wakeAll();
                continue;
            }
            chunk = m_queue.takeFirst();
            path = m_path;
            hash = m_hash;
            if (path != opened) {
                if (file.isOpen())
                    file.close();
                file.setFileName(path);
                opened.clear();
                if (!file.open(QIODevice::ReadOnly)) {
                    m_queue.clear();
                    m_pending = 0;
                    m_readOk = false;
                    m_idle.wakeAll();
                    continue;
                }
                opened = path;
                m_open = true;
            }
        }

        // The read happens without the lock, so queueing the next chunk never
        // waits for this one.
        bool chunkOk = file.seek(chunk.offset);
        qint64 done = 0;
        while (chunkOk && done < chunk.length) {
            const qint64 got = file.read(m_buffer.data() + done, chunk.length - done);
            if (got <= 0) {
                chunkOk = false;
                break;
            }
            if (hash)
                m_hashObject.addData(QByteArrayView(m_buffer.constData() + done, int(got)));
            done += got;
        }

        {
            QMutexLocker locker(&m_mutex);
            if (!chunkOk) {
                m_queue.clear();
                m_pending = 0;
                m_readOk = false;
                m_idle.wakeAll();
            } else if (--m_pending == 0) {
                if (hash && m_readOk)
                    m_digest = QString::fromLatin1(m_hashObject.result().toHex());
                m_idle.wakeAll();
            }
        }
    }
}

// One worker per thread that copies: started the first time a file is big
// enough to gain from it, joined when that thread ends.
ReadbackOnSecondCore &readbackOnSecondCore()
{
    static thread_local std::unique_ptr<ReadbackOnSecondCore> worker;
    if (!worker)
        worker = std::make_unique<ReadbackOnSecondCore>();
    return *worker;
}

bool copyFileData(const QString &source, const QString &target, QString *error,
                  const FileOps::Progress &progress, CopyJob *job = nullptr,
                  const QFileInfo *knownSource = nullptr, bool replaceApproved = false)
{
    FileOps::CopyTiming *timing = progress.timing;
    DirectorySyncBatch *dirSync = job ? &job->dirSync : nullptr;
    // The caller's stat already answered this, so the special-file check below
    // does not ask again. It also decides whether the source size is known.
    const bool regularFileKnown = knownSource && knownSource->isFile()
        && !knownSource->isSymLink();
#if defined(Q_OS_UNIX)
    // A pipe has no bytes to read: opening one waits for another process to
    // write, which would freeze the whole job. It is recreated with the same
    // mode and timestamps instead, and a device or socket, whose contents
    // cannot be copied into an ordinary folder, is reported instead of opened.
    struct ::stat special;
    bool specialKnown = regularFileKnown;
    if (!specialKnown) {
        TimedPhase phase(timing ? &timing->specialStatNs : nullptr);
        specialKnown = ::lstat(QFile::encodeName(source).constData(), &special) == 0;
    }
    if (!regularFileKnown && specialKnown && !S_ISREG(special.st_mode)) {
        if (!S_ISFIFO(special.st_mode)) {
            if (error) {
                *error = QObject::tr("Could not copy %1: it is not a regular file")
                             .arg(QFileInfo(source).fileName());
            }
            return false;
        }

        const QString staged = AtomicFile::stagingPath(target, QStringLiteral("copy"));
        const QByteArray nativeStaged = QFile::encodeName(staged);
        QFile::remove(staged);
        if (::mkfifo(nativeStaged.constData(), mode_t(special.st_mode & 07777)) != 0) {
            if (error) {
                *error = QObject::tr("Could not create the pipe %1")
                             .arg(QFileInfo(target).fileName());
            }
            return false;
        }
#if defined(Q_OS_LINUX)
        const struct timespec times[2] = {special.st_atim, special.st_mtim};
        ::utimensat(AT_FDCWD, nativeStaged.constData(), times, AT_SYMLINK_NOFOLLOW);
#endif
        bool pipePublished = false;
        int renameError = 0;
        if (replaceApproved) {
            pipePublished = ::rename(nativeStaged.constData(), QFile::encodeName(target).constData())
                == 0;
        } else {
            pipePublished = NoReplace::rename(nativeStaged, QFile::encodeName(target),
                                              &renameError);
        }
        if (!pipePublished) {
            QFile::remove(staged);
            if (error) {
                *error = (!replaceApproved && (renameError == EEXIST || renameError == ENOTEMPTY))
                    ? QObject::tr("%1 already exists").arg(QFileInfo(target).fileName())
                    : QObject::tr("Could not replace %1").arg(QFileInfo(target).fileName());
            }
            return false;
        }
        // The pipe's name is published by rename like a file's, so it is under
        // the same folder-sync bound. The caller reports the item complete; a
        // second itemDone here advanced the progress count twice for one pipe.
        if (dirSync)
            dirSync->add(target, progress.timing);
        return true;
    }
#endif

    QFile in(source);
    {
        TimedPhase phase(timing ? &timing->openNs : nullptr);
        if (!in.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QObject::tr("Could not read %1").arg(source);
            return false;
        }
    }

    // A source file with more than one name is copied once. Its second name
    // becomes a hard link to the first destination, so the pair stays one file,
    // when the destination can make one. The link joins two destination names,
    // so a destination on another filesystem than the source is fine; it fails
    // only when the destination tree spans filesystems or cannot hold links,
    // and then the full copy below gives the second name the same bytes in a
    // file of its own.
    SourceInode identity;
    SourceTimes sourceTimes;
    const bool linkable = job && regularFileKnown && sourceInodeOf(in, &identity, &sourceTimes);
    if (linkable) {
        const QString first = job->hardLinks.value(identity);
        const QByteArray firstRaw
            = first.isEmpty() ? job->rawHardLinks.value(identity) : QByteArray();
        if (!first.isEmpty() || !firstRaw.isEmpty()) {
            const QString stagedLink = AtomicFile::stagingPath(target, QStringLiteral("link"));
            QFile::remove(stagedLink);
            bool linked = false;
#if defined(Q_OS_UNIX)
            // A first copy below a raw-named folder has no QString path; its
            // bytes are linked to a staged sibling of this ordinary target.
            if (!firstRaw.isEmpty())
                linked = ::link(firstRaw.constData(), QFile::encodeName(stagedLink).constData()) == 0;
            else
                linked = makeHardLink(first, stagedLink);
#else
            linked = makeHardLink(first, stagedLink);
#endif
            if (linked) {
                TimedPhase phase(timing ? &timing->publishNs : nullptr);
                if (!AtomicFile::publish(stagedLink, target, error, true, job == nullptr,
                                         replaceApproved)) {
                    QFile::remove(stagedLink);
                    in.close();
                    return false;
                }
                job->dirSync.add(target, timing);
                in.close();
                if (timing)
                    ++timing->files;
                // The job's total counted this name's bytes. They are the first
                // copy's bytes, but counting them keeps the progress whole.
                if (progress.step && knownSource)
                    progress.step(knownSource->size());
                return true;
            }
        }
    }

    // Stage the copy in a private temporary sibling so an interrupted or
    // failed write can never destroy a pre-existing destination. The name is
    // chosen to fit the platform's path limit; near that limit it is short, so
    // it is created exclusively and chosen again when it is taken.
    QString tempPath = AtomicFile::stagingPath(target, QStringLiteral("copy"));

    // Read-write: the verification below reads the staged file back through
    // this same descriptor instead of opening it a second time.
    QFile out;
    {
        TimedPhase phase(timing ? &timing->openNs : nullptr);
        for (int attempt = 0; attempt < 8; ++attempt) {
            out.setFileName(tempPath);
            // Unbuffered: these bytes are pushed to the kernel as they are read,
            // so the flush below has nothing left to do and a small file does not
            // pay a buffered-copy pass of its own. A short write is retried below.
            if (out.open(QIODevice::ReadWrite | QIODevice::Unbuffered | QIODevice::NewOnly))
                break;
            // A taken name is not a failure: ask for another private one.
            if (!QFileInfo::exists(tempPath))
                break;
            tempPath = AtomicFile::stagingPath(target, QStringLiteral("copy"));
        }
        if (!out.isOpen()) {
            in.close();
            if (error)
                *error = QObject::tr("Could not write %1").arg(target);
            return false;
        }
    }

    // The size the caller already stat'ed bounds the copy, so the last read
    // reaches the end instead of being followed by another read that can only
    // return zero. A source that ends early changed under the copy: that is
    // reported instead of publishing a short file whose digest matches itself.
    const qint64 expected = knownSource ? knownSource->size() : -1;

    QByteArray buffer;
    // The buffer is the size of the file when that is known: a 5,000-file copy
    // of 1 KiB files allocated, touched and freed 256 KiB for every one of
    // them, which is 1.3 GB of memory traffic for 5 MB of data. A small floor
    // keeps the allocation out of the noise for tiny files.
    const qint64 wanted = expected >= 0 ? qMax<qint64>(expected, 4096) : kCopyChunk;
    buffer.resize(int(qMin<qint64>(wanted, kCopyChunk)));
    bool ok = true;
    qint64 written = 0;

    // A large file's read-back runs on a second core as the bytes are written;
    // see ReadbackOnSecondCore. The mode still decides whether that read also
    // hashes, so the benchmark's numbers stay comparable with the shipped one.
    const bool hashOnReadback = progress.readback == FileOps::Readback::ReadBackAndHash;
    ReadbackOnSecondCore *reader = nullptr;
    if (progress.readback != FileOps::Readback::None
        && expected >= FileOps::kReadbackOnSecondCoreBytes) {
        reader = &readbackOnSecondCore();
        reader->beginFile(tempPath, hashOnReadback);
    }

    // The source digest is taken from the bytes that are written, in the same
    // pass. Re-reading the source afterwards (what this used to do) cost a
    // second open, read and close for every file: 97 ms of the 883 ms a
    // 5,000-file copy took, measured with bench_paths.
    QCryptographicHash sourceDigest(QCryptographicHash::Sha256);

#if defined(Q_OS_UNIX)
    // The descriptors the loop moves the bytes through. Between the copy and
    // the file, the QIODevice layer costs about 7 us per 1 KiB read and 3 us
    // per write here, against a 3.5 us syscall, so for a bulk copy of small
    // files the wrapper is most of the phase. The bytes go straight to the
    // descriptor on Unix; the Qt calls stay for Windows. Both files are open
    // unbuffered, so the descriptor and the device hold no state of their own.
    const int sourceFd = in.handle();
    const int stagedFd = out.handle();
#endif

#if defined(Q_OS_UNIX)
    // A sparse source is copied sparse: a hole in the source becomes an
    // unwritten hole in the staged file, so a large file with little data keeps
    // its small size on disk. The logical bytes still take part in the digest
    // and the read-back, because a hole reads back as zeros.
    bool sparseSource = false;
    // A source that is sparse on disk but lives on a filesystem that cannot
    // report holes (tmpfs answers EINVAL to SEEK_DATA): all-zero chunks are
    // left as holes while the file is read, so the copy stays sparse too.
    bool sparseZeroSkip = false;
    qint64 sparseSize = 0;
    bool sparseHoleWritten = false;
    QByteArray zeroChunk;
    {
        struct stat stagedSource;
        if (::fstat(sourceFd, &stagedSource) == 0 && S_ISREG(stagedSource.st_mode)
            && stagedSource.st_blocks * 512 < stagedSource.st_size) {
            sparseSource = true;
            sparseSize = expected >= 0
                ? qMin<qint64>(expected, qint64(stagedSource.st_size))
                : qint64(stagedSource.st_size);
        }
    }
#if !(defined(SEEK_DATA) && defined(SEEK_HOLE))
    // This platform does not report holes: read the file and leave every
    // all-zero chunk as a hole in the staged file.
    if (sparseSource)
        sparseZeroSkip = true;
#endif
    // Writes one hole to the staged file: skip the bytes there, hash the zeros
    // the hole stands for, and let the read-back read the same zeros back.
    const auto writeHole = [&](qint64 start, qint64 length) -> bool {
        if (length <= 0)
            return true;
        if (zeroChunk.size() != buffer.size())
            zeroChunk = QByteArray(buffer.size(), '\0');
        if (::lseek(stagedFd, off_t(start + length), SEEK_SET) != off_t(start + length)) {
            if (error)
                *error = QObject::tr("Writing stopped at %1 — is the disk full?").arg(target);
            return false;
        }
        // Extend the staged file to the end of the hole before the read-back is
        // told about those bytes: reading past the current end is EOF, not zero.
        if (::ftruncate(stagedFd, off_t(start + length)) != 0) {
            if (error)
                *error = QObject::tr("Writing stopped at %1 — is the disk full?").arg(target);
            return false;
        }
        for (qint64 done = 0; done < length;) {
            const qint64 part = qMin<qint64>(zeroChunk.size(), length - done);
            sourceDigest.addData(QByteArrayView(zeroChunk.constData(), int(part)));
            if (reader) {
                for (qint64 queued = 0; queued < part; queued += kCopyChunk)
                    reader->queueChunk(start + done + queued,
                                       qMin<qint64>(kCopyChunk, part - queued));
            }
            done += part;
        }
        if (progress.step)
            progress.step(length);
        sparseHoleWritten = true;
        return true;
    };
#endif

    while (true) {
        waitIfPaused(progress);
        if (cancelledNow(progress)) {
            ok = false;
            break;
        }

        qint64 dataLimit = -1;
#if defined(Q_OS_UNIX) && defined(SEEK_DATA) && defined(SEEK_HOLE)
        if (sparseSource) {
            // SEEK_DATA and SEEK_HOLE move the descriptor's offset, so every
            // branch below puts it back at `written` before the next read().
            const qint64 dataStart = ::lseek(sourceFd, off_t(written), SEEK_DATA);
            if (dataStart < 0 && errno == ENXIO) {
                // No data is left: the rest of the file is one hole.
                if (sparseSize > written) {
                    if (!writeHole(written, sparseSize - written)) {
                        ok = false;
                        break;
                    }
                    written = sparseSize;
                }
                break;
            }
            if (dataStart < 0) {
                // The filesystem does not report holes: read dense from here,
                // and leave all-zero chunks as holes in the staged file.
                sparseSource = false;
                sparseZeroSkip = true;
                if (::lseek(sourceFd, off_t(written), SEEK_SET) != off_t(written)) {
                    if (error)
                        *error = QObject::tr("Could not read %1").arg(source);
                    ok = false;
                    break;
                }
            } else if (dataStart > written) {
                const qint64 holeEnd = qMin<qint64>(dataStart, sparseSize);
                if (!writeHole(written, holeEnd - written)) {
                    ok = false;
                    break;
                }
                written = holeEnd;
                if (written >= sparseSize)
                    break;
                // The skipped hole left the source's offset behind.
                if (::lseek(sourceFd, off_t(written), SEEK_SET) != off_t(written)) {
                    if (error)
                        *error = QObject::tr("Could not read %1").arg(source);
                    ok = false;
                    break;
                }
                continue;
            } else {
                const qint64 holeStart = ::lseek(sourceFd, off_t(written), SEEK_HOLE);
                if (holeStart < 0) {
                    sparseSource = false;
                    sparseZeroSkip = true;
                    if (::lseek(sourceFd, off_t(written), SEEK_SET) != off_t(written)) {
                        if (error)
                            *error = QObject::tr("Could not read %1").arg(source);
                        ok = false;
                        break;
                    }
                } else if (holeStart > written) {
                    // SEEK_HOLE moved the descriptor to the end of the data;
                    // read() must start at written, not at the hole.
                    if (::lseek(sourceFd, off_t(written), SEEK_SET) != off_t(written)) {
                        if (error)
                            *error = QObject::tr("Could not read %1").arg(source);
                        ok = false;
                        break;
                    }
                    dataLimit = holeStart;
                }
            }
        }
#endif

        qint64 want = expected >= 0
            ? qMin<qint64>(buffer.size(), expected - written) : buffer.size();
#if defined(Q_OS_UNIX) && defined(SEEK_DATA) && defined(SEEK_HOLE)
        if (sparseSource && dataLimit > written && want > dataLimit - written)
            want = dataLimit - written;
#endif
        if (expected >= 0 && want <= 0)
            break;

        qint64 read = 0;
        {
            TimedPhase phase(timing ? &timing->readNs : nullptr);
#if defined(Q_OS_UNIX)
            ssize_t got = 0;
            // A signal is not a read failure: the copy is retried after it.
            do {
                got = ::read(sourceFd, buffer.data(), size_t(want));
            } while (got < 0 && errno == EINTR);
            read = qint64(got);
#else
            read = in.read(buffer.data(), want);
#endif
        }
        if (read < 0) {
            if (error)
                *error = QObject::tr("Could not read %1").arg(source);
            ok = false;
            break;
        }
        if (read == 0) {
            if (expected >= 0) {
                if (error)
                    *error = QObject::tr("%1 changed while it was being copied")
                                 .arg(QFileInfo(source).fileName());
                ok = false;
            }
            break;
        }

#if defined(Q_OS_UNIX)
        if (sparseZeroSkip) {
            bool allZero = true;
            const char *bytes = buffer.constData();
            for (qint64 i = 0; i < read; ++i) {
                if (bytes[i] != '\0') {
                    allZero = false;
                    break;
                }
            }
            if (allZero) {
                TimedPhase phase(timing ? &timing->writeNs : nullptr);
                const qint64 end = written + read;
                if (::lseek(stagedFd, off_t(end), SEEK_SET) != off_t(end)
                    || ::ftruncate(stagedFd, off_t(end)) != 0) {
                    if (error)
                        *error = QObject::tr("Writing stopped at %1 — is the disk full?")
                                     .arg(target);
                    ok = false;
                    break;
                }
                sparseHoleWritten = true;
                if (reader)
                    reader->queueChunk(written, read);
                written += read;
                sourceDigest.addData(QByteArrayView(buffer.constData(), int(read)));
                if (progress.step)
                    progress.step(read);
                continue;
            }
        }
#endif

        {
            TimedPhase phase(timing ? &timing->writeNs : nullptr);
            qint64 put = 0;
            while (put < read) {
#if defined(Q_OS_UNIX)
                ssize_t wroteBytes = 0;
                do {
                    wroteBytes = ::write(stagedFd, buffer.constData() + put, size_t(read - put));
                } while (wroteBytes < 0 && errno == EINTR);
                const qint64 wrote = qint64(wroteBytes);
#else
                const qint64 wrote = out.write(buffer.constData() + put, read - put);
#endif
                if (wrote <= 0) {
                    if (error)
                        *error = QObject::tr("Writing stopped at %1 — is the disk full?")
                                     .arg(target);
                    ok = false;
                    break;
                }
                put += wrote;
            }
            if (!ok)
                break;
            if (reader)
                reader->queueChunk(written, put);
            written += put;
        }

        {
            TimedPhase phase(timing ? &timing->hashNs : nullptr);
            sourceDigest.addData(QByteArrayView(buffer.constData(), read));
        }

        if (progress.step)
            progress.step(read);
    }

    // The copied length must equal the size the copy was bounded by. A loop
    // that leaves early (a short source, a failed hole step) must fail the item
    // instead of publishing a short file whose digest matches itself.
    if (ok && expected >= 0 && written != expected) {
        if (error)
            *error = QObject::tr("%1 changed while it was being copied")
                         .arg(QFileInfo(source).fileName());
        ok = false;
    }

#if defined(Q_OS_UNIX)
    // A file that ends in a hole has to be given its logical size: seeking
    // past the last data byte does not extend the staged file on its own.
    if (ok && sparseHoleWritten && stagedFd >= 0) {
        if (::ftruncate(stagedFd, off_t(written)) != 0) {
            if (error)
                *error = QObject::tr("Writing stopped at %1 — is the disk full?").arg(target);
            ok = false;
        }
    }
#endif

    bool flushed = false;
    {
        TimedPhase phase(timing ? &timing->flushNs : nullptr);
        flushed = out.flush();
    }

    // Join the second core before the file is synced or closed: every byte has
    // to be read back and hashed before the name is published, and the worker
    // must never be left reading a file this copy has removed. A failing copy
    // joins here too.
    QString stagedHex;
    bool stagedReadOk = true;
    if (reader) {
        TimedPhase phase(timing ? &timing->verifyNs : nullptr);
        stagedHex = reader->finishFile(&stagedReadOk);
    }

    // Push the staged bytes to the disk through the descriptor that is already
    // open: publish() then has nothing left to flush, and a read that failed or
    // a write that never reached the disk stops the file here, before its name
    // is published.
    bool synced = flushed;
#ifdef Q_OS_UNIX
    if (synced) {
        TimedPhase phase(timing ? &timing->fileSyncNs : nullptr);
        const int descriptor = out.handle();
        if (descriptor >= 0 && ::fsync(descriptor) != 0)
            synced = false;
    }
#endif

    if (!ok || !flushed || out.error() != QFileDevice::NoError) {
        out.close();
        in.close();
        // Never leave half a file behind looking like a finished copy.
        QFile::remove(tempPath);
        if (error && error->isEmpty())
            *error = QObject::tr("Could not finalise %1").arg(target);
        return false;
    }

    // Verify the staged file before it is published, reading it back through
    // the descriptor the copy wrote through. The existing target is left
    // untouched while this check runs, so a failed verification cannot remove
    // or replace data that was already there. A large file did this on the
    // second core already, so only the inline path is left here.
    if (!reader && progress.readback != FileOps::Readback::None) {
        TimedPhase phase(timing ? &timing->verifyNs : nullptr);
        // The benchmark's ReadBackOnly mode is this same read without the hash,
        // so the two numbers differ by the hash alone.
        const bool hashReadback = hashOnReadback;
        QCryptographicHash stagedHash(QCryptographicHash::Sha256);
        // Exactly the bytes this copy wrote, read at an offset instead of
        // seeking first and then reading: one syscall per file, not two.
        qint64 remaining = written;
        qint64 offset = 0;
#if defined(Q_OS_UNIX)
        const int descriptor = out.handle();
        if (descriptor >= 0) {
            while (remaining > 0) {
                const qint64 want = qMin<qint64>(buffer.size(), remaining);
                const ssize_t got = ::pread(descriptor, buffer.data(), size_t(want),
                                            off_t(offset));
                if (got <= 0) {
                    stagedHash.reset();
                    stagedReadOk = false;
                    break;
                }
                if (hashReadback)
                    stagedHash.addData(QByteArrayView(buffer.constData(), got));
                remaining -= got;
                offset += got;
            }
        } else {
            stagedHash.reset();
            stagedReadOk = false;
        }
#else
        if (out.seek(0)) {
            while (remaining > 0) {
                const qint64 want = qMin<qint64>(buffer.size(), remaining);
                const qint64 got = out.read(buffer.data(), want);
                if (got <= 0) {
                    stagedHash.reset();
                    stagedReadOk = false;
                    break;
                }
                if (hashReadback)
                    stagedHash.addData(QByteArrayView(buffer.constData(), got));
                remaining -= got;
            }
        } else {
            stagedHash.reset();
            stagedReadOk = false;
        }
#endif
        if (hashReadback) {
            const QByteArray stagedResult = stagedHash.result();
            if (stagedResult.size() == 32)
                stagedHex = QString::fromLatin1(stagedResult.toHex());
        }
    }

    {
        FileMetadata metadata;
        {
            TimedPhase phase(timing ? &timing->metaReadNs : nullptr);
            metadata = readMetadata(source, regularFileKnown ? knownSource : nullptr,
                                    in.handle(), &sourceTimes);
        }
        // Through the descriptor that is still open: reopening the staged file
        // by name only to set its times cost an open and a close per file.
        TimedPhase phase(timing ? &timing->metaApplyNs : nullptr);
        applyMetadataToDevice(out, tempPath, metadata);
    }
    // Closed before the copy can fail and remove the staged file: Windows will
    // not delete a file that is still open, and would leave it behind.
    out.close();
    in.close();

    if (cancelledNow(progress)) {
        QFile::remove(tempPath);
        return false;
    }

    const QString sourceHex = QString::fromLatin1(sourceDigest.result().toHex());
    // The shipped mode requires the two digests to match. The benchmark's other
    // modes stop the second hash, and then the remaining checks still hold: the
    // file was written whole, synced, and the read-back reached its last byte.
    bool verified = stagedReadOk;
    if (progress.readback == FileOps::Readback::ReadBackAndHash)
        verified = !stagedHex.isEmpty() && sourceHex == stagedHex;
    if (sourceHex.isEmpty() || !verified || !synced) {
        QFile::remove(tempPath);
        if (error)
            *error = QObject::tr("Verification failed for %1").arg(QFileInfo(source).fileName());
        return false;
    }

    // Atomic replacement: the old target stays in place until the staged file
    // has taken its name, and the name is never missing in between. The file
    // was already flushed above. The folder entry is synced by the job, once
    // for the folder, instead of once per file.
    {
        TimedPhase phase(timing ? &timing->publishNs : nullptr);
        if (!AtomicFile::publish(tempPath, target, error, true, dirSync == nullptr,
                                 replaceApproved)) {
            QFile::remove(tempPath);
            return false;
        }
    }
    if (dirSync)
        dirSync->add(target, timing);

    // The next name of this same source file links to this destination.
    if (linkable)
        job->hardLinks.insert(identity, target);

    if (timing)
        ++timing->files;
    return true;
}

QString uniqueTargetAvoiding(const QString &targetDir, const QString &name,
                             const QSet<QString> &taken);
QString uniqueTarget(const QString &targetDir, const QString &name);

#if defined(Q_OS_UNIX)
// Removes one entry by its exact bytes. A folder is read with the shared raw
// reader, so a child whose name is not valid UTF-8 is removed too instead of
// hiding from QDir and leaving the folder behind with a failed rmdir. A link
// is removed as a link; the folder it names is left alone.
bool removeTreeRaw(const QByteArray &path, QString *error, const FileOps::Progress &progress)
{
    waitIfPaused(progress);
    if (cancelledNow(progress))
        return false;

    const QString name = RawName::detail::leafDisplay(path);
    struct stat info;
    if (::lstat(path.constData(), &info) != 0) {
        if (error)
            *error = QObject::tr("Could not delete %1").arg(name);
        return false;
    }

    if (!S_ISDIR(info.st_mode)) {
        if (::unlink(path.constData()) != 0) {
            if (error)
                *error = QObject::tr("Could not delete %1").arg(name);
            return false;
        }
        if (progress.step)
            progress.step(S_ISREG(info.st_mode) ? qint64(info.st_size) : 0);
        if (progress.itemDone)
            progress.itemDone();
        return true;
    }

    if (progress.current)
        progress.current(name);

    QVector<RawWalk::Item> children;
    if (!RawWalk::readFolderBytes(path, true, false, &children)) {
        if (error)
            *error = QObject::tr("Could not delete the folder %1").arg(name);
        return false;
    }
    // Same stable name order the Qt listing gave: a folder that stops half
    // way removes the same children on every platform.
    std::sort(children.begin(), children.end(),
              [](const RawWalk::Item &a, const RawWalk::Item &b) {
                  return QString::compare(a.name, b.name, Qt::CaseSensitive) < 0;
              });
    for (const RawWalk::Item &child : children) {
        if (!removeTreeRaw(RawName::path(path, RawWalk::detail::leafOf(child.rawFullPath, path)),
                           error, progress))
            return false;
    }

    if (::rmdir(path.constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not delete the folder %1").arg(name);
        return false;
    }
    return true;
}
#endif

// Removing an entry never walks into a symlink: the link is the thing the
// user selected, not the folder it names.
bool removeTreeLocal(const QString &path, QString *error, const FileOps::Progress &progress)
{
#if defined(Q_OS_UNIX)
    return removeTreeRaw(QFile::encodeName(path), error, progress);
#else
    waitIfPaused(progress);
    if (cancelledNow(progress))
        return false;

    const QFileInfo info(path);

    if (info.isSymLink() || !info.isDir()) {
        if (!QFile::remove(path)) {
            if (error)
                *error = QObject::tr("Could not delete %1").arg(info.fileName());
            return false;
        }
        if (progress.step)
            progress.step(info.size());
        if (progress.itemDone)
            progress.itemDone();
        return true;
    }

    if (progress.current)
        progress.current(info.fileName());

    const QFileInfoList children = QDir(path).entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &child : children) {
        if (!removeTreeLocal(child.absoluteFilePath(), error, progress))
            return false;
    }

    if (!QDir().rmdir(path)) {
        if (error)
            *error = QObject::tr("Could not delete the folder %1").arg(info.fileName());
        return false;
    }
    return true;
#endif
}

// A canonical path, even when the entry itself does not exist yet: resolve
// the nearest existing parent so a destination that is about to be created is
// still compared against the source folder.
QString canonicalLocalPath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty())
        return QDir::cleanPath(canonical);
    const QString parent = info.absolutePath();
    if (parent == info.absoluteFilePath())
        return QDir::cleanPath(info.absoluteFilePath());
    return QDir::cleanPath(canonicalLocalPath(parent) + QLatin1Char('/')
                           + info.fileName());
}

Qt::CaseSensitivity localPathCase()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

// True when the destination path is the source path itself or lives inside it,
// for paths that are already canonical. A recursive copy would otherwise walk
// the new children it is creating.
bool pathIsInside(const QString &sourcePath, const QString &targetPath,
                  Qt::CaseSensitivity pathCase)
{
    if (sourcePath.isEmpty() || targetPath.isEmpty())
        return false;
    if (targetPath.compare(sourcePath, pathCase) == 0)
        return true;
    const QString prefix = sourcePath.endsWith(QLatin1Char('/'))
        ? sourcePath : sourcePath + QLatin1Char('/');
    return targetPath.startsWith(prefix, pathCase);
}

bool copiesIntoSource(const QString &source, const QString &targetDir)
{
    return pathIsInside(canonicalLocalPath(source), canonicalLocalPath(targetDir),
                        localPathCase());
}

#if defined(Q_OS_UNIX)
// Copies one entry that sits below a name with no QString form. The ordinary
// copy cannot spell that path, so this walks the subtree by its exact bytes
// with the shared raw reader. Files and links use the byte-exact copy that
// stages, checks and publishes under the real name; a folder keeps its mode
// and times the way an ordinary folder copy does.
FileOps::CopyStatus copyRawTree(const QByteArray &source, const QByteArray &targetIn,
                                const QString &displayLeaf, QString *error,
                                const FileOps::Progress &progress, CopyJob *job)
{
    waitIfPaused(progress);
    if (cancelledNow(progress))
        return FileOps::CopyAborted;

    struct stat info;
    if (::lstat(source.constData(), &info) != 0) {
        if (error)
            *error = QObject::tr("Could not copy %1: it is not there").arg(displayLeaf);
        return FileOps::CopyFailed;
    }
    if (progress.current)
        progress.current(displayLeaf);

    QByteArray target = targetIn;
    // The name a kept copy takes beside an existing entry, in the same
    // "stem (2).ext" spelling the ordinary transfer uses.
    const auto keepBoth = [&target]() -> bool {
        const QByteArray parent = RawName::detail::parentPath(target);
        const QByteArray leaf = target.mid(target.lastIndexOf('/') + 1);
        const QByteArray kept = RawName::uniqueName(parent, leaf);
        if (kept.isEmpty())
            return false;
        target = RawName::path(parent, kept);
        return true;
    };
    const auto ask = [&](int *action) {
        if (!progress.conflict) {
            *action = FileOps::ConflictReplace;
            return;
        }
        *action = progress.conflict(RawName::display(source), RawName::display(target));
    };

    if (!S_ISDIR(info.st_mode)) {
        if (!S_ISREG(info.st_mode) && !S_ISLNK(info.st_mode)) {
            if (error)
                *error = QObject::tr("Could not copy %1: it is not a regular file")
                             .arg(displayLeaf);
            return FileOps::CopyFailed;
        }
        // An existing file or link is replaced only by a complete copy; a
        // folder is not something a file copy may remove. The same question
        // the ordinary copy asks comes first, so a raw-named child is not
        // silently overwritten when the user chose Skip.
        struct stat existing;
        bool replace = false;
        if (::lstat(target.constData(), &existing) == 0) {
            if (S_ISDIR(existing.st_mode)) {
                if (error)
                    *error = QObject::tr("Could not overwrite %1").arg(displayLeaf);
                return FileOps::CopyFailed;
            }
            int action = FileOps::ConflictReplace;
            ask(&action);
            if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll)
                return FileOps::CopySkipped;
            if (action == FileOps::ConflictAbort) {
                if (progress.requestCancel)
                    progress.requestCancel();
                return FileOps::CopyAborted;
            }
            if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll) {
                if (!keepBoth()) {
                    if (error)
                        *error = QObject::tr("Could not find a free name for %1").arg(displayLeaf);
                    return FileOps::CopyFailed;
                }
            } else {
                replace = true;
            }
        }
        // A source file with more than one name is copied once; its other
        // names become hard links to the first destination, the same way the
        // ordinary copy keeps them. The first name can be an ordinary path or
        // a byte-only one from another folder of the same job.
        SourceInode identity;
        const bool linkable = job && S_ISREG(info.st_mode) && info.st_nlink >= 2;
        if (linkable) {
            identity.device = quint64(info.st_dev);
            identity.inode = quint64(info.st_ino);
            QByteArray first = job->rawHardLinks.value(identity);
            if (first.isEmpty()) {
                const QString ordinary = job->hardLinks.value(identity);
                if (!ordinary.isEmpty())
                    first = QFile::encodeName(ordinary);
            }
            if (!first.isEmpty()) {
                const QByteArray staged = RawName::detail::stagedPath(target);
                ::unlink(staged.constData());
                if (::link(first.constData(), staged.constData()) == 0) {
                    const bool published = replace
                        ? ::rename(staged.constData(), target.constData()) == 0
                        : NoReplace::rename(staged, target);
                    if (published) {
                        RawName::detail::syncParent(target);
                        if (progress.step)
                            progress.step(qint64(info.st_size));
                        if (progress.itemDone)
                            progress.itemDone();
                        job->rawHardLinks.insert(identity, target);
                        return FileOps::CopyOk;
                    }
                }
                ::unlink(staged.constData());
            }
        }

        if (!RawName::copyEntry(source, target, progress, error, nullptr, replace))
            return cancelledNow(progress) ? FileOps::CopyAborted : FileOps::CopyFailed;
        if (S_ISREG(info.st_mode)) {
            // The extended attributes are read and written by the exact bytes
            // of the source and the destination; losing them here was silent.
            const QVector<QPair<QByteArray, QByteArray>> xattrs = readUserXattrsRaw(source);
            applyXattrsRawKeepingMode(target, xattrs, mode_t(info.st_mode & 07777));
            if (linkable)
                job->rawHardLinks.insert(identity, target);
        }
        return FileOps::CopyOk;
    }

    struct stat existing;
    bool created = true;
    if (::lstat(target.constData(), &existing) == 0) {
        if (!S_ISDIR(existing.st_mode)) {
            if (error)
                *error = QObject::tr("Could not overwrite %1").arg(displayLeaf);
            return FileOps::CopyFailed;
        }
        int action = FileOps::ConflictReplace;
        ask(&action);
        if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll)
            return FileOps::CopySkipped;
        if (action == FileOps::ConflictAbort) {
            if (progress.requestCancel)
                progress.requestCancel();
            return FileOps::CopyAborted;
        }
        if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll) {
            if (!keepBoth()) {
                if (error)
                    *error = QObject::tr("Could not find a free name for %1").arg(displayLeaf);
                return FileOps::CopyFailed;
            }
        } else {
            created = false;
        }
    }
    // Created with the owner write bit so the children can be written even
    // when the source folder is read-only; the source mode goes on at the end.
    if (created
        && ::mkdir(target.constData(), mode_t((info.st_mode & 07777) | S_IWUSR)) != 0) {
        if (error)
            *error = QObject::tr("Could not create %1").arg(displayLeaf);
        return FileOps::CopyFailed;
    }

    QVector<RawWalk::Item> children;
    if (!RawWalk::readFolderBytes(source, true, true, &children)) {
        if (created)
            ::rmdir(target.constData());
        if (error)
            *error = QObject::tr("Could not read the folder %1").arg(displayLeaf);
        return FileOps::CopyFailed;
    }
    std::sort(children.begin(), children.end(),
              [](const RawWalk::Item &a, const RawWalk::Item &b) {
                  return QString::compare(a.name, b.name, Qt::CaseSensitive) < 0;
              });

    FileOps::CopyStatus aggregate = FileOps::CopyOk;
    for (const RawWalk::Item &child : children) {
        if (cancelledNow(progress))
            return FileOps::CopyAborted;
        const QByteArray leaf = RawWalk::detail::leafOf(child.rawFullPath, source);
        const FileOps::CopyStatus status
            = copyRawTree(child.rawFullPath, RawName::path(target, leaf), child.name, error,
                          progress, job);
        if (status == FileOps::CopyFailed) {
            aggregate = FileOps::CopyFailed;
            break;
        }
        if (status == FileOps::CopyAborted) {
            aggregate = FileOps::CopyAborted;
            break;
        }
        if (status == FileOps::CopySkipped && aggregate == FileOps::CopyOk)
            aggregate = FileOps::CopySkipped;
    }
    if (cancelledNow(progress))
        return FileOps::CopyAborted;

    // A folder this copy created takes over the source's metadata; an existing
    // folder is merged into and keeps its own. The parent is synced so the new
    // names are durable, like every other published name of a copy job.
    if (created && aggregate == FileOps::CopyOk) {
        // Attributes first, while the owner write bit is still there.
        applyXattrsRaw(target, readUserXattrsRaw(source));
        ::chmod(target.constData(), mode_t(info.st_mode & 07777));
        struct timespec times[2];
#if defined(Q_OS_MACOS)
        times[0] = info.st_atimespec;
        times[1] = info.st_mtimespec;
#else
        times[0] = info.st_atim;
        times[1] = info.st_mtim;
#endif
        ::utimensat(AT_FDCWD, target.constData(), times, 0);
        RawName::detail::syncParent(target);
    }
    return aggregate;
}
#endif

FileOps::CopyStatus copyRecursivelyImpl(const QString &source, const QString &target, QString *error,
                                        const FileOps::Progress &progress, bool conflictResolved,
                                        CopyJob *job = nullptr,
                                        const QString &canonicalSource = QString(),
                                        const QString &canonicalTarget = QString(),
                                        const QFileInfo *knownSource = nullptr,
                                        int targetExists = -1, bool replaceApproved = false)
{
    DirectorySyncBatch *dirSync = job ? &job->dirSync : nullptr;
    QString destination = target;
    waitIfPaused(progress);
    if (cancelledNow(progress))
        return FileOps::CopyAborted;

    // The caller may already hold this source's information: the bulk job stats
    // every item before it starts, and a folder's children come from the folder
    // listing that stat'ed them. Asking the filesystem again for the same file
    // was one syscall of the twenty a copied file costs.
    const QFileInfo info = knownSource ? *knownSource : QFileInfo(source);
    // The canonical paths of this folder, when it is one. The caller passes
    // them for a child of a folder it copied: its source is a real directory of
    // a canonical parent, and a destination folder the copy just created is too.
    // Computing them here with one realpath per level walked the whole path for
    // every level, which cost 200 of the 270 ms a 120-level tree took.
    QString sourcePath;
    QString targetPath;
    if (info.isDir() && !info.isSymLink()) {
        sourcePath = canonicalSource.isEmpty() ? canonicalLocalPath(source) : canonicalSource;
        targetPath = canonicalTarget.isEmpty() ? canonicalLocalPath(target) : canonicalTarget;
        if (pathIsInside(sourcePath, targetPath, localPathCase())) {
            if (error)
                *error = QObject::tr("Cannot copy a folder into itself or one of its subfolders");
            return FileOps::CopyFailed;
        }
    }

    // Conflict check for an existing destination. A top-level conflict has
    // already been answered by the caller, so it must not ask twice.
    bool replacingAnotherEntry = false;
    {
        TimedPhase phase(progress.timing ? &progress.timing->itemCheckNs : nullptr);
        // The cheap question first: a fresh destination name needs no identity
        // check, and the identity check is what resolves symlinked parents.
        // A caller that has just asked this itself passes the answer in, so the
        // filesystem is not asked twice for one file.
        const bool targetPresent = targetExists >= 0 ? targetExists != 0 : entryExists(target);
        replacingAnotherEntry = targetPresent && !TransferPlan::samePath(source, target);
    }
    if (!conflictResolved && replacingAnotherEntry && progress.conflict) {
        const int action = progress.conflict(source, target);
        if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll)
            return FileOps::CopySkipped;
        if (action == FileOps::ConflictAbort) {
            if (progress.requestCancel)
                progress.requestCancel();
            return FileOps::CopyAborted;
        }
        if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll) {
            destination = uniqueTarget(QFileInfo(target).absolutePath(), QFileInfo(target).fileName());
            replaceApproved = false;
            if (destination.isEmpty()) {
                if (error)
                    *error = QObject::tr("Could not find a free name for %1").arg(info.fileName());
                return FileOps::CopyFailed;
            }
        } else {
            // Replace / ReplaceAll: the user approved replacing this file.
            replaceApproved = true;
        }
    }

    // A symlink is copied as a symlink: following it would duplicate data and
    // could loop forever on a directory that points at its own parent. It says
    // its name first, like a file does, so the window and a scripted job can
    // tell which link just completed.
    if (progress.current)
        progress.current(info.fileName());
    if (info.isSymLink()) {
        if (replaceApproved && entryExists(destination) && !QFile::remove(destination)) {
            if (error)
                *error = QObject::tr("Could not overwrite %1").arg(destination);
            return FileOps::CopyFailed;
        }
        if (!QFile::link(TreeSnapshot::readLinkTarget(source), destination)) {
            if (error) {
                *error = entryExists(destination)
                    ? QObject::tr("%1 already exists").arg(destination)
                    : QObject::tr("Could not create the link %1").arg(destination);
            }
            return FileOps::CopyFailed;
        }
        // A link's name is published here, so it needs the same folder sync a
        // copied file gets; otherwise it waited for the job's last flush and a
        // power loss could have taken every link name of the job at once.
        if (dirSync)
            dirSync->add(destination, progress.timing);
        if (progress.itemDone)
            progress.itemDone();
        return FileOps::CopyOk;
    }

    if (info.isDir()) {
        QDir dir(destination);
        const bool created = !dir.exists();
        if (created && !QDir().mkpath(destination)) {
            if (error)
                *error = QObject::tr("Could not create %1").arg(destination);
            return FileOps::CopyFailed;
        }

        if (progress.current)
            progress.current(info.fileName());

        FileOps::CopyStatus aggregate = FileOps::CopyOk;
        QVector<RawWalk::Item> children;
        bool listed = false;
        {
            TimedPhase phase(progress.timing ? &progress.timing->listNs : nullptr);
            listed = RawWalk::readFolder(source, true, false, &children);
        }
        // A folder this process cannot list must not look like an empty one:
        // reporting it as copied would tell the user a folder arrived when not
        // one file inside it was even listed, a silent empty copy. The folder
        // this job created is removed again, so a refused folder leaves
        // nothing behind.
        if (!listed) {
            if (created)
                QDir().rmdir(destination);
            if (error)
                *error = QObject::tr("Could not read the folder %1")
                             .arg(QFileInfo(source).fileName());
            return FileOps::CopyFailed;
        }
        // The same stable name order the Qt listing gave every platform.
        std::sort(children.begin(), children.end(),
                  [](const RawWalk::Item &a, const RawWalk::Item &b) {
                      return QString::compare(a.name, b.name, Qt::CaseSensitive) < 0;
                  });
        for (const RawWalk::Item &child : children) {
            if (cancelledNow(progress))
                return FileOps::CopyAborted;
#if defined(Q_OS_UNIX)
            // A child whose own name has no QString form cannot be addressed by
            // the ordinary path code; copy its whole subtree by its bytes.
            if (!child.rawName.isEmpty()) {
                const QByteArray targetRaw
                    = RawName::path(QFile::encodeName(destination), child.rawName);
                const FileOps::CopyStatus status
                    = copyRawTree(child.rawFullPath, targetRaw, child.name, error, progress, job);
                if (status == FileOps::CopyFailed) {
                    aggregate = FileOps::CopyFailed;
                    break;
                }
                if (status == FileOps::CopyAborted) {
                    aggregate = FileOps::CopyAborted;
                    break;
                }
                if (status == FileOps::CopySkipped && aggregate == FileOps::CopyOk)
                    aggregate = FileOps::CopySkipped;
                continue;
            }
#endif
            const QString childSource = QDir(source).filePath(child.name);
            const QString childPath = QDir(destination).filePath(child.name);
            const QFileInfo childInfo(childSource);
            // A child folder's canonical path is the parent's plus its name,
            // because it is a real directory (a link is never descended into).
            // A folder this copy created cannot hold an existing link either.
            const bool childIsFolder = child.isDir && !child.isSymLink;
            const FileOps::CopyStatus status = copyRecursivelyImpl(
                childSource, childPath, error, progress, false, job,
                childIsFolder ? sourcePath + QLatin1Char('/') + child.name : QString(),
                childIsFolder ? (created ? targetPath + QLatin1Char('/') + child.name
                                         : canonicalLocalPath(childPath))
                              : QString(),
                &childInfo, created ? 0 : -1);
            if (status == FileOps::CopyFailed) {
                aggregate = FileOps::CopyFailed;
                break;
            }
            if (status == FileOps::CopyAborted) {
                aggregate = FileOps::CopyAborted;
                break;
            }
            if (status == FileOps::CopySkipped && aggregate == FileOps::CopyOk)
                aggregate = FileOps::CopySkipped;
        }
        if (cancelledNow(progress))
            return FileOps::CopyAborted;

        // A folder that this copy created takes over the source's metadata;
        // an existing folder is merged into and keeps its own.
        if (created && aggregate == FileOps::CopyOk)
            applyMetadata(destination, readMetadata(source));

        return aggregate;
    }

    if (progress.current)
        progress.current(info.fileName());

    if (!copyFileData(source, destination, error, progress, job, &info, replaceApproved)) {
        if (cancelledNow(progress))
            return FileOps::CopyAborted;
        return FileOps::CopyFailed;
    }

    if (progress.itemDone)
        progress.itemDone();
    return FileOps::CopyOk;
}

// Moves one entry without ever destroying the source before the destination has
// been proved to be a complete copy of it.
FileOps::CopyStatus moveLocalEntry(const QString &source, const QString &destination,
                                   bool destinationExisted, QString *error,
                                   const FileOps::Progress &progress, bool replaceApproved = false)
{
    const QFileInfo info(source);

    // On the same volume a real rename keeps contents, timestamps, extended
    // attributes, hard links and symlinks exactly as they were, and it cannot
    // half-finish. A folder that already exists is merged instead, per Listi's
    // behaviour. The rename is exclusive so a name that appeared at the target
    // is never overwritten without approval.
    if (!destinationExisted) {
        if (NoReplace::rename(source, destination)) {
            if (progress.itemDone)
                progress.itemDone();
            return FileOps::CopyOk;
        }
    }

    const TreeSnapshot::Tree before = TreeSnapshot::capture(source);
    if (!before.complete) {
        if (error)
            *error = before.error;
        return FileOps::CopyFailed;
    }

    // A move across filesystems copies the tree, so the copy keeps the links.
    CopyJob job;
    DirectorySyncGuard dirSyncGuard(&job.dirSync, progress.timing);
    const FileOps::CopyStatus copied = copyRecursivelyImpl(
        source, destination, error, progress, true, &job, QString(), QString(), nullptr, -1,
        replaceApproved);
    if (copied != FileOps::CopyOk)
        return copied;

    const TreeSnapshot::Tree after = TreeSnapshot::capture(destination);
    const QStringList absent = TreeSnapshot::missing(before, after);
    if (!absent.isEmpty()) {
        if (error) {
            *error = QObject::tr("The move did not deliver everything to %1: %2")
                         .arg(destination, absent.mid(0, 4).join(QStringLiteral("; ")));
        }
        return FileOps::CopyFailed;
    }

    const QStringList metadata = metadataDifferences(source, destination);
    if (!metadata.isEmpty()) {
        if (error) {
            *error = QObject::tr("The move could not preserve all of %1's metadata: %2")
                         .arg(info.fileName(), metadata.mid(0, 4).join(QStringLiteral("; ")));
        }
        return FileOps::CopyFailed;
    }

    // If the source changed while it was being copied, the copy is not the same
    // file any more; keep the source rather than publish a stale version.
    const TreeSnapshot::Tree current = TreeSnapshot::capture(source);
    const QStringList changed = TreeSnapshot::compare(before, current);
    if (!changed.isEmpty()) {
        if (error) {
            *error = QObject::tr("%1 changed while it was being moved; the original was kept.")
                         .arg(info.fileName());
        }
        return FileOps::CopyFailed;
    }

    if (!removeTreeLocal(source, error, progress))
        return FileOps::CopyFailed;

    return FileOps::CopyOk;
}

QString uniqueTargetAvoiding(const QString &targetDir, const QString &name,
                             const QSet<QString> &taken)
{
    QString candidate = QDir(targetDir).filePath(name);
    if (!QFileInfo::exists(candidate) && !QFileInfo(candidate).isSymLink()
        && !taken.contains(candidate))
        return candidate;

    const QFileInfo info(name);
    const QString base = info.completeBaseName().isEmpty() ? name : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();

    for (quint64 i = 2; i < 1000000000ULL; ++i) {
        candidate = QDir(targetDir).filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(i).arg(suffix));
        if (!QFileInfo::exists(candidate) && !QFileInfo(candidate).isSymLink()
            && !taken.contains(candidate))
            return candidate;
    }
    return QString();
}

QString uniqueTarget(const QString &targetDir, const QString &name)
{
    return uniqueTargetAvoiding(targetDir, name, {});
}

// Existing names plus the names earlier items of this same job would add, so a
// dry run sees the destination as it will look while a real job runs.
// Reads the destination folder once per job. Before this, every item read the
// whole folder again, so previewing a 5,000-item transfer into a folder of
// 5,000 entries did 25 million entries of work and left the dialog frozen.
Destination::SiblingNames &destinationSiblings(Destination::SiblingNames &cache,
                                               bool &loaded, const QString &targetDir)
{
    if (!loaded) {
        const QStringList names = QDir(targetDir).entryList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        for (const QString &name : names)
            cache.add(name);
        loaded = true;
    }
    return cache;
}

// The declared destination rules for one item. None declared means empty.
QVector<Destination::Problem> destinationProblems(const FileOps::Progress &progress,
                                                  const QString &targetDir,
                                                  const QFileInfo &sourceInfo,
                                                  const QString &name,
                                                  Destination::SiblingNames &siblings,
                                                  bool &siblingsLoaded)
{
    if (progress.filesystem == Destination::Filesystem::None)
        return {};
    Destination::Context rules;
    rules.filesystem = progress.filesystem;
    rules.destinationPath = targetDir;
    rules.fileSize = sourceInfo.isDir() ? -1 : sourceInfo.size();
    rules.hasPermissions = true;
    const qint64 granularity
        = Destination::timestampGranularityMs(progress.filesystem);
    rules.hasTimestamp = granularity > 1
        && sourceInfo.lastModified().toMSecsSinceEpoch() % granularity != 0;
    rules.siblings = destinationSiblings(siblings, siblingsLoaded, targetDir);
    return Destination::check(rules, name);
}

} // namespace

namespace FileOps {

FileOps::Result copyAllResult(const QStringList &sources, const QString &targetDir, bool moveFiles,
                             QString *error, const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = sources.size();

    if (!QFileInfo(targetDir).isDir()) {
        if (error)
            *error = QObject::tr("%1 is not a folder").arg(targetDir);
        result.failed = sources;
        result.error = error ? *error : QString();
        return result;
    }

    // Refuse a job that would overwrite its own source before anything is
    // written. This is the check that keeps "Move here" in the same folder from
    // deleting the only copy of a file.
    // A preview plans a folder-into-itself item itself so it can explain the
    // refusal per file; the real job still refuses the whole batch up front.
    QStringList problems;
    {
        TimedPhase phase(progress.timing ? &progress.timing->planNs : nullptr);
        problems = TransferPlan::validate(sources, targetDir, moveFiles,
                                          progress.planned != nullptr);
    }
    if (!problems.isEmpty()) {
        result.failed = sources;
        result.error = problems.join(QLatin1Char('\n'));
        if (error)
            *error = result.error;
        return result;
    }

    // One folder flush for the whole job, not one per file.
    CopyJob job;
    DirectorySyncGuard dirSyncGuard(&job.dirSync, progress.timing);

    qint64 totalBytes = 0;
    {
        TimedPhase phase(progress.timing ? &progress.timing->treeWalkNs : nullptr);
        for (const QString &source : sources)
            totalBytes += treeBytes(source);
    }
    result.bytesTotal = totalBytes;

    // Refuse a copy that the destination volume cannot hold before anything is
    // written. A dry run writes nothing and is not refused; a move on one
    // volume is a rename and needs no room, so only copies are checked.
    if (!moveFiles && !progress.planned) {
        qint64 neededBytes = 0;
        for (const QString &source : sources)
            neededBytes += neededTreeBytes(source);
        const qint64 available = progress.availableBytes >= 0
            ? progress.availableBytes : QStorageInfo(targetDir).bytesAvailable();
        if (available >= 0 && neededBytes > available) {
            result.failed = sources;
            result.error = QObject::tr("Not enough free space in %1: %2 bytes needed, %3 bytes available")
                               .arg(targetDir).arg(neededBytes).arg(available);
            if (error)
                *error = result.error;
            return result;
        }
    }

    Progress wrapped = progress;
    if (progress.total)
        wrapped.total = [&result, progress](qint64 totalBytes) {
            result.bytesTotal = totalBytes;
            progress.total(totalBytes);
        };
    if (progress.step)
        wrapped.step = [&result, progress](qint64 bytes) {
            result.bytesCopied += bytes;
            progress.step(bytes);
        };
    // itemDone stays a progress notification. Counting in it made one copied
    // file report two items and a folder report one per file inside it, because
    // the source is counted once below. `itemsCopied` must be the number of
    // sources that completed whether or not the caller asked for callbacks.
    if (progress.current)
        wrapped.current = progress.current;
    if (progress.cancelled)
        wrapped.cancelled = progress.cancelled;
    if (progress.paused)
        wrapped.paused = progress.paused;
    if (progress.requestCancel)
        wrapped.requestCancel = progress.requestCancel;
    if (progress.conflict)
        wrapped.conflict = progress.conflict;

    if (wrapped.total)
        wrapped.total(totalBytes);


    // Names earlier items of this same job would add. Only used by a planning
    // pass, so a dry run sees the destination as it will look during the real
    // job; a real job sees its own files on disk.
    QSet<QString> plannedPaths;
    Destination::SiblingNames destinationNames;
    bool destinationNamesLoaded = false;

    for (const QString &source : sources) {
        waitIfPaused(wrapped);
        if (cancelled(wrapped))
            break;

        const QFileInfo info(source);
        QString destination = QDir(targetDir).filePath(info.fileName());

        // Moving or copying an entry onto itself leaves the original alone.
        // A destination name that is not there cannot be the source, so the
        // symlink-aware comparison, which resolves both paths, only runs when
        // the name is taken; a job with 5,000 selected files paid it 5,000
        // times for nothing.
        // One question to the filesystem answers both "is the name taken" and
        // "is it the source itself": a name that is not there cannot be the
        // source. Every item used to ask twice.
        bool destinationPresent = false;
        {
            TimedPhase phase(wrapped.timing ? &wrapped.timing->itemCheckNs : nullptr);
            destinationPresent = entryExists(destination);
        }
        const bool ontoItself = destinationPresent
            && TransferPlan::samePath(source, destination);
        if (ontoItself) {
            if (wrapped.planned) {
                FileOps::PlanItem item;
                item.action = FileOps::PlanItem::Action::Skip;
                item.source = source;
                item.name = info.fileName();
                item.destination = destination;
                item.reason = QObject::tr("the entry is already there");
                wrapped.planned->append(item);
            }
            ++result.itemsCopied;
            continue;
        }

        const bool intoItself = info.isDir() && !info.isSymLink()
            && copiesIntoSource(source, targetDir);
        bool destinationExisted = destinationPresent
            || (wrapped.planned && plannedPaths.contains(destination));
        bool skip = false;
        bool keptBoth = false;
        bool replaceApproved = false;

        // Conflict resolution: when a destination already exists and a conflict
        // callback is available, ask instead of silently renaming. A folder
        // that would copy into itself is refused before any question.
        if (!intoItself && destinationExisted && wrapped.conflict) {
            const int action = wrapped.conflict(source, destination);
            if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll || action == FileOps::ConflictSkipAll) {
                skip = true;
            } else if (action == FileOps::ConflictAbort) {
                if (wrapped.requestCancel)
                    wrapped.requestCancel();
                break;
            } else if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll) {
                destination = uniqueTargetAvoiding(targetDir, info.fileName(), plannedPaths);
                destinationExisted = false;
                keptBoth = true;
                replaceApproved = false;
            } else {
                // Replace / ReplaceAll: the user approved replacing this file.
                replaceApproved = true;
            }
        } else if (!intoItself && destinationExisted && !wrapped.conflict) {
            // No conflict callback: keep the old auto-rename behaviour.
            destination = uniqueTargetAvoiding(targetDir, info.fileName(), plannedPaths);
            destinationExisted = false;
            keptBoth = true;
        }
        if (keptBoth && destination.isEmpty()) {
            result.failed.append(source);
            if (error)
                *error = QObject::tr("Could not find a free name for %1").arg(info.fileName());
            continue;
        }

        const QString finalName = QFileInfo(destination).fileName();
        QVector<Destination::Problem> problems;
        if (intoItself) {
            problems.append(
                {Destination::Severity::Error,
                 moveFiles ? QObject::tr("Cannot move a folder into itself or one of its subfolders")
                           : QObject::tr("Cannot copy a folder into itself or one of its subfolders")});
        }
        problems.append(destinationProblems(wrapped, targetDir, info, finalName,
                                            destinationNames, destinationNamesLoaded));
        const bool blocked = Destination::hasError(problems);

        if (wrapped.planned) {
            FileOps::PlanItem item;
            item.source = source;
            item.name = finalName;
            item.destination = destination;
            item.problems = problems;
            if (skip)
                item.action = FileOps::PlanItem::Action::Skip;
            else if (blocked) {
                item.action = FileOps::PlanItem::Action::Reject;
                item.reason = problems.first().detail;
            } else if (keptBoth)
                item.action = FileOps::PlanItem::Action::KeepBoth;
            else if (destinationExisted)
                item.action = FileOps::PlanItem::Action::Overwrite;
            else
                item.action = FileOps::PlanItem::Action::Create;
            wrapped.planned->append(item);
            if (!skip && !blocked) {
                plannedPaths.insert(destination);
                destinationNames.add(finalName);
            }
            continue; // a planning pass writes nothing at all
        }

        if (skip) {
            ++result.itemsSkipped;
            ++result.skipped;
            continue;
        }

        if (blocked) {
            ++result.itemsSkipped;
            ++result.skipped;
            for (const Destination::Problem &problem : problems) {
                if (problem.severity == Destination::Severity::Error)
                    result.notes.append(
                        QObject::tr("%1: %2").arg(info.fileName(), problem.detail));
            }
            continue;
        }
        for (const Destination::Problem &problem : problems) {
            if (problem.severity == Destination::Severity::Warning)
                result.notes.append(
                    QObject::tr("%1: %2").arg(info.fileName(), problem.detail));
        }
        if (!finalName.isEmpty())
            destinationNames.add(finalName);

        // The destination was just checked, and the source's information is in
        // hand: the copy below starts from those answers instead of asking the
        // filesystem for them a second time.
        const FileOps::CopyStatus status
            = moveFiles
                ? moveLocalEntry(source, destination, destinationExisted, error, wrapped,
                                 replaceApproved)
                : copyRecursivelyImpl(source, destination, error, wrapped, true, &job,
                                      QString(), QString(), &info, destinationExisted ? 1 : 0,
                                      replaceApproved);

        if (status == FileOps::CopyOk) {
            ++result.itemsCopied;
            continue;
        }
        if (status == FileOps::CopySkipped) {
            ++result.itemsSkipped;
            ++result.skipped;
        } else if (status == FileOps::CopyAborted) {
            result.cancelled = true;
        } else {
            result.failed.append(source);
        }
    }

    result.cancelled = wrapped.cancelled && wrapped.cancelled();
    result.error = error ? *error : QString();
    if (result.itemsTotal == 0)
        result.itemsTotal = result.itemsCopied + result.failed.size();
    // A copy on a system without user attributes cannot keep them; say so once
    // in the job result, and never in a dry run, which writes nothing.
    if (!wrapped.planned)
        noteMissingXattrSupport(result);
    return result;
}

namespace {

// Compares one downloaded file with what the backend listed for it. A move
// deletes the original afterwards, so a transfer that silently stopped early
// (or that was written with the wrong contents) has to stop the job with both
// copies still in place instead of being reported as a finished move.
// The listed size is checked when the backend knows it; a listed digest is
// compared directly, and otherwise the member is read back from the backend and
// hashed to prove the local copy is the one it just served.
bool verifyFetchedFile(const QString &uri, const QString &localPath, const Entry &listed,
                       QString *error)
{
    const QString name = vfsLeafName(uri);
    const QFileInfo local(localPath);
    if (!local.exists() || local.isDir()) {
        if (error) {
            *error = QObject::tr("%1 did not arrive as a file. Both copies were kept.")
                         .arg(name);
        }
        return false;
    }

    if (listed.hasSize && local.size() != listed.size) {
        if (error) {
            *error = QObject::tr("%1 did not arrive intact: the downloaded copy has %2 "
                                 "bytes but the source lists %3. Both copies were kept.")
                         .arg(name)
                         .arg(local.size())
                         .arg(listed.size);
        }
        return false;
    }

    QString hashError;
    const QString localDigest
        = FileHash::hexDigest(localPath, FileHash::Algorithm::Sha256, &hashError);
    if (localDigest.isEmpty()) {
        if (error) {
            *error = QObject::tr("Could not checksum %1, so it was not removed from its "
                                 "source: %2")
                         .arg(name, hashError);
        }
        return false;
    }

    if (!listed.digest.isEmpty()) {
        if (localDigest != listed.digest) {
            if (error) {
                *error = QObject::tr("%1 did not arrive intact: its checksum does not match "
                                     "the source. Both copies were kept.")
                             .arg(name);
            }
            return false;
        }
        return true;
    }

    // No digest from the listing: read the member back and compare. This catches
    // a transfer that was cut short in a way the size did not reveal (for
    // example a backend that reports no size at all).
    const ScratchFile temp(QStringLiteral("verify"));
    const QString tempPath = temp.path();

    QString fetchError;
    if (!Vfs::instance().fetch(uri, tempPath, &fetchError)) {
        if (error) {
            *error = QObject::tr("%1 could not be read back to verify the move, so the "
                                 "original was kept: %2")
                         .arg(name, fetchError);
        }
        return false;
    }

    const QString readBackDigest
        = FileHash::hexDigest(tempPath, FileHash::Algorithm::Sha256, &hashError);
    if (readBackDigest.isEmpty() || readBackDigest != localDigest) {
        if (error) {
            *error = QObject::tr("%1 did not arrive intact: reading it back from the source "
                                 "gave different contents. Both copies were kept.")
                         .arg(name);
        }
        return false;
    }
    return true;
}

// Finds the listing entry for one member, so a move can compare the download
// with what the backend says about it before deleting anything.
bool findListedEntry(const QString &uri, Entry *found, QString *error)
{
    const QString name = vfsLeafName(uri);
    QVector<Entry> entries;
    QString listError;
    if (!Vfs::instance().list(VfsUri::parentUri(uri), true, &entries, &listError)) {
        if (error) {
            *error = QObject::tr("%1 could not be listed at its source, so it was not "
                                 "removed: %2")
                         .arg(name, listError);
        }
        return false;
    }
    for (const Entry &entry : entries) {
        if (entry.name == name) {
            *found = entry;
            return true;
        }
    }
    if (error) {
        *error = QObject::tr("%1 is no longer listed at its source, so it was not removed.")
                     .arg(name);
    }
    return false;
}

// Walks a folder that lives inside an archive or on a remote site, creating
// the same shape locally.
bool copyRemoteTree(const QString &uri, const QString &target, QString *error,
                    const FileOps::Progress &progress, bool verifyDownloads = false,
                    bool replaceExisting = false)
{
    waitIfPaused(progress);
    if (cancelledNow(progress))
        return false;

    QVector<Entry> entries;
    if (!Vfs::instance().list(uri, true, &entries, error))
        return false;

    if (!QDir().mkpath(target)) {
        if (error)
            *error = QObject::tr("Could not create %1").arg(target);
        return false;
    }

    for (const Entry &entry : entries) {
        if (cancelledNow(progress))
            return false;

        // Defend against a malicious or malformed listing: only join a single,
        // safe component and never let the destination escape `target`.
        if (!PathSafety::isSafePathComponent(entry.name))
            continue;
        QString joinError;
        const QString childTarget = PathSafety::safeJoin(target, entry.name, &joinError);
        if (childTarget.isEmpty()) {
            if (error)
                *error = joinError;
            continue;
        }

        const QString childUri = VfsUri::childUri(uri, entry.name);

        if (entry.isDir) {
            if (!copyRemoteTree(childUri, childTarget, error, progress, verifyDownloads,
                                replaceExisting))
                return false;
            continue;
        }

        if (progress.current)
            progress.current(entry.name);

        if (!Vfs::instance().fetch(childUri, childTarget, error,
                                   std::function<void(qint64, qint64)>(),
                                   std::function<bool()>(), replaceExisting))
            return false;

        if (verifyDownloads && !verifyFetchedFile(childUri, childTarget, entry, error))
            return false;

        // Remote sizes only become known as the listing arrives, so the total is
        // adjusted on the way instead of guessed up front.
        if (progress.total)
            progress.total(entry.size);
        if (progress.step)
            progress.step(entry.size);
        if (progress.itemDone)
            progress.itemDone();
    }

    return true;
}

// Every archive that a job reads from must survive the job untouched. A member
// named like the archive itself, copied into the archive's own folder with
// "Replace", would otherwise overwrite the whole container.
QStringList archiveProtectionProblems(const QVector<FileOps::CopyItem> &items,
                                      const QString &targetDir)
{
    QStringList problems;
    for (const FileOps::CopyItem &item : items) {
        const VfsUri parsed = VfsUri::parse(item.uri);
        if (!parsed.isArchive())
            continue;

        const QString name = vfsLeafName(item.uri);
        if (name.isEmpty())
            continue;
        const QString target = QDir(targetDir).filePath(name);
        if (TransferPlan::samePath(target, parsed.path)) {
            problems.append(QObject::tr("\"%1\" is the archive being read; it cannot be "
                                        "replaced by one of its own members.")
                                .arg(QFileInfo(parsed.path).fileName()));
        }
    }
    return problems;
}

} // namespace

FileOps::Result copyUrisResult(const QVector<CopyItem> &items, const QString &targetDir, bool moveFiles,
                               QString *error, const Progress &progress)
{
    FileOps::Result result;

    if (!QFileInfo(targetDir).isDir()) {
        if (error)
            *error = QObject::tr("%1 is not a folder").arg(targetDir);
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = error ? *error : QString();
        return result;
    }

    QStringList localSources;
    for (const CopyItem &item : items) {
        if (VfsUri::parse(item.uri).isLocal())
            localSources.append(VfsUri::parse(item.uri).path);
    }

    // A preview plans a folder-into-itself item itself so it can explain the
    // refusal per file; the real job still refuses the whole batch up front.
    QStringList problems = TransferPlan::validate(
        localSources, targetDir, moveFiles, progress.planned != nullptr);
    problems += archiveProtectionProblems(items, targetDir);
    if (!problems.isEmpty()) {
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = problems.join(QLatin1Char('\n'));
        if (error)
            *error = result.error;
        return result;
    }

    // One folder flush for the whole job, not one per file.
    CopyJob job;
    DirectorySyncGuard dirSyncGuard(&job.dirSync, progress.timing);

    qint64 totalBytes = 0;
    for (const CopyItem &item : items) {
        const VfsUri parsed = VfsUri::parse(item.uri);
        if (parsed.isLocal())
            totalBytes += treeBytes(parsed.path);
    }
    result.bytesTotal = totalBytes;
    result.itemsTotal = items.size();

    // Refuse a copy that the destination volume cannot hold before anything is
    // written. Only local sources can be sized; the remote and archive items
    // still check their own space when they write.
    if (!moveFiles && !progress.planned) {
        qint64 neededBytes = 0;
        for (const QString &source : localSources)
            neededBytes += neededTreeBytes(source);
        const qint64 available = progress.availableBytes >= 0
            ? progress.availableBytes : QStorageInfo(targetDir).bytesAvailable();
        if (available >= 0 && neededBytes > available) {
            for (const CopyItem &item : items)
                result.failed.append(item.uri);
            result.error = QObject::tr("Not enough free space in %1: %2 bytes needed, %3 bytes available")
                               .arg(targetDir).arg(neededBytes).arg(available);
            if (error)
                *error = result.error;
            return result;
        }
    }

    Progress wrapped = progress;
    if (progress.total)
        wrapped.total = [&result, progress](qint64 totalBytes) {
            result.bytesTotal = totalBytes;
            progress.total(totalBytes);
        };
    if (progress.step)
        wrapped.step = [&result, progress](qint64 bytes) {
            result.bytesCopied += bytes;
            progress.step(bytes);
        };
    // itemDone stays a progress notification. Counting in it made one copied
    // file report two items and a folder report one per file inside it, because
    // the source is counted once below. `itemsCopied` must be the number of
    // sources that completed whether or not the caller asked for callbacks.
    if (progress.current)
        wrapped.current = progress.current;
    if (progress.cancelled)
        wrapped.cancelled = progress.cancelled;
    if (progress.paused)
        wrapped.paused = progress.paused;
    if (progress.requestCancel)
        wrapped.requestCancel = progress.requestCancel;
    if (progress.conflict)
        wrapped.conflict = progress.conflict;

    if (wrapped.total)
        wrapped.total(totalBytes);

    // Names earlier items of this same job would add, so a planning pass sees
    // the destination as it will look during the real job.
    QSet<QString> plannedPaths;
    Destination::SiblingNames destinationNames;
    bool destinationNamesLoaded = false;

    for (const CopyItem &item : items) {
        waitIfPaused(wrapped);
        if (cancelled(wrapped))
            break;

        const VfsUri parsed = VfsUri::parse(item.uri);
        const QString name = vfsLeafName(item.uri);
        if (name.isEmpty()) {
            continue;
        }

        // Defend against a crafted URI whose leaf name is not a safe single
        // component (path traversal, reserved device name, control chars).
        if (!PathSafety::isSafePathComponent(name)) {
            result.failed.append(item.uri);
            if (error)
                *error = QStringLiteral("Unsafe file name: %1").arg(name);
            continue;
        }

        QString target = PathSafety::safeJoin(targetDir, name);
        if (target.isEmpty()) {
            result.failed.append(item.uri);
            if (error)
                *error = QStringLiteral("Unsafe destination: %1").arg(name);
            continue;
        }

        if (parsed.isLocal() && TransferPlan::samePath(parsed.path, target)) {
            if (wrapped.planned) {
                FileOps::PlanItem plannedItem;
                plannedItem.action = FileOps::PlanItem::Action::Skip;
                plannedItem.source = item.uri;
                plannedItem.name = name;
                plannedItem.destination = target;
                plannedItem.reason = QObject::tr("the entry is already there");
                wrapped.planned->append(plannedItem);
            }
            ++result.itemsCopied;
            continue;
        }

        const QFileInfo sourceInfo = parsed.isLocal() ? QFileInfo(parsed.path) : QFileInfo();
        const bool intoItself = sourceInfo.isDir() && !sourceInfo.isSymLink()
            && copiesIntoSource(parsed.path, targetDir);
        bool destinationExisted = QFileInfo::exists(target)
            || QFileInfo(target).isSymLink()
            || (wrapped.planned && plannedPaths.contains(target));
        bool skip = false;
        bool keptBoth = false;
        bool replaceApproved = false;
        if (!intoItself && destinationExisted && wrapped.conflict) {
            const int action = wrapped.conflict(item.uri, target);
            if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll) {
                skip = true;
            } else if (action == FileOps::ConflictAbort) {
                if (wrapped.requestCancel)
                    wrapped.requestCancel();
                break;
            } else if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll) {
                target = uniqueTargetAvoiding(targetDir, name, plannedPaths);
                destinationExisted = false;
                keptBoth = true;
                replaceApproved = false;
            } else {
                // Replace / ReplaceAll: the user approved replacing this entry.
                replaceApproved = true;
            }
        } else if (!intoItself && destinationExisted && !wrapped.conflict) {
            target = uniqueTargetAvoiding(targetDir, name, plannedPaths);
            destinationExisted = false;
            keptBoth = true;
        }
        if (keptBoth && target.isEmpty()) {
            result.failed.append(item.uri);
            if (error)
                *error = QObject::tr("Could not find a free name for %1").arg(name);
            continue;
        }

        const QString finalName = QFileInfo(target).fileName();
        QVector<Destination::Problem> problems;
        if (intoItself) {
            problems.append(
                {Destination::Severity::Error,
                 moveFiles ? QObject::tr("Cannot move a folder into itself or one of its subfolders")
                           : QObject::tr("Cannot copy a folder into itself or one of its subfolders")});
        }
        if (wrapped.filesystem != Destination::Filesystem::None) {
            Destination::Context rules;
            rules.filesystem = wrapped.filesystem;
            rules.destinationPath = targetDir;
            rules.fileSize = sourceInfo.isDir() || !parsed.isLocal()
                ? -1 : sourceInfo.size();
            rules.hasPermissions = parsed.isLocal();
            const qint64 granularity
                = Destination::timestampGranularityMs(wrapped.filesystem);
            rules.hasTimestamp = parsed.isLocal() && granularity > 1
                && sourceInfo.lastModified().toMSecsSinceEpoch() % granularity != 0;
            rules.siblings = destinationSiblings(destinationNames, destinationNamesLoaded,
                                                 targetDir);
            problems = Destination::check(rules, finalName);
        }
        const bool blocked = Destination::hasError(problems);

        if (wrapped.planned) {
            FileOps::PlanItem plannedItem;
            plannedItem.source = item.uri;
            plannedItem.name = finalName;
            plannedItem.destination = target;
            plannedItem.problems = problems;
            if (skip)
                plannedItem.action = FileOps::PlanItem::Action::Skip;
            else if (blocked) {
                plannedItem.action = FileOps::PlanItem::Action::Reject;
                plannedItem.reason = problems.first().detail;
            } else if (keptBoth)
                plannedItem.action = FileOps::PlanItem::Action::KeepBoth;
            else if (destinationExisted)
                plannedItem.action = FileOps::PlanItem::Action::Overwrite;
            else
                plannedItem.action = FileOps::PlanItem::Action::Create;
            wrapped.planned->append(plannedItem);
            if (!skip && !blocked) {
                plannedPaths.insert(target);
                destinationNames.add(finalName);
            }
            continue; // a planning pass writes nothing at all
        }

        if (skip) {
            ++result.itemsSkipped;
            ++result.skipped;
            continue;
        }

        if (blocked) {
            ++result.itemsSkipped;
            ++result.skipped;
            for (const Destination::Problem &problem : problems) {
                if (problem.severity == Destination::Severity::Error)
                    result.notes.append(
                        QObject::tr("%1: %2").arg(finalName, problem.detail));
            }
            continue;
        }
        for (const Destination::Problem &problem : problems) {
            if (problem.severity == Destination::Severity::Warning)
                result.notes.append(
                    QObject::tr("%1: %2").arg(finalName, problem.detail));
        }
        if (!finalName.isEmpty())
            destinationNames.add(finalName);

        if (parsed.isLocal()) {
            const FileOps::CopyStatus localStatus
                = moveFiles
                      ? moveLocalEntry(parsed.path, target, destinationExisted, error, wrapped,
                                       replaceApproved)
                      : copyRecursivelyImpl(parsed.path, target, error, wrapped, true, &job,
                                            QString(), QString(), nullptr, -1, replaceApproved);
            if (localStatus == FileOps::CopyOk) {
                ++result.itemsCopied;
                continue;
            }
            if (localStatus == FileOps::CopyFailed) {
                if (!cancelled(wrapped) && error)
                    *error = error->isEmpty() ? QObject::tr("Could not copy %1").arg(name) : *error;
                result.failed.append(item.uri);
            }
            if (localStatus == FileOps::CopySkipped) {
                ++result.itemsSkipped;
                ++result.skipped;
            }
            if (localStatus == FileOps::CopyAborted)
                result.cancelled = true;
            continue;
        }

        // Archive and remote entries are pulled out through their backend.
        if (wrapped.current)
            wrapped.current(name);

        QString fetchError;
        if (item.isDir) {
            if (!copyRemoteTree(item.uri, target, &fetchError, wrapped, moveFiles,
                                replaceApproved)) {
                if (!cancelled(wrapped) && error)
                    *error = fetchError;
                result.failed.append(item.uri);
                continue;
            }
        } else {
            if (!Vfs::instance().fetch(item.uri, target, &fetchError,
                                       std::function<void(qint64, qint64)>(),
                                       std::function<bool()>(), replaceApproved)) {
                if (!cancelled(wrapped) && error)
                    *error = fetchError;
                result.failed.append(item.uri);
                continue;
            }
        }

        if (moveFiles) {
            // The source is about to be deleted, so the copy is checked against
            // the backend's listing first. A truncated or mismatched download
            // keeps both copies and fails this item instead of losing data.
            Entry listed;
            if (!findListedEntry(item.uri, &listed, &fetchError)) {
                result.failed.append(item.uri);
                if (error)
                    *error = fetchError;
                continue;
            }
            if (!item.isDir && !verifyFetchedFile(item.uri, target, listed, &fetchError)) {
                result.failed.append(item.uri);
                if (error)
                    *error = fetchError;
                continue;
            }

            // The local copy is complete and verified, so the second half of a
            // move is to remove the original. A backend that refuses (read-only
            // format, a server without delete) leaves both copies and says so
            // instead of reporting a finished move.
            QString removeError;
            if (!Vfs::instance().remove(item.uri, true, &removeError)) {
                result.failed.append(item.uri);
                if (error) {
                    *error = QObject::tr("%1 was copied, but the original could not be removed: %2")
                                 .arg(name, removeError);
                }
                continue;
            }
            ++result.itemsCopied;
            UploadRecord::MoveOutItem record;
            record.localPath = target;
            record.sourceParentUri = VfsUri::parentUri(item.uri);
            record.sourceName = name;
            record.isDir = item.isDir;
            record.fingerprint = TreeSnapshot::fingerprint(target);
            result.movesOut.append(record);
        } else {
            ++result.itemsCopied;
        }
    }

    result.cancelled = wrapped.cancelled && wrapped.cancelled();
    result.error = error ? *error : QString();
    if (result.itemsTotal == 0)
        result.itemsTotal = result.itemsCopied + result.failed.size();
    // Same note as the path-based job: a local copy on this system lost any
    // user attributes the source had, and the result must not imply otherwise.
    if (!wrapped.planned)
        noteMissingXattrSupport(result);
    return result;
}

namespace {

struct PreparedUndo
{
    UploadRecord::Item item;
    std::unique_ptr<ScratchFile> temp;
    bool needsRestore = false;
};

} // namespace

FileOps::Result undoUploadsResult(const QVector<UploadRecord::Item> &items, QString *error,
                                  const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = items.size();

    // Read every uploaded file back and compare it with the digest recorded at
    // upload time before changing anything. A server that is gone, a member
    // that was edited by someone else and a missing original all stop the undo
    // with the uploaded copies still in place.
    std::vector<PreparedUndo> prepared;
    prepared.reserve(size_t(items.size()));
    for (const UploadRecord::Item &item : items) {
        if (item.isDir)
            continue;
        if (cancelled(progress)) {
            result.cancelled = true;
            if (error)
                *error = QObject::tr("Undo cancelled.");
            return result;
        }

        const QString name = vfsLeafName(item.destinationUri);
        auto temp = std::make_unique<ScratchFile>(QStringLiteral("undo"));
        const QString tempPath = temp->path();

        QString fetchError;
        if (!Vfs::instance().fetch(item.destinationUri, tempPath, &fetchError)) {
            result.failed.append(item.destinationUri);
            if (error) {
                *error = QObject::tr("%1 could not be read back, so nothing was changed: %2")
                             .arg(name, fetchError);
            }
            return result;
        }

        if (item.digest.isEmpty()) {
            result.failed.append(item.destinationUri);
            if (error)
                *error = QObject::tr("%1 has no verification record and will not be removed.")
                             .arg(name);
            return result;
        }

        QString hashError;
        const QString digest = FileHash::hexDigest(tempPath, FileHash::Algorithm::Sha256,
                                                   &hashError);
        if (digest.isEmpty() || digest != item.digest) {
            result.failed.append(item.destinationUri);
            if (error) {
                *error = QObject::tr("%1 changed after it was uploaded. It was left in place "
                                     "and the undo stopped.")
                             .arg(name);
            }
            return result;
        }

        PreparedUndo preparedItem;
        preparedItem.item = item;
        preparedItem.temp = std::move(temp);
        preparedItem.needsRestore = !item.sourcePath.isEmpty();

        if (preparedItem.needsRestore
            && (QFileInfo::exists(item.sourcePath) || QFileInfo(item.sourcePath).isSymLink())) {
            const QString localDigest = FileHash::hexDigest(
                item.sourcePath, FileHash::Algorithm::Sha256, nullptr);
            if (localDigest == item.digest) {
                // The file is already back (a previous, partly finished undo);
                // only the uploaded copy still has to go.
                preparedItem.needsRestore = false;
            } else {
                result.failed.append(item.destinationUri);
                if (error) {
                    *error = QObject::tr("%1 already exists again. It was not replaced and "
                                         "nothing was removed.")
                                 .arg(item.sourcePath);
                }
                return result;
            }
        }

        prepared.push_back(std::move(preparedItem));
    }

    // Recreate the original folders before their files. Sorting by path length
    // makes a nested folder come after its parent.
    QStringList sourceDirs;
    for (const UploadRecord::Item &item : items) {
        if (item.isDir && !item.sourcePath.isEmpty())
            sourceDirs.append(item.sourcePath);
    }
    std::sort(sourceDirs.begin(), sourceDirs.end(),
              [](const QString &a, const QString &b) { return a.size() < b.size(); });
    for (const QString &dir : sourceDirs) {
        if (!QDir().mkpath(dir)) {
            result.failed.append(dir);
            if (error)
                *error = QObject::tr("Could not recreate the folder %1.").arg(dir);
            return result;
        }
    }

    // Restore the local files through a staged sibling so an interrupted undo
    // never leaves a half-written file under the original name.
    for (PreparedUndo &entry : prepared) {
        if (!entry.needsRestore)
            continue;
        const QString parent = QFileInfo(entry.item.sourcePath).absolutePath();
        if (!QDir().mkpath(parent)) {
            result.failed.append(entry.item.destinationUri);
            if (error)
                *error = QObject::tr("Could not recreate the folder %1.").arg(parent);
            return result;
        }

        const QString staged = AtomicFile::stagingPath(entry.item.sourcePath,
                                                       QStringLiteral("undo"));
        QFile::remove(staged);
        if (!QFile::copy(entry.temp->path(), staged)) {
            result.failed.append(entry.item.destinationUri);
            if (error)
                *error = QObject::tr("Could not write %1 back.").arg(entry.item.sourcePath);
            return result;
        }
        QFile::setPermissions(staged, QFile::permissions(entry.temp->path()));
        if (!AtomicFile::publish(staged, entry.item.sourcePath, error, false, true, false)) {
            QFile::remove(staged);
            result.failed.append(entry.item.destinationUri);
            return result;
        }
    }

    // Only now remove the uploaded copies. Files first, then the folders this
    // upload created, deepest first, so an empty folder can be removed.
    QStringList uploadedDirs;
    for (const PreparedUndo &entry : prepared) {
        QString removeError;
        if (!Vfs::instance().remove(entry.item.destinationUri, false, &removeError)) {
            result.failed.append(entry.item.destinationUri);
            result.error += QObject::tr("Could not remove %1 from the destination: %2\n")
                                .arg(vfsLeafName(entry.item.destinationUri), removeError);
            continue;
        }
        ++result.itemsCopied;
        if (progress.itemDone)
            progress.itemDone();
    }
    for (const UploadRecord::Item &item : items) {
        if (item.isDir && item.createdHere)
            uploadedDirs.append(item.destinationUri);
    }
    std::sort(uploadedDirs.begin(), uploadedDirs.end(),
              [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &dir : uploadedDirs) {
        QString removeError;
        if (!Vfs::instance().remove(dir, false, &removeError)) {
            result.failed.append(dir);
            result.error += QObject::tr("Could not remove the uploaded folder %1: %2\n")
                                .arg(vfsLeafName(dir), removeError);
            continue;
        }
        ++result.itemsCopied;
    }

    result.error = result.error.trimmed();
    if (!result.failed.isEmpty()) {
        if (result.error.isEmpty())
            result.error = QObject::tr("The undo did not finish; the items that are listed were "
                                       "left in place.");
        if (error)
            *error = result.error;
    }
    return result;
}

FileOps::Result undoMovesOutResult(const QVector<UploadRecord::MoveOutItem> &items,
                                    QString *error, const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = items.size();

    // Preflight: every local copy must still be the one this program downloaded,
    // and every original name must be free again. Nothing changes otherwise.
    for (const UploadRecord::MoveOutItem &item : items) {
        if (!QFileInfo::exists(item.localPath) && !QFileInfo(item.localPath).isSymLink()) {
            result.failed.append(item.localPath);
            if (error)
                *error = QObject::tr("%1 is no longer there, so it cannot be put back.")
                             .arg(item.sourceName);
            return result;
        }
        if (!item.fingerprint.isEmpty()
            && TreeSnapshot::fingerprint(item.localPath) != item.fingerprint) {
            result.failed.append(item.localPath);
            if (error) {
                *error = QObject::tr("%1 changed after it was moved here. It was left in "
                                     "place and the undo stopped.")
                             .arg(item.sourceName);
            }
            return result;
        }

        QVector<Entry> entries;
        QString listError;
        if (!Vfs::instance().listNames(item.sourceParentUri, true, &entries, &listError)) {
            result.failed.append(item.localPath);
            if (error)
                *error = listError;
            return result;
        }
        for (const Entry &entry : entries) {
            if (entry.name == item.sourceName) {
                result.failed.append(item.localPath);
                if (error) {
                    *error = QObject::tr("%1 already exists at the original location. It was "
                                         "not replaced and nothing was put back.")
                                 .arg(item.sourceName);
                }
                return result;
            }
        }
    }

    for (const UploadRecord::MoveOutItem &item : items) {
        if (cancelled(progress)) {
            result.cancelled = true;
            if (error)
                *error = QObject::tr("Undo cancelled.");
            return result;
        }

        // A "keep both" move gave the local copy another name. Put it back under
        // the original name first so the original state is restored exactly.
        QString localPath = item.localPath;
        if (QFileInfo(localPath).fileName() != item.sourceName) {
            const QString renamed
                = QDir(QFileInfo(localPath).absolutePath()).filePath(item.sourceName);
            if (QFileInfo::exists(renamed) || QFileInfo(renamed).isSymLink()) {
                result.failed.append(item.localPath);
                if (error) {
                    *error = QObject::tr("The original name %1 is taken in this folder; the "
                                         "copy was left where it is.")
                                 .arg(item.sourceName);
                }
                return result;
            }
            const bool renamedOk = item.isDir ? QDir().rename(localPath, renamed)
                                              : QFile::rename(localPath, renamed);
            if (!renamedOk) {
                result.failed.append(item.localPath);
                if (error)
                    *error = QObject::tr("Could not rename %1 for the undo.").arg(item.sourceName);
                return result;
            }
            localPath = renamed;
        }

        // Moving the local copy back through the verified upload path puts it
        // where it came from and removes the local one only after the read-back
        // check succeeds.
        CopyItem uploadItem;
        uploadItem.uri = QStringLiteral("file://") + localPath;
        uploadItem.isDir = item.isDir;
        Progress moveProgress = progress;
        moveProgress.conflict = [](const QString &, const QString &) {
            return FileOps::ConflictAbort;
        };
        QString uploadError;
        const Result moved
            = uploadUrisResult({uploadItem}, item.sourceParentUri, true, &uploadError,
                               moveProgress);
        if (!moved.failed.isEmpty() || moved.cancelled) {
            result.failed.append(item.localPath);
            if (error) {
                *error = uploadError.isEmpty()
                    ? QObject::tr("Could not put %1 back.").arg(item.sourceName)
                    : uploadError;
            }
            return result;
        }
        ++result.itemsCopied;
        if (progress.itemDone)
            progress.itemDone();
    }

    return result;
}

namespace {

// A stable description of what a staged copy holds: a SHA-256 for a file and a
// hash of a sorted manifest for a folder. A move between two servers keeps its
// digest so that undoing it can prove the copy it moves back is still the one
// this program made.
bool collectManifest(const QString &root, const QString &relative, QStringList *lines,
                     QString *error)
{
    const QFileInfoList entries = QDir(root).entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &entry : entries) {
        const QString rel = relative.isEmpty() ? entry.fileName()
                                               : relative + QLatin1Char('/') + entry.fileName();
        if (entry.isSymLink()) {
            lines->append(QStringLiteral("l|") + rel);
            continue;
        }
        if (entry.isDir()) {
            lines->append(QStringLiteral("d|") + rel);
            if (!collectManifest(entry.absoluteFilePath(), rel, lines, error))
                return false;
            continue;
        }
        const QString digest = FileHash::hexDigest(entry.absoluteFilePath(),
                                                  FileHash::Algorithm::Sha256, error);
        if (digest.isEmpty())
            return false;
        lines->append(QStringLiteral("f|") + rel + QLatin1Char('|')
                      + QString::number(entry.size()) + QLatin1Char('|') + digest);
    }
    return true;
}

QString contentDigest(const QString &path, QString *error)
{
    const QFileInfo info(path);
    if (!info.isDir())
        return FileHash::hexDigest(path, FileHash::Algorithm::Sha256, error);

    QStringList lines;
    if (!collectManifest(path, QString(), &lines, error))
        return QString();
    std::sort(lines.begin(), lines.end());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QString &line : lines)
        hash.addData(line.toUtf8());
    return QStringLiteral("tree:") + QString::fromLatin1(hash.result().toHex());
}

// Downloads one entry into a staging folder and compares it with what its
// backend lists, so a truncated or mismatched transfer can never be treated as
// the copy that replaces the original.
bool stageVerified(const FileOps::CopyItem &item, const QString &target, QString *error,
                   const FileOps::Progress &progress)
{
    if (item.isDir)
        return copyRemoteTree(item.uri, target, error, progress, true);

    if (!Vfs::instance().fetch(item.uri, target, error))
        return false;

    Entry listed;
    if (!findListedEntry(item.uri, &listed, error))
        return false;
    return verifyFetchedFile(item.uri, target, listed, error);
}

// A destination name that no other selected item has claimed, so the staged
// copies can never overwrite each other inside the temporary folder.
QString stagingPathFor(const QString &stagingRoot, int index, const QString &name)
{
    const QString folder = QDir(stagingRoot).filePath(QString::number(index));
    QDir().mkpath(folder);
    return QDir(folder).filePath(name);
}

QString displayUri(const QString &uri)
{
    return VfsUri::redactCredentials(uri);
}

} // namespace

FileOps::Result moveRemoteToRemoteResult(const QVector<CopyItem> &items, const QString &targetUri,
                                         QString *error, const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = items.size();

    const VfsUri target = VfsUri::parse(targetUri);
    if (!target.isValid() || target.isLocal()) {
        if (error)
            *error = QObject::tr("%1 is not an archive or server folder.").arg(displayUri(targetUri));
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = error ? *error : QString();
        return result;
    }

    if (!Vfs::instance().writable(targetUri)) {
        if (error)
            *error = QObject::tr("%1 is not writable.").arg(displayUri(targetUri));
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = error ? *error : QString();
        return result;
    }

    // Preflight before anything is downloaded: the move only makes sense for
    // entries that live in an archive or on a server, with unique safe names,
    // and never into the folder they already sit in.
    QStringList problems;
    QSet<QString> names;
    for (const CopyItem &item : items) {
        const QString name = vfsLeafName(item.uri);
        const VfsUri source = VfsUri::parse(item.uri);
        if (!PathSafety::isSafePathComponent(name)) {
            problems.append(QObject::tr("Unsafe file name: %1").arg(name));
            continue;
        }
        if (source.isLocal()) {
            problems.append(QObject::tr("%1 is a local entry; a local move has its own "
                                        "verified path.")
                                .arg(name));
            continue;
        }
        if (names.contains(name)) {
            problems.append(QObject::tr("Two selected items are both named \"%1\".").arg(name));
            continue;
        }
        names.insert(name);
        const VfsUri parent = VfsUri::parse(VfsUri::parentUri(item.uri));
        if (parent.toString() == target.toString()
            || VfsUri::childUri(targetUri, name) == item.uri) {
            problems.append(QObject::tr("\"%1\" is already in that folder.").arg(name));
        }
    }

    if (!problems.isEmpty()) {
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = problems.join(QLatin1Char('\n'));
        if (error)
            *error = result.error;
        return result;
    }

    QTemporaryDir staging(QDir::tempPath() + QStringLiteral("/listista-remote-move-XXXXXX"));
    if (!staging.isValid()) {
        if (error)
            *error = QObject::tr("Could not create a temporary folder for the move.");
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        return result;
    }

    struct Staged
    {
        CopyItem item;
        QString localPath;
        QString digest;
    };
    std::vector<Staged> staged;

    // Half one: bring every entry down and prove it arrived intact. Nothing at
    // either end has changed yet, so a failure here costs nothing.
    for (int i = 0; i < items.size(); ++i) {
        if (cancelledNow(progress)) {
            result.cancelled = true;
            if (error)
                *error = QObject::tr("Move cancelled.");
            return result;
        }

        const CopyItem &item = items.at(i);
        const QString name = vfsLeafName(item.uri);
        const QString localPath = stagingPathFor(staging.path(), i, name);
        QString fetchError;
        if (!stageVerified(item, localPath, &fetchError, progress)) {
            result.failed.append(item.uri);
            if (!fetchError.isEmpty())
                result.error = fetchError;
            continue;
        }
        Staged entry;
        entry.item = item;
        entry.localPath = localPath;
        entry.digest = contentDigest(localPath, &fetchError);
        if (entry.digest.isEmpty()) {
            result.failed.append(item.uri);
            result.error = fetchError.isEmpty()
                ? QObject::tr("Could not checksum %1, so nothing was moved.").arg(name)
                : fetchError;
            continue;
        }
        staged.push_back(entry);
    }

    // Half two: publish each verified copy, then remove the original. The
    // original only goes once its copy has been read back from the destination.
    for (Staged &entry : staged) {
        if (cancelledNow(progress)) {
            result.cancelled = true;
            break;
        }

        const QString name = vfsLeafName(entry.item.uri);
        CopyItem uploadItem;
        uploadItem.uri = QStringLiteral("file://") + entry.localPath;
        uploadItem.isDir = entry.item.isDir;

        QString uploadError;
        const Result uploaded
            = uploadUrisResult({uploadItem}, targetUri, true, &uploadError, progress);
        if (uploaded.cancelled) {
            result.cancelled = true;
            break;
        }
        if (!uploaded.failed.isEmpty()) {
            result.failed.append(entry.item.uri);
            if (uploadError.isEmpty())
                uploadError = QObject::tr("Could not put %1 at the destination.").arg(name);
            result.error = uploadError;
            continue;
        }
        if (uploaded.itemsSkipped > 0) {
            ++result.itemsSkipped;
            ++result.skipped;
            continue;
        }

        QString destinationUri;
        for (const UploadRecord::Item &record : uploaded.uploads) {
            if (record.sourcePath == entry.localPath) {
                destinationUri = record.destinationUri;
                break;
            }
        }
        if (destinationUri.isEmpty())
            destinationUri = VfsUri::childUri(targetUri, name);

        QString removeError;
        if (!Vfs::instance().remove(entry.item.uri, true, &removeError)) {
            result.failed.append(entry.item.uri);
            result.error = QObject::tr("%1 is now at %2, but the original could not be removed: %3")
                               .arg(name, displayUri(targetUri), removeError);
            continue;
        }

        UploadRecord::RemoteMoveItem record;
        record.sourceParentUri = VfsUri::parentUri(entry.item.uri);
        record.sourceName = name;
        record.destinationUri = destinationUri;
        record.isDir = entry.item.isDir;
        record.digest = entry.digest;
        result.movesRemote.append(record);

        ++result.itemsCopied;
        if (progress.itemDone)
            progress.itemDone();
    }

    result.cancelled = result.cancelled || cancelledNow(progress);
    result.error = result.error.trimmed();
    if (!result.failed.isEmpty() && error && !result.error.isEmpty())
        *error = result.error;
    return result;
}

FileOps::Result undoRemoteMovesResult(const QVector<UploadRecord::RemoteMoveItem> &items,
                                      QString *error, const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = items.size();
    if (items.isEmpty()) {
        if (error)
            *error = QObject::tr("Nothing to undo.");
        return result;
    }

    QTemporaryDir staging(QDir::tempPath() + QStringLiteral("/listista-remote-undo-XXXXXX"));
    if (!staging.isValid()) {
        if (error)
            *error = QObject::tr("Could not create a temporary folder for the undo.");
        result.failed.append(items.first().destinationUri);
        return result;
    }

    struct Prepared
    {
        UploadRecord::RemoteMoveItem item;
        QString localPath;
    };
    std::vector<Prepared> prepared;

    // Preflight: every moved copy must still be the one this program wrote, and
    // every original name must be free. Nothing is changed until all of them
    // pass, so a partial undo cannot leave the tree half restored.
    for (int i = 0; i < items.size(); ++i) {
        if (cancelled(progress)) {
            result.cancelled = true;
            if (error)
                *error = QObject::tr("Undo cancelled.");
            return result;
        }

        const UploadRecord::RemoteMoveItem &item = items.at(i);
        QVector<Entry> entries;
        QString listError;
        if (!Vfs::instance().listNames(item.sourceParentUri, true, &entries, &listError)) {
            result.failed.append(item.destinationUri);
            if (error)
                *error = listError;
            return result;
        }
        for (const Entry &entry : entries) {
            if (entry.name == item.sourceName) {
                result.failed.append(item.destinationUri);
                if (error) {
                    *error = QObject::tr("%1 already exists at the original location. It was "
                                         "not replaced and nothing was put back.")
                                 .arg(item.sourceName);
                }
                return result;
            }
        }

        const QString localPath = stagingPathFor(staging.path(), i, item.sourceName);
        QString fetchError;
        FileOps::CopyItem staged;
        staged.uri = item.destinationUri;
        staged.isDir = item.isDir;
        if (!stageVerified(staged, localPath, &fetchError, progress)) {
            result.failed.append(item.destinationUri);
            if (error) {
                *error = fetchError.isEmpty()
                    ? QObject::tr("%1 is no longer at the destination, so it cannot be put "
                                  "back.")
                          .arg(item.sourceName)
                    : fetchError;
            }
            return result;
        }
        if (item.digest.isEmpty() || contentDigest(localPath, &fetchError) != item.digest) {
            result.failed.append(item.destinationUri);
            if (error) {
                *error = QObject::tr("%1 changed after it was moved. It was left in place and "
                                     "the undo stopped.")
                             .arg(item.sourceName);
            }
            return result;
        }

        Prepared ready;
        ready.item = item;
        ready.localPath = localPath;
        prepared.push_back(ready);
    }

    // Put every copy back first, then remove the moved copies. A failure while
    // uploading leaves the destination copy untouched.
    for (Prepared &ready : prepared) {
        if (cancelled(progress)) {
            result.cancelled = true;
            break;
        }

        CopyItem uploadItem;
        uploadItem.uri = QStringLiteral("file://") + ready.localPath;
        uploadItem.isDir = ready.item.isDir;
        Progress moveProgress = progress;
        moveProgress.conflict = [](const QString &, const QString &) {
            return FileOps::ConflictAbort;
        };

        QString uploadError;
        const Result moved = uploadUrisResult({uploadItem}, ready.item.sourceParentUri, true,
                                              &uploadError, moveProgress);
        if (!moved.failed.isEmpty() || moved.cancelled) {
            result.failed.append(ready.item.destinationUri);
            if (error) {
                *error = uploadError.isEmpty()
                    ? QObject::tr("Could not put %1 back.").arg(ready.item.sourceName)
                    : uploadError;
            }
            return result;
        }

        QString removeError;
        if (!Vfs::instance().remove(ready.item.destinationUri, true, &removeError)) {
            result.failed.append(ready.item.destinationUri);
            if (error) {
                *error = QObject::tr("%1 was put back, but its copy at the destination could "
                                     "not be removed: %2")
                             .arg(ready.item.sourceName, removeError);
            }
            return result;
        }

        ++result.itemsCopied;
        if (progress.itemDone)
            progress.itemDone();
    }

    return result;
}

bool makeDirectory(const QString &parentDir, const QString &name, QString *newPath, QString *error)
{
    const QString path = QDir(parentDir).filePath(name);
    if (QFileInfo::exists(path)) {
        if (error)
            *error = QObject::tr("%1 already exists").arg(name);
        return false;
    }

    if (!QDir().mkpath(path)) {
        if (error)
            *error = QObject::tr("Could not create %1").arg(name);
        return false;
    }

    if (newPath)
        *newPath = path;
    return true;
}

bool createFile(const QString &parentDir, const QString &name, QString *newPath, QString *error)
{
    if (!PathSafety::isSafePathComponent(name)) {
        if (error)
            *error = QObject::tr("That name contains unsafe characters.");
        return false;
    }

    const QString path = PathSafety::safeJoin(parentDir, name, error);
    if (path.isEmpty())
        return false;

    QFile file(path);
    // NewOnly refuses to truncate or replace any existing file, including one
    // created between the name check and this open.
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (error)
            *error = QObject::tr("%1 already exists or could not be created").arg(name);
        return false;
    }
    const bool flushed = file.flush();
    file.close();
    if (!flushed) {
        QFile::remove(path);
        if (error)
            *error = QObject::tr("Could not create %1").arg(name);
        return false;
    }

    if (newPath)
        *newPath = path;
    return true;
}

namespace {

// A link name is one new entry. An existing file, directory or symlink,
// including a dangling symlink, is never replaced.
bool linkTargetIsFree(const QString &linkPath, QString *error)
{
    const QFileInfo link(linkPath);
    if (!link.exists() && !link.isSymLink())
        return true;
    if (error)
        *error = QObject::tr("%1 already exists").arg(link.fileName());
    return false;
}

QString linkFailure(const QString &what, int code)
{
#if defined(Q_OS_WIN)
    return QObject::tr("%1 (error %2)").arg(what).arg(code);
#else
    if (code == EXDEV)
        return QObject::tr("Hard links cannot cross filesystems.");
    if (code != 0)
        return QObject::tr("%1: %2").arg(what, QString::fromLocal8Bit(::strerror(code)));
    return what;
#endif
}

} // namespace

bool createHardLink(const QString &sourcePath, const QString &linkPath, QString *error)
{
    const QFileInfo source(sourcePath);
    if (!source.exists()) {
        if (error)
            *error = QObject::tr("The source file does not exist.");
        return false;
    }
    if (source.isSymLink() || !source.isFile()) {
        if (error)
            *error = QObject::tr("Hard links can only be made to regular files.");
        return false;
    }
    if (!linkTargetIsFree(linkPath, error))
        return false;

    const QString sourceNative = QDir::cleanPath(source.absoluteFilePath());
    const QString linkNative = QDir::cleanPath(QFileInfo(linkPath).absoluteFilePath());
#if !defined(Q_OS_WIN)
    errno = 0;
#endif
    if (makeHardLink(sourceNative, linkNative))
        return true;
#if defined(Q_OS_WIN)
    const int code = int(::GetLastError());
#else
    const int code = errno;
#endif
    if (error)
        *error = linkFailure(QObject::tr("The hard link could not be created"), code);
    return false;
}

bool createSymbolicLink(const QString &linkTarget, const QString &linkPath, QString *error)
{
    if (!linkTargetIsFree(linkPath, error))
        return false;
#if !defined(Q_OS_WIN)
    errno = 0;
#endif
    if (QFile::link(linkTarget, linkPath))
        return true;
#if defined(Q_OS_WIN)
    const int code = int(::GetLastError());
#else
    const int code = errno;
#endif
    if (error)
        *error = linkFailure(QObject::tr("The link could not be created"), code);
    return false;
}

namespace {

// True when `b` is `a` under another case: the same directory entry, which a
// case-insensitive volume resolves to one file. Two files that are only case
// apart on a case-sensitive volume have different identities, so the identity
// check is what decides, not the spelling.
bool sameFileDifferentCase(const QString &a, const QString &b)
{
    if (QString::compare(a, b, Qt::CaseInsensitive) != 0)
        return false;
#if defined(Q_OS_WIN)
    // Windows has no inode number: the volume serial plus the file index of two
    // open handles is the same answer.
    const auto open = [](const QString &path) {
        const QString native = WinPath::extended(path);
        return ::CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), 0,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    };
    const HANDLE first = open(a);
    if (first == INVALID_HANDLE_VALUE)
        return false;
    const HANDLE second = open(b);
    if (second == INVALID_HANDLE_VALUE) {
        ::CloseHandle(first);
        return false;
    }
    BY_HANDLE_FILE_INFORMATION firstInfo{};
    BY_HANDLE_FILE_INFORMATION secondInfo{};
    const bool same = ::GetFileInformationByHandle(first, &firstInfo)
        && ::GetFileInformationByHandle(second, &secondInfo)
        && firstInfo.dwVolumeSerialNumber == secondInfo.dwVolumeSerialNumber
        && firstInfo.nFileIndexHigh == secondInfo.nFileIndexHigh
        && firstInfo.nFileIndexLow == secondInfo.nFileIndexLow;
    ::CloseHandle(first);
    ::CloseHandle(second);
    return same;
#else
    struct stat first;
    struct stat second;
    return ::lstat(QFile::encodeName(a).constData(), &first) == 0
        && ::lstat(QFile::encodeName(b).constData(), &second) == 0
        && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
#endif
}

} // namespace

bool rename(const QString &path, const QString &newName, QString *newPath, QString *error)
{
    // A trailing slash is a legal way to spell a folder and is not part of its
    // name; without this, fileName() comes back empty and the failure reads
    // "Could not rename " with nothing after it.
    const QString source = QDir::cleanPath(path);
    const QFileInfo info(source);

    // The new name is one entry in the folder the old one lives in. A name that
    // is a path would move the entry into another folder, or out of this one,
    // which is not what a rename asks for.
    if (!PathSafety::isSafePathComponent(newName)) {
        if (error)
            *error = QObject::tr("That name contains unsafe characters.");
        return false;
    }

    const QString target = QDir(info.absolutePath()).filePath(newName);

    if (target == info.absoluteFilePath()) {
        if (newPath)
            *newPath = target;
        return true;
    }

    // Finder, Explorer, Dolphin and Thunar all rename `File` to `FILE`. The
    // target of that rename exists on a case-insensitive volume, so only a
    // different file is a collision.
    if ((QFileInfo::exists(target) && !sameFileDifferentCase(source, target))
        || QFileInfo(target).isSymLink()) {
        if (error)
            *error = QObject::tr("%1 already exists").arg(newName);
        return false;
    }

    bool renamed = NoReplace::rename(source, target);
    if (!renamed && sameFileDifferentCase(source, target)) {
        // Some systems refuse to move a file onto a name that "exists" because
        // it is the same file in another case. A temporary name in the same
        // folder turns the case change into two ordinary renames.
        const QString staged = AtomicFile::stagingPath(target, QStringLiteral("case"));
        if (QFile::rename(source, staged)) {
            if (QFile::rename(staged, target))
                renamed = true;
            else
                QFile::rename(staged, source); // put the old name back
        }
    }
    if (!renamed) {
        if (error)
            *error = QObject::tr("Could not rename %1").arg(info.fileName());
        return false;
    }

    if (newPath)
        *newPath = target;
    return true;
}

bool writeFileAtomically(const QString &path, const QByteArray &data, QString *error)
{
    return AtomicFile::write(path, data, error);
}

namespace {

bool uploadParentHasEntry(const QString &parentUri, const QString &name, Entry *found = nullptr)
{
    // Only the name and, for a folder, the kind are asked for here: a large
    // destination folder must not stat every entry to answer this check.
    QVector<Entry> entries;
    if (!Vfs::instance().listNames(parentUri, true, &entries, nullptr))
        return false;
    for (const Entry &entry : entries) {
        if (entry.name == name) {
            if (found)
                *found = entry;
            return true;
        }
    }
    return false;
}

QString uniqueUploadName(const QString &parentUri, const QString &name)
{
    QVector<Entry> entries;
    QSet<QString> taken;
    if (Vfs::instance().listNames(parentUri, true, &entries, nullptr)) {
        for (const Entry &entry : entries)
            taken.insert(entry.name);
    }

    const QFileInfo info(name);
    const QString base = info.completeBaseName().isEmpty() ? name : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();
    for (int i = 2; i < 1000; ++i) {
        const QString candidate = QStringLiteral("%1 (%2)%3").arg(base).arg(i).arg(suffix);
        if (!taken.contains(candidate))
            return candidate;
    }
    return name;
}

// Reads the uploaded entry back into a temporary file and compares it with the
// local source. An archive or server that silently truncated the file, or a
// connection that dropped after the server had accepted the bytes, is caught
// here instead of being reported as a finished move.
bool verifyUploadedFile(const QString &targetUri, const QString &localSource, QString *error,
                        QString *digestOut = nullptr)
{
    const QFileInfo local(localSource);
    QString hashError;
    const QString expected = FileHash::hexDigest(localSource, FileHash::Algorithm::Sha256, &hashError);
    if (expected.isEmpty()) {
        if (error)
            *error = hashError.isEmpty()
                ? QObject::tr("Could not read %1 for verification").arg(localSource)
                : hashError;
        return false;
    }

    const ScratchFile temporary(QStringLiteral("verify"));
    const QString path = temporary.path();

    QString fetchError;
    if (!Vfs::instance().fetch(targetUri, path, &fetchError)) {
        if (error) {
            *error = QObject::tr("The upload of %1 could not be read back to verify it: %2")
                         .arg(local.fileName(), fetchError);
        }
        return false;
    }

    const QString actual
        = FileHash::hexDigest(path, FileHash::Algorithm::Sha256, &hashError);
    if (actual.isEmpty() || actual != expected) {
        if (error) {
            *error = QObject::tr("The upload of %1 does not match the source after reading it "
                                 "back. The source was kept.")
                         .arg(local.fileName());
        }
        return false;
    }
    if (digestOut)
        *digestOut = expected;
    return true;
}

enum class UploadOutcome
{
    Ok,
    Skipped,
    Failed,
    Aborted,
};

struct UploadContext
{
    const FileOps::Progress &progress;
    bool moveFiles = false;
    int *copied = nullptr;
    QStringList *notes = nullptr;
    QVector<UploadRecord::Item> *uploads = nullptr;
};

UploadOutcome uploadFile(const UploadContext &context, const QString &sourceUri,
                         const QString &localSource, const QString &targetParentUri,
                         const QString &name, QString *error)
{
    const QFileInfo local(localSource);
    if (!local.isFile() || local.isSymLink()) {
        if (error)
            *error = QObject::tr("%1 is not a regular file and cannot be uploaded")
                         .arg(local.fileName());
        return UploadOutcome::Failed;
    }

    const QString originalTarget = VfsUri::childUri(targetParentUri, name);
    QString uploadName = name;
    bool replaceApproved = false;

    if (uploadParentHasEntry(targetParentUri, name)) {
        int action = FileOps::ConflictReplace;
        if (context.progress.conflict)
            action = context.progress.conflict(sourceUri, originalTarget);

        if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll)
            return UploadOutcome::Skipped;
        if (action == FileOps::ConflictAbort) {
            if (context.progress.requestCancel)
                context.progress.requestCancel();
            return UploadOutcome::Aborted;
        }
        if (action == FileOps::ConflictKeepBoth || action == FileOps::ConflictKeepBothAll)
            uploadName = uniqueUploadName(targetParentUri, name);
        else
            replaceApproved = true;
    }

    if (context.progress.current)
        context.progress.current(name);

    if (!Vfs::instance().put(targetParentUri, uploadName, localSource, error, replaceApproved)) {
        if (error && error->isEmpty())
            *error = QObject::tr("Could not upload %1").arg(name);
        return UploadOutcome::Failed;
    }

    const QString uploadedUri = VfsUri::childUri(targetParentUri, uploadName);
    QString verifyError;
    QString digest;
    if (!verifyUploadedFile(uploadedUri, localSource, &verifyError, &digest)) {
        if (error)
            *error = verifyError;
        return UploadOutcome::Failed;
    }

    if (context.progress.step)
        context.progress.step(local.size());
    if (context.progress.itemDone)
        context.progress.itemDone();
    if (context.copied)
        ++(*context.copied);

    if (context.moveFiles) {
        if (Vfs::isLocal(sourceUri)) {
            // The item has already been counted; removing the source must not
            // report a second "item done".
            FileOps::Progress deletion = context.progress;
            deletion.itemDone = nullptr;
            if (!removeTreeLocal(Vfs::localPathOf(sourceUri), error, deletion))
                return UploadOutcome::Failed;
        } else if (context.notes) {
            context.notes->append(QObject::tr("%1 was uploaded, but the copy inside the archive "
                                              "or on the server was kept because it cannot be "
                                              "deleted safely here.")
                                      .arg(name));
        }
    }

    if (context.uploads) {
        UploadRecord::Item record;
        if (context.moveFiles && Vfs::isLocal(sourceUri))
            record.sourcePath = Vfs::localPathOf(sourceUri);
        record.destinationUri = uploadedUri;
        record.digest = digest;
        context.uploads->append(record);
    }

    return UploadOutcome::Ok;
}

UploadOutcome uploadDirectory(const UploadContext &context, const QString &sourceUri,
                              const QString &targetParentUri, const QString &name, QString *error)
{
    const QString childTarget = VfsUri::childUri(targetParentUri, name);

    bool createdHere = false;
    Entry existing;
    if (uploadParentHasEntry(targetParentUri, name, &existing)) {
        if (!existing.isDir) {
            if (error)
                *error = QObject::tr("%1 already exists as a file at the destination").arg(name);
            return UploadOutcome::Failed;
        }
    } else if (!Vfs::instance().mkdir(targetParentUri, name, error)) {
        if (error && error->isEmpty())
            *error = QObject::tr("Could not create the folder %1").arg(name);
        return UploadOutcome::Failed;
    } else {
        createdHere = true;
    }

    // The walk only needs each entry's name and whether it is a folder, so it
    // uses the name-only listing and pays no stat per ordinary entry.
    QVector<Entry> entries;
    if (!Vfs::instance().listNames(sourceUri, true, &entries, error))
        return UploadOutcome::Failed;

    bool anySkipped = false;
    for (const Entry &entry : entries) {
        if (context.progress.cancelled && context.progress.cancelled())
            return UploadOutcome::Aborted;
        if (!PathSafety::isSafePathComponent(entry.name))
            continue;

        const QString childSource = VfsUri::childUri(sourceUri, entry.name);
        if (entry.isDir) {
            const UploadOutcome nested
                = uploadDirectory(context, childSource, childTarget, entry.name, error);
            if (nested == UploadOutcome::Failed || nested == UploadOutcome::Aborted)
                return nested;
            if (nested == UploadOutcome::Skipped)
                anySkipped = true;
            continue;
        }

        const VfsUri parsed = VfsUri::parse(childSource);
        bool cleanup = false;
        QString localSource;
        // Declared outside the branch: it deletes its file when it goes out of
        // scope, which must be after the upload has read it.
        std::unique_ptr<ScratchFile> scratch;
        if (parsed.isLocal()) {
            localSource = parsed.path;
        } else {
            scratch = std::make_unique<ScratchFile>(QStringLiteral("upload"));
            localSource = scratch->path();
            QString fetchError;
            if (!Vfs::instance().fetch(childSource, localSource, &fetchError)) {
                if (error)
                    *error = fetchError;
                QFile::remove(localSource);
                return UploadOutcome::Failed;
            }
            cleanup = true;
        }

        const UploadOutcome uploaded
            = uploadFile(context, childSource, localSource, childTarget, entry.name, error);
        if (cleanup)
            QFile::remove(localSource);
        if (uploaded == UploadOutcome::Failed || uploaded == UploadOutcome::Aborted)
            return uploaded;
        if (uploaded == UploadOutcome::Skipped)
            anySkipped = true;
    }

    // An empty folder is only really there when the destination lists it.
    if (!anySkipped && !uploadParentHasEntry(targetParentUri, name)) {
        if (error)
            *error = QObject::tr("The folder %1 does not appear at the destination").arg(name);
        return UploadOutcome::Failed;
    }

    // Removing a local source folder only succeeds once every file inside it
    // has been uploaded and removed; skipped or failed files keep it alive.
    if (context.moveFiles && Vfs::isLocal(sourceUri)) {
        const QString sourcePath = Vfs::localPathOf(sourceUri);
        const bool empty = QDir(sourcePath)
                               .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                              | QDir::System)
                               .isEmpty();
        if (empty)
            QDir().rmdir(sourcePath);
        else if (context.notes) {
            context.notes->append(QObject::tr("The folder %1 was kept because not everything "
                                              "inside it was uploaded.")
                                      .arg(name));
        }
    }

    if (context.uploads) {
        UploadRecord::Item record;
        if (context.moveFiles && Vfs::isLocal(sourceUri))
            record.sourcePath = Vfs::localPathOf(sourceUri);
        record.destinationUri = childTarget;
        record.isDir = true;
        record.createdHere = createdHere;
        context.uploads->append(record);
    }

    return anySkipped ? UploadOutcome::Skipped : UploadOutcome::Ok;
}

} // namespace

FileOps::Result uploadUrisResult(const QVector<CopyItem> &items, const QString &targetUri,
                                 bool moveFiles, QString *error, const Progress &progress)
{
    FileOps::Result result;
    result.itemsTotal = items.size();

    if (!Vfs::instance().writable(targetUri)) {
        if (error)
            *error = QObject::tr("%1 is not writable").arg(targetUri);
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = error ? *error : QString();
        return result;
    }

    const VfsUri target = VfsUri::parse(targetUri);
    QSet<QString> names;
    QStringList problems;
    for (const CopyItem &item : items) {
        const QString name = vfsLeafName(item.uri);
        if (!PathSafety::isSafePathComponent(name)) {
            problems.append(QObject::tr("Unsafe file name: %1").arg(name));
            continue;
        }
        if (names.contains(name))
            problems.append(QObject::tr("Two selected items are both named \"%1\".").arg(name));
        names.insert(name);

        // Uploading an archive into itself would replace the container with
        // one of its own members while it is being read.
        const VfsUri source = VfsUri::parse(item.uri);
        if (target.isArchive() && source.isLocal()
            && TransferPlan::samePath(source.path, target.path)) {
            problems.append(QObject::tr("\"%1\" is the archive being written to; it cannot "
                                        "upload itself into itself.")
                                .arg(QFileInfo(target.path).fileName()));
        }
    }

    if (!problems.isEmpty()) {
        for (const CopyItem &item : items)
            result.failed.append(item.uri);
        result.error = problems.join(QLatin1Char('\n'));
        if (error)
            *error = result.error;
        return result;
    }

    Progress wrapped = progress;
    if (progress.conflict)
        wrapped.conflict = progress.conflict;

    UploadContext context{wrapped};
    context.moveFiles = moveFiles;
    context.copied = &result.itemsCopied;
    context.notes = &result.notes;
    context.uploads = &result.uploads;

    for (const CopyItem &item : items) {
        waitIfPaused(wrapped);
        if (cancelled(wrapped)) {
            result.cancelled = true;
            break;
        }

        const QString name = vfsLeafName(item.uri);
        const VfsUri parsed = VfsUri::parse(item.uri);

        // Links are not followed when uploading: the result would be a copy of
        // the target under a different name, which is not what the row says.
        if (parsed.isLocal() && QFileInfo(parsed.path).isSymLink()) {
            result.failed.append(item.uri);
            if (error)
                *error = QObject::tr("%1 is a link and cannot be uploaded").arg(name);
            continue;
        }

        UploadOutcome outcome = UploadOutcome::Failed;
        if (item.isDir) {
            outcome = uploadDirectory(context, item.uri, targetUri, name, error);
        } else {
            bool cleanup = false;
            QString localSource;
            std::unique_ptr<ScratchFile> scratch;
            if (parsed.isLocal()) {
                localSource = parsed.path;
            } else {
                scratch = std::make_unique<ScratchFile>(QStringLiteral("upload"));
                localSource = scratch->path();
                QString fetchError;
                if (!Vfs::instance().fetch(item.uri, localSource, &fetchError)) {
                    if (error)
                        *error = fetchError;
                    QFile::remove(localSource);
                    result.failed.append(item.uri);
                    continue;
                }
                cleanup = true;
            }

            outcome = uploadFile(context, item.uri, localSource, targetUri, name, error);
            if (cleanup)
                QFile::remove(localSource);
        }

        switch (outcome) {
        case UploadOutcome::Ok:
            break;
        case UploadOutcome::Skipped:
            ++result.itemsSkipped;
            ++result.skipped;
            break;
        case UploadOutcome::Aborted:
            result.cancelled = true;
            break;
        case UploadOutcome::Failed:
            result.failed.append(item.uri);
            break;
        }
    }

    result.cancelled = result.cancelled || (wrapped.cancelled && wrapped.cancelled());
    result.error = error ? *error : QString();
    return result;
}

namespace {

QString xdgDataHome()
{
    const QByteArray custom = qgetenv("XDG_DATA_HOME");
    return custom.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share")
                            : QString::fromLocal8Bit(custom);
}

QString trashBaseDir()
{
    return xdgDataHome() + QStringLiteral("/Trash");
}

QString uniqueTrashName(const QString &filesDir, const QString &infoDir, const QString &name)
{
    const auto isFree = [&](const QString &candidate) {
        return !entryExists(QDir(filesDir).filePath(candidate))
            && !entryExists(QDir(infoDir).filePath(candidate + QStringLiteral(".trashinfo")));
    };
    if (isFree(name))
        return name;

    const QFileInfo info(name);
    const QString base = info.completeBaseName().isEmpty() ? name : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();

    // Keep searching until both the stored file and its record have a free
    // name: falling back to the original name would overwrite the old record
    // (and an existing stored file would refuse the move anyway).
    for (quint64 i = 2; i < 1000000000ULL; ++i) {
        const QString candidate = QStringLiteral("%1.%2%3").arg(base).arg(i).arg(suffix);
        if (isFree(candidate))
            return candidate;
    }
    return QString();
}

} // namespace

#if defined(Q_OS_WIN)
namespace {
QString primaryRecycleBinFolder();
} // namespace
#endif

QString trashFolderPath()
{
#if defined(Q_OS_WIN)
    return primaryRecycleBinFolder();
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + QStringLiteral("/.Trash");
#else
    return trashBaseDir() + QStringLiteral("/files");
#endif
}

namespace {

bool isPlainLeaf(const QString &name)
{
    return !name.isEmpty() && name != QStringLiteral(".") && name != QStringLiteral("..")
        && !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\'));
}

// Picks the next free "name (2)" spelling in the folder the original lived in.
// An entry that cannot be stat'ed, like a dangling symlink, still owns its name.
QString uniqueRestoreName(const QString &originalPath)
{
    const QFileInfo info(originalPath);
    const QString dir = info.absolutePath();
    const QString baseName = info.completeBaseName().isEmpty() ? info.fileName()
                                                              : info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString()
                                                   : QStringLiteral(".") + info.suffix();
    for (quint64 i = 2; i < 1000000000ULL; ++i) {
        const QString candidate = QDir(dir).filePath(
            QStringLiteral("%1 (%2)%3").arg(baseName).arg(i).arg(suffix));
        if (!entryExists(candidate))
            return candidate;
    }
    return QString();
}

// Puts a stored entry back at `originalPath`, or at the next free name when
// something already sits there. A rename keeps the exact bytes and is tried
// first; a cross-filesystem restore copies, verifies the whole tree and only
// then removes the stored copy. An existing entry is never replaced.
bool restoreToOriginalPath(const QString &storedPath, const QString &originalPath, QString *error)
{
    QString destination = originalPath;
    if (entryExists(destination)) {
        destination = uniqueRestoreName(originalPath);
        if (destination.isEmpty()) {
            if (error) {
                *error = QObject::tr("There is no free name to restore %1 to")
                             .arg(QFileInfo(originalPath).fileName());
            }
            return false;
        }
    }

    const QString parent = QFileInfo(destination).absolutePath();
    if (!parent.isEmpty() && !QDir().mkpath(parent)) {
        if (error) {
            *error = QObject::tr("Could not create the folder to restore %1 into")
                         .arg(QFileInfo(destination).fileName());
        }
        return false;
    }

    if (NoReplace::rename(storedPath, destination))
        return true;

    const TreeSnapshot::Tree before = TreeSnapshot::capture(storedPath);
    QString copyError;
    const FileOps::CopyStatus copied
        = copyRecursivelyImpl(storedPath, destination, &copyError, Progress(), true);
    if (copied != FileOps::CopyOk) {
        removeTreeLocal(destination, nullptr, Progress());
        if (error) {
            *error = copyError.isEmpty()
                ? QObject::tr("Could not restore %1").arg(QFileInfo(destination).fileName())
                : copyError;
        }
        return false;
    }
    const QStringList differences
        = TreeSnapshot::missing(before, TreeSnapshot::capture(destination));
    if (!differences.isEmpty()) {
        removeTreeLocal(destination, nullptr, Progress());
        if (error) {
            *error = QObject::tr("Verification failed for %1: %2")
                         .arg(QFileInfo(destination).fileName(),
                              differences.mid(0, 4).join(QStringLiteral("; ")));
        }
        return false;
    }
    if (!removeTreeLocal(storedPath, &copyError, Progress())) {
        if (error) {
            *error = copyError.isEmpty()
                ? QObject::tr("Could not remove %1 after restoring it")
                      .arg(QFileInfo(storedPath).fileName())
                : copyError;
        }
        return false;
    }
    return true;
}

// Reads the original location recorded in a freedesktop .trashinfo file, as
// the bytes the record holds. The text version decodes them, which is right
// only when the name they describe is valid UTF-8.
QByteArray trashOriginalPathBytes(const QString &infoPath)
{
    QFile infoFile(infoPath);
    if (!infoFile.open(QIODevice::ReadOnly))
        return QByteArray();
    const QByteArray content = infoFile.readAll();
    infoFile.close();
    for (const QByteArray &line : content.split('\n')) {
        if (line.startsWith("Path="))
            return QByteArray::fromPercentEncoding(line.mid(5));
    }
    return QByteArray();
}

// Sidecar records for the native macOS Trash. They are plain text under the
// data home and are shared by the macOS branch and the platform-neutral
// multi-bin tests, so they stay outside the macOS-only block.
QString nativeTrashRecordDir()
{
    return xdgDataHome() + QStringLiteral("/listista/native-trash");
}

QString nativeTrashRecordPath(const QString &storedPath)
{
    const QByteArray digest
        = QCryptographicHash::hash(storedPath.toUtf8(), QCryptographicHash::Sha256).toHex();
    return nativeTrashRecordDir() + QLatin1Char('/') + QString::fromLatin1(digest)
        + QStringLiteral(".trashrecord");
}

bool writeNativeTrashRecord(const QString &originalPath, const QString &storedPath,
                            QString *error)
{
    if (!QDir().mkpath(nativeTrashRecordDir())) {
        if (error) {
            *error = QObject::tr("Could not create the folder that records trashed items.");
        }
        return false;
    }
    const QString recordPath = nativeTrashRecordPath(storedPath);
    QFile file(recordPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QObject::tr("Could not record where %1 came from").arg(QFileInfo(originalPath).fileName());
        return false;
    }
    const QByteArray data = "Stored=" + QUrl::toPercentEncoding(storedPath.toUtf8(), "/")
        + "\nOriginal=" + QUrl::toPercentEncoding(originalPath.toUtf8(), "/") + "\n";
    const bool written = file.write(data) == data.size() && file.flush();
    file.close();
    if (!written) {
        QFile::remove(recordPath);
        if (error)
            *error = QObject::tr("Could not record where %1 came from").arg(QFileInfo(originalPath).fileName());
        return false;
    }
    return true;
}

bool readNativeTrashRecord(const QString &recordPath, QByteArray *storedBytes,
                           QByteArray *originalBytes)
{
    QFile file(recordPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray content = file.readAll();
    file.close();
    bool hasStored = false;
    bool hasOriginal = false;
    for (const QByteArray &line : content.split('\n')) {
        if (line.startsWith("Stored=")) {
            if (storedBytes)
                *storedBytes = QByteArray::fromPercentEncoding(line.mid(7));
            hasStored = true;
        } else if (line.startsWith("Original=")) {
            if (originalBytes)
                *originalBytes = QByteArray::fromPercentEncoding(line.mid(9));
            hasOriginal = true;
        }
    }
    return hasStored && hasOriginal;
}

bool removeNativeTrashRecordForStoredPath(const QString &storedPath)
{
    const QString direct = nativeTrashRecordPath(storedPath);
    if (entryExists(direct))
        return QFile::remove(direct);
    // A path can reach the same folder through a different spelling (on macOS
    // /var and /private/var are one place). Fall back to the stored path in the
    // records so an entry's sidecar is still removed.
    QDir records(nativeTrashRecordDir());
    if (!records.exists())
        return true;
    const QString wanted = QDir::cleanPath(storedPath);
    const QStringList files = records.entryList({QStringLiteral("*.trashrecord")}, QDir::Files);
    for (const QString &fileName : files) {
        const QString recordPath = records.filePath(fileName);
        QByteArray storedBytes;
        if (!readNativeTrashRecord(recordPath, &storedBytes, nullptr))
            continue;
        if (QDir::cleanPath(QString::fromUtf8(storedBytes)) != wanted)
            continue;
        if (!QFile::remove(recordPath))
            return false;
    }
    return true;
}

#if defined(Q_OS_WIN)

// Local copies of the few shell GUIDs this file needs, so the build does not
// depend on the import library exporting them under MinGW.
const CLSID kClsidFileOperation = {0x3ad05575,
                                   0x8857,
                                   0x4850,
                                   {0x92, 0x77, 0x11, 0xb8, 0x5b, 0xdb, 0x8e, 0x09}};
const IID kIidFileOperation = {0x947aab5f,
                               0x0a5c,
                               0x4c13,
                               {0xb4, 0xd6, 0x4b, 0xf7, 0x83, 0x6f, 0xc9, 0xf8}};
const IID kIidFileOperationProgressSink
    = {0x04b0f1a7,
       0x9490,
       0x44bc,
       {0x96, 0xe1, 0x42, 0x96, 0xa3, 0x12, 0x52, 0xe2}};
const IID kIidShellItem = {0x43826d1e,
                           0xe718,
                           0x42ee,
                           {0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe}};

class RecycleSink final : public IFileOperationProgressSink
{
public:
    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == kIidFileOperationProgressSink) {
            *ppv = static_cast<IFileOperationProgressSink *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(::InterlockedIncrement(&m_refs)); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG refs = ULONG(::InterlockedDecrement(&m_refs));
        if (refs == 0)
            delete this;
        return refs;
    }

    // IFileOperationProgressSink: only the delete hooks matter here.
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem *, LPCWSTR, HRESULT,
                                             IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT,
                                          IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR, HRESULT,
                                          IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem *) override
    {
        // The shell sets this flag only when the item will really go to the
        // Recycle Bin. Without it the delete would be permanent, so stop it.
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE)) {
            m_refused = true;
            return E_ABORT;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem *, HRESULT hrDelete,
                                             IShellItem *newlyCreated) override
    {
        m_deleteResult = hrDelete;
        if (SUCCEEDED(hrDelete) && newlyCreated) {
            PWSTR path = nullptr;
            if (SUCCEEDED(newlyCreated->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                m_storedPath = QDir::fromNativeSeparators(QString::fromWCharArray(path));
                ::CoTaskMemFree(path);
                m_hasStored = true;
            }
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem *, LPCWSTR, LPCWSTR, DWORD, HRESULT,
                                          IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }

    bool m_refused = false;
    HRESULT m_deleteResult = S_OK;
    bool m_hasStored = false;
    QString m_storedPath;

private:
    LONG m_refs = 1;
};

QString currentUserSid()
{
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token))
        return QString();
    DWORD needed = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    QByteArray buffer(int(needed), '\0');
    QString sidText;
    if (needed > 0 && ::GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed)) {
        const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer.constData());
        LPWSTR text = nullptr;
        if (::ConvertSidToStringSidW(const_cast<PSID>(user->User.Sid), &text) && text) {
            sidText = QString::fromWCharArray(text);
            ::LocalFree(text);
        }
    }
    ::CloseHandle(token);
    return sidText;
}

QString recycleBinFolderForVolume(const QString &volumeRoot, const QString &sid)
{
    QString root = QDir::fromNativeSeparators(volumeRoot);
    if (!root.endsWith(QLatin1Char('/')))
        root += QLatin1Char('/');
    return root + QStringLiteral("$Recycle.Bin/") + sid;
}

QString recycleBinFolderForPath(const QString &path, const QString &sid)
{
    if (sid.isEmpty())
        return QString();
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    wchar_t volume[MAX_PATH + 1] = {};
    if (!::GetVolumePathNameW(reinterpret_cast<const wchar_t *>(native.utf16()), volume, MAX_PATH))
        return QString();
    return recycleBinFolderForVolume(QString::fromWCharArray(volume), sid);
}

QString primaryRecycleBinFolder()
{
    const QString sid = currentUserSid();
    if (sid.isEmpty())
        return QString();
    QString systemDrive = qEnvironmentVariable("SystemDrive");
    if (systemDrive.isEmpty())
        systemDrive = QDir::rootPath();
    if (!systemDrive.endsWith(QLatin1Char('/')) && !systemDrive.endsWith(QLatin1Char('\\')))
        systemDrive += QLatin1Char('/');
    return recycleBinFolderForVolume(systemDrive, sid);
}

QStringList recycleBinFolders()
{
    const QString sid = currentUserSid();
    if (sid.isEmpty())
        return QStringList();
    QStringList roots;
    // GetLogicalDrives lists every drive letter, including a drive that
    // QStorageInfo leaves out of mountedVolumes(). The directory check in
    // recycleBinBasesForVolumes skips drives with no Recycle Bin yet.
    const DWORD drives = ::GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (drives & (DWORD(1) << i))
            roots.append(QString(QChar(ushort('A' + i))) + QStringLiteral(":/"));
    }
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo &volume : volumes) {
        if (volume.isValid() && volume.isReady())
            roots.append(volume.rootPath());
    }
    return recycleBinBasesForVolumes(roots, sid);
}

// Moves one path to the native Recycle Bin with IFileOperation. The progress
// sink refuses a delete the shell would carry out permanently, and reports the
// stored $R entry so the record can be found again for Restore.
bool recycleOnWindows(const QString &path, QString *storedPath, QString *error)
{
    const HRESULT initialized
        = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool uninitialize = initialized == S_OK || initialized == S_FALSE;
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) {
        if (error) {
            *error = QObject::tr("Could not open the Recycle Bin for %1")
                         .arg(QFileInfo(path).fileName());
        }
        return false;
    }

    bool moved = false;
    QString stored;
    QString message;
    IFileOperation *operation = nullptr;
    HRESULT hr = ::CoCreateInstance(kClsidFileOperation, nullptr, CLSCTX_ALL, kIidFileOperation,
                                    reinterpret_cast<void **>(&operation));
    if (FAILED(hr) || !operation) {
        message = QObject::tr("Could not open the Recycle Bin for %1").arg(QFileInfo(path).fileName());
    } else {
        const DWORD flags = FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOF_NOCONFIRMATION
            | FOF_NOERRORUI | FOF_SILENT | FOFX_EARLYFAILURE;
        hr = operation->SetOperationFlags(flags);
        IShellItem *item = nullptr;
        if (SUCCEEDED(hr)) {
            const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
            hr = ::SHCreateItemFromParsingName(
                reinterpret_cast<const wchar_t *>(native.utf16()), nullptr, kIidShellItem,
                reinterpret_cast<void **>(&item));
        }
        auto *sink = new RecycleSink();
        if (SUCCEEDED(hr) && item) {
            hr = operation->DeleteItem(item, sink);
            if (SUCCEEDED(hr))
                hr = operation->PerformOperations();
        }
        if (item)
            item->Release();
        if (SUCCEEDED(hr) && !sink->m_refused && SUCCEEDED(sink->m_deleteResult)
            && sink->m_hasStored) {
            stored = sink->m_storedPath;
            moved = true;
        } else if (sink->m_refused) {
            message = QObject::tr("The Recycle Bin cannot hold %1").arg(QFileInfo(path).fileName());
        } else if (FAILED(sink->m_deleteResult)) {
            message = QObject::tr("Could not move %1 to the Recycle Bin")
                          .arg(QFileInfo(path).fileName());
        } else if (FAILED(hr)) {
            message = QObject::tr("Could not move %1 to the Recycle Bin")
                          .arg(QFileInfo(path).fileName());
        } else {
            message = QObject::tr("%1 was not put in the Recycle Bin")
                          .arg(QFileInfo(path).fileName());
        }
        sink->Release();
        operation->Release();
    }
    if (uninitialize)
        ::CoUninitialize();
    if (!moved) {
        if (error) {
            *error = message.isEmpty()
                ? QObject::tr("Could not move %1 to the Recycle Bin").arg(QFileInfo(path).fileName())
                : message;
        }
        return false;
    }
    if (storedPath)
        *storedPath = stored;
    return true;
}

// Reads the original path from a Windows $I record (format versions 1 and 2).
bool readRecycleInfo(const QString &infoPath, QString *originalPath)
{
    QFile file(infoPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.readAll();
    file.close();
    if (data.size() < 28)
        return false;
    const auto read64 = [&data](int offset) {
        quint64 value = 0;
        for (int i = 7; i >= 0; --i)
            value = (value << 8) | quint8(data.at(offset + i));
        return value;
    };
    const auto read32 = [&data](int offset) {
        return quint32(quint8(data.at(offset)))
            | (quint32(quint8(data.at(offset + 1))) << 8)
            | (quint32(quint8(data.at(offset + 2))) << 16)
            | (quint32(quint8(data.at(offset + 3))) << 24);
    };
    const quint64 version = read64(0);
    QByteArray utf16;
    if (version == 1) {
        if (data.size() < 24 + 520)
            return false;
        utf16 = data.mid(24, 520);
    } else if (version == 2) {
        const quint32 chars = read32(24);
        if (chars == 0 || chars > 32768)
            return false;
        const qint64 bytes = qint64(chars) * 2;
        if (qint64(data.size()) < 28 + bytes)
            return false;
        utf16 = data.mid(28, int(bytes));
    } else {
        return false;
    }
    QVector<ushort> units(utf16.size() / 2);
    for (int i = 0; i < units.size(); ++i) {
        units[i] = ushort(quint8(utf16.at(i * 2)) | (quint8(utf16.at(i * 2 + 1)) << 8));
    }
    int length = units.size();
    while (length > 0 && units.at(length - 1) == 0)
        --length;
    if (length <= 0)
        return false;
    if (originalPath) {
        *originalPath
            = QString::fromUtf16(reinterpret_cast<const char16_t *>(units.constData()), length);
    }
    return true;
}

bool restoreWindowsEntry(const QString &base, const QString &name, QString *error)
{
    if (!isPlainLeaf(name)) {
        if (error)
            *error = QObject::tr("Could not restore %1").arg(name);
        return false;
    }
    QString infoName = name;
    if (!infoName.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive)) {
        if (infoName.startsWith(QStringLiteral("$R"), Qt::CaseInsensitive))
            infoName = QStringLiteral("$I") + infoName.mid(2);
        else {
            if (error)
                *error = QObject::tr("Could not restore %1").arg(name);
            return false;
        }
    }

    QString infoPath;
    if (!base.isEmpty()) {
        infoPath = QDir(base).filePath(infoName);
    } else {
        const QStringList folders = recycleBinFolders();
        for (const QString &folder : folders) {
            const QString candidate = QDir(folder).filePath(infoName);
            if (entryExists(candidate)) {
                infoPath = candidate;
                break;
            }
        }
    }
    if (infoPath.isEmpty() || !entryExists(infoPath)) {
        if (error)
            *error = QObject::tr("%1 is not in the trash").arg(name);
        return false;
    }

    QString original;
    if (!readRecycleInfo(infoPath, &original) || original.isEmpty()) {
        if (error)
            *error = QObject::tr("The trash record for %1 is missing or unreadable").arg(name);
        return false;
    }
    const QString folder = QFileInfo(infoPath).absolutePath();
    const QString storedPath = QDir(folder).filePath(QStringLiteral("$R") + infoName.mid(2));
    if (!entryExists(storedPath)) {
        if (error)
            *error = QObject::tr("%1 is not in the trash").arg(infoName);
        return false;
    }
    if (!restoreToOriginalPath(storedPath, original, error))
        return false;
    QFile::remove(infoPath);
    return true;
}

#elif defined(Q_OS_MACOS)

QStringList macMountedVolumeRoots()
{
    QStringList roots;
    const auto add = [&roots](const QString &root) {
        const QString clean = QDir::cleanPath(root);
        if (clean.isEmpty() || (clean != QLatin1String("/") && !QFileInfo(clean).isDir()))
            return;
        if (!roots.contains(clean))
            roots.append(clean);
    };
    add(QDir::rootPath());
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo &volume : volumes) {
        if (volume.isValid() && volume.isReady())
            add(volume.rootPath());
    }
    // QStorageInfo can miss a mounted volume in some environments, and every
    // mounted volume appears under /Volumes.
    QDir volumeDir(QStringLiteral("/Volumes"));
    if (volumeDir.exists()) {
        const QFileInfoList entries
            = volumeDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden
                                          | QDir::System,
                                      QDir::Name);
        for (const QFileInfo &entry : entries)
            add(entry.absoluteFilePath());
    }
    return roots;
}

bool moveToNativeTrash(const QString &path, QString *storedPath, QString *error)
{
    QString stored;
    QString moveError;
    if (!NativeTrashMac::moveToTrash(path, &stored, &moveError)) {
        if (error)
            *error = moveError;
        return false;
    }
    QString recordError;
    if (!writeNativeTrashRecord(path, stored, &recordError)) {
        // Without a record our Restore cannot find the original folder. Put the
        // item back when the system lets us, and report the failure; if it
        // stays in the Trash, Finder's own Put Back still knows where it was.
        if (NoReplace::rename(stored, path)) {
            if (error) {
                *error = recordError.isEmpty()
                    ? QObject::tr("Could not record where %1 came from, so it was put back")
                          .arg(QFileInfo(path).fileName())
                    : recordError;
            }
            return false;
        }
    }
    if (storedPath)
        *storedPath = stored;
    return true;
}

bool restoreMacEntry(const QString &base, const QString &name, QString *error)
{
    if (!isPlainLeaf(name)) {
        if (error)
            *error = QObject::tr("Could not restore %1").arg(name);
        return false;
    }
    QString storedPath = base.isEmpty() ? QString() : QDir(base).filePath(name);
    if (base.isEmpty()) {
        QDir records(nativeTrashRecordDir());
        const QStringList files
            = records.entryList({QStringLiteral("*.trashrecord")}, QDir::Files);
        for (const QString &fileName : files) {
            QByteArray storedBytes;
            if (!readNativeTrashRecord(records.filePath(fileName), &storedBytes, nullptr))
                continue;
            const QString stored = QString::fromUtf8(storedBytes);
            if (QFileInfo(stored).fileName() == name && entryExists(stored)) {
                storedPath = stored;
                break;
            }
        }
    }
    if (storedPath.isEmpty()) {
        if (error)
            *error = QObject::tr("%1 is not in the trash").arg(name);
        return false;
    }
    const QString recordPath = nativeTrashRecordPath(storedPath);
    QByteArray recordedStored;
    QByteArray originalBytes;
    if (!readNativeTrashRecord(recordPath, &recordedStored, &originalBytes)
        || recordedStored != storedPath.toUtf8()) {
        if (error) {
            *error = QObject::tr("%1 is in the Trash, but Listista has no record of where it came from.")
                         .arg(QFileInfo(storedPath).fileName());
        }
        return false;
    }
    if (!entryExists(storedPath)) {
        if (error)
            *error = QObject::tr("%1 is not in the trash").arg(name);
        return false;
    }
    const QString original = QString::fromUtf8(originalBytes);
    if (!restoreToOriginalPath(storedPath, original, error))
        return false;
    removeNativeTrashRecordForStoredPath(storedPath);
    return true;
}

#else

QString existingAncestor(const QString &path)
{
    QString probe = QDir::cleanPath(path);
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).absolutePath();
        if (parent.isEmpty() || parent == probe)
            break;
        probe = parent;
    }
    return probe;
}

dev_t homeTrashDevice()
{
    struct stat st;
    const QString probe = existingAncestor(trashBaseDir());
    if (probe.isEmpty() || ::stat(QFile::encodeName(probe).constData(), &st) != 0)
        return 0;
    return st.st_dev;
}

bool isOnHomeFilesystem(const QString &path)
{
    struct stat st;
    const QFileInfo info(path);
    QString probe = info.absolutePath();
    if (probe.isEmpty() || ::stat(QFile::encodeName(probe).constData(), &st) != 0) {
        if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
            return false;
    }
    const dev_t home = homeTrashDevice();
    return home != 0 && st.st_dev == home;
}

// The mount point of the filesystem that holds `path`, found by walking up
// while the device stays the same.
QString volumeTopDirFor(const QString &path)
{
    QString dir = QFileInfo(path).absolutePath();
    if (dir.isEmpty())
        return QString();
    dir = existingAncestor(dir);
    struct stat st;
    if (dir.isEmpty() || ::stat(QFile::encodeName(dir).constData(), &st) != 0)
        return QString();
    const dev_t device = st.st_dev;
    for (;;) {
        const QString parent = QFileInfo(dir).absolutePath();
        if (parent.isEmpty() || parent == dir)
            break;
        struct stat parentInfo;
        if (::stat(QFile::encodeName(parent).constData(), &parentInfo) != 0
            || parentInfo.st_dev != device) {
            break;
        }
        dir = parent;
    }
    return dir;
}

uid_t currentUid()
{
    return ::geteuid();
}

bool isOwnedDir(const QString &path, struct stat *out = nullptr)
{
    struct stat st;
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
        return false;
    if (!S_ISDIR(st.st_mode) || st.st_uid != currentUid())
        return false;
    if (out)
        *out = st;
    return true;
}

bool ensureOwnedDir(const QString &path, QString *error)
{
    struct stat st;
    if (::lstat(QFile::encodeName(path).constData(), &st) == 0) {
        if (!S_ISDIR(st.st_mode) || st.st_uid != currentUid()) {
            if (error)
                *error = QObject::tr("The trash folder %1 cannot be used").arg(path);
            return false;
        }
        return true;
    }
    if (errno != ENOENT) {
        if (error)
            *error = QObject::tr("The trash folder %1 cannot be used").arg(path);
        return false;
    }
    if (::mkdir(QFile::encodeName(path).constData(), 0700) != 0) {
        if (errno == EEXIST && isOwnedDir(path))
            return true;
        if (error)
            *error = QObject::tr("Could not create the trash folder %1").arg(path);
        return false;
    }
    return true;
}

bool ensureVolumeTrashSlot(const QString &base)
{
    return ensureOwnedDir(base, nullptr)
        && ensureOwnedDir(base + QStringLiteral("/files"), nullptr)
        && ensureOwnedDir(base + QStringLiteral("/info"), nullptr);
}

// Chooses $topdir/.Trash/$uid when the shared sticky .Trash exists and is
// usable, else $topdir/.Trash-$uid. Creates the folder with mode 0700.
QString findVolumeTrashBase(const QString &topDir)
{
    if (topDir.isEmpty())
        return QString();
    const QString shared = topDir + QStringLiteral("/.Trash");
    struct stat st;
    if (::lstat(QFile::encodeName(shared).constData(), &st) == 0
        && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)) {
        const QString mine = shared + QLatin1Char('/') + QString::number(currentUid());
        if (ensureVolumeTrashSlot(mine))
            return mine;
    }
    const QString base = topDir + QStringLiteral("/.Trash-") + QString::number(currentUid());
    if (ensureVolumeTrashSlot(base))
        return base;
    return QString();
}

QString volumeTrashBaseForPath(const QString &path, QString *topDir)
{
    const QString top = volumeTopDirFor(path);
    if (topDir)
        *topDir = top;
    return findVolumeTrashBase(top);
}

// The volume root a per-volume trash base belongs to, or empty for the home
// trash.
QString trashTopDirOfBase(const QString &base)
{
    if (base == trashBaseDir())
        return QString();
    const QFileInfo info(base);
    const QString name = info.fileName();
    if (name == QStringLiteral(".Trash-") + QString::number(currentUid()))
        return info.absolutePath();
    if (name == QString::number(currentUid())) {
        const QFileInfo parent(info.absolutePath());
        if (parent.fileName() == QStringLiteral(".Trash"))
            return parent.absolutePath();
    }
    return QString();
}

bool isVolumeTrashBase(const QString &base)
{
    return !trashTopDirOfBase(base).isEmpty();
}

QString resolveFreedesktopOriginal(const QString &base, const QByteArray &originalBytes)
{
    if (originalBytes.isEmpty())
        return QString();
    if (originalBytes.startsWith('/'))
        return QString::fromUtf8(originalBytes);
    const QString top = trashTopDirOfBase(base);
    if (top.isEmpty())
        return QString::fromUtf8(originalBytes);
    return QDir(top).filePath(QString::fromUtf8(originalBytes));
}

bool restoreFreedesktopEntry(const QString &base, const QString &name, QString *error)
{
    if (!isPlainLeaf(name)) {
        if (error)
            *error = QObject::tr("Could not restore %1").arg(name);
        return false;
    }
    const QString filesDir = base + QStringLiteral("/files");
    const QString infoDir = base + QStringLiteral("/info");
    const QString infoPath = QDir(infoDir).filePath(name + QStringLiteral(".trashinfo"));
    const QByteArray originalBytes = trashOriginalPathBytes(infoPath);
    const QString topDir = trashTopDirOfBase(base);
    if (!originalBytes.isEmpty() && RawName::isLossy(originalBytes)) {
        QString rawError;
        if (!RawName::restoreFromTrash(QFile::encodeName(base), QFile::encodeName(name),
                                       &rawError, nullptr, QFile::encodeName(topDir))) {
            if (error) {
                *error = rawError.isEmpty() ? QObject::tr("Could not restore %1").arg(name)
                                            : rawError;
            }
            return false;
        }
        return true;
    }
    const QString originalPath = resolveFreedesktopOriginal(base, originalBytes);
    if (originalPath.isEmpty()) {
        if (error)
            *error = QObject::tr("Missing original path for %1").arg(name);
        return false;
    }
    const QString src = QDir(filesDir).filePath(name);
    if (!entryExists(src)) {
        if (error)
            *error = QObject::tr("%1 is not in the trash").arg(name);
        return false;
    }
    if (!restoreToOriginalPath(src, originalPath, error))
        return false;
    QFile::remove(infoPath);
    return true;
}

void addTrashBaseIfExists(const QString &base, QStringList *bases)
{
    if (base.isEmpty() || bases->contains(base))
        return;
    const QFileInfo files(base + QStringLiteral("/files"));
    if (files.isDir() && !files.isSymLink())
        bases->append(base);
}

void addVolumeBasesUnderTopDir(const QString &topDir, QStringList *bases)
{
    if (topDir.isEmpty())
        return;
    addTrashBaseIfExists(topDir + QStringLiteral("/.Trash/") + QString::number(currentUid()),
                         bases);
    addTrashBaseIfExists(topDir + QStringLiteral("/.Trash-") + QString::number(currentUid()),
                         bases);
}

QStringList trashVolumeRoots()
{
    QStringList roots;
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo &volume : volumes) {
        if (!volume.isValid() || !volume.isReady())
            continue;
        const QString root = QDir::cleanPath(volume.rootPath());
        if (!root.isEmpty())
            roots.append(root);
    }
#if defined(Q_OS_LINUX)
    // In containers QStorageInfo can miss a mount that is listed in
    // /proc/mounts (for example /dev/shm), and a missing root would leave
    // that volume's trash out of Empty trash. Read the mount table directly.
    QFile mounts(QStringLiteral("/proc/mounts"));
    if (mounts.open(QIODevice::ReadOnly)) {
        // readAll instead of readLine: /proc files report size 0, and atEnd()
        // on some Qt builds treats such a file as already finished.
        const QList<QByteArray> lines = mounts.readAll().split('\n');
        for (const QByteArray &rawLine : lines) {
            const QByteArray line = rawLine.trimmed();
            const QList<QByteArray> fields = line.split(' ');
            if (fields.size() < 2)
                continue;
            QByteArray raw = fields.at(1);
            QByteArray decoded;
            for (int i = 0; i < raw.size(); ++i) {
                if (raw.at(i) == '\\' && i + 3 < raw.size()
                    && raw.at(i + 1) >= '0' && raw.at(i + 1) <= '7'
                    && raw.at(i + 2) >= '0' && raw.at(i + 2) <= '7'
                    && raw.at(i + 3) >= '0' && raw.at(i + 3) <= '7') {
                    decoded.append(static_cast<char>((raw.at(i + 1) - '0') * 64
                                                     + (raw.at(i + 2) - '0') * 8
                                                     + (raw.at(i + 3) - '0')));
                    i += 3;
                } else {
                    decoded.append(raw.at(i));
                }
            }
            if (!decoded.isEmpty()) {
                const QString root = QDir::cleanPath(QFile::decodeName(decoded));
                if (!root.isEmpty())
                    roots.append(root);
            }
        }
    }
#endif
    roots.removeDuplicates();
    return roots;
}

QStringList existingTrashBases(const QStringList &paths)
{
    QStringList bases;
    addTrashBaseIfExists(trashBaseDir(), &bases);
    for (const QString &root : trashVolumeRoots())
        addVolumeBasesUnderTopDir(root, &bases);
    for (const QString &path : paths) {
        const QString parent = QFileInfo(path).absolutePath();
        if (!parent.isEmpty())
            addVolumeBasesUnderTopDir(volumeTopDirFor(parent), &bases);
    }
    return bases;
}

#endif

} // namespace

TrashFormat currentTrashFormat()
{
#if defined(Q_OS_WIN)
    return TrashFormat::RecycleBin;
#elif defined(Q_OS_MACOS)
    return TrashFormat::Mac;
#else
    return TrashFormat::Freedesktop;
#endif
}

QStringList macTrashBasesForVolumes(const QStringList &volumeRoots, const QString &homeTrash,
                                    const QString &uid)
{
    QStringList bases;
    const auto addIfDir = [&bases](const QString &path) {
        if (path.isEmpty())
            return;
        const QString clean = QDir::cleanPath(path);
        if (QFileInfo(clean).isDir() && !bases.contains(clean))
            bases.append(clean);
    };
    addIfDir(homeTrash);
    const QString user = uid.trimmed();
    if (user.isEmpty() || user.contains(QLatin1Char('/')) || user.contains(QLatin1Char('\\')))
        return bases;
    for (const QString &root : volumeRoots) {
        if (root.isEmpty())
            continue;
        QString top = QDir::cleanPath(QDir::fromNativeSeparators(root));
        if (!top.endsWith(QLatin1Char('/')))
            top += QLatin1Char('/');
        addIfDir(top + QStringLiteral(".Trashes/") + user);
    }
    return bases;
}

QStringList recycleBinBasesForVolumes(const QStringList &volumeRoots, const QString &sid)
{
    QStringList bases;
    const QString user = sid.trimmed();
    if (user.isEmpty() || user.contains(QLatin1Char('/')) || user.contains(QLatin1Char('\\')))
        return bases;
    for (const QString &root : volumeRoots) {
        if (root.isEmpty())
            continue;
        QString top = QDir::cleanPath(QDir::fromNativeSeparators(root));
        if (!top.endsWith(QLatin1Char('/')))
            top += QLatin1Char('/');
        const QString folder = QDir::cleanPath(top + QStringLiteral("$Recycle.Bin/") + user);
        if (QFileInfo(folder).isDir() && !bases.contains(folder, Qt::CaseInsensitive))
            bases.append(folder);
    }
    return bases;
}

QStringList trashEntryNamesFor(TrashFormat format, const QString &base)
{
    if (base.isEmpty())
        return QStringList();
    const QString dir = format == TrashFormat::Freedesktop
        ? base + QStringLiteral("/files")
        : base;
    const QStringList names = QDir(dir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                      | QDir::Hidden | QDir::System,
                                                  QDir::Name);
    if (format != TrashFormat::RecycleBin)
        return names;
    QStringList payloads;
    for (const QString &name : names) {
        if (name.startsWith(QStringLiteral("$R"), Qt::CaseInsensitive))
            payloads.append(name);
    }
    return payloads;
}

QStringList trashEntryNames(const QString &base)
{
    return trashEntryNamesFor(currentTrashFormat(), base);
}

QString trashEntryPathFor(TrashFormat format, const QString &base, const QString &entryName)
{
    if (base.isEmpty() || !isPlainLeaf(entryName))
        return QString();
    if (format == TrashFormat::RecycleBin && entryName.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive))
        return QDir(base).filePath(QStringLiteral("$R") + entryName.mid(2));
    if (format == TrashFormat::Freedesktop)
        return QDir(base).filePath(QStringLiteral("files/") + entryName);
    return QDir(base).filePath(entryName);
}

QString trashEntryPath(const QString &base, const QString &entryName)
{
    return trashEntryPathFor(currentTrashFormat(), base, entryName);
}

QString trashRecordPathFor(TrashFormat format, const QString &base, const QString &entryName)
{
    if (base.isEmpty() || !isPlainLeaf(entryName))
        return QString();
    if (format == TrashFormat::Freedesktop)
        return QDir(base).filePath(QStringLiteral("info/") + entryName + QStringLiteral(".trashinfo"));
    if (format == TrashFormat::Mac)
        return nativeTrashRecordPath(trashEntryPathFor(format, base, entryName));
    QString recordName = entryName;
    if (recordName.startsWith(QStringLiteral("$R"), Qt::CaseInsensitive))
        recordName = QStringLiteral("$I") + recordName.mid(2);
    else if (!recordName.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive))
        return QString();
    return QDir(base).filePath(recordName);
}

bool removeTrashEntryRecordFor(TrashFormat format, const QString &base,
                               const QString &entryName, QString *error)
{
    if (format == TrashFormat::Mac) {
        const QString storedPath = trashEntryPathFor(format, base, entryName);
        if (storedPath.isEmpty()
            || removeNativeTrashRecordForStoredPath(storedPath))
            return true;
        if (error)
            *error = QObject::tr("Could not remove %1 from the trash index").arg(entryName);
        return false;
    }
    const QString recordPath = trashRecordPathFor(format, base, entryName);
    if (recordPath.isEmpty() || !entryExists(recordPath))
        return true;
    if (!QFile::remove(recordPath)) {
        if (error)
            *error = QObject::tr("Could not remove %1 from the trash index").arg(entryName);
        return false;
    }
    return true;
}

bool emptyTrashBasesFor(TrashFormat format, const QStringList &bases, QString *error)
{
    const Progress noProgress;
    for (const QString &base : bases) {
        if (base.isEmpty())
            continue;
        if (format == TrashFormat::Freedesktop) {
            const QString filesDir = base + QStringLiteral("/files");
            const QString infoDir = base + QStringLiteral("/info");
            QDir files(filesDir);
            // System includes entries whose target does not stat, so a dangling
            // symlink is emptied too instead of hiding in the trash forever.
            for (const QString &name : files.entryList(QDir::AllEntries | QDir::System
                                                      | QDir::Hidden | QDir::NoDotAndDotDot)) {
                if (!removeTreeLocal(filesDir + QLatin1Char('/') + name, error, noProgress))
                    return false;
            }
            QDir info(infoDir);
            for (const QString &name : info.entryList(QDir::Files)) {
                if (!QFile::remove(infoDir + QLatin1Char('/') + name)) {
                    if (error)
                        *error = QObject::tr("Could not remove %1 from the trash").arg(name);
                    return false;
                }
            }
            continue;
        }
        const QStringList names = trashEntryNamesFor(format, base);
        if (format == TrashFormat::RecycleBin) {
            // Remove the payload and its $I record together. Any record whose
            // payload is already gone is cleared in the second pass.
            for (const QString &name : names) {
                const QString stored = trashEntryPathFor(format, base, name);
                if (entryExists(stored) && !removeTreeLocal(stored, error, noProgress))
                    return false;
                if (!removeTrashEntryRecordFor(format, base, name, error))
                    return false;
            }
            QDir bin(base);
            const QStringList records = bin.entryList(QStringList(), QDir::AllEntries
                                                                       | QDir::NoDotAndDotDot
                                                                       | QDir::Hidden | QDir::System,
                                                       QDir::Name);
            for (const QString &name : records) {
                if (name.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive)
                    && !removeTrashEntryRecordFor(format, base, name, error)) {
                    return false;
                }
            }
            continue;
        }
        for (const QString &name : names) {
            const QString stored = trashEntryPathFor(format, base, name);
            if (entryExists(stored) && !removeTreeLocal(stored, error, noProgress))
                return false;
            if (!removeTrashEntryRecordFor(format, base, name, error))
                return false;
        }
    }
    return true;
}

QStringList trashBases()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    return existingTrashBases(QStringList());
#elif defined(Q_OS_WIN)
    return recycleBinFolders();
#elif defined(Q_OS_MACOS)
    return macTrashBasesForVolumes(macMountedVolumeRoots(),
                                   QDir::homePath() + QStringLiteral("/.Trash"),
                                   QString::number(::getuid()));
#else
    return QStringList();
#endif
}

QString trashBaseForPath(const QString &path, QString *topDir)
{
    if (topDir)
        topDir->clear();
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (isOnHomeFilesystem(path))
        return trashBaseDir();
    QString top;
    const QString volume = volumeTrashBaseForPath(path, &top);
    if (!volume.isEmpty()) {
        if (topDir)
            *topDir = top;
        return volume;
    }
    // No usable trash folder on the item's own volume: use the home trash,
    // which copies across filesystems and verifies the copy before removing
    // the original.
    return trashBaseDir();
#elif defined(Q_OS_WIN)
    const QString folder = recycleBinFolderForPath(path, currentUserSid());
    return folder.isEmpty() ? trashFolderPath() : folder;
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + QStringLiteral("/.Trash");
#else
    Q_UNUSED(path)
    return trashBaseDir();
#endif
}

bool trashBaseForFolder(const QString &folder, QString *base)
{
    if (folder.isEmpty())
        return false;
    const QString clean = QDir::cleanPath(folder);
#if defined(Q_OS_WIN)
    const QFileInfo info(clean);
    const QFileInfo parent(info.absolutePath());
    if (parent.fileName().compare(QStringLiteral("$Recycle.Bin"), Qt::CaseInsensitive) == 0) {
        if (base)
            *base = clean;
        return true;
    }
    return false;
#elif defined(Q_OS_MACOS)
    if (clean == QDir::cleanPath(QDir::homePath() + QStringLiteral("/.Trash"))) {
        if (base)
            *base = clean;
        return true;
    }
    const QFileInfo info(clean);
    if (QFileInfo(info.absolutePath()).fileName() == QStringLiteral(".Trashes")) {
        if (base)
            *base = clean;
        return true;
    }
    return false;
#else
    const QFileInfo info(clean);
    if (info.fileName() != QStringLiteral("files"))
        return false;
    const QString candidate = info.absolutePath();
    if (candidate == trashBaseDir() || isVolumeTrashBase(candidate)) {
        if (base)
            *base = candidate;
        return true;
    }
    return false;
#endif
}

namespace {

// Drops a copy this file made inside the trash. The copy carries the source's
// modes, so a folder the user may not write is a folder this cannot empty; it
// is a copy that will not be kept, so adding the owner's write bit is enough to
// let every child go.
void discardTrashCopy(const QString &path)
{
    const Progress noProgress;
    if (removeTreeLocal(path, nullptr, noProgress))
        return;
#if defined(Q_OS_UNIX)
    const QFileInfo info(path);
    if (!info.isSymLink() && info.isDir()) {
        QDirIterator folders(path,
                             QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                             QDirIterator::Subdirectories);
        while (folders.hasNext()) {
            const QFileInfo folder(folders.next());
            if (!folder.isSymLink())
                ::chmod(QFile::encodeName(folder.filePath()).constData(), 0700);
        }
        ::chmod(QFile::encodeName(path).constData(), 0700);
    }
#endif
    removeTreeLocal(path, nullptr, noProgress);
}

} // namespace

TrashResult moveToTrashDetailed(const QStringList &paths, const Progress &progress)
{
    TrashResult result;

    // One item per path: the window shows which one it is on, and the job
    // counts the paths it has finished.
    const auto itemFinished = [&progress]() {
        if (progress.itemDone)
            progress.itemDone();
    };
    for (const QString &path : paths) {
        waitIfPaused(progress);
        if (cancelled(progress))
            break;
        const QFileInfo info(path);
        if (progress.current)
            progress.current(info.fileName());
        if (!entryExists(path)) {
            result.failed.append(path);
            result.errors.append(QObject::tr("%1 does not exist").arg(QFileInfo(path).fileName()));
            itemFinished();
            continue;
        }

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        QString storedPath;
        QString nativeError;
#if defined(Q_OS_WIN)
        const bool moved = recycleOnWindows(path, &storedPath, &nativeError);
#else
        const bool moved = moveToNativeTrash(path, &storedPath, &nativeError);
#endif
        if (!moved) {
            result.failed.append(path);
            result.errors.append(nativeError.isEmpty()
                                     ? QObject::tr("Could not move %1 to the trash").arg(info.fileName())
                                     : nativeError);
            itemFinished();
            continue;
        }
        const QFileInfo storedInfo(storedPath);
#if defined(Q_OS_WIN)
        QString storedName = storedInfo.fileName();
        if (storedName.startsWith(QStringLiteral("$R")))
            storedName = QStringLiteral("$I") + storedName.mid(2);
        if (!QFileInfo::exists(QDir(storedInfo.absolutePath()).filePath(storedName))) {
            result.errors.append(QObject::tr("The Recycle Bin did not write a restore record for %1")
                                     .arg(info.fileName()));
        }
        result.bases.append(storedInfo.absolutePath());
        result.names.append(storedName);
#else
        result.bases.append(storedInfo.absolutePath());
        result.names.append(storedInfo.fileName());
#endif
        result.trashed.append(path);
        itemFinished();
        continue;
#else
        QString topDir;
        QString trashBase;
        if (isOnHomeFilesystem(path)) {
            trashBase = trashBaseDir();
        } else {
            const QString volume = volumeTrashBaseForPath(path, &topDir);
            if (!volume.isEmpty())
                trashBase = volume;
            else
                trashBase = trashBaseDir(); // copy across filesystems as before
        }
        const auto ensureSlot = [](const QString &candidate) {
            const QString files = candidate + QStringLiteral("/files");
            const QString infos = candidate + QStringLiteral("/info");
            if (candidate == trashBaseDir())
                return QDir().mkpath(files) && QDir().mkpath(infos);
            return ensureOwnedDir(files, nullptr) && ensureOwnedDir(infos, nullptr);
        };
        if (!ensureSlot(trashBase)) {
            if (trashBase == trashBaseDir()) {
                result.failed.append(path);
                result.errors.append(
                    QObject::tr("Could not create the trash folder in %1").arg(trashBase));
                itemFinished();
                continue;
            }
            // The volume trash folder became unusable: fall back to the home
            // trash, which copies across filesystems and verifies the copy.
            trashBase = trashBaseDir();
            topDir.clear();
            if (!ensureSlot(trashBase)) {
                result.failed.append(path);
                result.errors.append(
                    QObject::tr("Could not create the trash folder in %1").arg(trashBase));
                itemFinished();
                continue;
            }
        }
        const QString filesDir = trashBase + QStringLiteral("/files");
        const QString infoDir = trashBase + QStringLiteral("/info");

        const QString trashName = uniqueTrashName(filesDir, infoDir, info.fileName());
        if (trashName.isEmpty()) {
            result.failed.append(path);
            result.errors.append(QObject::tr("Could not find a free name in the trash for %1")
                                     .arg(info.fileName()));
            itemFinished();
            continue;
        }
        const QString targetPath = QDir(filesDir).filePath(trashName);
        const QString infoPath = QDir(infoDir).filePath(trashName + QStringLiteral(".trashinfo"));

        QFile infoFile(infoPath);
        // NewOnly: a record that appeared under this name in the meantime must
        // not be overwritten with the path of a different file.
        if (!infoFile.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            result.failed.append(path);
            result.errors.append(QObject::tr("Could not write %1").arg(infoPath));
            itemFinished();
            continue;
        }

        // A per-volume trash records the path relative to its volume root, as
        // the freedesktop specification asks; the home trash records it
        // absolute.
        QString recordedPath = info.absoluteFilePath();
        if (!topDir.isEmpty()) {
            QString prefix = topDir;
            if (!prefix.endsWith(QLatin1Char('/')))
                prefix += QLatin1Char('/');
            if (recordedPath.startsWith(prefix))
                recordedPath = recordedPath.mid(prefix.size());
        }
        const QByteArray encodedPath = QUrl::toPercentEncoding(recordedPath, "/");
        const QByteArray record = "[Trash Info]\nPath=" + encodedPath + "\nDeletionDate="
            + QDateTime::currentDateTime()
                  .toString(QStringLiteral("yyyy-MM-ddThh:mm:ss"))
                  .toUtf8()
            + "\n";
        const bool wroteRecord = infoFile.write(record) == record.size();
        infoFile.close();
        if (!wroteRecord) {
            QFile::remove(infoPath);
            result.failed.append(path);
            result.errors.append(QObject::tr("Could not write %1").arg(infoPath));
            itemFinished();
            continue;
        }

        if (NoReplace::rename(info.absoluteFilePath(), targetPath)) {
            result.trashed.append(path);
            result.names.append(trashName);
            result.bases.append(trashBase);
            itemFinished();
            continue;
        }

        // A folder the user may not write cannot be renamed into the trash: the
        // kernel refuses because the folder's own ".." entry has to change, and
        // a copy across would be followed by the same refusal when the original
        // has to go. Say it once, and name the folder the user picked instead of
        // one of its children.
        if (!info.isSymLink() && info.isDir() && !info.isWritable()) {
            QFile::remove(infoPath);
            result.failed.append(path);
            result.errors.append(QObject::tr("Could not move %1 to the trash: it is a folder "
                                             "that cannot be written")
                                     .arg(info.fileName()));
            itemFinished();
            continue;
        }

        // Different filesystem: copy across, then remove the original. The
        // original is removed only after the copy has been independently
        // verified; a failed or cancelled copy must never take the source.
        QString copyError;
        const FileOps::CopyStatus copied = copyRecursivelyImpl(info.absoluteFilePath(), targetPath,
                                                               &copyError, progress, true);
        if (copied != FileOps::CopyOk) {
            QFile::remove(infoPath);
            discardTrashCopy(targetPath);
            if (cancelled(progress))
                break; // the user stopped the job; nothing of this item is left behind
            result.failed.append(path);
            result.errors.append(copyError.isEmpty()
                                     ? QObject::tr("Could not move %1 to the trash").arg(info.fileName())
                                     : copyError);
            itemFinished();
            continue;
        }

        const TreeSnapshot::Tree source = TreeSnapshot::capture(info.absoluteFilePath());
        const TreeSnapshot::Tree trash = TreeSnapshot::capture(targetPath);
        const QStringList differences = TreeSnapshot::missing(source, trash);
        if (!differences.isEmpty()) {
            QFile::remove(infoPath);
            discardTrashCopy(targetPath);
            result.failed.append(path);
            result.errors.append(QObject::tr("Verification failed for %1: %2")
                                     .arg(info.fileName(),
                                          differences.mid(0, 4).join(QStringLiteral("; "))));
            itemFinished();
            continue;
        }

        if (!removeTreeLocal(info.absoluteFilePath(), &copyError, progress)) {
            result.failed.append(path);
            // Removing a tree can stop half way. If it removed nothing, the copy
            // is redundant and goes with its record: an entry with no record
            // can never be restored, and this one would only look like a second
            // copy the user deleted. If part of the source is gone, the copy
            // holds the only remaining copy of what went, so it stays, with its
            // record, where the user can bring it back.
            const QStringList gone
                = TreeSnapshot::compare(source, TreeSnapshot::capture(info.absoluteFilePath()));
            if (gone.isEmpty()) {
                QFile::remove(infoPath);
                discardTrashCopy(targetPath);
                result.errors.append(copyError.isEmpty()
                                         ? QObject::tr("Could not remove %1 after copying it to the "
                                                       "trash")
                                               .arg(info.fileName())
                                         : copyError);
            } else {
                result.errors.append(
                    QObject::tr("Only part of %1 could be removed; the copy in the trash "
                                "holds all of it")
                        .arg(info.fileName()));
            }
            itemFinished();
            continue;
        }

        result.trashed.append(path);
        result.names.append(trashName);
        result.bases.append(trashBase);
        itemFinished();
#endif
    }

    result.error = result.errors.join(QLatin1Char('\n'));
    return result;
}

// Own implementation of the freedesktop trash specification instead of
// QFile::moveToTrash, because the Qt variant refuses to create a missing trash
// directory and leaves the user with no way to delete anything.
bool moveToTrash(const QStringList &paths, QStringList *trashNames, QString *error)
{
    const TrashResult result = moveToTrashDetailed(paths);
    if (trashNames)
        *trashNames = result.names;
    if (error)
        *error = result.error;
    return result.failed.isEmpty();
}

bool removePermanently(const QStringList &paths, QString *error, const Progress &progress)
{
    qint64 totalBytes = 0;
    for (const QString &path : paths)
        totalBytes += treeBytes(path);
    if (progress.total)
        progress.total(totalBytes);

    for (const QString &path : paths) {
        if (cancelled(progress))
            return false;
        if (!removeTreeLocal(path, error, progress))
            return false;
    }
    return true;
}

bool restoreTrash(const QVector<TrashRef> &entries, QString *error)
{
#if defined(Q_OS_WIN)
    // A selection can contain both $R<id> and $I<id> for one item. Restore the
    // pair once; the second name is the record the first restore just removed.
    QSet<QString> restoredIds;
#endif
    for (const TrashRef &entry : entries) {
#if defined(Q_OS_WIN)
        QString id = entry.name;
        if (id.startsWith(QStringLiteral("$R"), Qt::CaseInsensitive))
            id = QStringLiteral("$I") + id.mid(2);
        const QString key
            = QDir::cleanPath(entry.base).toLower() + QLatin1Char('|') + id.toLower();
        if (restoredIds.contains(key))
            continue;
        if (!restoreWindowsEntry(entry.base, entry.name, error))
            return false;
        restoredIds.insert(key);
#elif defined(Q_OS_MACOS)
        if (!restoreMacEntry(entry.base, entry.name, error))
            return false;
#else
        const QString base = entry.base.isEmpty() ? trashBaseDir() : entry.base;
        if (!restoreFreedesktopEntry(base, entry.name, error))
            return false;
#endif
    }
    return true;
}

bool restoreFromTrash(const QStringList &trashNames, QString *error)
{
    QVector<TrashRef> refs;
    refs.reserve(trashNames.size());
    for (const QString &name : trashNames) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        refs.append({QString(), name});
#else
        refs.append({trashBaseDir(), name});
#endif
    }
    return restoreTrash(refs, error);
}

bool restoreLocalPaths(const QStringList &paths, QStringList *restored, QString *error)
{
    QVector<TrashRef> refs;
    QStringList failures;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QHash<QString, TrashRef> byOriginalPath;
#if defined(Q_OS_WIN)
    QStringList folders = recycleBinFolders();
    const QString sid = currentUserSid();
    for (const QString &path : paths) {
        const QString folder = recycleBinFolderForPath(path, sid);
        if (!folder.isEmpty() && QFileInfo(folder).isDir() && !folders.contains(folder))
            folders.append(folder);
    }
    for (const QString &folder : folders) {
        QDir bin(folder);
        const QStringList names = bin.entryList({QStringLiteral("$I*")},
                                               QDir::Files | QDir::Hidden | QDir::System);
        for (const QString &name : names) {
            QString original;
            if (!readRecycleInfo(bin.filePath(name), &original) || original.isEmpty())
                continue;
            byOriginalPath.insert(TransferPlan::normalised(original), {folder, name});
        }
    }
#else
    QDir records(nativeTrashRecordDir());
    const QStringList files
        = records.entryList({QStringLiteral("*.trashrecord")}, QDir::Files);
    for (const QString &fileName : files) {
        QByteArray storedBytes;
        QByteArray originalBytes;
        if (!readNativeTrashRecord(records.filePath(fileName), &storedBytes, &originalBytes))
            continue;
        const QString stored = QString::fromUtf8(storedBytes);
        const QString original = QString::fromUtf8(originalBytes);
        if (stored.isEmpty() || original.isEmpty())
            continue;
        const QFileInfo storedInfo(stored);
        byOriginalPath.insert(TransferPlan::normalised(original),
                              {storedInfo.absolutePath(), storedInfo.fileName()});
    }
#endif
    for (const QString &path : paths) {
        const QString normalised = TransferPlan::normalised(path);
        const auto found = byOriginalPath.constFind(normalised);
        if (found != byOriginalPath.constEnd()) {
            refs.append(found.value());
            continue;
        }
        // A selected entry inside a trash folder is restored by its name.
        QString base;
        const QString parent = QFileInfo(path).absolutePath();
        if (trashBaseForFolder(parent, &base)
            && entryExists(QDir(base).filePath(QFileInfo(path).fileName()))) {
            refs.append({base, QFileInfo(path).fileName()});
            continue;
        }
        failures.append(QObject::tr("%1 is not in the trash").arg(QFileInfo(path).fileName()));
    }
#else
    const QStringList bases = existingTrashBases(paths);
    QHash<QString, TrashRef> byOriginalPath;
    for (const QString &base : bases) {
        const QString infoDir = base + QStringLiteral("/info");
        QDir info(infoDir);
        const QStringList files
            = info.entryList({QStringLiteral("*.trashinfo")}, QDir::Files);
        for (const QString &fileName : files) {
            const QByteArray originalBytes = trashOriginalPathBytes(info.filePath(fileName));
            if (originalBytes.isEmpty())
                continue;
            const QString original = resolveFreedesktopOriginal(base, originalBytes);
            if (original.isEmpty())
                continue;
            const QString name
                = fileName.left(fileName.size() - QStringLiteral(".trashinfo").size());
            byOriginalPath.insert(TransferPlan::normalised(original), {base, name});
        }
    }
    for (const QString &path : paths) {
        const QString normalised = TransferPlan::normalised(path);
        const auto found = byOriginalPath.constFind(normalised);
        if (found != byOriginalPath.constEnd()) {
            refs.append(found.value());
            continue;
        }
        // A selected entry inside a trash folder is restored by its name.
        QString base;
        const QString parent = QFileInfo(path).absolutePath();
        if (trashBaseForFolder(parent, &base)
            && entryExists(QDir(base).filePath(QStringLiteral("files/")
                                              + QFileInfo(path).fileName()))) {
            refs.append({base, QFileInfo(path).fileName()});
            continue;
        }
        failures.append(QObject::tr("%1 is not in the trash").arg(QFileInfo(path).fileName()));
    }
#endif
    QString restoreError;
    if (!refs.isEmpty() && !restoreTrash(refs, &restoreError))
        failures.append(restoreError);
    QStringList names;
    names.reserve(refs.size());
    for (const TrashRef &ref : refs)
        names.append(ref.name);
    if (restored)
        *restored = names;
    if (error)
        *error = failures.join(QLatin1Char('\n'));
    return failures.isEmpty();
}

bool emptyTrash(QString *error)
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // A file on another volume goes to that volume's trash, not to the home
    // trash. Emptying the trash has to visit every trash base or those files
    // stay behind while the command reports success.
    QStringList bases = existingTrashBases(QStringList());
    if (!bases.contains(trashBaseDir()))
        bases.prepend(trashBaseDir());
    return emptyTrashBasesFor(TrashFormat::Freedesktop, bases, error);
#elif defined(Q_OS_WIN)
    // Every drive keeps its own $Recycle.Bin/<sid>; visiting only the system
    // drive would leave items on other drives behind.
    return emptyTrashBasesFor(TrashFormat::RecycleBin, recycleBinFolders(), error);
#elif defined(Q_OS_MACOS)
    // The home Trash plus every mounted volume's .Trashes/<uid>.
    return emptyTrashBasesFor(TrashFormat::Mac, trashBases(), error);
#else
    Q_UNUSED(error)
    return true;
#endif
}

QByteArray trashRecordedPath(const QString &infoPath)
{
    return trashOriginalPathBytes(infoPath);
}

QString resolveTrashRecordedPath(const QString &base, const QByteArray &recorded)
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    return resolveFreedesktopOriginal(base, recorded);
#else
    Q_UNUSED(base)
    return QString::fromUtf8(recorded);
#endif
}

bool removeTrashInfoInBase(const QString &base, const QStringList &fileNames, QString *error)
{
    const TrashFormat format = currentTrashFormat();
    for (const QString &name : fileNames) {
        if (!removeTrashEntryRecordFor(format, base, name, error))
            return false;
    }
    return true;
}

bool removeTrashInfo(const QStringList &fileNames, QString *error)
{
    return removeTrashInfoInBase(QFileInfo(trashFolderPath()).absolutePath(), fileNames, error);
}

FileOps::CopyStatus copyRecursively(const QString &source, const QString &target, QString *error,
                     const Progress &progress)
{
    CopyJob job;
    DirectorySyncGuard dirSyncGuard(&job.dirSync, progress.timing);
    return copyRecursivelyImpl(source, target, error, progress, false, &job);
}

QStringList copyAll(const QStringList &sources, const QString &targetDir, bool moveFiles,
                    QString *error, const Progress &progress)
{
    return copyAllResult(sources, targetDir, moveFiles, error, progress).failed;
}

QStringList copyUris(const QVector<CopyItem> &items, const QString &targetDir, bool moveFiles,
                     QString *error, const Progress &progress)
{
    return copyUrisResult(items, targetDir, moveFiles, error, progress).failed;
}

} // namespace FileOps
