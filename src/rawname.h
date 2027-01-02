#pragma once

#include <QAtomicInt>
#include <QByteArray>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QObject>
#include <QStorageInfo>
#include <QString>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <cstring>
#include <vector>

#include "fileops.h"
#include "noreplace.h"

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#endif

// A name on a Unix filesystem is a byte string, and not every byte string is
// UTF-8. A QString can hold such a name only after replacing the bytes it
// cannot decode, so two different files can end up with one name, and every
// path the program builds from that name points at nothing.
//
// This header is the small, byte-exact corner of that problem: a lossless
// display form, and a rename and a delete that work on the bytes the listing
// read. Everything else (copy, open, the trash, undo, sessions) still needs the
// path layer described in docs/TODO.md. It is header-only so the existing test
// targets that link vfs_local.cpp need no new source file.
namespace RawName {

#if defined(Q_OS_UNIX)

namespace detail {

// The length of the well-formed UTF-8 sequence at `at`, or 0 when the bytes
// there are not one. Overlong forms, surrogates and values past the last code
// point are not valid UTF-8, so they are 0 too.
inline int utf8Length(const char *data, int size, int at)
{
    const uchar lead = uchar(data[at]);
    int length = 0;
    uint code = 0;
    if (lead < 0x80)
        return 1;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        code = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        code = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        code = lead & 0x07;
    } else {
        return 0;
    }

    if (at + length > size)
        return 0;
    for (int i = 1; i < length; ++i) {
        const uchar next = uchar(data[at + i]);
        if ((next & 0xC0) != 0x80)
            return 0;
        code = (code << 6) | (next & 0x3F);
    }

    static const uint minimum[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (code < minimum[length] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
        return 0;
    return length;
}

inline int utf8Length(const QByteArray &raw, int at)
{
    return utf8Length(raw.constData(), raw.size(), at);
}

} // namespace detail

// True when every byte is part of a well-formed UTF-8 sequence.
inline bool isValidUtf8(const char *data, int size)
{
    int at = 0;
    while (at < size) {
        // Most names are plain ASCII. A byte below 0x80 is always one valid
        // character, so the common case is one compare per byte.
        if (uchar(data[at]) < 0x80) {
            ++at;
            continue;
        }
        const int length = detail::utf8Length(data, size, at);
        if (length <= 0)
            return false;
        at += length;
    }
    return true;
}

inline bool isValidUtf8(const QByteArray &raw)
{
    return isValidUtf8(raw.constData(), raw.size());
}

// True when the system codec is UTF-8, which is what every desktop Unix uses
// and what macOS forces. The answer is taken from the codec itself: one accented
// letter must encode to its UTF-8 bytes. Asking the codec for its name is not
// enough, because Qt reports some UTF-8 locales without one.
// Both spellings of é count: Linux and FreeBSD write it composed, macOS writes
// it decomposed. A probe that only knew the composed bytes said "not UTF-8" on
// macOS, so every ordinary name there fell back to the round-trip test and a
// composed name was escaped.
inline bool localeIsUtf8()
{
    static const bool utf8 = [] {
        const QByteArray encoded = QFile::encodeName(QString(QChar(0x00E9)));
        return encoded == QByteArrayLiteral("\xc3\xa9")     // composed
            || encoded == QByteArrayLiteral("e\xcc\x81");   // decomposed
    }();
    return utf8;
}

// True when the name has no lossless QString form, so its display must be
// escaped and only the bytes can name the file. Under a UTF-8 locale that is
// exactly "the bytes are not valid UTF-8". Comparing an encode with the raw
// bytes would also call a name lossy merely because the platform normalises
// it, which is what macOS does to every name: an NFC name would have been
// escaped and sent down the byte path for no reason. Under another locale the
// round trip is the honest test, because there a byte that is not UTF-8 can
// still decode and encode back unchanged.
// The listing passes the decoded form it already holds, so an ordinary folder
// pays no second decode. The pointer form lets the listing check a name in place,
// without making a QByteArray for every ordinary name.
inline bool isLossy(const char *raw, int size, const QString &decoded)
{
    if (size <= 0)
        return false;
    if (localeIsUtf8())
        return !isValidUtf8(raw, size);
    return QFile::encodeName(decoded) != QByteArray(raw, size);
}

inline bool isLossy(const QByteArray &raw, const QString &decoded)
{
    return isLossy(raw.constData(), raw.size(), decoded);
}

inline bool isLossy(const QByteArray &raw)
{
    return isLossy(raw, QFile::decodeName(raw));
}

// The name to show. A name that survives the round trip is returned unchanged;
// otherwise the readable UTF-8 parts stay readable and every other byte becomes
// \xHH, with a backslash doubled, so two different byte strings never look the
// same and no control character reaches the screen.
inline QString display(const QByteArray &raw)
{
    if (!isLossy(raw))
        return QFile::decodeName(raw);

    QString out;
    out.reserve(raw.size());
    for (int i = 0; i < raw.size();) {
        // A backslash is doubled even in the readable parts of a lossy name.
        // Otherwise a real name holding the text "\xFF" would look exactly
        // like a name whose byte is 0xFF.
        if (raw.at(i) == '\\') {
            out += QLatin1String("\\\\");
            ++i;
            continue;
        }
        const int length = detail::utf8Length(raw, i);
        if (length > 0) {
            out += QString::fromUtf8(raw.constData() + i, length);
            i += length;
            continue;
        }

        const uchar byte = uchar(raw.at(i));
        out += QStringLiteral("\\x")
            + QString::number(byte, 16).rightJustified(2, QLatin1Char('0')).toUpper();
        ++i;
    }
    return out;
}

namespace detail {

inline QString leafDisplay(const QByteArray &path)
{
    const int slash = path.lastIndexOf('/');
    return display(slash < 0 ? path : path.mid(slash + 1));
}

} // namespace detail

// The raw path of `rawName` inside `parent`.
inline QByteArray path(const QByteArray &parent, const QByteArray &rawName)
{
    QByteArray base = parent;
    if (base.isEmpty())
        base = "/";
    if (!base.endsWith('/'))
        base += '/';
    return base + rawName;
}

// Deletes one entry by its raw bytes. A directory is walked with the same raw
// reads, so a name inside it may also be undecodable; a symlink is removed as a
// link and the folder it names is left alone. `removedFiles` counts the files
// and links removed, not the folders.
inline bool removeTree(const QByteArray &target, QString *error, int *removedFiles = nullptr)
{
    struct stat info;
    if (::lstat(target.constData(), &info) != 0) {
        if (error)
            *error = QObject::tr("Could not delete %1: it is not there")
                         .arg(detail::leafDisplay(target));
        return false;
    }

    if (!S_ISDIR(info.st_mode)) {
        if (::unlink(target.constData()) != 0) {
            if (error)
                *error = QObject::tr("Could not delete %1").arg(detail::leafDisplay(target));
            return false;
        }
        if (removedFiles)
            ++*removedFiles;
        return true;
    }

    DIR *handle = ::opendir(target.constData());
    if (!handle) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(detail::leafDisplay(target));
        return false;
    }

