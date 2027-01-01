#include "searchscan.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QRegularExpression>

#include <QVector>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "pathsafety.h"
#include "rawwalk.h"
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
    QByteArray rawFullPath;
    bool isDir = false;
    bool isSymLink = false;
    bool hasMetadata = false;
    qint64 size = 0;
    QDateTime modified;
};

ChildEntry fromItem(const RawWalk::Item &item)
{
    ChildEntry child;
    child.name = item.name;
    child.rawFullPath = item.rawFullPath;
    child.isDir = item.isDir;
    child.isSymLink = item.isSymLink;
    child.hasMetadata = item.hasMetadata;
    child.size = item.size;
    child.modified = item.modified;
    return child;
}

// Fills `children` with one folder's entries, in the order the filesystem
// returns them. Returns false when the folder cannot be read, so the caller can
// report it instead of showing an empty result.
bool readChildren(const QByteArray &dirRaw, bool includeHidden, QVector<ChildEntry> *children)
{
    children->clear();
    // The shared raw walker reads the names with raw readdir bytes on Unix and
    // uses Qt's listing on Windows. No contents are read and, on Unix, no stat
    // is done for an ordinary file or folder.
    QVector<RawWalk::Item> items;
    if (!RawWalk::readFolderBytes(dirRaw, includeHidden, false, &items))
        return false;
    children->reserve(items.size());
    for (const RawWalk::Item &item : items)
        children->append(fromItem(item));
    return true;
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
        Q_UNUSED(path)
        // Stat by the exact bytes so a name that is not valid UTF-8 is read
        // too. A folder has no file size for a search filter: using its
        // directory entry's st_size made size filters depend on the platform.
        const RawWalk::Stat info = RawWalk::statPath(child.rawFullPath);
        size = child.isDir ? 0 : (info.ok ? info.size : 0);
        modified = info.modified;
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

// Compiles a glob or regular expression once. Both the matcher and the
// pre-scan validation use this, so they cannot disagree about a pattern.
// A glob covers the whole name; a regular expression may match any part. Both
// ignore case, like the plain substring search.
bool compileNamePattern(SearchScan::Query::NameMatch mode, const QString &pattern,
                        QRegularExpression *expression, QString *error)
{
    if (mode == SearchScan::Query::NameMatch::Contains || pattern.isEmpty())
        return true;
    QString regexPattern;
    const QString label = mode == SearchScan::Query::NameMatch::Glob
        ? QObject::tr("glob pattern")
        : QObject::tr("regular expression");
    if (mode == SearchScan::Query::NameMatch::Glob) {
        // wildcardToRegularExpression keeps `*`, `?` and `[...]` and rejects
        // nothing: an unclosed `[` becomes an invalid expression, which is
        // reported instead of silently matching no files. The anchors make a
        // glob match the whole file name, not a part of it.
        const QString converted
            = QRegularExpression::wildcardToRegularExpression(pattern);
        regexPattern = QStringLiteral("\\A(?:%1)\\z").arg(converted);
    } else {
        regexPattern = pattern;
    }
    *expression = QRegularExpression(regexPattern, QRegularExpression::CaseInsensitiveOption);
    if (expression->isValid())
        return true;
    if (error) {
        *error = QObject::tr("The %1 is not valid: %2")
                     .arg(label, expression->errorString());
    }
    return false;
}

// One compiled name rule, built once per scan so a pattern is not compiled for
// every entry. All modes ignore case, like the plain substring search did.
struct NameMatcher
{
    SearchScan::Query::NameMatch mode = SearchScan::Query::NameMatch::Contains;
    QString needle;
    QRegularExpression regex;

    explicit NameMatcher(const SearchScan::Query &query)
        : mode(query.nameMatch), needle(query.nameContains)
    {
        if (needle.isEmpty()) {
            mode = SearchScan::Query::NameMatch::Contains;
            return;
        }
        if (mode == SearchScan::Query::NameMatch::Glob
            || mode == SearchScan::Query::NameMatch::Regex) {
            compileNamePattern(mode, needle, &regex, nullptr);
        }
    }

    bool matches(const QString &name) const
    {
        if (needle.isEmpty())
            return true;
        if (mode == SearchScan::Query::NameMatch::Contains)
            return name.contains(needle, Qt::CaseInsensitive);
        return regex.isValid() && regex.match(name).hasMatch();
    }
};

bool contentMatchesImpl(const QString &displayPath, const QByteArray &rawPath,
                        const QString &needle, qint64 maxBytes, QString *error)
{
    if (needle.isEmpty())
        return false;

    const RawWalk::Stat info = RawWalk::statPath(rawPath);
    if (!info.isFile || info.isSymLink) {
        // A path that is not there, or not a regular file, cannot be read.
        // Report it as such instead of failing silently, so callers can tell
        // "not found" apart from "binary".
        if (error && !info.ok)
            *error = QObject::tr("Could not read %1").arg(displayPath);
        return false;
    }
    if (maxBytes > 0 && info.size > maxBytes)
        return false;

    QByteArray data;
#if defined(Q_OS_UNIX)
    const int descriptor = ::open(rawPath.constData(), O_RDONLY);
    if (descriptor < 0) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(displayPath);
        return false;
    }
    char buffer[16384];
    for (;;) {
        const ssize_t got = ::read(descriptor, buffer, sizeof buffer);
        if (got < 0) {
            ::close(descriptor);
            if (error)
                *error = QObject::tr("Could not read %1").arg(displayPath);
            return false;
        }
        if (got == 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(descriptor);
#else
    QFile file(QFile::decodeName(rawPath));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(displayPath);
        return false;
    }
    data = file.readAll();
    file.close();
    if (file.error() != QFile::NoError) {
        if (error)
            *error = QObject::tr("Could not read %1").arg(displayPath);
        return false;
    }
#endif

    // Binary detection covers the first 8 KB only, as documented: a NUL byte
    // there makes the file binary, and no error is reported for it.
    const QByteArray head = data.size() > 8192 ? data.left(8192) : data;
    if (isBinary(head))
        return false;

    return QString::fromUtf8(data).contains(needle, Qt::CaseInsensitive);
}

} // namespace

