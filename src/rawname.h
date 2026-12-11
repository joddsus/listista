#pragma once

#include <QByteArray>
#include <QFile>
#include <QObject>
#include <QString>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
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
inline int utf8Length(const QByteArray &raw, int at)
{
    const uchar lead = uchar(raw.at(at));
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

    if (at + length > raw.size())
        return 0;
    for (int i = 1; i < length; ++i) {
        const uchar next = uchar(raw.at(at + i));
        if ((next & 0xC0) != 0x80)
            return 0;
        code = (code << 6) | (next & 0x3F);
    }

    static const uint minimum[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (code < minimum[length] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
        return 0;
    return length;
}

} // namespace detail

// True when every byte is part of a well-formed UTF-8 sequence.
inline bool isValidUtf8(const QByteArray &raw)
{
    for (int i = 0; i < raw.size();) {
        const int length = detail::utf8Length(raw, i);
        if (length <= 0)
            return false;
        i += length;
    }
    return true;
}

// True when the system codec is UTF-8, which is what every desktop Unix uses
// and what macOS forces. The answer is taken from the codec itself: one accented
// letter must encode to its two UTF-8 bytes. Asking the codec for its name is
// not enough, because Qt reports some UTF-8 locales without one.
inline bool localeIsUtf8()
{
    static const bool utf8
        = QFile::encodeName(QString(QChar(0x00E9))) == QByteArrayLiteral("\xc3\xa9");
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
// pays no second decode.
inline bool isLossy(const QByteArray &raw, const QString &decoded)
{
    if (raw.isEmpty())
        return false;
    if (localeIsUtf8())
        return !isValidUtf8(raw);
    return QFile::encodeName(decoded) != raw;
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

    struct stat info;
    if (::lstat(renamed.constData(), &info) == 0) {
        struct stat source;
        const bool same = ::lstat(target.constData(), &source) == 0
            && source.st_dev == info.st_dev && source.st_ino == info.st_ino;
        if (!same) {
            if (error)
                *error = QObject::tr("%1 already exists").arg(newName);
            return false;
        }
    }

    if (::rename(target.constData(), renamed.constData()) != 0) {
        if (error)
            *error = QObject::tr("Could not rename %1").arg(detail::leafDisplay(target));
        return false;
    }

    if (newPath)
        *newPath = renamed;
    return true;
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

#endif // Q_OS_UNIX

} // namespace RawName