    bool ok = true;
    while (const dirent *item = ::readdir(handle)) {
        const char *name = item->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            continue;

        const QByteArray child = path(target, QByteArray(name));
        if (!removeTree(child, error, removedFiles)) {
            ok = false;
            break;
        }
    }
    ::closedir(handle);
    if (!ok)
        return false;

    if (::rmdir(target.constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not delete %1").arg(detail::leafDisplay(target));
        return false;
    }
    return true;
}

// Renames an entry whose current name has no QString form to `newName`, which
// must be a valid name. An existing entry is never replaced: the filesystem
// would do it silently, and the user did not ask for that.
inline bool rename(const QByteArray &target, const QString &newName, QByteArray *newPath,
                   QString *error)
{
    if (newName.isEmpty() || newName == QLatin1String(".") || newName == QLatin1String("..")
        || newName.contains(QLatin1Char('/')) || newName.contains(QChar(0))) {
        if (error)
            *error = QObject::tr("%1 is not a usable name").arg(newName);
        return false;
    }

    const int slash = target.lastIndexOf('/');
    QByteArray parent = slash < 0 ? QByteArray("/") : target.left(slash);
    if (parent.isEmpty())
        parent = "/";
    const QByteArray renamed = parent + '/' + QFile::encodeName(newName);

    int renameError = 0;
    if (!NoReplace::rename(target, renamed, &renameError)) {
        // A rename onto another name of the same entry is a no-op; a different
        // entry that holds the name must not be replaced.
        struct stat info;
        struct stat source;
        const bool same = ::lstat(renamed.constData(), &info) == 0
            && ::lstat(target.constData(), &source) == 0
            && source.st_dev == info.st_dev && source.st_ino == info.st_ino;
        if (same) {
            if (newPath)
                *newPath = renamed;
            return true;
        }
        if (error) {
            *error = (renameError == EEXIST || renameError == ENOTEMPTY)
                ? QObject::tr("%1 already exists").arg(newName)
                : QObject::tr("Could not rename %1").arg(detail::leafDisplay(target));
        }
        return false;
    }

    if (newPath)
        *newPath = renamed;
    return true;
}

namespace detail {

// The chunk a copy reads and writes at a time. Small enough that cancelling is
// quick, large enough that a 5 GB file is not 5 million syscalls.
constexpr int kCopyChunk = 256 * 1024;

// A path that is safe to put in a URL: everything except the unreserved
// characters and the separator becomes %HH. Encoding every byte here, instead
// of going through QString, is what keeps a name that is not valid UTF-8 exact.
inline QByteArray percentEncodedPath(const QByteArray &path)
{
    static const char hex[] = "0123456789ABCDEF";
    QByteArray out;
    out.reserve(path.size() + 8);
    for (char character : path) {
        const uchar byte = uchar(character);
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z')
            || (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' || byte == '.'
            || byte == '~' || byte == '/') {
            out += character;
        } else {
            out += '%';
            out += hex[byte >> 4];
            out += hex[byte & 0x0F];
        }
    }
    return out;
}

// The directory entry that holds `target`.
inline QByteArray parentPath(const QByteArray &target)
{
    const int slash = target.lastIndexOf('/');
    if (slash < 0)
        return QByteArray(".");
    if (slash == 0)
        return QByteArray("/");
    return target.left(slash);
}

// A private sibling next to the destination, so a failed or interrupted copy
// never looks like a finished file.
inline QByteArray stagedPath(const QByteArray &target)
{
    static QAtomicInt counter;
    return parentPath(target) + "/.listista-copy-"
        + QByteArray::number(qint64(::getpid())) + '-'
        + QByteArray::number(counter.fetchAndAddRelaxed(1));
}

inline void waitWhilePaused(const FileOps::Progress &progress)
{
    while (progress.paused && progress.paused() && !(progress.cancelled && progress.cancelled()))
        QThread::msleep(50);
}

inline bool writeFully(int descriptor, const char *data, qint64 size)
{
    qint64 written = 0;
    while (written < size) {
        const ssize_t put = ::write(descriptor, data + written, size_t(size - written));
        if (put <= 0)
            return false;
        written += put;
    }
    return true;
}

// True when something exists under these bytes, including a link that points
// at nothing (lstat, not stat).
inline bool existsBytes(const QByteArray &path)
{
    struct stat info;
    return ::lstat(path.constData(), &info) == 0;
}

// SHA-256 of one regular file, empty when it is not one or cannot be read.
// Used to prove that a copy is still the one this program wrote before Undo
// removes or moves it back.
inline QByteArray digestFile(const QByteArray &path)
{
    const int descriptor = ::open(path.constData(), O_RDONLY);
    if (descriptor < 0)
        return QByteArray();

    struct stat info;
    if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode)) {
        ::close(descriptor);
        return QByteArray();
    }

