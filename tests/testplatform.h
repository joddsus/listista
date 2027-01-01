#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#endif
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
#include <sys/stat.h>
#include <unistd.h>
#endif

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

// Make an existing entry hidden the way this platform means it: the leading dot
// in its name already does that on Unix, and on Windows the hidden attribute
// does it whatever the name is.
inline bool markHidden(const QString &path)
{
#ifdef Q_OS_WIN
    return ::SetFileAttributesW(
               reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
               FILE_ATTRIBUTE_HIDDEN)
        != 0;
#else
    Q_UNUSED(path)
    return true;
#endif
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

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
// Creates a regular file where a per-volume trash folder would go, so a test
// that needs the cross-filesystem fallback into the home trash really gets it.
// A sticky shared .Trash or an existing per-volume trash makes blocked() false
// so the test skips instead of touching a real trash.
class VolumeTrashBlock
{
public:
    explicit VolumeTrashBlock(const QString &top)
        : m_blocker(top + QStringLiteral("/.Trash-") + QString::number(::geteuid()))
    {
        struct stat st;
        const QString shared = top + QStringLiteral("/.Trash");
        if (::lstat(QFile::encodeName(shared).constData(), &st) == 0
            && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)) {
            m_shared = true;
            return;
        }
        if (::lstat(QFile::encodeName(m_blocker).constData(), &st) == 0)
            return;
        QFile file(m_blocker);
        if (file.open(QIODevice::WriteOnly)) {
            file.close();
            m_created = true;
        }
    }
    ~VolumeTrashBlock()
    {
        if (m_created)
            QFile::remove(m_blocker);
    }
    bool blocked() const { return m_created && !m_shared; }
    bool shared() const { return m_shared; }

private:
    QString m_blocker;
    bool m_created = false;
    bool m_shared = false;
};

// Removes the empty trash folders a per-volume test created, never touching an
// entry that is still inside them.
class VolumeTrashCleanup
{
public:
    ~VolumeTrashCleanup()
    {
        for (const QString &base : m_bases) {
            for (const QString &sub : {QStringLiteral("files"), QStringLiteral("info")}) {
                QDir dir(base + QLatin1Char('/') + sub);
                if (dir.exists()
                    && dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                     | QDir::System)
                           .isEmpty()) {
                    QDir().rmdir(dir.absolutePath());
                }
            }
            QDir().rmdir(base);
        }
    }
    void add(const QString &base)
    {
        if (!base.isEmpty() && !m_bases.contains(base))
            m_bases.append(base);
    }

private:
    QStringList m_bases;
};
#endif

} // namespace TestPlatform
