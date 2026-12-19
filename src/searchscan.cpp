#include "searchscan.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <QVector>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <sys/stat.h>
#endif

#include "pathsafety.h"
#include "vfs.h"

namespace {

// One entry as the directory read gives it: the name always, and the kind
// whenever the filesystem reports it without a stat. Metadata (size, date) is
// only read when the query actually filters on it. A name search over a
// 20,000-file tree used to stat every entry through QFileInfo and sort every
// folder; measured against `find -name` that was 194 ms against 26 ms.
struct ChildEntry
{
    QString name;
    bool isDir = false;
    bool isSymLink = false;
    bool hasMetadata = false;
    qint64 size = 0;
    QDateTime modified;
};

// Fills `children` with one folder's entries, in the order the filesystem
// returns them. Returns false when the folder cannot be read, so the caller can
// report it instead of showing an empty result.
bool readChildren(const QString &dirPath, bool includeHidden, QVector<ChildEntry> *children)
{
    children->clear();
#if defined(Q_OS_UNIX)
    const QByteArray root = QFile::encodeName(dirPath);
    DIR *handle = ::opendir(root.constData());
    if (!handle)
        return false;
    while (const dirent *item = ::readdir(handle)) {
        const char *raw = item->d_name;
        // QDir always leaves out the two dot entries.
        if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0')))
            continue;
        // On Unix Qt's Hidden filter means a name that starts with a dot.
        if (!includeHidden && raw[0] == '.')
            continue;

        ChildEntry child;
        child.name = QFile::decodeName(raw);

        // d_type is the file's kind straight from the directory read: no stat
        // for an ordinary file or folder. A link still needs the target's kind,
        // because a link to a folder is neither listed nor walked, and a
        // filesystem that reports DT_UNKNOWN needs a stat to say anything.
        switch (item->d_type) {
        case DT_DIR:
            child.isDir = true;
            break;
        case DT_REG:
            break;
        case DT_LNK: {
            child.isSymLink = true;
            QByteArray full = root;
            if (!full.endsWith('/'))
                full += '/';
            full += raw;
            struct stat target;
            child.isDir = ::stat(full.constData(), &target) == 0 && S_ISDIR(target.st_mode);
            break;
        }
        default: {
            QByteArray full = root;
            if (!full.endsWith('/'))
                full += '/';
            full += raw;
            struct stat info;
            if (::lstat(full.constData(), &info) == 0) {
                child.isSymLink = S_ISLNK(info.st_mode);
                child.isDir = S_ISDIR(info.st_mode);
                if (child.isSymLink) {
                    struct stat target;
                    child.isDir = ::stat(full.constData(), &target) == 0
                        && S_ISDIR(target.st_mode);
                }
            }
            break;
        }
        }
        children->append(child);
    }
    ::closedir(handle);
    return true;
#else
    QDir dir(dirPath);
    if (!dir.isReadable())
        return false;

    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
    if (includeHidden)
        filters |= QDir::Hidden;

    // Qt reads the name and the attributes of every entry in the same directory
    // call on Windows, so its metadata comes for free here.
    const QFileInfoList entries = dir.entryInfoList(filters, QDir::Name);
    children->reserve(entries.size());
    for (const QFileInfo &info : entries) {
        ChildEntry child;
        child.name = info.fileName();
        child.isDir = info.isDir();
        child.isSymLink = info.isSymLink();
        child.hasMetadata = true;
        child.size = child.isDir ? 0 : info.size();
        child.modified = info.lastModified();
        children->append(child);
    }
    return true;
#endif
}

// True when the query rejects the entry on its extension, size or date. A
// query with none of those filters is answered from the name alone, which is
// what keeps a plain name search free of stats.
namespace {
// The extension a name is grouped by, or an empty string when it has none.
// A leading dot marks a hidden file rather than an extension, and a trailing
// dot leaves nothing after it, so neither counts as a type. This matches
// SortState::typeKey, which the listing uses for "Sort by Type".
QString fileExtension(const QString &name)
{
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot == name.size() - 1)
        return QString();
    return name.mid(dot + 1).toLower();
}
} // namespace