    QCryptographicHash digest(QCryptographicHash::Sha256);
    QByteArray buffer;
    buffer.resize(kCopyChunk);
    for (;;) {
        const ssize_t got = ::read(descriptor, buffer.data(), size_t(buffer.size()));
        if (got < 0) {
            ::close(descriptor);
            return QByteArray();
        }
        if (got == 0)
            break;
        digest.addData(buffer.constData(), got);
    }
    ::close(descriptor);
    return digest.result();
}

// mkdir -p on bytes, so a restore can put an entry back into a folder that was
// removed while it sat in the trash.
inline bool makeDirs(const QByteArray &dir)
{
    if (dir.isEmpty())
        return false;
    for (int i = 1; i <= dir.size(); ++i) {
        if (i < dir.size() && dir.at(i) != '/')
            continue;
        const QByteArray part = dir.left(i);
        if (::mkdir(part.constData(), 0755) != 0 && errno != EEXIST)
            return false;
    }
    return true;
}

// Makes the renamed entry itself durable, not just the bytes in the file.
inline void syncParent(const QByteArray &path)
{
    const QByteArray parent = parentPath(path);
    const int descriptor = ::open(parent.constData(), O_RDONLY
#if defined(O_DIRECTORY)
                                                         | O_DIRECTORY
#endif
    );
    if (descriptor >= 0) {
        ::fsync(descriptor);
        ::close(descriptor);
    }
}

// The nearest folder at or above `dir` that exists, so a destination whose
// own parent has not been made yet is still sized against its volume.
inline QByteArray existingFolder(const QByteArray &dir)
{
    QByteArray current = dir;
    while (!current.isEmpty()) {
        struct stat info;
        if (::stat(current.constData(), &info) == 0 && S_ISDIR(info.st_mode))
            return current;
        if (current == "/")
            break;
        const QByteArray parent = parentPath(current);
        if (parent == current)
            break;
        current = parent;
    }
    return QByteArray();
}

// The space a copy of these bytes needs: what the source occupies on disk, so
// a sparse file is counted by its blocks and not by its logical size. A link
// is copied as a link and needs no data blocks.
inline qint64 neededBytesForCopy(const struct stat &info)
{
    if (S_ISREG(info.st_mode))
        return qint64(info.st_blocks) * 512;
    return 0;
}

inline qint64 neededBytesForTree(const QByteArray &source)
{
    struct stat info;
    if (::lstat(source.constData(), &info) != 0)
        return 0;
    if (S_ISLNK(info.st_mode))
        return 0;
    if (!S_ISDIR(info.st_mode))
        return neededBytesForCopy(info);
    DIR *handle = ::opendir(source.constData());
    if (!handle)
        return 0;
    qint64 total = 0;
    while (const dirent *entry = ::readdir(handle)) {
        const char *name = entry->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            continue;
        total += neededBytesForTree(path(source, QByteArray(name)));
    }
    ::closedir(handle);
    return total;
}

// Same refusal the ordinary copy makes before it writes anything: when the
// destination volume has less free space than the source blocks need, fail
// with a clear message instead of starting a job that cannot finish.
inline bool hasRoomForCopy(const QByteArray &source, const QByteArray &destination,
                           const FileOps::Progress &progress, QString *error)
{
    qint64 available = progress.availableBytes;
    if (available < 0) {
        const QByteArray folder = existingFolder(parentPath(destination));
        if (!folder.isEmpty()) {
            const QStorageInfo storage(QFile::decodeName(folder));
            if (storage.isValid() && storage.isReady())
                available = storage.bytesAvailable();
        }
    }
    if (available < 0)
        return true;
    const qint64 needed = neededBytesForTree(source);
    if (needed <= available)
        return true;
    if (error) {
        *error = QObject::tr("Not enough free space in %1: %2 bytes needed, %3 bytes available")
                     .arg(QFile::decodeName(parentPath(destination)))
                     .arg(needed)
                     .arg(available);
    }
    return false;
}

inline bool copyFileBytes(const QByteArray &source, const QByteArray &destination,
                          const FileOps::Progress &progress, QString *error,
                          QByteArray *digest, bool replaceExisting = false)
{
    struct stat info;
    if (::lstat(source.constData(), &info) != 0) {
        if (error)
            *error = QObject::tr("Could not copy %1: it is not there").arg(leafDisplay(source));
        return false;
    }
    if (!S_ISREG(info.st_mode)) {
        if (error)
            *error = QObject::tr("Could not copy %1: it is not a regular file")
                         .arg(leafDisplay(source));
        return false;
    }

    const int input = ::open(source.constData(), O_RDONLY);
    if (input < 0) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
        return false;
    }

    // The staged sibling is created before the bytes move, so a destination
    // that cannot take the name fails with nothing left behind.
    const QByteArray staged = stagedPath(destination);
    // Read-write because the staged bytes are read back through this same
    // descriptor to compare them with the source before anything is published.
    const int output = ::open(staged.constData(), O_RDWR | O_CREAT | O_EXCL, 0600);
    if (output < 0) {
        ::close(input);
        if (error)
            *error = QObject::tr("Could not write %1").arg(leafDisplay(destination));
        return false;
    }

    QByteArray buffer;
    buffer.resize(kCopyChunk);
    QCryptographicHash sourceDigest(QCryptographicHash::Sha256);
    QCryptographicHash stagedDigest(QCryptographicHash::Sha256);
    bool ok = true;
    qint64 written = 0;
    const qint64 expected = qint64(info.st_size);

#if defined(Q_OS_UNIX)
    // The same sparse copy the ordinary path makes: a hole in the source is a
    // hole in the staged file, while its logical zeros still take part in both
    // digests. A source that is sparse on disk but lives on a filesystem that
    // cannot report holes (tmpfs answers EINVAL) leaves all-zero chunks as
    // holes while it is read. Platforms without SEEK_DATA leave all-zero
    // chunks as holes while reading, which keeps sparse files sparse there.
    bool sparseSource = neededBytesForCopy(info) < expected;
    bool sparseZeroSkip = false;
#if !(defined(SEEK_DATA) && defined(SEEK_HOLE))
    sparseZeroSkip = sparseSource;
#endif
    bool sparseHoleWritten = false;
    QByteArray zeros;
    const auto writeHole = [&](qint64 start, qint64 length) -> bool {
        if (length <= 0)
            return true;
        if (zeros.size() != buffer.size())
            zeros = QByteArray(buffer.size(), '\0');
        if (::lseek(output, off_t(start + length), SEEK_SET) != off_t(start + length))
            return false;
        if (::ftruncate(output, off_t(start + length)) != 0)
            return false;
        for (qint64 done = 0; done < length;) {
            const qint64 part = qMin<qint64>(zeros.size(), length - done);
            sourceDigest.addData(QByteArrayView(zeros.constData(), int(part)));
            done += part;
        }
        if (progress.step)
            progress.step(length);
        sparseHoleWritten = true;
        return true;
    };
    const auto diskFull = [&]() {
        if (error)
            *error = QObject::tr("Writing stopped at %1 — is the disk full?")
                         .arg(leafDisplay(destination));
        ok = false;
    };
#endif

