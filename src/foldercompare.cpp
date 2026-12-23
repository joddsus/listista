#include "foldercompare.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <algorithm>

#include "rawwalk.h"
#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

struct Node
{
    bool isDir = false;
    bool isSymLink = false;
    bool isFile = false;
    qint64 size = 0;
    QString linkTarget;
    QByteArray rawPath; // exact relative path bytes from the side's root
};

// Walks one side with the shared raw walker. A folder below the root that
// cannot be read is reported as incomplete instead of disappearing from the
// comparison, which is what QDirIterator would have done.
bool collect(const QString &root, const QString &side, const FolderCompare::Options &options,
             QHash<QString, Node> *nodes, FolderCompare::Result *result,
             const std::atomic_bool *cancel)
{
    RawWalk::Options walkOptions;
    walkOptions.includeHidden = options.includeHidden;
    walkOptions.wantMetadata = true;

    QStringList unreadable;
    int seen = 0;
    const bool walked = RawWalk::walk(
        root, walkOptions,
        [&](const RawWalk::Item &item) {
            if (cancel && cancel->load()) {
                result->cancelled = true;
                return false;
            }
            ++seen;

            Node node;
            node.isSymLink = item.isSymLink;
            node.isDir = item.isDir && !node.isSymLink;
            node.isFile = item.isFile && !node.isSymLink;
            node.size = node.isFile ? item.size : 0;
            // Sockets, FIFOs and device nodes have no content to compare and
            // no meaning in a folder comparison.
            if (!node.isDir && !node.isFile && !node.isSymLink)
                return true;

            if (node.isSymLink) {
                // A link is compared by the text it stores, relative to the
                // folder holding it. Two identical "sub/item" links under two
                // different roots are the same link, not two different paths.
                const QString target = item.linkTarget;
                const QString parent = QFileInfo(QDir(root).filePath(item.relativePath))
                                           .absolutePath();
                node.linkTarget = QDir::isAbsolutePath(target)
                    ? QDir(parent).relativeFilePath(target)
                    : QDir::cleanPath(target);
            }

            node.rawPath = item.rawRelativePath.isEmpty()
                ? QFile::encodeName(item.relativePath)
                : item.rawRelativePath;

            if (node.isDir) {
                nodes->insert(item.relativePath, node);
                return true;
            }

            // Extension filter: skip files whose suffix is not in the list.
            // Keep directories so the comparison still sees the tree shape.
            if (node.isFile && !node.isSymLink && !options.extensions.isEmpty()) {
                const QString suffix = QFileInfo(item.name).suffix().toLower();
                bool match = false;
                for (const QString &ext : options.extensions) {
                    if (ext.trimmed().toLower().remove(QChar('.')) == suffix) {
                        match = true;
                        break;
                    }
                }
                if (!match)
                    return true;
            }

            nodes->insert(item.relativePath, node);
            return true;
        },
        nullptr, &unreadable);

    if (!walked) {
        result->incomplete = true;
        result->unreadable.append(QObject::tr("%1: %2 could not be listed").arg(side, root));
    }
    for (const QString &folder : unreadable) {
        result->incomplete = true;
        result->unreadable.append(QObject::tr("%1: %2 is not readable").arg(side, folder));
    }
    return !result->cancelled;
}

// Hashes one file by its exact bytes. A name that is not valid UTF-8 has no
// QString path that reaches it, so the Unix build opens the raw path directly.
bool hashFile(const QByteArray &path, QByteArray *digest, qint64 *bytes, QString *error,
              const std::atomic_bool *cancel, bool *cancelled)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
#if defined(Q_OS_UNIX)
    const int descriptor = ::open(path.constData(), O_RDONLY);
    if (descriptor < 0) {
        *error = QObject::tr("Could not open file");
        return false;
    }
    for (;;) {
        if (cancel && cancel->load()) {
            ::close(descriptor);
            *cancelled = true;
            return false;
        }
        const ssize_t read = ::read(descriptor, buffer.data(), size_t(buffer.size()));
        if (read < 0) {
            ::close(descriptor);
            *error = QObject::tr("Could not read file");
            return false;
        }
        if (read == 0)
            break;
        hash.addData(QByteArrayView(buffer.constData(), static_cast<qsizetype>(read)));
        *bytes += read;
    }
    ::close(descriptor);
#else
    QFile file(QFile::decodeName(path));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    while (!file.atEnd()) {
        if (cancel && cancel->load()) {
            *cancelled = true;
            return false;
        }
        const qint64 read = file.read(buffer.data(), buffer.size());
        if (read < 0) {
            *error = file.errorString();
            return false;
        }
        if (read == 0)
            break;
        hash.addData(QByteArrayView(buffer.constData(), static_cast<qsizetype>(read)));
        *bytes += read;
    }
#endif
    *digest = hash.result();
    return true;
}

bool hasAncestor(const QString &path, const QSet<QString> &directories)
{
    int slash = path.indexOf(QLatin1Char('/'));
    while (slash >= 0) {
        if (directories.contains(path.left(slash)))
            return true;
        slash = path.indexOf(QLatin1Char('/'), slash + 1);
    }
    return false;
}

} // namespace