bool filtersPass(const SearchScan::Query &query, const ChildEntry &child, const QString &path)
{
    if (!query.extension.isEmpty()) {
        QString wanted = query.extension.toLower();
        if (wanted.startsWith(QLatin1Char('.')))
            wanted.remove(0, 1);
        if (fileExtension(child.name) != wanted)
            return false;
    }
    if (query.minBytes <= 0 && query.maxBytes < 0 && !query.modifiedAfter.isValid())
        return true;

    qint64 size = child.size;
    QDateTime modified = child.modified;
    if (!child.hasMetadata) {
        const QFileInfo info(path);
        // A folder has no file size for a search filter. On Unix its directory
        // entry has a non-zero st_size, while the Windows reader reports zero;
        // using that number made size filters include or exclude folders by
        // platform instead of by their contents.
        size = child.isDir ? 0 : info.size();
        modified = info.lastModified();
    }
    if (query.minBytes > 0 && size < query.minBytes)
        return false;
    if (query.maxBytes >= 0 && size > query.maxBytes)
        return false;
    if (query.modifiedAfter.isValid() && modified < query.modifiedAfter)
        return false;
    return true;
}

bool isBinary(const QByteArray &head)
{
    return head.contains('\0');
}

bool matchesFilters(const SearchScan::Query &query, const QString &name, qint64 size,
                    const QDateTime &modified)
{
    if (!query.extension.isEmpty()) {
        QString wanted = query.extension.toLower();
        if (wanted.startsWith(QLatin1Char('.')))
            wanted.remove(0, 1);
        if (fileExtension(name) != wanted)
            return false;
    }
    if (query.minBytes > 0 && size < query.minBytes)
        return false;
    if (query.maxBytes >= 0 && size > query.maxBytes)
        return false;
    if (query.modifiedAfter.isValid() && modified < query.modifiedAfter)
        return false;
    return true;
}

bool matchesName(const SearchScan::Query &query, const QString &name)
{
    return query.nameContains.isEmpty()
        || name.contains(query.nameContains, Qt::CaseInsensitive);
}

} // namespace

namespace SearchScan {

bool contentMatches(const QString &path, const QString &needle, qint64 maxBytes, QString *error)
{
    if (needle.isEmpty())
        return false;

    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink()) {
        // A path that is not there, or not a regular file, cannot be read.
        // Report it as such instead of failing silently, so callers can tell
        // "not found" apart from "binary".
        if (error && !info.exists())
            *error = QObject::tr("Could not read %1").arg(path);
        return false;
    }
    if (maxBytes > 0 && info.size() > maxBytes)
        return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(path);
        return false;
    }
    const QByteArray data = file.readAll();
    file.close();
    if (file.error() != QFile::NoError) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(path);
        return false;
    }

    // Binary detection covers the first 8 KB only, as documented: a NUL byte
    // there makes the file binary, and no error is reported for it.
    const QByteArray head = data.size() > 8192 ? data.left(8192) : data;
    if (isBinary(head))
        return false;

    return QString::fromUtf8(data).contains(needle, Qt::CaseInsensitive);
}

Result run(const QString &root, const Query &query, const Callbacks &callbacks)
{
    Result result;
    const int maximumResults = query.maximumResults > 0 ? query.maximumResults : 0;

    const auto stopped = [&]() {
        if (result.cancelled || result.truncated)
            return true;
        if (callbacks.cancelled && callbacks.cancelled()) {
            result.cancelled = true;
            return true;
        }
        return false;
    };

    std::function<void(const QString &)> scan = [&](const QString &dirPath) {
        if (stopped())
            return;

        QVector<ChildEntry> children;
        if (!readChildren(dirPath, query.includeHidden, &children)) {
            result.unreadableFolders.append(dirPath);
            return;
        }

        const QString base = dirPath.endsWith(QLatin1Char('/'))
            ? dirPath : dirPath + QLatin1Char('/');
        for (const ChildEntry &child : children) {
            if (stopped())
                return;

            ++result.scannedEntries;
            const QString path = base + child.name;
            if (callbacks.current)
                callbacks.current(path);

            // A symlinked folder is never followed: it could loop, and its
            // contents belong to another place in the tree. It is not listed
            // as a match either, as before.
            if (child.isDir) {
                if (child.isSymLink)
                    continue;

                if (query.includeFolders && filtersPass(query, child, path)
                    && matchesName(query, child.name)) {
                    result.matches.append(path);
                    if (callbacks.matched)
                        callbacks.matched(int(result.matches.size()));
                    if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                        result.truncated = true;
                        return;
                    }
                }
                scan(path);
                continue;
            }

            if (!filtersPass(query, child, path))
                continue;

            bool matched = matchesName(query, child.name);

            // Content search is an extra way to match, never a replacement for
            // a name match: a file whose name matches is listed even when its
            // content is binary.
            if (!matched && query.searchContents && !query.nameContains.isEmpty()) {
                // Count a file only when contentMatches will actually read it:
                // a file that is too large, missing or not a regular file is
                // rejected before any read, so counting it would overstate how
                // much work the search did.
                const QFileInfo contentInfo(path);
                const bool willRead = contentInfo.isFile() && !contentInfo.isSymLink()
                    && (query.maxContentBytes <= 0
                        || contentInfo.size() <= query.maxContentBytes);
                if (willRead)
                    ++result.contentFilesRead;
                matched = contentMatches(path, query.nameContains, query.maxContentBytes,
                                         nullptr);
            }

            if (!matched)
                continue;

            result.matches.append(path);
            if (callbacks.matched)
                callbacks.matched(int(result.matches.size()));
            if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                result.truncated = true;
                return;
            }
        }
    };

    scan(root);
    return result;
}