    for (;;) {
        waitWhilePaused(progress);
        if (progress.cancelled && progress.cancelled()) {
            ok = false;
            break;
        }

#if defined(SEEK_DATA) && defined(SEEK_HOLE)
        qint64 dataLimit = -1;
        if (sparseSource) {
            const qint64 dataStart = ::lseek(input, off_t(written), SEEK_DATA);
            if (dataStart < 0 && errno == ENXIO) {
                if (expected > written) {
                    if (!writeHole(written, expected - written)) {
                        diskFull();
                        break;
                    }
                    written = expected;
                }
                break;
            }
            if (dataStart < 0) {
                sparseSource = false;
                sparseZeroSkip = true;
                if (::lseek(input, off_t(written), SEEK_SET) != off_t(written)) {
                    if (error)
                        *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
                    ok = false;
                    break;
                }
            } else if (dataStart > written) {
                const qint64 holeEnd = qMin<qint64>(dataStart, expected);
                if (!writeHole(written, holeEnd - written)) {
                    diskFull();
                    break;
                }
                written = holeEnd;
                if (written >= expected)
                    break;
                if (::lseek(input, off_t(written), SEEK_SET) != off_t(written)) {
                    if (error)
                        *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
                    ok = false;
                    break;
                }
                continue;
            } else {
                const qint64 holeStart = ::lseek(input, off_t(written), SEEK_HOLE);
                if (holeStart < 0) {
                    sparseSource = false;
                    sparseZeroSkip = true;
                    if (::lseek(input, off_t(written), SEEK_SET) != off_t(written)) {
                        if (error)
                            *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
                        ok = false;
                        break;
                    }
                } else if (holeStart > written) {
                    // SEEK_HOLE moved the descriptor to the end of the data;
                    // read() must start at written, not at the hole.
                    if (::lseek(input, off_t(written), SEEK_SET) != off_t(written)) {
                        if (error)
                            *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
                        ok = false;
                        break;
                    }
                    dataLimit = holeStart;
                }
            }
        }
#endif

        qint64 want = qint64(buffer.size());
#if defined(SEEK_DATA) && defined(SEEK_HOLE)
        if (sparseSource && dataLimit > written && want > dataLimit - written)
            want = dataLimit - written;
#endif
        const ssize_t got = ::read(input, buffer.data(), size_t(want));
        if (got < 0) {
            if (errno == EINTR)
                continue;
            if (error)
                *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
            ok = false;
            break;
        }
        if (got == 0)
            break;

#if defined(Q_OS_UNIX)
        if (sparseZeroSkip) {
            bool allZero = true;
            for (ssize_t i = 0; i < got; ++i) {
                if (buffer.at(int(i)) != '\0') {
                    allZero = false;
                    break;
                }
            }
            if (allZero) {
                if (!writeHole(written, qint64(got))) {
                    diskFull();
                    break;
                }
                written += got;
                continue;
            }
        }
#endif

        if (!writeFully(output, buffer.constData(), got)) {
            if (error)
                *error = QObject::tr("Writing stopped at %1 — is the disk full?")
                             .arg(leafDisplay(destination));
            ok = false;
            break;
        }

        sourceDigest.addData(QByteArrayView(buffer.constData(), int(got)));
        if (progress.step)
            progress.step(got);
        written += got;
    }

    // A short read (the source ended early or the copy stopped before the last
    // byte the stat named) must never count as a complete copy: both digests
    // would otherwise match the same truncated bytes and moveEntry would
    // remove the original.
    if (ok && written != expected) {
        if (error)
            *error = QObject::tr("%1 changed while it was being copied")
                         .arg(leafDisplay(source));
        ok = false;
    }

#if defined(Q_OS_UNIX)
    // A file that ends in a hole has to be given its logical size: seeking and
    // writing past a hole does not change the staged file's size by itself.
    if (ok && sparseHoleWritten && ::ftruncate(output, off_t(written)) != 0) {
        if (error)
            *error = QObject::tr("Writing stopped at %1 — is the disk full?")
                         .arg(leafDisplay(destination));
        ok = false;
    }
#endif

    // Flush the staged bytes, then read them back through the descriptor the
    // copy wrote through: this is the same check the ordinary copy makes.
    bool synced = ok && ::fsync(output) == 0;
    if (ok && synced && ::lseek(output, 0, SEEK_SET) == 0) {
        for (;;) {
            const ssize_t got = ::read(output, buffer.data(), size_t(buffer.size()));
            if (got < 0) {
                synced = false;
                break;
            }
            if (got == 0)
                break;
            stagedDigest.addData(buffer.constData(), got);
        }
    } else if (ok) {
        synced = false;
    }
    ::close(output);
    ::close(input);

    const QByteArray sourceSum = sourceDigest.result();
    const QByteArray stagedSum = stagedDigest.result();
    if (!ok || !synced || sourceSum.size() != 32 || sourceSum != stagedSum) {
        ::unlink(staged.constData());
        if (error && error->isEmpty()) {
            *error = QObject::tr("Verification failed for %1").arg(leafDisplay(source));
        }
        return false;
    }

    // The same shape the ordinary copy gives the new file: its mode and the
    // two timestamps it was read with.
    ::chmod(staged.constData(), mode_t(info.st_mode & 07777));
    struct timespec times[2];
#if defined(Q_OS_MACOS)
    times[0] = info.st_atimespec;
    times[1] = info.st_mtimespec;
#else
    times[0] = info.st_atim;
    times[1] = info.st_mtim;
#endif
    ::utimensat(AT_FDCWD, staged.constData(), times, 0);

    // Never replace something that appeared under the destination name while
    // the copy ran unless the caller chose Replace. Without approval the
    // rename itself is exclusive, so the check and the move are one operation.
    int renameError = 0;
    if (replaceExisting) {
        struct stat existing;
        const bool targetExists = ::lstat(destination.constData(), &existing) == 0;
        if (targetExists && S_ISDIR(existing.st_mode)) {
            ::unlink(staged.constData());
            if (error)
                *error = QObject::tr("Could not overwrite %1").arg(leafDisplay(destination));
            return false;
        }
        if (::rename(staged.constData(), destination.constData()) != 0) {
            ::unlink(staged.constData());
            if (error)
                *error = QObject::tr("Could not replace %1").arg(leafDisplay(destination));
            return false;
        }
    } else if (!NoReplace::rename(staged, destination, &renameError)) {
        ::unlink(staged.constData());
        if (error) {
            *error = (renameError == EEXIST || renameError == ENOTEMPTY)
                ? QObject::tr("%1 already exists").arg(leafDisplay(destination))
                : QObject::tr("Could not replace %1").arg(leafDisplay(destination));
        }
        return false;
    }

    syncParent(destination);
    if (digest)
        *digest = sourceSum;
    if (progress.itemDone)
        progress.itemDone();
    return true;
}

