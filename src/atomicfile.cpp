#include "atomicfile.h"
#include "noreplace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUuid>

#include <atomic>
#include <cstring>

#ifdef Q_OS_UNIX
#include <limits.h>
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include "winpath.h"
#endif

namespace {

// A name of its own for every staged sibling. One random draw per process
// identifies the run, and a counter tells the siblings of that run apart, so
// two calls never return the same name without a random draw and a string
// rewrite in every file of a bulk copy.
QString stagingSuffix()
{
    static const QString salt = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    static std::atomic<quint64> counter{0};
    return salt + QLatin1Char('-') + QString::number(counter.fetch_add(1, std::memory_order_relaxed) + 1);
}

// How many bytes a staged sibling's name may have next to `target`. The path
// limit, not the name limit, is what a deep destination runs out of: the folder
// path is already most of the allowance, so the private name has to shrink to
// what is left. A name never gets shorter than two bytes, so it stays a real
// name that is neither "." nor "..".
int stagingNameRoom(const QString &target)
{
    int room = 255; // the usual NAME_MAX
#if defined(Q_OS_UNIX)
#if defined(PATH_MAX)
    const long pathLimit = PATH_MAX;
#else
    const long pathLimit = ::pathconf("/", _PC_PATH_MAX);
#endif
    if (pathLimit > 0) {
        // The folder, the separator, and the terminating zero are already used.
        const long used = long(QFile::encodeName(QFileInfo(target).absolutePath()).size()) + 1;
        const long left = pathLimit - used - 1;
        if (left < room)
            room = int(left < 2 ? 2 : left);
    }
#else
    // Windows reaches a long path through the extended-length form, so only the
    // name limit applies.
    Q_UNUSED(target)
#endif
    return room;
}

// A failed publish must not leave the staged copy behind: the caller only knows
// the error, never the random name the copy was given.
bool fail(const QString &staged, const QString &message, QString *error)
{
    QFile::remove(staged);
    if (error)
        *error = message;
    return false;
}

} // namespace

namespace AtomicFile {

bool syncDirectory(const QString &path, QString *error)
{
#if defined(Q_OS_UNIX)
    QFile handle(path);
    if (!handle.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QObject::tr("Could not open %1 to sync it").arg(path);
        return false;
    }
    const int descriptor = handle.handle();
    const bool synced = descriptor >= 0 && ::fsync(descriptor) == 0;
    handle.close();
    if (!synced && error)
        *error = QObject::tr("Could not sync %1").arg(path);
    return synced;
#else
    // No directory flush on this platform; publish() already asked the system
    // to write the move through where it can.
    Q_UNUSED(path)
    Q_UNUSED(error)
    return true;
#endif
}

QString stagingPath(const QString &target, const QString &tag)
{
    const QString dir = QFileInfo(target).absolutePath();
    const QString random = stagingSuffix();
    QString name = QStringLiteral(".listista-%1-%2").arg(tag, random);
    const int room = stagingNameRoom(target);
    if (name.size() > room) {
        // No room for the readable private name. Keep a leading dot and as much
        // of the random part as fits; hex digits are never "." or "..", so the
        // short form is still a name. The caller opens it with NewOnly and asks
        // again when it is taken, so it stays private to one copy.
        name = QLatin1Char('.') + random.left(room - 1);
    }
    return QDir(dir).filePath(name);
}

bool publish(const QString &staged, const QString &target, QString *error, bool alreadyFlushed,
             bool syncFolder, bool replaceExisting)
{
#ifdef Q_OS_UNIX
    // On Unix the whole publish is one rename, and the two questions above are
    // asked only when it fails: a bulk copy of 5,000 files paid two extra stats
    // per file for answers it needed only if something went wrong.
    //
    // Flush the staged file to disk before it becomes visible under the real
    // name, so a crash right after the rename cannot leave an empty file. A
    // caller that flushed it while it was still open says so, and this pass is
    // skipped: reopening the file just to sync it doubled the file handles a
    // bulk copy needed.
    if (!alreadyFlushed) {
        QFile stagedFile(staged);
        if (stagedFile.open(QIODevice::ReadOnly)) {
            const int descriptor = stagedFile.handle();
            if (descriptor >= 0)
                ::fsync(descriptor);
            stagedFile.close();
        }
    }
    bool published = false;
    int renameError = 0;
    if (replaceExisting) {
        published = ::rename(QFile::encodeName(staged).constData(),
                             QFile::encodeName(target).constData()) == 0;
    } else {
        published = NoReplace::rename(QFile::encodeName(staged), QFile::encodeName(target),
                                      &renameError);
    }
    if (published) {
        // Make the directory entry itself durable where the platform allows it.
        // A bulk copy leaves this to the whole job and syncs each folder once.
        if (syncFolder)
            syncDirectory(QFileInfo(target).absolutePath());
        return true;
    }
    if (!QFileInfo::exists(staged) && !QFileInfo(staged).isSymLink())
        return fail(staged, QObject::tr("The staged copy of %1 is missing").arg(target), error);
    if (QFileInfo(target).isDir() && !QFileInfo(target).isSymLink())
        return fail(staged,
                    QObject::tr("%1 is a folder and cannot be replaced by a file").arg(target),
                    error);
    if (!replaceExisting && (renameError == EEXIST || renameError == ENOTEMPTY))
        return fail(staged, QObject::tr("%1 already exists").arg(target), error);
    return fail(staged, QObject::tr("Could not replace %1").arg(target), error);
#else
    if (!QFileInfo::exists(staged) && !QFileInfo(staged).isSymLink())
        return fail(staged, QObject::tr("The staged copy of %1 is missing").arg(target), error);

    if (QFileInfo(target).isDir() && !QFileInfo(target).isSymLink())
        return fail(staged,
                    QObject::tr("%1 is a folder and cannot be replaced by a file").arg(target),
                    error);
#endif
#ifdef Q_OS_WIN
    // The move itself is written through by the system call below.
    Q_UNUSED(syncFolder)
    if (!replaceExisting) {
        int renameError = 0;
        if (NoReplace::rename(staged, target, &renameError))
            return true;
        if (renameError == EEXIST || renameError == ENOTEMPTY)
            return fail(staged, QObject::tr("%1 already exists").arg(target), error);
        return fail(staged,
                    QObject::tr("Could not create %1: %2")
                        .arg(target, QString::fromLocal8Bit(::strerror(renameError))),
                    error);
    }
    // MoveFileExW reads only the extended-length form past MAX_PATH (it fails
    // with ERROR_PATH_NOT_FOUND), and Qt builds that form for its own calls, so
    // this one must build it too.
    const QString nativeStaged = WinPath::extended(staged);
    const QString nativeTarget = WinPath::extended(target);
    // Windows refuses the rename while any handle is open on either name, which
    // a scanner, the search indexer or a writer that closed a moment ago can do
    // for a few milliseconds. Retry briefly, then fall back to removing the old
    // name first: the staged copy is complete and flushed, so the only thing the
    // fallback gives up is atomicity, not data.
    DWORD lastError = 0;
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeStaged.utf16()),
                          reinterpret_cast<const wchar_t *>(nativeTarget.utf16()),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        lastError = ::GetLastError();
        if (lastError != ERROR_SHARING_VIOLATION && lastError != ERROR_ACCESS_DENIED)
            break;
        ::Sleep(DWORD(20 * (attempt + 1)));
    }
    // The target is still in place. Last resort: move it aside, put the staged
    // copy in its place, and put the old name back if that fails. Removing the
    // target first would lose it whenever the second move also fails.
    const bool hadTarget = QFileInfo(target).isFile() && !QFileInfo(target).isSymLink();
    const QString backup = stagingPath(target, QStringLiteral("backup"));
    const QString nativeBackup = WinPath::extended(backup);
    if (hadTarget
        && !::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeTarget.utf16()),
                          reinterpret_cast<const wchar_t *>(nativeBackup.utf16()), 0)) {
        lastError = ::GetLastError();
    } else if (::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeStaged.utf16()),
                             reinterpret_cast<const wchar_t *>(nativeTarget.utf16()),
                             MOVEFILE_WRITE_THROUGH)) {
        if (hadTarget)
            QFile::remove(backup);
        return true;
    } else {
        lastError = ::GetLastError();
        if (hadTarget)
            ::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeBackup.utf16()),
                          reinterpret_cast<const wchar_t *>(nativeTarget.utf16()),
                          MOVEFILE_WRITE_THROUGH);
    }
    return fail(staged,
                QObject::tr("Could not replace %1 (Windows error %2)").arg(target, QString::number(lastError)),
                error);