Result runVfs(const QString &rootUri, const Query &query, const Callbacks &callbacks)
{
    Result result;
    // Contents live on the other side of the connection and downloading every
    // file to grep it is not a search; say so instead of silently ignoring it.
    result.contentSearchSkipped = query.searchContents;

    const int maximumResults = query.maximumResults > 0 ? query.maximumResults : 0;
    const auto stopped = [&]() {
        if (result.cancelled || result.truncated)
            return true;
        if (callbacks.cancelled && callbacks.cancelled()) {
            result.cancelled = true;
            return true;
        }
        return false;
    };

    std::function<void(const QString &)> scan = [&](const QString &dirUri) {
        if (stopped())
            return;

        QVector<Entry> entries;
        QString listError;
        if (!Vfs::instance().list(dirUri, query.includeHidden, &entries, &listError)) {
            // One unreadable folder (permissions, a dropped connection) must
            // not hide the matches found elsewhere.
            result.unreadableFolders.append(dirUri);
            return;
        }

        for (const Entry &entry : entries) {
            if (stopped())
                return;
            if (!PathSafety::isSafePathComponent(entry.name))
                continue;

            ++result.scannedEntries;
            const QString child = VfsUri::childUri(dirUri, entry.name);
            if (callbacks.current)
                callbacks.current(child);

            if (entry.isDir) {
                // Same rule as the local scan: a symlinked folder is neither
                // listed nor walked. A link that points back up the tree would
                // otherwise make the scan recurse until it runs out of stack.
                if (entry.isSymLink)
                    continue;

                if (query.includeFolders
                    && matchesFilters(query, entry.name, entry.size, entry.modified)
                    && matchesName(query, entry.name)) {
                    result.matches.append(child);
                    if (callbacks.matched)
                        callbacks.matched(int(result.matches.size()));
                    if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                        result.truncated = true;
                        return;
                    }
                }
                scan(child);
                continue;
            }

            if (!matchesFilters(query, entry.name, entry.size, entry.modified)
                || !matchesName(query, entry.name)) {
                continue;
            }

            result.matches.append(child);
            if (callbacks.matched)
                callbacks.matched(int(result.matches.size()));
            if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                result.truncated = true;
                return;
            }
        }
    };

    scan(rootUri);
    return result;
}

QString summary(const Result &result)
{
    QString text;
    if (result.truncated) {
        text = QObject::tr("Showing the first %1 matches; there are more. Narrow the "
                           "search to see the rest.")
                   .arg(result.matches.size());
    } else if (result.cancelled) {
        text = QObject::tr("Search cancelled after %1 matches.").arg(result.matches.size());
    } else {
        text = QObject::tr("%1 matches").arg(result.matches.size());
    }

    if (result.contentFilesRead > 0)
        text += QLatin1Char('\n')
            + QObject::tr("%1 file(s) were read to look inside their contents.")
                  .arg(result.contentFilesRead);

    if (result.contentSearchSkipped) {
        text += QLatin1Char('\n')
            + QObject::tr("Content search reads local files only; this search matched "
                          "names, sizes and dates.");
    }

    if (!result.unreadableFolders.isEmpty()) {
        text += QLatin1Char('\n')
            + QObject::tr("%1 folder(s) could not be read, so the list may be incomplete: %2")
                  .arg(result.unreadableFolders.size())
                  .arg(result.unreadableFolders.mid(0, 3).join(QStringLiteral(", ")));
    }
    return text;
}

} // namespace SearchScan