inline bool copyLinkBytes(const QByteArray &source, const QByteArray &destination,
                          const FileOps::Progress &progress, QString *error,
                          bool replaceExisting = false)
{
    QByteArray target(4096, '\0');
    const ssize_t length = ::readlink(source.constData(), target.data(), size_t(target.size()));
    if (length <= 0 || length >= target.size()) {
        if (error)
            *error = QObject::tr("Could not read the link %1").arg(leafDisplay(source));
        return false;
    }
    target.truncate(int(length));
    // A link replaces a file or another link; unlinking a folder is a tree
    // removal the caller did not ask this copy for, so it is refused instead.
    if (replaceExisting && existsBytes(destination)
        && ::unlink(destination.constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not replace %1").arg(leafDisplay(destination));
        return false;
    }
    if (::symlink(target.constData(), destination.constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not create the link %1").arg(leafDisplay(destination));
        return false;
    }
    syncParent(destination);
    if (progress.itemDone)
        progress.itemDone();
    return true;
}

inline bool copyDirectoryBytes(const QByteArray &source, const QByteArray &destination,
                               const FileOps::Progress &progress, QString *error,
                               QByteArray *digest)
{
    struct stat info;
    if (::lstat(source.constData(), &info) != 0)
        return copyFileBytes(source, destination, progress, error, digest);

    if (::mkdir(destination.constData(), mode_t(info.st_mode & 07777)) != 0) {
        if (error)
            *error = QObject::tr("Could not create %1").arg(leafDisplay(destination));
        return false;
    }

    DIR *handle = ::opendir(source.constData());
    if (!handle) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(leafDisplay(source));
        ::rmdir(destination.constData());
        return false;
    }

    bool ok = true;
    while (const dirent *item = ::readdir(handle)) {
        const char *name = item->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            continue;

        waitWhilePaused(progress);
        if (progress.cancelled && progress.cancelled()) {
            ok = false;
            break;
        }

        const QByteArray childSource = path(source, QByteArray(name));
        const QByteArray childDestination = path(destination, QByteArray(name));
        struct stat childInfo;
        bool copied = false;
        if (::lstat(childSource.constData(), &childInfo) != 0) {
            if (error)
                *error = QObject::tr("Could not copy %1: it is not there")
                             .arg(leafDisplay(childSource));
        } else if (S_ISDIR(childInfo.st_mode)) {
            copied = copyDirectoryBytes(childSource, childDestination, progress, error, nullptr);
        } else if (S_ISLNK(childInfo.st_mode)) {
            copied = copyLinkBytes(childSource, childDestination, progress, error, false);
        } else {
            copied = copyFileBytes(childSource, childDestination, progress, error, nullptr, false);
        }
        if (!copied) {
            ok = false;
            break;
        }
    }
    ::closedir(handle);

    if (!ok) {
        // A folder that stopped halfway must not be left looking like a copy,
        // and the destination was created here, so removing it removes only
        // what this call wrote.
        removeTree(destination, nullptr);
        return false;
    }

    syncParent(destination);
    return true;
}

} // namespace detail

// The URL the desktop opener needs for a path that has no QString form. The
// bytes travel percent-encoded, which the platform decodes back to the same
// bytes before it runs the program that opens the file.
inline QUrl fileUrl(const QByteArray &path)
{
    return QUrl::fromEncoded(QByteArrayLiteral("file://") + detail::percentEncodedPath(path),
                             QUrl::StrictMode);
}

// Copies one entry by its bytes. A file is staged beside the destination,
// flushed, read back and compared by SHA-256, given the source's mode and
// timestamps, and only then renamed into place. A folder is walked with the
// True when two byte paths name the same entry. lstat keeps a link distinct
// from the file it points at, so replacing a link is not a no-op.
inline bool sameEntry(const QByteArray &a, const QByteArray &b)
{
    if (a == b)
        return true;
    struct stat first;
    struct stat second;
    return ::lstat(a.constData(), &first) == 0
        && ::lstat(b.constData(), &second) == 0
        && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}

// same raw reads, and a symlink is copied as a link. Nothing is left behind at
// the destination when any step fails. With `replaceExisting` the destination
// is swapped out only for a complete copy: a file by one rename, a folder
// through a private staging copy, so a failed replacement keeps the old entry.
inline bool copyEntry(const QByteArray &source, const QByteArray &destination,
                      const FileOps::Progress &progress, QString *error,
                      QByteArray *digest = nullptr, bool replaceExisting = false)
{
    if (digest)
        digest->clear();

    struct stat info;
    if (::lstat(source.constData(), &info) != 0) {
        if (error)
            *error = QObject::tr("Could not copy %1: it is not there").arg(detail::leafDisplay(source));
        return false;
    }

    // Copying an entry onto itself leaves the original alone, like the
    // ordinary transfer. Moving has its own check below so removeTree never
    // runs on the source.
    if (!replaceExisting && sameEntry(source, destination))
        return true;

    if (!detail::hasRoomForCopy(source, destination, progress, error))
        return false;

    if (S_ISLNK(info.st_mode))
        return detail::copyLinkBytes(source, destination, progress, error, replaceExisting);
    if (S_ISDIR(info.st_mode)) {
        if (!replaceExisting || !detail::existsBytes(destination))
            return detail::copyDirectoryBytes(source, destination, progress, error, digest);

        const QByteArray staged = detail::stagedPath(destination);
        if (!detail::copyDirectoryBytes(source, staged, progress, error, digest))
            return false;
        const QByteArray backup = detail::stagedPath(destination);
        if (::rename(destination.constData(), backup.constData()) != 0
            || ::rename(staged.constData(), destination.constData()) != 0) {
            ::rename(backup.constData(), destination.constData());
            removeTree(staged, nullptr);
            if (error && error->isEmpty())
                *error = QObject::tr("Could not replace %1").arg(detail::leafDisplay(destination));
            return false;
        }
        removeTree(backup, nullptr);
        detail::syncParent(destination);
        return true;
    }
    return detail::copyFileBytes(source, destination, progress, error, digest, replaceExisting);
}

// True when something (including a dangling link) is there under these bytes.
inline bool exists(const QByteArray &path)
{
    return detail::existsBytes(path);
}

