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

namespace AtomicFile {

QString stagingPath(const QString &target, const QString &tag)
{
    const QString dir = QFileInfo(target).absolutePath();
    return QDir(dir).filePath(QStringLiteral(".listista-%1-%2")
                                  .arg(tag, QUuid::createUuid().toString(QUuid::WithoutBraces)));
}

bool publish(const QString &staged, const QString &target, QString *error)
{
    if (!QFileInfo::exists(staged) && !QFileInfo(staged).isSymLink()) {
        if (error)
            *error = QObject::tr("The staged copy of %1 is missing").arg(target);
        return false;
    }

    if (QFileInfo(target).isDir() && !QFileInfo(target).isSymLink()) {
        if (error)
            *error = QObject::tr("%1 is a folder and cannot be replaced by a file").arg(target);
        return false;
    }

    // Flush the staged file to disk before it becomes visible under the real
    // name, so a crash right after the rename cannot leave an empty file.
#ifdef Q_OS_UNIX
    {
        QFile stagedFile(staged);
        if (stagedFile.open(QIODevice::ReadOnly)) {
            const int descriptor = stagedFile.handle();
            if (descriptor >= 0)
                ::fsync(descriptor);
            stagedFile.close();
        }
    }
    if (::rename(QFile::encodeName(staged).constData(), QFile::encodeName(target).constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not replace %1").arg(target);
        return false;
    }
    // Make the directory entry itself durable where the platform allows it.
    const QString dir = QFileInfo(target).absolutePath();
    QFile dirHandle(dir);
    if (dirHandle.open(QIODevice::ReadOnly)) {
        const int descriptor = dirHandle.handle();
        if (descriptor >= 0)
            ::fsync(descriptor);
        dirHandle.close();
    }
    return true;
#elif defined(Q_OS_WIN)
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
    if (QFileInfo(target).isFile() && QFile::remove(target)
        && ::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeStaged.utf16()),
                         reinterpret_cast<const wchar_t *>(nativeTarget.utf16()),
                         MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    if (error)
        *error = QObject::tr("Could not replace %1 (Windows error %2)")
                     .arg(target)
                     .arg(lastError);
    return false;
#else
    // No atomic replacement primitive: keep the old target until the new file
    // has been moved into place under a backup name.
    const QString backup = stagingPath(target, QStringLiteral("backup"));
    const bool hadTarget = QFileInfo::exists(target) || QFileInfo(target).isSymLink();
    if (hadTarget && !QFile::rename(target, backup)) {
        if (error)
            *error = QObject::tr("Could not replace %1").arg(target);
        return false;
    }
    if (!QFile::rename(staged, target)) {
        if (hadTarget)
            QFile::rename(backup, target);
        if (error)
            *error = QObject::tr("Could not replace %1").arg(target);
        return false;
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
