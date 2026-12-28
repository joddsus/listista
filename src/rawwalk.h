#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

#include "rawname.h"

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// One shared directory reader and recursive walk for the local features that
// visit folders: Flat View, folder compare, duplicate finder, batch properties,
// recovery-bin sizes, the folder preview and local search. On Unix the names
// come from raw readdir reads, so a name whose bytes are not valid UTF-8 is
// listed with its escaped display form and keeps the exact bytes in
// rawRelativePath / rawFullPath. On Windows Qt's own listing already carries
// every name, so it is used there. The walker never reads file contents.
namespace RawWalk {

struct Item
{
    QString name;                 // display leaf name
    QString relativePath;         // display path relative to the walk root
    QByteArray rawName;           // exact leaf bytes when lossy; empty otherwise
    QByteArray rawRelativePath;   // exact relative bytes when lossy; empty otherwise
    QByteArray rawFullPath;       // exact full path bytes (always filled on Unix)
    QByteArray rawLinkTarget;     // exact bytes a symlink stores
    QString linkTarget;           // display form of those bytes
    qint64 size = 0;
    // Bytes the file occupies on disk (st_blocks * 512), which is less than
    // size for a sparse file. Zero when the platform does not report it.
    qint64 allocated = 0;
    QDateTime modified;
    bool isDir = false;           // a folder, or a link to one
    bool isSymLink = false;
    bool isFile = false;          // a regular file, or a link to one
    bool unreadable = false;      // target could not be stat'ed (dangling link)
    bool hasMetadata = false;     // size and modified are valid
};

struct Options
{
    bool includeHidden = false;
    // True: stat every entry for kind, size and date. False: use the directory
    // entry's kind (d_type) on Unix and stat only links or unknown kinds, which
    // keeps a name-only search as fast as before.
    bool wantMetadata = true;
    // -1 is unlimited; 0 lists the root only.
    int maxDepth = -1;
    // 0 or less is unlimited.
    int maxEntries = 0;
};

struct Stat
{
    qint64 size = 0;
    qint64 allocated = 0;
    QDateTime modified;
    bool isDir = false;
    bool isSymLink = false;
    bool isFile = false;
    bool ok = false;
};

namespace detail {

#if defined(Q_OS_UNIX)
inline qint64 modifiedMs(const struct ::stat &st)
{
#if defined(Q_OS_MACOS)
    const qint64 nsec = qint64(st.st_mtimespec.tv_nsec);
#else
    const qint64 nsec = qint64(st.st_mtim.tv_nsec);
#endif
    return qint64(st.st_mtime) * 1000 + nsec / 1000000;
}

inline void fillLinkTarget(const QByteArray &rawFull, Item *item)
{
    QByteArray target(4096, '\0');
    const ssize_t length = ::readlink(rawFull.constData(), target.data(), size_t(target.size()));
    if (length <= 0)
        return;
    target.truncate(int(length));
    item->rawLinkTarget = target;
    item->linkTarget = RawName::display(target);
}

// Reads one folder with raw reads. Entries keep filesystem order. `ok` is
// false when the folder cannot be opened.
inline void readFolderUnix(const QByteArray &dirRaw, bool includeHidden, bool wantMetadata,
                           QVector<Item> *items, bool *ok)
{
    *ok = false;
    items->clear();
    DIR *handle = ::opendir(dirRaw.constData());
    if (!handle)
        return;

    *ok = true;
    while (const dirent *entry = ::readdir(handle)) {
        const char *raw = entry->d_name;
        if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0')))
            continue;
        if (!includeHidden && raw[0] == '.')
            continue;

        const QByteArray rawLeaf(raw);
        const QString decoded = QFile::decodeName(rawLeaf);
        const bool lossy = RawName::isLossy(rawLeaf, decoded);

        Item item;
        item.name = lossy ? RawName::display(rawLeaf) : decoded;
        if (lossy)
            item.rawName = rawLeaf;
        item.rawFullPath = RawName::path(dirRaw, rawLeaf);

        if (wantMetadata) {
            struct stat link;
            const bool linkKnown = ::lstat(item.rawFullPath.constData(), &link) == 0;
            item.isSymLink = linkKnown && S_ISLNK(link.st_mode);
            struct stat target;
            bool targetKnown = false;
            if (linkKnown) {
                target = link;
                targetKnown = true;
                if (item.isSymLink)
                    targetKnown = ::stat(item.rawFullPath.constData(), &target) == 0;
            }
            item.isDir = targetKnown && S_ISDIR(target.st_mode);
            item.isFile = targetKnown && S_ISREG(target.st_mode);
            item.size = item.isDir
                ? 0
                : (targetKnown ? qint64(target.st_size)
                               : (linkKnown ? qint64(link.st_size) : 0));
            if (item.isFile && !item.isSymLink && targetKnown)
                item.allocated = qint64(target.st_blocks) * 512;
            item.hasMetadata = true;
            item.modified = targetKnown
                ? QDateTime::fromMSecsSinceEpoch(modifiedMs(target))
                : (linkKnown ? QDateTime::fromMSecsSinceEpoch(modifiedMs(link)) : QDateTime());
            item.unreadable = !targetKnown;
            if (item.isSymLink)
                fillLinkTarget(item.rawFullPath, &item);
        } else {
            switch (entry->d_type) {
            case DT_DIR:
                item.isDir = true;
                break;
            case DT_REG:
                item.isFile = true;
                break;
            case DT_LNK: {
                item.isSymLink = true;
                struct stat target;
                if (::stat(item.rawFullPath.constData(), &target) == 0) {
                    item.isDir = S_ISDIR(target.st_mode);
                    item.isFile = S_ISREG(target.st_mode);
                } else {
                    item.unreadable = true;
                }
                break;
            }
            default: {
                struct stat info;
                if (::lstat(item.rawFullPath.constData(), &info) == 0) {
                    item.isSymLink = S_ISLNK(info.st_mode);
                    struct stat target;
                    bool targetKnown = true;
                    target = info;
                    if (item.isSymLink)
                        targetKnown = ::stat(item.rawFullPath.constData(), &target) == 0;
                    item.isDir = targetKnown && S_ISDIR(target.st_mode);
                    item.isFile = targetKnown && S_ISREG(target.st_mode);
                    item.unreadable = !targetKnown;
                } else {
                    item.unreadable = true;
                }
                break;
            }
            }
        }
        items->append(item);
    }
    ::closedir(handle);
}

inline QByteArray leafOf(const QByteArray &full, const QByteArray &dirRaw)
{
    int prefix = dirRaw.size();
    if (!dirRaw.endsWith('/'))
        ++prefix;
    return prefix <= full.size() ? full.mid(prefix) : full;
}

inline bool walkUnix(const QByteArray &dirRaw, const QString &dirDisplay, const QByteArray &relRaw,
                     const QString &relDisplay, bool ancestorLossy, const Options &options,
                     int depth, const std::function<bool(const Item &)> &visit,
                     QStringList *unreadable, int *count, bool root, QString *error)
{
    QVector<Item> raw;
    bool ok = false;
    readFolderUnix(dirRaw, options.includeHidden, options.wantMetadata, &raw, &ok);
    if (!ok) {
        if (root) {
            if (error)
                *error = QObject::tr("%1 cannot be read").arg(dirDisplay);
            return false;
        }
        if (unreadable)
            unreadable->append(relDisplay.isEmpty() ? QStringLiteral(".") : relDisplay);
        return true;
    }

    for (Item item : raw) {
        if (options.maxEntries > 0 && *count >= options.maxEntries)
            return true;

        const QByteArray leafRaw = leafOf(item.rawFullPath, dirRaw);
        const bool lossy = ancestorLossy || !item.rawName.isEmpty();
        const QByteArray childRelRaw = relRaw.isEmpty() ? leafRaw : relRaw + '/' + leafRaw;
        if (lossy) {
            item.rawRelativePath = childRelRaw;
            item.relativePath = RawName::display(childRelRaw);
        } else {
            item.rawRelativePath.clear();
            item.relativePath = relDisplay.isEmpty()
                ? item.name
                : relDisplay + QLatin1Char('/') + item.name;
        }

        if (!visit(item))
            return true;
        ++*count;

        // Descend only into a real folder. A link to a folder is one row, so a
        // link loop cannot make the walk continue forever.
        const bool canDescend = options.maxDepth < 0 || depth < options.maxDepth;
        if (item.isDir && !item.isSymLink && canDescend) {
            if (options.maxEntries > 0 && *count >= options.maxEntries)
                return true;
            if (!walkUnix(item.rawFullPath, item.relativePath, childRelRaw, item.relativePath,
                          lossy, options, depth + 1, visit, unreadable, count, false, error)) {
                return false;
            }
        }
    }
    return true;
}
#endif

#if defined(Q_OS_WIN)
inline bool readFolderWindows(const QString &dirPath, bool includeHidden, QVector<Item> *items,
                              bool *ok)
{
    *ok = false;
    items->clear();
    const QFileInfo dirInfo(dirPath);
    if (!dirInfo.isDir() || !dirInfo.isReadable())
        return false;

    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
    if (includeHidden)
        filters |= QDir::Hidden;
    const QFileInfoList infos = QDir(dirPath).entryInfoList(filters, QDir::Name);
    for (const QFileInfo &info : infos) {
        if (info.fileName() == QLatin1String(".") || info.fileName() == QLatin1String(".."))
            continue;
        Item item;
        item.name = info.fileName();
        item.rawFullPath = QFile::encodeName(info.absoluteFilePath());
        item.isDir = info.isDir();
        item.isSymLink = info.isSymLink();
        item.isFile = info.isFile();
        item.size = item.isDir ? 0 : info.size();
        item.modified = info.lastModified();
        item.unreadable = !info.exists();
        item.hasMetadata = true;
        if (item.isSymLink) {
            item.linkTarget = info.symLinkTarget();
            item.rawLinkTarget = QFile::encodeName(item.linkTarget);
        }
                items->append(item);
    }
    *ok = true;
    return true;
}

#endif

} // namespace detail

// Reads one folder without recursing. On Unix names come from raw reads; on
// Windows from Qt's listing. Returns false when the folder cannot be read.
inline bool readFolder(const QString &dirPath, bool includeHidden, bool wantMetadata,
                       QVector<Item> *items, QString *error = nullptr, int maxEntries = 0)
{
    bool ok = false;
#if defined(Q_OS_UNIX)
    detail::readFolderUnix(QFile::encodeName(dirPath), includeHidden, wantMetadata, items, &ok);
#elif defined(Q_OS_WIN)
    detail::readFolderWindows(dirPath, includeHidden, items, &ok);
#else
    Q_UNUSED(dirPath)
    Q_UNUSED(includeHidden)
    Q_UNUSED(wantMetadata)
    items->clear();
#endif
    if (!ok) {
        if (error)
            *error = QObject::tr("%1 cannot be read").arg(dirPath);
        return false;
    }
    for (Item &item : *items) {
        item.relativePath = item.name;
        item.rawRelativePath = item.rawName;
    }
    if (maxEntries > 0 && items->size() > maxEntries)
        items->resize(maxEntries);
    return true;
}

// Reads one folder given as exact bytes, for a caller that holds the raw path
// of a folder with a name that is not valid UTF-8.
inline bool readFolderBytes(const QByteArray &dirRaw, bool includeHidden, bool wantMetadata,
                            QVector<Item> *items, int maxEntries = 0)
{
    bool ok = false;
#if defined(Q_OS_UNIX)
    detail::readFolderUnix(dirRaw, includeHidden, wantMetadata, items, &ok);
#else
    return readFolder(QFile::decodeName(dirRaw), includeHidden, wantMetadata, items, nullptr,
                      maxEntries);
#endif
    if (!ok)
        return false;
    for (Item &item : *items) {
        item.relativePath = item.name;
        item.rawRelativePath = item.rawName;
    }
    if (maxEntries > 0 && items->size() > maxEntries)
        items->resize(maxEntries);
    return true;
}

// Walks `root` recursively in pre-order. `visit` returns false to stop early.
// A folder below the root that cannot be read is added to `unreadable` (in
// display form) and the walk continues; a root that cannot be read returns
// false and sets `error`.
inline bool walk(const QString &root, const Options &options,
                 const std::function<bool(const Item &)> &visit, QString *error = nullptr,
                 QStringList *unreadable = nullptr)
{
    int count = 0;
#if defined(Q_OS_UNIX)
    const QByteArray rootRaw = QFile::encodeName(root);
    return detail::walkUnix(rootRaw, root, QByteArray(), QString(), false, options, 0, visit,
                            unreadable, &count, true, error);
#else
    std::function<bool(const QString &, const QString &, int)> walkDir
        = [&](const QString &dirPath, const QString &relDisplay, int depth) {
        QVector<Item> items;
        bool ok = false;
#if defined(Q_OS_WIN)
        detail::readFolderWindows(dirPath, options.includeHidden, &items, &ok);
#else
        Q_UNUSED(dirPath)
#endif
        if (!ok) {
            if (depth == 0) {
                if (error)
                    *error = QObject::tr("%1 cannot be read").arg(dirPath);
                return false;
            }
            if (unreadable)
                unreadable->append(relDisplay.isEmpty() ? QStringLiteral(".") : relDisplay);
            return true;
        }
        for (Item item : items) {
            if (options.maxEntries > 0 && count >= options.maxEntries)
                return true;
            item.relativePath = relDisplay.isEmpty()
                ? item.name
                : relDisplay + QLatin1Char('/') + item.name;
            if (!visit(item))
                return true;
            ++count;
            const bool canDescend = options.maxDepth < 0 || depth < options.maxDepth;
            if (item.isDir && !item.isSymLink && canDescend) {
                const QString child = QDir(dirPath).filePath(item.name);
                if (!walkDir(child, item.relativePath, depth + 1))
                    return false;
            }
        }
        return true;
    };
    return walkDir(root, QString(), 0);
#endif
}

// Stats one path given as bytes. Follows a symlink for the kind and size, the
// same way QFileInfo does.
inline Stat statPath(const QByteArray &rawPath)
{
    Stat result;
#if defined(Q_OS_UNIX)
    struct stat link;
    if (::lstat(rawPath.constData(), &link) != 0)
        return result;
    result.isSymLink = S_ISLNK(link.st_mode);
    struct stat target;
    bool known = true;
    target = link;
    if (result.isSymLink)
        known = ::stat(rawPath.constData(), &target) == 0;
    if (!known)
        return result;
    result.isDir = S_ISDIR(target.st_mode);
    result.isFile = S_ISREG(target.st_mode);
    result.size = result.isDir ? 0 : qint64(target.st_size);
    if (result.isFile && !result.isSymLink)
        result.allocated = qint64(target.st_blocks) * 512;
    result.modified = QDateTime::fromMSecsSinceEpoch(detail::modifiedMs(target));
    result.ok = true;
#else
    const QFileInfo info(QFile::decodeName(rawPath));
    if (!info.exists() && !info.isSymLink())
        return result;
    result.isDir = info.isDir();
    result.isFile = info.isFile();
    result.isSymLink = info.isSymLink();
    result.size = result.isDir ? 0 : info.size();
    result.modified = info.lastModified();
    result.ok = info.exists();
#endif
    return result;
}

} // namespace RawWalk
