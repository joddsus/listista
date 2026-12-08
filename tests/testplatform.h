#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>

// What the machine running the tests can actually do, asked of the machine
// itself rather than assumed from a platform name. A test that needs POSIX
// permission bits, a real symbolic link or a case-sensitive filesystem says so
// and skips with the reason instead of failing on a platform where the thing
// does not exist.
namespace TestPlatform {

// Windows has no group/other permission bits: QFile::setPermissions can only
// set or clear the read-only attribute, so a mode does not round-trip there.
inline bool hasPosixPermissions()
{
#ifdef Q_OS_WIN
    return false;
#else
    return true;
#endif
}

// Can this machine make a symbolic link? Windows needs Developer Mode or
// SeCreateSymbolicLinkPrivilege, and QFile::link falls back to a .lnk shortcut,
// so the honest answer is to make one and look at what appeared.
inline bool canCreateSymlinks(const QString &dir)
{
    const QString target = QDir(dir).filePath(QStringLiteral(".listista-link-target"));
    const QString link = QDir(dir).filePath(QStringLiteral(".listista-link-probe"));
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.close();
    QFile::remove(link);
    const bool created = QFile::link(target, link);
    const bool real = created && QFileInfo(link).isSymLink();
    QFile::remove(link);
    QFile::remove(target);
    return real;
}

// Does the folder's filesystem ignore case? Windows always does, macOS usually
// does, and Linux can mount a volume that does.
inline bool folderIgnoresCase(const QString &dir)
{
    const QString probe = QDir(dir).filePath(QStringLiteral(".listista-case-probe"));
    const QString folded = QDir(dir).filePath(QStringLiteral(".LISTISTA-CASE-PROBE"));
    QFile file(probe);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.close();
    const bool ignoresCase = QFileInfo::exists(folded);
    QFile::remove(probe);
    return ignoresCase;
}

} // namespace TestPlatform
