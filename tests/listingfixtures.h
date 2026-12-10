#pragma once

// Fixtures shared by the listing test and the listing benchmark: one file, a
// folder of many files, and a folder deeper than MAX_PATH. They live here so
// the benchmark measures the same folder shapes the tests use instead of
// growing a second harness of its own.

#include <QDir>
#include <QFile>
#include <QString>
#include <QUrl>

#include "winpath.h"

namespace ListingFixtures {

inline QString localUri(const QString &path)
{
    return QUrl::fromLocalFile(path).toString();
}

inline bool writeOne(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("x") == 1;
}

// A file whose name is kept exactly as written. On Windows an ordinary create
// strips a trailing dot or space and refuses a path past MAX_PATH; the
// extended-length form does neither, and it is what the application itself
// uses to read such a folder.
inline bool writeOneRaw(const QString &path)
{
#if defined(Q_OS_WIN)
    const QString wide = WinPath::extended(path);
    const HANDLE handle = ::CreateFileW(reinterpret_cast<LPCWSTR>(wide.utf16()), GENERIC_WRITE, 0,
                                        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    ::CloseHandle(handle);
    return true;
#else
    return writeOne(path);
#endif
}

// A folder of N empty files with zero-padded names, so both the numeric name
// order and the count are unambiguous.
inline bool createManyFiles(const QString &path, int count)
{
    QDir dir(path);
    for (int i = 0; i < count; ++i) {
        const QString name = QStringLiteral("file_%1.dat").arg(i, 5, 10, QLatin1Char('0'));
        if (!writeOne(dir.filePath(name)))
            return false;
    }
    return true;
}

// The same, written in the extended-length form, for a folder a plain path
// cannot reach on Windows.
inline bool createManyFilesRaw(const QString &path, int count)
{
    QDir dir(path);
    for (int i = 0; i < count; ++i) {
        const QString name = QStringLiteral("file_%1.dat").arg(i, 5, 10, QLatin1Char('0'));
        if (!writeOneRaw(dir.filePath(name)))
            return false;
    }
    return true;
}

// A folder whose path is longer than MAX_PATH on Windows. Each component is
// made in the extended-length form, so the limit is never hit while building
// it. The name is ordinary apart from its depth.
inline QString makeDeepFolder(const QString &root)
{
    QString path = root;
    for (int i = 0; i < 20; ++i) {
        path += QStringLiteral("/deep folder %1").arg(i, 2, 10, QLatin1Char('0'));
#if defined(Q_OS_WIN)
        if (!::CreateDirectoryW(reinterpret_cast<LPCWSTR>(WinPath::extended(path).utf16()),
                                nullptr))
            return QString();
#else
        if (!QDir().mkdir(path))
            return QString();
#endif
    }
    return path;
}

} // namespace ListingFixtures
