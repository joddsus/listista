#include "recoverybin.h"

#include "treesnapshot.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSet>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

QString dataHome()
{
    const QByteArray custom = qgetenv("XDG_DATA_HOME");
    if (!custom.isEmpty())
        return QString::fromLocal8Bit(custom);
    return QDir::homePath() + QStringLiteral("/.local/share");
}

bool isInside(const QString &path, const QString &folder)
{
    const QString clean = QDir::cleanPath(path);
    const QString root = QDir::cleanPath(folder);
    return clean == root || clean.startsWith(root + QLatin1Char('/'));
}

QString cleanPath(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool existsAsEntry(const QString &path)
{
    return QFileInfo::exists(path) || QFileInfo(path).isSymLink();
}

// Puts one entry at `target`. A rename is atomic, keeps links and metadata, and
// costs nothing; when the bin lives on another filesystem the entry is copied
// and verified instead, and the original is only removed after that check.
bool moveEntry(const QString &source, const QString &target, bool *copied, QString *error,
               const FileOps::Progress &progress)
{
    *copied = false;
    if (::rename(QFile::encodeName(source).constData(), QFile::encodeName(target).constData())
        == 0) {
        return true;
    }

    const int saved = errno;
    if (saved != EXDEV) {
        if (error) {
            *error = QObject::tr("Could not move %1: %2")
                         .arg(QFileInfo(source).fileName(),
                              QString::fromLocal8Bit(::strerror(saved)));
        }
        return false;
    }

    // Different filesystems: copy, prove the copy, and only then drop the
    // original. A failure keeps the original exactly where it was.
    const TreeSnapshot::Tree before = TreeSnapshot::capture(source);
    if (!before.complete) {
        if (error)
            *error = before.error;
        return false;
    }

    const FileOps::CopyStatus status
        = FileOps::copyRecursively(source, target, error, progress);
    if (status != FileOps::CopyOk) {
        FileOps::removePermanently({target}, nullptr);
        if (error && error->isEmpty())
            *error = QObject::tr("Could not copy %1 into the recovery bin.").arg(source);
        return false;
    }

    const TreeSnapshot::Tree after = TreeSnapshot::capture(target);
    const QStringList absent = TreeSnapshot::missing(before, after);
    if (!absent.isEmpty()) {
        FileOps::removePermanently({target}, nullptr);
        if (error) {
            *error = QObject::tr("%1 did not reach the recovery bin intact: %2")
                         .arg(QFileInfo(source).fileName(),
                              absent.mid(0, 4).join(QStringLiteral("; ")));
        }
        return false;
    }

    if (!FileOps::removePermanently({source}, error, progress)) {
        // Both copies exist. Keeping the original and dropping the bin copy is
        // the state the user expects when the delete did not happen.
        FileOps::removePermanently({target}, nullptr);
        return false;
    }

    *copied = true;
    return true;
}

// The shape of an entry: names, types, sizes, timestamps and link text. Built
// without reading any file contents, so taking a huge folder stays a rename
// rather than a full read, while a copy that was edited or replaced is still
// noticed when it is put back.
void addField(QCryptographicHash *hash, const QString &field)
{
    hash->addData(field.toUtf8());
}

bool collectShape(const QString &root, const QString &relative, QCryptographicHash *hash,
                  QString *error)
{
    QDir dir(root);
    if (!dir.isReadable()) {
        if (error)
            *error = QObject::tr("Could not read %1, so nothing was deleted.").arg(root);
        return false;
    }

    const QFileInfoList entries = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &entry : entries) {
        const QString rel = relative.isEmpty()
            ? entry.fileName()
            : relative + QLatin1Char('/') + entry.fileName();
        if (entry.isSymLink()) {
            addField(hash, QStringLiteral("l|") + rel + QLatin1Char('|')
                                + TreeSnapshot::readLinkTarget(entry.absoluteFilePath()));
            continue;
        }
        if (entry.isDir()) {
            addField(hash, QStringLiteral("d|") + rel);
            if (!collectShape(entry.absoluteFilePath(), rel, hash, error))
                return false;
            continue;
        }
        addField(hash, QStringLiteral("f|") + rel + QLatin1Char('|')
                           + QString::number(entry.size()) + QLatin1Char('|')
                           + QString::number(entry.lastModified().toSecsSinceEpoch()));
    }
    return true;
}

