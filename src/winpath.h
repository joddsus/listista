#pragma once

#include <QDir>
#include <QString>

#if defined(Q_OS_WIN)
// windows.h defines min and max as macros, which breaks the Qt templates.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Windows reads a path of MAX_PATH characters or more only in the
// extended-length form, and that form is also the only one that keeps a name
// ending in a dot or a space as written: it turns off the path cleanup the
// ordinary form does. These helpers build that form for the Win32 calls this
// program makes itself. Qt builds the same form for its own calls (see
// QFSFileEnginePrivate::longFileName), so a name read here is the name the
// finished listing shows.
namespace WinPath {

// The absolute path in the extended-length form: \\?\C:\..., or
// \\?\UNC\server\share\... for a network path. A relative path, which cannot
// carry the prefix, is returned as it is.
inline QString extended(const QString &path)
{
#if defined(Q_OS_WIN)
    static const QString prefix = QStringLiteral("\\\\?\\");
    if (path.startsWith(prefix))
        return path;
    // The prefixed form does no cleanup of its own, so ".", ".." and a doubled
    // separator have to be gone before the prefix goes on.
    const QString native = QDir::toNativeSeparators(QDir::cleanPath(path));
    if (native.startsWith(QLatin1String("\\\\"))) // \\server\share
        return prefix + QStringLiteral("UNC\\") + native.mid(2);
    if (native.size() >= 2 && native.at(0).isLetter() && native.at(1) == QLatin1Char(':'))
        return prefix + native;
    return path;
#else
    return path;
#endif
}

// The wildcard that names every entry of the folder, in the form the Win32 call
// needs: backslashes, a trailing star, and the extended-length prefix, so a
// folder deeper than MAX_PATH is read at all.
inline QString folderPattern(const QString &path)
{
#if defined(Q_OS_WIN)
    QString native = QDir::toNativeSeparators(QDir::cleanPath(path));
    if (!native.endsWith(QLatin1Char('\\')))
        native += QLatin1Char('\\');
    native += QLatin1Char('*');
    if (native.startsWith(QLatin1String("\\\\?\\")))
        return native;
    if (native.startsWith(QLatin1String("\\\\")))
        return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    if (native.size() >= 2 && native.at(0).isLetter() && native.at(1) == QLatin1Char(':'))
        return QStringLiteral("\\\\?\\") + native;
    return native;
#else
    return path;
#endif
}

// True when the folder can be read. Qt gives an empty listing, and no error,
// for a folder it cannot open, so on Windows the folder itself is asked. Only
// an empty listing needs the answer, which is why a big folder costs nothing.
inline bool folderCanBeRead(const QString &path)
{
#if defined(Q_OS_WIN)
    WIN32_FIND_DATAW data;
    const QString pattern = folderPattern(path);
    const HANDLE handle = ::FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),
                                             FindExInfoBasic, &data, FindExSearchNameMatch,
                                             nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    ::FindClose(handle);
    return true;
#else
    Q_UNUSED(path)
    return true;
#endif
}

} // namespace WinPath
