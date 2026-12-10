#pragma once

#include <QDir>
#include <QFileInfo>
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

// The path in the extended-length form: \\?\C:\..., or
// \\?\UNC\server\share\... for a network path. Shapes that must be left alone:
//   - a path that is already extended, or a \\.\ device path;
//   - a relative path, which cannot carry the prefix.
// A drive-relative path ("C:folder") is resolved against that drive's current
// folder first, because the prefixed form must be fully qualified.
inline QString extended(const QString &path)
{
#if defined(Q_OS_WIN)
    static const QString prefix = QStringLiteral("\\\\?\\");
    if (path.startsWith(prefix) || path.startsWith(QLatin1String("\\\\.\\")))
        return path;

    // The prefixed form does no cleanup of its own, so ".", ".." and a doubled
    // separator have to be gone before the prefix goes on.
    const QString native = QDir::toNativeSeparators(QDir::cleanPath(path));
    if (native.startsWith(QLatin1String("\\\\"))) // \\server\share
        return prefix + QStringLiteral("UNC\\") + native.mid(2);

    if (native.size() >= 2 && native.at(0).isLetter() && native.at(1) == QLatin1Char(':')) {
        if (native.size() == 2)
            return prefix + native + QLatin1Char('\\'); // C: -> \\?\C:\
        if (native.at(2) == QLatin1Char('\\'))
            return prefix + native; // C:\...
        // "C:folder" hangs off that drive's current folder, which only the
        // system knows; ask it, then prefix the answer.
        const QString absolute = QDir::toNativeSeparators(QFileInfo(native).absoluteFilePath());
        if (absolute.startsWith(QLatin1String("\\\\")))
            return prefix + QStringLiteral("UNC\\") + absolute.mid(2);
        return prefix + absolute;
    }

    return path; // relative: the prefix cannot be used
#else
    return path;
#endif
}

// True when the path is long enough that only the extended-length form reaches
// it, and can carry the prefix at all: a relative path cannot, so it is never
// "long" here whatever its text says.
inline bool needsExtended(const QString &path)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(QDir::cleanPath(path));
    return native.size() >= MAX_PATH && extended(native) != native;
#else
    Q_UNUSED(path)
    return false;
#endif
}

// The wildcard that names every entry of the folder, in the form the Win32 call
// needs: backslashes, a trailing star, and the extended-length prefix, so a
// folder deeper than MAX_PATH is read at all.
inline QString folderPattern(const QString &path)
{
#if defined(Q_OS_WIN)
    QString pattern = extended(path);
    if (pattern.isEmpty())
        return pattern;
    if (!pattern.endsWith(QLatin1Char('\\')))
        pattern += QLatin1Char('\\');
    pattern += QLatin1Char('*');
    return pattern;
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