// A free name in `dir` for `name`, spelled the way the ordinary transfer
// spells a kept copy: "stem (2).ext". The bytes of `name` come back unchanged
// when the name is free, so the caller can write them without decoding.
inline QByteArray uniqueName(const QByteArray &dir, const QByteArray &name)
{
    if (!detail::existsBytes(path(dir, name)))
        return name;
    const int dot = name.lastIndexOf('.');
    const QByteArray stem = dot > 0 ? name.left(dot) : name;
    const QByteArray suffix = dot > 0 ? name.mid(dot) : QByteArray();
    for (quint64 i = 2; i < 1000000000ULL; ++i) {
        const QByteArray candidate
            = stem + " (" + QByteArray::number(i) + ')' + suffix;
        if (!detail::existsBytes(path(dir, candidate)))
            return candidate;
    }
    return QByteArray();
}

// Percent-encoded bytes, for a clipboard payload that has to carry a name no
// URL can. `decodePath` is the inverse.
inline QByteArray encodePath(const QByteArray &path)
{
    return detail::percentEncodedPath(path);
}

inline QByteArray decodePath(const QByteArray &encoded)
{
    return QByteArray::fromPercentEncoding(encoded);
}

// True when `name` is one leaf that a path can carry exactly: not empty, no
// separator, no NUL, and not a dot entry. A name from the clipboard payload is
// checked with this before any task starts, so a damaged payload cannot make
// the copy touch a name other than the one the payload wrote.
inline bool isPlainName(const QByteArray &name)
{
    return !name.isEmpty() && name != QByteArrayLiteral(".") && name != QByteArrayLiteral("..")
        && !name.contains('/') && !name.contains('\0');
}

