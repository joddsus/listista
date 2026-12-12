#include "atomicfile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include "winpath.h"
#endif

namespace {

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
    return QDir(dir).filePath(QStringLiteral(".listista-%1-%2")
                                  .arg(tag, QUuid::createUuid().toString(QUuid::WithoutBraces)));
}

bool publish(const QString &staged, const QString &target, QString *error, bool alreadyFlushed,
             bool syncFolder)
{
    if (!QFileInfo::exists(staged) && !QFileInfo(staged).isSymLink())
        return fail(staged, QObject::tr("The staged copy of %1 is missing").arg(target), error);

    if (QFileInfo(target).isDir() && !QFileInfo(target).isSymLink())
        return fail(staged,
                    QObject::tr("%1 is a folder and cannot be replaced by a file").arg(target),
                    error);

    // Flush the staged file to disk before it becomes visible under the real
    // name, so a crash right after the rename cannot leave an empty file. A
    // caller that flushed it while it was still open says so, and this pass is
    // skipped: reopening the file just to sync it doubled the file handles a
    // bulk copy needed.
#ifdef Q_OS_UNIX
    if (!alreadyFlushed) {
        QFile stagedFile(staged);
        if (stagedFile.open(QIODevice::ReadOnly)) {
            const int descriptor = stagedFile.handle();
            if (descriptor >= 0)
                ::fsync(descriptor);
            stagedFile.close();
        }
    }
    if (::rename(QFile::encodeName(staged).constData(), QFile::encodeName(target).constData()) != 0)
        return fail(staged, QObject::tr("Could not replace %1").arg(target), error);
    // Make the directory entry itself durable where the platform allows it.
    // A bulk copy leaves this to the whole job and syncs each folder once.
    if (syncFolder)
        syncDirectory(QFileInfo(target).absolutePath());
    return true;
#elif defined(Q_OS_WIN)
    // The move itself is written through by the system call below.
    Q_UNUSED(syncFolder)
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

    const QString staged = stagingPath(destination, QStringLiteral("save"));
    QFile out(staged);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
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

    if (!publish(staged, destination, error)) {
        QFile::remove(staged);
        return false;
    }
    return true;
}

} // namespace AtomicFile
