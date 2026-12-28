#pragma once

// Helpers for a local file that has no lossless QString path ("raw" name).
// The byte path is the only reliable address for such a file. Unix uses POSIX
// calls for byte paths and sub-second times; other platforms use Qt, so the
// same helpers compile and can be tested everywhere. A raw name cannot exist
// on Windows today, but the helpers no longer depend on that.

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QtGlobal>

#include "textdiff.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace RawText {

#if defined(Q_OS_UNIX)
// Sub-second precision, spelled st_mtim on Linux and st_mtimespec on macOS, so
// an external edit in the same second is still noticed.
inline qint64 modifiedMsOf(const struct stat &st)
{
#if defined(Q_OS_MACOS)
    const qint64 nsec = qint64(st.st_mtimespec.tv_nsec);
#else
    const qint64 nsec = qint64(st.st_mtim.tv_nsec);
#endif
    return qint64(st.st_mtime) * 1000 + nsec / 1000000;
}
#endif

// Reads the snapshot a text editor needs: the decoded text, its encoding and
// line endings, and the modification time and size to compare against on save.
inline bool readRawFileText(const QByteArray &rawPath, QString *content,
                            TextDiff::Encoding *encoding, bool *crlf,
                            QDateTime *modified, qint64 *size)
{
#if defined(Q_OS_UNIX)
    const int fd = ::open(rawPath.constData(), O_RDONLY);
    if (fd < 0)
        return false;
    struct stat st;
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return false;
    }
    QByteArray raw;
    raw.resize(st.st_size);
    ssize_t got = 0;
    while (got < st.st_size) {
        const ssize_t r = ::read(fd, raw.data() + got, st.st_size - got);
        if (r <= 0)
            break;
        got += r;
    }
    ::close(fd);
    raw.resize(got);
    bool latin1 = false;
    *content = TextDiff::decodeText(raw, true, &latin1);
    *encoding = latin1 ? TextDiff::Encoding::Latin1 : TextDiff::Encoding::Utf8;
    *crlf = TextDiff::usesCrLf(raw);
    *modified = QDateTime::fromMSecsSinceEpoch(modifiedMsOf(st));
    *size = st.st_size;
    return true;
#else
    QFile file(QFile::decodeName(rawPath));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QFileInfo info(file);
    if (!info.isFile())
        return false;
    const QByteArray raw = file.readAll();
    bool latin1 = false;
    *content = TextDiff::decodeText(raw, true, &latin1);
    *encoding = latin1 ? TextDiff::Encoding::Latin1 : TextDiff::Encoding::Utf8;
    *crlf = TextDiff::usesCrLf(raw);
    *modified = info.lastModified();
    *size = info.size();
    return true;
#endif
}

// Reads the current modification time and size of a byte path, for the
// "changed on disk while it was open" check before a save. Returns false when
// the file is gone or cannot be examined.
inline bool statRawFile(const QByteArray &rawPath, QDateTime *modified, qint64 *size)
{
#if defined(Q_OS_UNIX)
    struct stat st;
    if (::stat(rawPath.constData(), &st) != 0)
        return false;
    *modified = QDateTime::fromMSecsSinceEpoch(modifiedMsOf(st));
    *size = qint64(st.st_size);
    return true;
#else
    const QFileInfo info(QFile::decodeName(rawPath));
    if (!info.exists())
        return false;
    *modified = info.lastModified();
    *size = info.size();
    return true;
#endif
}

// True when the byte path itself can be opened for writing. Asked of the path
// and not of its lossy QString form, which may name a different file.
inline bool isWritable(const QByteArray &rawPath)
{
#if defined(Q_OS_UNIX)
    return ::access(rawPath.constData(), W_OK) == 0;
#else
    return QFileInfo(QFile::decodeName(rawPath)).isWritable();
#endif
}

} // namespace RawText