// True when `dir` will take `name` exactly. It creates and removes a private
// file with those bytes, so a copy to a filesystem that rejects the name fails
// before any data moves. An existing entry counts as acceptable: the copy then
// refuses with its own "already exists" message, which is the truthful one.
// The probe holds the destination name for a moment with no bytes, so anything
// that watches the destination must wait for the content, not for the name.
inline bool destinationAcceptsName(const QByteArray &dir, const QByteArray &name)
{
    if (!isPlainName(name))
        return false;

    const QByteArray probe = path(dir, name);
    const int descriptor = ::open(probe.constData(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0)
        return errno == EEXIST;
    ::close(descriptor);
    ::unlink(probe.constData());
    return true;
}

// The verified SHA-256 of one regular file, empty for a folder or a link.
inline QByteArray fileDigest(const QByteArray &path)
{
    return detail::digestFile(path);
}

// Renames one entry by its bytes, the way `rename(2)` does: atomic, no copy,
// and a folder or a link moves as itself. An existing destination is refused so
// Undo can never replace the file that took the old name.
inline bool renameEntry(const QByteArray &source, const QByteArray &destination, QString *error)
{
    int renameError = 0;
    if (NoReplace::rename(source, destination, &renameError)) {
        detail::syncParent(destination);
        return true;
    }
    if (error) {
        if (renameError == EEXIST || renameError == ENOTEMPTY)
            *error = QObject::tr("%1 already exists").arg(detail::leafDisplay(destination));
        else
            *error = QObject::tr("Could not rename %1: %2")
                         .arg(detail::leafDisplay(source),
                              QString::fromLocal8Bit(::strerror(renameError)));
    }
    return false;
}

namespace detail {

// A SHA-256 over the entry's type and contents without its own leaf name, so
// comparing a source with the destination it was published under works even
// when the destination folder or name differs. Children are hashed in sorted
// byte order with their names. Empty means part of the entry could not be read.
inline void addFingerprintField(QCryptographicHash &hash, const QByteArray &bytes)
{
    hash.addData(QByteArray::number(bytes.size()));
    hash.addData(":");
    hash.addData(bytes);
}

inline QByteArray treeFingerprint(const QByteArray &entryPath)
{
    struct stat info;
    if (::lstat(entryPath.constData(), &info) != 0)
        return QByteArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (S_ISREG(info.st_mode)) {
        const QByteArray bytes = digestFile(entryPath);
        if (bytes.size() != 32)
            return QByteArray();
        hash.addData("F", 1);
        addFingerprintField(hash, bytes);
        return hash.result();
    }
    if (S_ISLNK(info.st_mode)) {
        QByteArray target(4096, '\0');
        const ssize_t length = ::readlink(entryPath.constData(), target.data(), size_t(target.size()));
        if (length < 0 || length >= target.size())
            return QByteArray();
        target.truncate(int(length));
        hash.addData("L", 1);
        addFingerprintField(hash, target);
        return hash.result();
    }
    if (S_ISDIR(info.st_mode)) {
        DIR *handle = ::opendir(entryPath.constData());
        if (!handle)
            return QByteArray();
        std::vector<QByteArray> names;
        while (const dirent *item = ::readdir(handle)) {
            const char *name = item->d_name;
            if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
                continue;
            names.push_back(QByteArray(name));
        }
        ::closedir(handle);
        std::sort(names.begin(), names.end());
        hash.addData("D", 1);
        for (const QByteArray &name : names) {
            const QByteArray childDigest = treeFingerprint(path(entryPath, name));
            if (childDigest.size() != 32)
                return QByteArray();
            addFingerprintField(hash, name);
            addFingerprintField(hash, childDigest);
        }
        return hash.result();
    }
    hash.addData("O", 1);
    addFingerprintField(hash, QByteArray::number(quint64(info.st_mode)));
    return hash.result();
}

} // namespace detail

// Copy, verify, and only then remove the original. A failed removal says so;
// the verified copy stays, so the data exists in both places. Before the
// original is removed, both the published entry and the source are fingerprinted
// again by their exact bytes; a destination replaced or changed after publishing,
// or a source changed after publishing, keeps the original.
inline bool moveEntry(const QByteArray &source, const QByteArray &destination,
                      const FileOps::Progress &progress, QString *error,
                      QByteArray *digest = nullptr, bool replaceExisting = false)
{
    if (sameEntry(source, destination) && detail::existsBytes(source))
        return true;
    const QByteArray before = detail::treeFingerprint(source);
    if (before.size() != 32) {
        if (error)
            *error = QObject::tr("Could not read %1 for the move").arg(detail::leafDisplay(source));
        return false;
    }
    if (!copyEntry(source, destination, progress, error, digest, replaceExisting))
        return false;

    // The copy verified the bytes it read. This proves the entry that now sits
    // at the destination is still the one that was copied, and the source has
    // not changed since it was read, before anything is deleted.
    const QByteArray delivered = detail::treeFingerprint(destination);
    if (delivered.size() != 32 || delivered != before) {
        if (error)
            *error = QObject::tr("%1 was not copied whole to %2, so the original stayed")
                         .arg(detail::leafDisplay(source), detail::leafDisplay(destination));
        return false;
    }
    const QByteArray current = detail::treeFingerprint(source);
    if (current.size() != 32 || current != before) {
        if (error)
            *error = QObject::tr("%1 changed while it was being moved; the original was kept.")
                         .arg(detail::leafDisplay(source));
        return false;
    }

    QString removeError;
    if (!removeTree(source, &removeError)) {
        if (error) {
            *error = QObject::tr("%1 was copied to %2, but the original stayed: %3")
                         .arg(detail::leafDisplay(source), detail::leafDisplay(destination),
                              removeError);
        }
        return false;
    }
    return true;
}

// Moves one entry into the trash folder at `trashBase` (which holds `files` and
// `info`, the freedesktop layout), writing the record that says where it came
// from. A rename when the trash is on the same filesystem, a verified copy when
// it is not; the file goes back to where it was if the record cannot be written.
inline bool trash(const QByteArray &source, const QByteArray &trashBase, QString *error,
                  QByteArray *storedName = nullptr,
                  const QByteArray &trashTopDir = QByteArray())
{
    const QByteArray files = path(trashBase, QByteArrayLiteral("files"));
    const QByteArray info = path(trashBase, QByteArrayLiteral("info"));
    if (::mkdir(trashBase.constData(), 0700) != 0 && errno != EEXIST) {
        if (error)
            *error = QObject::tr("Could not create the trash folder");
        return false;
    }
    if ((::mkdir(files.constData(), 0700) != 0 && errno != EEXIST)
        || (::mkdir(info.constData(), 0700) != 0 && errno != EEXIST)) {
        if (error)
            *error = QObject::tr("Could not create the trash folder");
        return false;
    }

    QByteArray stored;
    const FileOps::Progress noProgress;
    int lastError = 0;
    for (int attempt = 0; attempt < 10000; ++attempt) {
        const QByteArray candidate
            = "listista-" + QByteArray::number(QDateTime::currentMSecsSinceEpoch()) + '-'
            + QByteArray::number(attempt);
        const QByteArray candidatePath = path(files, candidate);
        int renameError = 0;
        if (NoReplace::rename(source, candidatePath, &renameError)) {
            stored = candidate;
            break;
        }
        if (renameError == EXDEV) {
            // Another filesystem: the copy is verified and the original is only
            // removed after that, exactly like a move.
            if (!moveEntry(source, candidatePath, noProgress, error))
                return false;
            stored = candidate;
            break;
        }
        if (renameError != EEXIST) {
            lastError = renameError;
            break;
        }
    }
    if (stored.isEmpty()) {
        if (error) {
            *error = lastError
                ? QObject::tr("Could not move %1 to the trash: %2")
                      .arg(detail::leafDisplay(source),
                           QString::fromLocal8Bit(::strerror(lastError)))
                : QObject::tr("Could not find a free name in the trash");
        }
        return false;
    }

    const QByteArray storedPath = path(files, stored);

    // A per-volume trash records the path relative to the volume root, as the
    // freedesktop specification asks. The home trash records it absolute.
    QByteArray recorded = source;
    if (!trashTopDir.isEmpty()) {
        QByteArray prefix = trashTopDir;
        if (!prefix.endsWith('/'))
            prefix.append('/');
        if (recorded.startsWith(prefix))
            recorded = recorded.mid(prefix.size());
    }

    const QByteArray record = "[Trash Info]\nPath=" + detail::percentEncodedPath(recorded)
        + "\nDeletionDate="
        + QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8() + '\n';
    const QByteArray infoPath = path(info, stored + QByteArrayLiteral(".trashinfo"));
    const int descriptor = ::open(infoPath.constData(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0 || !detail::writeFully(descriptor, record.constData(), record.size())
        || ::fsync(descriptor) != 0) {
        if (descriptor >= 0)
            ::close(descriptor);
        ::rename(storedPath.constData(), source.constData());
        if (error)
            *error = QObject::tr("Could not record where %1 came from, so it was put back")
                         .arg(detail::leafDisplay(source));
        return false;
    }
    ::close(descriptor);
    if (storedName)
        *storedName = stored;
    return true;
}

// Puts a trashed entry back under the exact bytes its .trashinfo recorded. A
// lossy text path would create a second file with replacement characters in
// its name and leave the real one in the trash, so the record is decoded as
// bytes and the entry is moved (and verified) by them. A name that is already
// taken gets the same " (2)" suffix the ordinary restore uses, and is never
// overwritten.
inline bool restoreFromTrash(const QByteArray &trashBase, const QByteArray &storedName,
                             QString *error, QByteArray *restoredPath = nullptr,
                             const QByteArray &trashTopDir = QByteArray())
{
    const QByteArray infoPath
        = path(path(trashBase, QByteArrayLiteral("info")),
               storedName + QByteArrayLiteral(".trashinfo"));

    QByteArray record;
    {
        const int descriptor = ::open(infoPath.constData(), O_RDONLY);
        if (descriptor < 0) {
            if (error)
                *error = QObject::tr("The trash record for %1 is missing").arg(display(storedName));
            return false;
        }
        char buffer[8192];
        for (;;) {
            const ssize_t got = ::read(descriptor, buffer, sizeof buffer);
            if (got <= 0)
                break;
            record.append(buffer, int(got));
        }
        ::close(descriptor);
    }

    QByteArray original;
    for (const QByteArray &line : record.split('\n')) {
        if (line.startsWith(QByteArrayLiteral("Path="))) {
            original = QByteArray::fromPercentEncoding(line.mid(5));
            break;
        }
    }
    if (original.isEmpty()) {
        if (error)
            *error = QObject::tr("The trash record for %1 has no original path")
                         .arg(display(storedName));
        return false;
    }
    if (!trashTopDir.isEmpty() && !original.startsWith('/')) {
        QByteArray top = trashTopDir;
        while (top.endsWith('/'))
            top.chop(1);
        original = top + '/' + original;
    }

    QByteArray destination = original;
    if (detail::existsBytes(destination)) {
        const int slash = original.lastIndexOf('/');
        const QByteArray parent = slash < 0 ? QByteArray() : original.left(slash + 1);
        const QByteArray leaf = slash < 0 ? original : original.mid(slash + 1);
        const int dot = leaf.lastIndexOf('.');
        const QByteArray stem = dot > 0 ? leaf.left(dot) : leaf;
        const QByteArray suffix = dot > 0 ? leaf.mid(dot) : QByteArray();
        for (quint64 i = 2; i < 1000000000ULL && destination == original; ++i) {
            const QByteArray candidate = parent + stem + " (" + QByteArray::number(i) + ')'
                + suffix;
            if (!detail::existsBytes(candidate))
                destination = candidate;
        }
        if (destination == original) {
            if (error)
                *error = QObject::tr("There is no free name to restore %1 to")
                             .arg(display(leaf));
            return false;
        }
    }

    if (!detail::makeDirs(detail::parentPath(destination))) {
        if (error)
            *error = QObject::tr("Could not create the folder to restore %1 into")
                         .arg(detail::leafDisplay(destination));
        return false;
    }

    QString moveError;
    if (!moveEntry(path(path(trashBase, QByteArrayLiteral("files")), storedName), destination,
                   FileOps::Progress(), &moveError))
    {
        if (error)
            *error = moveError.isEmpty()
                ? QObject::tr("Could not restore %1").arg(detail::leafDisplay(destination))
                : moveError;
        return false;
    }

    ::unlink(infoPath.constData());
    if (restoredPath)
        *restoredPath = destination;
    return true;
}

// What a command that still needs a QString path says, so the user is never
// told a file that is there does not exist.
inline QString unsupported(const QString &name, const QString &operation)
{
    return QObject::tr("%1 has a name that is not valid UTF-8; %2 is not supported for it.")
        .arg(name, operation);
}

#else // Q_OS_UNIX

inline bool isLossy(const QByteArray &raw)
{
    Q_UNUSED(raw)
    return false;
}

inline QString display(const QByteArray &raw)
{
    return QFile::decodeName(raw);
}

namespace detail {
inline QByteArray parentPath(const QByteArray &target)
{
    const int slash = target.lastIndexOf('/');
    if (slash < 0)
        return QByteArray(".");
    if (slash == 0)
        return QByteArray("/");
    return target.left(slash);
}

inline QString leafDisplay(const QByteArray &path)
{
    const int slash = path.lastIndexOf('/');
    return display(slash < 0 ? path : path.mid(slash + 1));
}
} // namespace detail

inline QByteArray path(const QByteArray &parent, const QByteArray &rawName)
{
    return parent + '/' + rawName;
}

inline bool removeTree(const QByteArray &target, QString *error, int *removedFiles = nullptr)
{
    Q_UNUSED(target)
    Q_UNUSED(removedFiles)
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline bool renameEntry(const QByteArray &source, const QByteArray &destination, QString *error)
{
    // Ordinary undo calls this on every platform. The bytes are the local
    // encoding QFile::encodeName gave, so an ordinary path renames with the
    // same exclusive call the Unix branch uses.
    int renameError = 0;
    if (NoReplace::rename(source, destination, &renameError))
        return true;
    if (error) {
        if (renameError == EEXIST || renameError == ENOTEMPTY)
            *error = QObject::tr("%1 already exists").arg(detail::leafDisplay(destination));
        else
            *error = QObject::tr("Could not rename %1: %2")
                         .arg(detail::leafDisplay(source),
                              QString::fromLocal8Bit(::strerror(renameError)));
    }
    return false;
}

inline bool rename(const QByteArray &target, const QString &newName, QByteArray *newPath,
                   QString *error)
{
    Q_UNUSED(target)
    Q_UNUSED(newName)
    Q_UNUSED(newPath)
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline QUrl fileUrl(const QByteArray &path)
{
    return QUrl::fromLocalFile(QFile::decodeName(path));
}

inline bool sameEntry(const QByteArray &a, const QByteArray &b)
{
    return a == b;
}

inline bool copyEntry(const QByteArray &source, const QByteArray &destination,
                      const FileOps::Progress &progress, QString *error,
                      QByteArray *digest = nullptr, bool replaceExisting = false)
{
    Q_UNUSED(source)
    Q_UNUSED(destination)
    Q_UNUSED(progress)
    Q_UNUSED(replaceExisting)
    if (digest)
        digest->clear();
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline bool moveEntry(const QByteArray &source, const QByteArray &destination,
                      const FileOps::Progress &progress, QString *error,
                      QByteArray *digest = nullptr, bool replaceExisting = false)
{
    Q_UNUSED(source)
    Q_UNUSED(destination)
    Q_UNUSED(progress)
    Q_UNUSED(replaceExisting)
    if (digest)
        digest->clear();
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline bool exists(const QByteArray &path)
{
    Q_UNUSED(path)
    return false;
}

inline QByteArray uniqueName(const QByteArray &dir, const QByteArray &name)
{
    Q_UNUSED(dir)
    return name;
}

inline QByteArray fileDigest(const QByteArray &path)
{
    Q_UNUSED(path)
    return QByteArray();
}

inline QByteArray encodePath(const QByteArray &path)
{
    return path;
}

inline QByteArray decodePath(const QByteArray &encoded)
{
    return encoded;
}

// The same leaf check the Unix build uses; no name here can be a byte-only one,
// so the payload path never reaches it, but the rule must compile everywhere.
inline bool isPlainName(const QByteArray &name)
{
    return !name.isEmpty() && name != QByteArrayLiteral(".") && name != QByteArrayLiteral("..")
        && !name.contains('/') && !name.contains('\0');
}

inline bool destinationAcceptsName(const QByteArray &dir, const QByteArray &name)
{
    Q_UNUSED(dir)
    Q_UNUSED(name)
    return false;
}

inline bool trash(const QByteArray &source, const QByteArray &trashBase, QString *error,
                  QByteArray *storedName = nullptr,
                  const QByteArray &trashTopDir = QByteArray())
{
    Q_UNUSED(source)
    Q_UNUSED(trashBase)
    Q_UNUSED(trashTopDir)
    if (storedName)
        storedName->clear();
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline bool restoreFromTrash(const QByteArray &trashBase, const QByteArray &storedName,
                             QString *error, QByteArray *restoredPath = nullptr,
                             const QByteArray &trashTopDir = QByteArray())
{
    Q_UNUSED(trashBase)
    Q_UNUSED(storedName)
    Q_UNUSED(trashTopDir)
    if (restoredPath)
        restoredPath->clear();
    if (error)
        *error = QObject::tr("Names that are not valid UTF-8 can only be handled on Unix.");
    return false;
}

inline QString unsupported(const QString &name, const QString &operation)
{
    return QObject::tr("%1 has a name that is not valid UTF-8; %2 is not supported for it.")
        .arg(name, operation);
}

#endif // Q_OS_UNIX

} // namespace RawName