namespace SearchScan {

bool contentMatches(const QString &path, const QString &needle, qint64 maxBytes, QString *error)
{
    return contentMatchesImpl(path, QFile::encodeName(path), needle, maxBytes, error);
}

bool validateNamePattern(const Query &query, QString *error)
{
    QRegularExpression expression;
    return compileNamePattern(query.nameMatch, query.nameContains, &expression, error);
}

Result run(const QString &root, const Query &query, const Callbacks &callbacks)
{
    Result result;
    const NameMatcher nameMatcher(query);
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

    // Metadata is read only for entries that matched, not for the whole tree,
    // and it is kept with the match so the result list does not stat again on
    // the UI thread. A folder has no file size: its size stays -1.
    const auto appendLocalMatch = [&](const QString &path, const QByteArray &rawPath,
                                      const ChildEntry &child, bool isDir) {
        result.matches.append(path);
        result.rawMatches.append(rawPath);
        result.matchIsDir.append(isDir);
        qint64 size = -1;
        QDateTime modified;
        if (child.hasMetadata) {
            if (!isDir)
                size = child.size;
            modified = child.modified;
        } else {
            const RawWalk::Stat info = RawWalk::statPath(rawPath);
            if (info.ok) {
                if (!isDir && info.isFile)
                    size = info.size;
                modified = info.modified;
            }
        }
        result.matchSizes.append(size);
        result.matchModified.append(modified);
    };

    std::function<void(const QString &, const QByteArray &)> scan
        = [&](const QString &dirPath, const QByteArray &rawDir) {
        if (stopped())
            return;

        QVector<ChildEntry> children;
        if (!readChildren(rawDir, query.includeHidden, &children)) {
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
            const QByteArray rawPath = child.rawFullPath.isEmpty()
                ? QFile::encodeName(path)
                : child.rawFullPath;
            if (callbacks.current)
                callbacks.current(path);

            // A symlinked folder is never followed: it could loop, and its
            // contents belong to another place in the tree. It is not listed
            // as a match either, as before.
            if (child.isDir) {
                if (child.isSymLink)
                    continue;

                if (query.includeFolders && filtersPass(query, child, path)
                    && nameMatcher.matches(child.name)) {
                    appendLocalMatch(path, rawPath, child, true);
                    if (callbacks.matched)
                        callbacks.matched(int(result.matches.size()));
                    if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                        result.truncated = true;
                        return;
                    }
                }
                scan(path, rawPath);
                continue;
            }

            if (!filtersPass(query, child, path))
                continue;

            bool matched = nameMatcher.matches(child.name);

            // Content search is an extra way to match, never a replacement for
            // a name match: a file whose name matches is listed even when its
            // content is binary. It uses the plain text of the name field, so
            // it is not mixed with a glob or regular expression.
            if (!matched && query.searchContents
                && query.nameMatch == Query::NameMatch::Contains
                && !query.nameContains.isEmpty()) {
                // Count a file only when contentMatches will actually read it:
                // a file that is too large, missing or not a regular file is
                // rejected before any read, so counting it would overstate how
                // much work the search did.
                const RawWalk::Stat contentInfo = RawWalk::statPath(rawPath);
                const bool willRead = contentInfo.ok && contentInfo.isFile
                    && !contentInfo.isSymLink
                    && (query.maxContentBytes <= 0
                        || contentInfo.size <= query.maxContentBytes);
                if (willRead)
                    ++result.contentFilesRead;
                matched = contentMatchesImpl(path, rawPath, query.nameContains,
                                             query.maxContentBytes, nullptr);
            }

            if (!matched)
                continue;

            appendLocalMatch(path, rawPath, child, false);
            if (callbacks.matched)
                callbacks.matched(int(result.matches.size()));
            if (maximumResults > 0 && result.matches.size() >= maximumResults) {
                result.truncated = true;
                return;
            }
        }
    };

    scan(root, QFile::encodeName(root));
    return result;
}

Result runVfs(const QString &rootUri, const Query &query, const Callbacks &callbacks)
{
    Result result;
    const NameMatcher nameMatcher(query);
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

    const auto appendVfsMatch = [&](const QString &child, const Entry &entry) {
        result.matches.append(child);
        result.rawMatches.append(QByteArray());
        result.matchIsDir.append(entry.isDir);
        result.matchSizes.append(entry.isDir || !entry.hasSize ? -1 : entry.size);
        result.matchModified.append(entry.modified);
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
                    && nameMatcher.matches(entry.name)) {
                    appendVfsMatch(child, entry);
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
                || !nameMatcher.matches(entry.name)) {
                continue;
            }

            appendVfsMatch(child, entry);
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
        QStringList shown;
        for (const QString &folder : result.unreadableFolders.mid(0, 3))
            shown.append(VfsUri::redactCredentials(folder));
        text += QLatin1Char('\n')
            + QObject::tr("%1 folder(s) could not be read, so the list may be incomplete: %2")
                  .arg(result.unreadableFolders.size())
                  .arg(shown.join(QStringLiteral(", ")));
    }
    return text;
}

} // namespace SearchScan