namespace FolderCompare {

Result run(const QString &leftRoot, const QString &rightRoot, const Options &options,
           const std::atomic_bool *cancel)
{
    Result result;

    const QFileInfo leftInfo(leftRoot);
    const QFileInfo rightInfo(rightRoot);
    if (!leftInfo.exists() || !leftInfo.isDir()) {
        result.error = QObject::tr("Left folder does not exist: %1").arg(leftRoot);
        return result;
    }
    if (!rightInfo.exists() || !rightInfo.isDir()) {
        result.error = QObject::tr("Right folder does not exist: %1").arg(rightRoot);
        return result;
    }
    if (!QDir(leftRoot).isReadable() || !QDir(rightRoot).isReadable()) {
        result.error = QObject::tr("Both folders must be readable to compare them.");
        return result;
    }

    // Comparing a folder with itself is a no-op, not a reason to walk it twice.
    if (!leftInfo.canonicalFilePath().isEmpty()
        && leftInfo.canonicalFilePath() == rightInfo.canonicalFilePath()) {
        return result;
    }

    QHash<QString, Node> left;
    QHash<QString, Node> right;
    if (!collect(leftRoot, QObject::tr("left"), options, &left, &result, cancel)
        || !collect(rightRoot, QObject::tr("right"), options, &right, &result, cancel)) {
        return result;
    }
    const QByteArray leftRootRaw = QFile::encodeName(leftRoot);
    const QByteArray rightRootRaw = QFile::encodeName(rightRoot);

    QStringList paths = left.keys();
    const QStringList rightKeys = right.keys();
    for (const QString &path : rightKeys) {
        if (!left.contains(path))
            paths.append(path);
    }
    std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) {
        return a < b;
    });

    QSet<QString> leftOnlyDirs;
    QSet<QString> rightOnlyDirs;

    for (const QString &path : paths) {
        if (cancel && cancel->load()) {
            result.cancelled = true;
            break;
        }

        const bool inLeft = left.contains(path);
        const bool inRight = right.contains(path);

        if (!inRight) {
            const Node node = left.value(path);
            if (!hasAncestor(path, leftOnlyDirs)) {
                result.items.append({Difference::OnlyLeft, path, node.size, -1, QString(),
                                     node.rawPath});
                if (node.isDir)
                    leftOnlyDirs.insert(path);
            }
            continue;
        }

        if (!inLeft) {
            const Node node = right.value(path);
            if (!hasAncestor(path, rightOnlyDirs)) {
                result.items.append({Difference::OnlyRight, path, -1, node.size, QString(),
                                     node.rawPath});
                if (node.isDir)
                    rightOnlyDirs.insert(path);
            }
            continue;
        }

        const Node l = left.value(path);
        const Node r = right.value(path);

        if (l.isDir || r.isDir) {
            if (l.isDir && r.isDir) {
                ++result.directoriesCompared;
            } else {
                result.items.append({Difference::TypeChanged, path, l.size, r.size, QString(),
                                     l.rawPath});
            }
            continue;
        }

        if (l.isSymLink || r.isSymLink) {
            if (!l.isSymLink || !r.isSymLink) {
                result.items.append({Difference::TypeChanged, path, l.size, r.size, QString(),
                                     l.rawPath});
            } else if (l.linkTarget != r.linkTarget) {
                result.items.append({Difference::LinkChanged, path, 0, 0,
                                     QStringLiteral("%1 → %2").arg(l.linkTarget, r.linkTarget),
                                     l.rawPath});
            }
            continue;
        }

        if (l.isFile != r.isFile) {
            result.items.append({Difference::TypeChanged, path, l.size, r.size, QString(),
                                 l.rawPath});
            continue;
        }

        ++result.filesCompared;

        if (l.size != r.size) {
            result.items.append({Difference::SizeChanged, path, l.size, r.size, QString(),
                                 l.rawPath});
            continue;
        }

        if (!options.compareContents || !l.isFile)
            continue;

        QByteArray leftHash;
        QByteArray rightHash;
        QString leftError;
        QString rightError;
        bool cancelled = false;
        qint64 leftBytes = 0;
        qint64 rightBytes = 0;

        if (!hashFile(RawName::path(leftRootRaw, l.rawPath), &leftHash, &leftBytes, &leftError,
                      cancel, &cancelled)) {
            if (cancelled) {
                result.cancelled = true;
                break;
            }
            result.incomplete = true;
            result.unreadable.append(QObject::tr("left: %1 (%2)").arg(path, leftError));
            result.items.append({Difference::ReadError, path, l.size, r.size,
                                 QObject::tr("left: %1").arg(leftError), l.rawPath});
            continue;
        }

        if (!hashFile(RawName::path(rightRootRaw, r.rawPath), &rightHash, &rightBytes, &rightError,
                      cancel, &cancelled)) {
            if (cancelled) {
                result.cancelled = true;
                break;
            }
            result.incomplete = true;
            result.unreadable.append(QObject::tr("right: %1 (%2)").arg(path, rightError));
            result.items.append({Difference::ReadError, path, l.size, r.size,
                                 QObject::tr("right: %1").arg(rightError), r.rawPath});
            continue;
        }

        result.bytesHashed += leftBytes + rightBytes;
        if (leftHash != rightHash)
            result.items.append({Difference::ContentChanged, path, l.size, r.size, QString(),
                                 l.rawPath});
    }

    std::sort(result.items.begin(), result.items.end(), [](const Item &a, const Item &b) {
        return a.relativePath < b.relativePath;
    });
    return result;
}

} // namespace FolderCompare
