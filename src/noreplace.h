#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>

#include <cerrno>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(Q_OS_LINUX)
#include <sys/syscall.h>
#endif
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1 << 0)
#endif
#elif defined(Q_OS_WIN)
#include <windows.h>
#include "winpath.h"
#endif

// Rename a file without ever replacing an entry that already has the target
// name. This is the primitive every publish uses when the user did not approve
// replacing a specific file: the check and the rename are one filesystem
// operation, never a stat followed by a plain rename.
//
// Linux, macOS and FreeBSD use their native exclusive-rename call when the
// system has it. When that call or the filesystem does not support the flag, a
// hard link takes the name only if it is free and the source name is removed
// afterwards. A directory has no hard link, so in that case the target is
// checked once with lstat and an existing entry is refused with EEXIST before
// a plain rename. Windows uses MoveFileExW without MOVEFILE_REPLACE_EXISTING.
namespace NoReplace {

#if defined(Q_OS_WIN)

namespace detail {
// Callers compare the answer with errno values (EEXIST, EXDEV, ...) exactly
// like the Unix path, so the Win32 code is translated to the same set.
inline int errnoFromWindowsError(unsigned long error)
{
    switch (error) {
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
        return EEXIST;
    case ERROR_NOT_SAME_DEVICE:
        return EXDEV;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return EACCES;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return ENOENT;
    case ERROR_DIR_NOT_EMPTY:
        return ENOTEMPTY;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
        return ENOSPC;
    case ERROR_WRITE_PROTECT:
        return EROFS;
    case ERROR_FILENAME_EXCED_RANGE:
        return ENAMETOOLONG;
    case ERROR_INVALID_NAME:
        return EINVAL;
    default:
        return EIO;
    }
}
} // namespace detail

inline bool rename(const QString &from, const QString &to, int *systemError = nullptr)
{
    // MoveFileExW only reads the extended-length form past MAX_PATH.
    const QString nativeFrom = WinPath::extended(from);
    const QString nativeTo = WinPath::extended(to);
    DWORD lastError = 0;
    // Windows refuses the rename while another handle is open on either name:
    // a preview, a scanner or a writer that closed a moment ago. Retry briefly
    // so an undo right after a copy or a rename is not refused by a transient
    // reader, then report the answer as an errno value like the Unix path.
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (::MoveFileExW(reinterpret_cast<const wchar_t *>(nativeFrom.utf16()),
                          reinterpret_cast<const wchar_t *>(nativeTo.utf16()),
                          MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        lastError = ::GetLastError();
        if (lastError != ERROR_SHARING_VIOLATION && lastError != ERROR_ACCESS_DENIED)
            break;
        ::Sleep(DWORD(20 * (attempt + 1)));
    }
    if (systemError)
        *systemError = detail::errnoFromWindowsError(lastError);
    return false;
}

inline bool rename(const QByteArray &from, const QByteArray &to, int *systemError = nullptr)
{
    return rename(QFile::decodeName(from), QFile::decodeName(to), systemError);
}

#else

// Returns 0 on success, or -1 with errno set.
inline int renameRaw(const char *from, const char *to)
{
#if defined(Q_OS_LINUX)
#if defined(SYS_renameat2)
    const long result = ::syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to,
                                  unsigned(RENAME_NOREPLACE));
    if (result == 0)
        return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP)
        return -1;
#endif
#elif defined(Q_OS_MACOS)
    if (::renamex_np(from, to, RENAME_EXCL) == 0)
        return 0;
    if (errno != ENOTSUP && errno != ENOSYS && errno != EINVAL)
        return -1;
#elif defined(Q_OS_FREEBSD)
#if defined(AT_RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, from, AT_FDCWD, to, AT_RENAME_NOREPLACE) == 0)
        return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP)
        return -1;
#elif defined(RENAME_EXCL)
    if (::renameatx_np(AT_FDCWD, from, AT_FDCWD, to, RENAME_EXCL) == 0)
        return 0;
    if (errno != ENOTSUP && errno != ENOSYS && errno != EINVAL)
        return -1;
#endif
#endif
    // A directory has no hard link, so the link fallback below cannot move one.
    // That fallback is the only path left when the system has no exclusive
    // rename (FreeBSD 14 has no renameat2) or the filesystem refuses the flag.
    // Check the target once and rename, so a folder can still be renamed
    // without replacing a name that is already there.
    struct stat fromInfo;
    struct stat toInfo;
    if (::lstat(from, &fromInfo) == 0 && S_ISDIR(fromInfo.st_mode)) {
        if (::lstat(to, &toInfo) == 0) {
            errno = EEXIST;
            return -1;
        }
        if (::rename(from, to) == 0)
            return 0;
        return -1;
    }
    // No native exclusive rename on this filesystem: a hard link cannot take a
    // name that is taken, and removing the source afterwards finishes the
    // move.
    if (::linkat(AT_FDCWD, from, AT_FDCWD, to, 0) == 0) {
        if (::unlink(from) == 0)
            return 0;
        const int saved = errno;
        ::unlink(to);
        errno = saved;
        return -1;
    }
    return -1;
}

inline bool rename(const QByteArray &from, const QByteArray &to, int *systemError = nullptr)
{
    if (renameRaw(from.constData(), to.constData()) == 0)
        return true;
    if (systemError)
        *systemError = errno;
    return false;
}

inline bool rename(const QString &from, const QString &to, int *systemError = nullptr)
{
    return rename(QFile::encodeName(from), QFile::encodeName(to), systemError);
}

#endif

} // namespace NoReplace