#else
    // No atomic replacement primitive: keep the old target until the new file
    // has been moved into place under a backup name.
    Q_UNUSED(syncFolder)
    if (!replaceExisting)
        return fail(staged, QObject::tr("Could not create %1").arg(target), error);
    const QString backup = stagingPath(target, QStringLiteral("backup"));
    const bool hadTarget = QFileInfo::exists(target) || QFileInfo(target).isSymLink();
    if (hadTarget && !QFile::rename(target, backup))
        return fail(staged, QObject::tr("Could not replace %1").arg(target), error);
    if (!QFile::rename(staged, target)) {
        if (hadTarget)
            QFile::rename(backup, target);
        return fail(staged, QObject::tr("Could not replace %1").arg(target), error);
    }
    if (hadTarget)
        QFile::remove(backup);
    return true;
#endif
}

bool write(const QString &target, const QByteArray &data, QString *error)
{
    // Writing through a symlink replaces the file it names, not the link: a
    // dot-file setup keeps its links, and the editor's Save must not turn a
    // link into an ordinary file.
    QString destination = target;
    if (QFileInfo(target).isSymLink()) {
        destination = QFileInfo(target).canonicalFilePath();
        if (destination.isEmpty()) {
            if (error)
                *error = QObject::tr("%1 points at a file that is not there").arg(target);
            return false;
        }
    }

    QString staged = stagingPath(destination, QStringLiteral("save"));
    QFile out;
    for (int attempt = 0; attempt < 8; ++attempt) {
        out.setFileName(staged);
        // NewOnly: the staged name is this write's own, so a name shortened by
        // a destination near the path limit can never truncate a file that is
        // not ours. A short name can be taken, and then another is asked for.
        if (out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            break;
        if (!QFileInfo::exists(staged))
            break;
        staged = stagingPath(destination, QStringLiteral("save"));
    }
    if (!out.isOpen()) {
        if (error)
            *error = QObject::tr("Could not write %1").arg(target);
        return false;
    }

    if (out.write(data) != data.size()) {
        out.close();
        QFile::remove(staged);
        if (error)
            *error = QObject::tr("Could not write %1 — is the disk full?").arg(target);
        return false;
    }

    const bool flushed = out.flush();
    out.close();
    if (!flushed || out.error() != QFileDevice::NoError) {
        QFile::remove(staged);
        if (error)
            *error = QObject::tr("Could not finish writing %1").arg(target);
        return false;
    }

    // Keep the mode of the file being replaced; a fresh file keeps the umask.
    const QFileInfo existing(destination);
    if (existing.exists() && !existing.isSymLink())
        QFile::setPermissions(staged, existing.permissions());

    // A save deliberately replaces the file the user is editing.
    if (!publish(staged, destination, error, false, true, true)) {
        QFile::remove(staged);
        return false;
    }
    return true;
}

} // namespace AtomicFile