QString shapeOf(const QString &path, QString *error)
{
    const QFileInfo info(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (info.isSymLink()) {
        addField(&hash, QStringLiteral("l||") + TreeSnapshot::readLinkTarget(path));
        return QString::fromLatin1(hash.result().toHex());
    }
    if (!info.isDir()) {
        addField(&hash, QStringLiteral("f||") + QString::number(info.size()) + QLatin1Char('|')
                            + QString::number(info.lastModified().toSecsSinceEpoch()));
        return QString::fromLatin1(hash.result().toHex());
    }

    addField(&hash, QStringLiteral("d||"));
    if (!collectShape(path, QString(), &hash, error))
        return QString();
    return QString::fromLatin1(hash.result().toHex());
}

QString uniqueStoredName(const QString &root, const QString &name, int index)
{
    for (int i = index; i < index + 100000; ++i) {
        const QString candidate = QStringLiteral("%1-%2").arg(i).arg(name);
        const QString path = QDir(root).filePath(candidate);
        if (!existsAsEntry(path))
            return path;
    }
    return QDir(root).filePath(QStringLiteral("%1-%2").arg(index).arg(name));
}

qint64 treeSize(const QString &path)
{
    const QFileInfo info(path);
    if (info.isSymLink() || !info.isDir())
        return info.isDir() ? 0 : info.size();

    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

} // namespace

namespace RecoveryBin {

QString baseRoot()
{
    return dataHome() + QStringLiteral("/listista/recovery");
}

QString sessionRoot()
{
    static const QString root
        = baseRoot() + QStringLiteral("/session-%1-%2")
              .arg(QCoreApplication::applicationPid())
              .arg(QDateTime::currentSecsSinceEpoch());
    return root;
}

TakeResult take(const QStringList &paths, const QString &root, const FileOps::Progress &progress)
{
    TakeResult result;
    if (paths.isEmpty()) {
        result.error = QObject::tr("Nothing to delete.");
        return result;
    }

    const QString bin = cleanPath(root);
    if (bin.isEmpty()) {
        result.error = QObject::tr("The recovery bin has no folder.");
        result.failed = paths;
        return result;
    }

    // Preflight: an unreadable entry, a missing path, a bin that is actually a
    // file, or a path inside the bin itself stops the whole call. Nothing is
    // moved, so a refusal cannot half-delete a selection.
    struct Prepared
    {
        QString path;
        QString storedPath;
        QString fingerprint;
    };
    std::vector<Prepared> prepared;
    QStringList problems;

    if (existsAsEntry(bin) && !QFileInfo(bin).isDir()) {
        problems.append(
            QObject::tr("%1 is a file, so a recovery bin cannot be created there.").arg(bin));
    }

    // A selection can contain a folder and something inside it. The folder move
    // already carries the child, so the nested path is dropped instead of being
    // stored twice (which would also make the restore ambiguous).
    QStringList wanted;
    for (const QString &raw : paths) {
        const QString candidate = cleanPath(raw);
        bool covered = false;
        for (const QString &kept : wanted) {
            if (isInside(candidate, kept)) {
                covered = true;
                break;
            }
        }
        if (!covered)
            wanted.append(candidate);
    }

    for (int i = 0; i < wanted.size(); ++i) {
        const QString path = wanted.at(i);
        const QFileInfo info(path);
        if (path.isEmpty() || path == QLatin1String("/")) {
            problems.append(QObject::tr("That path cannot be deleted."));
            continue;
        }
        if (!existsAsEntry(path)) {
            problems.append(QObject::tr("%1 is no longer there.").arg(path));
            continue;
        }
        if (isInside(path, bin)) {
            problems.append(QObject::tr("%1 is inside the recovery bin and is not deleted from "
                                        "there.")
                                .arg(info.fileName()));
            continue;
        }

        QString shapeError;
        const QString fingerprint = shapeOf(path, &shapeError);
        if (fingerprint.isEmpty()) {
            problems.append(shapeError.isEmpty()
                                ? QObject::tr("%1 could not be read, so nothing was deleted.")
                                      .arg(info.fileName())
                                : shapeError);
            continue;
        }

        Prepared entry;
        entry.path = path;
        entry.storedPath = uniqueStoredName(bin, info.fileName(), i + 1);
        entry.fingerprint = fingerprint;
        prepared.push_back(entry);
    }

    if (!problems.isEmpty()) {
        result.failed = paths;
        result.errors = problems;
        result.error = problems.join(QLatin1Char('\n'));
        return result;
    }

    if (!QDir().mkpath(bin)) {
        result.failed = paths;
        result.error = QObject::tr("Could not create the recovery bin in %1.").arg(bin);
        result.errors = {result.error};
        return result;
    }

    qint64 totalBytes = 0;
    for (const Prepared &entry : prepared)
        totalBytes += treeSize(entry.path);
    if (progress.total)
        progress.total(totalBytes);

    for (const Prepared &entry : prepared) {
        if (progress.cancelled && progress.cancelled()) {
            result.cancelled = true;
            break;
        }
        if (progress.current)
            progress.current(QFileInfo(entry.path).fileName());

        bool copied = false;
        QString failure;
        if (!moveEntry(entry.path, entry.storedPath, &copied, &failure, progress)) {
            result.failed.append(entry.path);
            result.errors.append(failure.isEmpty()
                                     ? QObject::tr("Could not delete %1.").arg(entry.path)
                                     : failure);
            continue;
        }

        Item item;
        item.originalPath = entry.path;
        item.storedPath = entry.storedPath;
        item.binRoot = bin;
        item.fingerprint = entry.fingerprint;
        item.storedByCopy = copied;
        result.stored.append(item);

        if (progress.itemDone)
            progress.itemDone();
    }

    result.error = result.errors.join(QLatin1Char('\n'));
    return result;
}

bool restore(const Item &item, QString *error, const FileOps::Progress &progress)
{
    const QString original = cleanPath(item.originalPath);
    const QString stored = cleanPath(item.storedPath);
    const QString name = QFileInfo(original).fileName();

    const bool storedThere = existsAsEntry(stored);
    const bool originalThere = existsAsEntry(original);

    if (!storedThere) {
        if (!originalThere) {
            if (error) {
                *error = QObject::tr("%1 is no longer in the recovery bin or at its original "
                                     "path.")
                             .arg(name);
            }
            return false;
        }
        // A previous attempt already put it back: retrying must not fail.
        if (item.fingerprint.isEmpty() || shapeOf(original, nullptr) == item.fingerprint)
            return true;
        if (error) {
            *error = QObject::tr("%1 is gone from the recovery bin, and something else now sits "
                                 "at its original path.")
                         .arg(name);
        }
        return false;
    }

    if (!item.fingerprint.isEmpty() && shapeOf(stored, nullptr) != item.fingerprint) {
        if (error) {
            *error = QObject::tr("%1 changed inside the recovery bin, so it was left there.")
                         .arg(name);
        }
        return false;
    }

    if (originalThere) {
        if (error) {
            *error = QObject::tr("%1 already exists again. It was not replaced and nothing was "
                                 "put back.")
                         .arg(name);
        }
        return false;
    }

    const QString parent = QFileInfo(original).absolutePath();
    if (!QDir().mkpath(parent)) {
        if (error)
            *error = QObject::tr("Could not recreate the folder %1.").arg(parent);
        return false;
    }

    bool copied = false;
    if (!moveEntry(stored, original, &copied, error, progress))
        return false;

    if (progress.itemDone)
        progress.itemDone();
    return true;
}

RestoreResult restoreAll(const QVector<Item> &items, const QString &errorPrefix,
                         const FileOps::Progress &progress)
{
    RestoreResult result;

    // Deepest path first: restoring "a" before "a/b" would put the child into a
    // folder that does not exist yet.
    QVector<Item> ordered = items;
    std::sort(ordered.begin(), ordered.end(), [](const Item &a, const Item &b) {
        return a.originalPath.size() > b.originalPath.size();
    });

    for (const Item &item : ordered) {
        if (progress.cancelled && progress.cancelled())
            break;
        QString failure;
        if (!restore(item, &failure, progress)) {
            result.failed.append(item.originalPath);
            result.errors.append(failure.isEmpty()
                                     ? QObject::tr("Could not restore %1.").arg(item.originalPath)
                                     : failure);
            continue;
        }
    }

    result.error = result.errors.join(QLatin1Char('\n'));
    if (!result.error.isEmpty() && !errorPrefix.isEmpty())
        result.error = errorPrefix + QLatin1Char('\n') + result.error;
    return result;
}

bool purge(QString *error, int *entriesRemoved)
{
    int removed = 0;
    const QString base = baseRoot();
    QDir dir(base);
    if (!dir.exists()) {
        if (entriesRemoved)
            *entriesRemoved = 0;
        return true;
    }

    const QFileInfoList sessions = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &session : sessions) {
        if (session.isDir() && !session.isSymLink()) {
            removed += int(QDir(session.absoluteFilePath())
                               .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                              | QDir::System)
                               .size());
        } else {
            ++removed;
        }
        if (!FileOps::removePermanently({session.absoluteFilePath()}, error))
            return false;
    }

    if (entriesRemoved)
        *entriesRemoved = removed;
    return true;
}

int storedCount()
{
    int count = 0;
    const QString base = baseRoot();
    QDir dir(base);
    if (!dir.exists())
        return 0;
    const QFileInfoList sessions = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &session : sessions) {
        if (!session.isDir() || session.isSymLink()) {
            ++count;
            continue;
        }
        count += int(QDir(session.absoluteFilePath())
                         .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                        | QDir::System)
                         .size());
    }
    return count;
}

qint64 storedBytes()
{
    qint64 total = 0;
    const QString base = baseRoot();
    QDir dir(base);
    if (!dir.exists())
        return 0;
    const QFileInfoList sessions = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &session : sessions)
        total += treeSize(session.absoluteFilePath());
    return total;
}

} // namespace RecoveryBin
