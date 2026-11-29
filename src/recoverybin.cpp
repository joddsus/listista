#include "recoverybin.h"

#include "treesnapshot.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QUrl>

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

// Every stored entry gets a small record beside it, because the undo journal is
// session-only: without this, a restart would leave data nobody can trace back
// to a folder. The record holds the original path and the shape check value.
QString sidecarPath(const QString &storedPath)
{
    return storedPath + QStringLiteral(".entry");
}

bool writeSidecar(const RecoveryBin::Item &item, QString *error)
{
    QFile file(sidecarPath(item.storedPath));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QObject::tr("Could not record where %1 came from, so it was not deleted.")
                         .arg(QFileInfo(item.originalPath).fileName());
        }
        return false;
    }

    const QString text = QStringLiteral("listista-recovery 1\n")
        + QStringLiteral("original=") + QString::fromLatin1(QUrl::toPercentEncoding(item.originalPath))
        + QLatin1Char('\n') + QStringLiteral("fingerprint=") + item.fingerprint + QLatin1Char('\n')
        + QStringLiteral("copied=") + (item.storedByCopy ? QLatin1Char('1') : QLatin1Char('0'))
        + QLatin1Char('\n') + QStringLiteral("taken=")
        + QDateTime::currentDateTimeUtc().toString(Qt::ISODate) + QLatin1Char('\n');

    const bool written = file.write(text.toUtf8()) >= 0 && file.flush();
    file.close();
    if (!written) {
        QFile::remove(sidecarPath(item.storedPath));
        if (error) {
            *error = QObject::tr("Could not record where %1 came from, so it was not deleted.")
                         .arg(QFileInfo(item.originalPath).fileName());
        }
        return false;
    }
    return true;
}

// Reads the record beside a stored entry. A missing or unreadable record is not
// an error: the entry is still listed and can be purged or moved by hand, but
// the bin honestly says it does not know where it belongs.
bool readSidecar(const QString &storedPath, RecoveryBin::Item *item, QString *problem)
{
    QFile file(sidecarPath(storedPath));
    if (!file.open(QIODevice::ReadOnly)) {
        if (problem) {
            *problem = QObject::tr("no record of where this entry came from, so it can only be "
                                   "purged or moved by hand");
        }
        return false;
    }

    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    if (lines.isEmpty() || lines.first() != QLatin1String("listista-recovery 1")) {
        if (problem) {
            *problem = QObject::tr("its record is not in a format this version understands");
        }
        return false;
    }

    QHash<QString, QString> values;
    for (int i = 1; i < lines.size(); ++i) {
        const int equals = lines.at(i).indexOf(QLatin1Char('='));
        if (equals <= 0)
            continue;
        values.insert(lines.at(i).left(equals), lines.at(i).mid(equals + 1));
    }

    const QString original
        = QUrl::fromPercentEncoding(values.value(QStringLiteral("original")).toUtf8());
    if (original.isEmpty()) {
        if (problem) {
            *problem = QObject::tr("its record has no original location, so it can only be "
                                   "purged or moved by hand");
        }
        return false;
    }

    item->originalPath = original;
    item->storedPath = storedPath;
    item->binRoot = QFileInfo(storedPath).absolutePath();
    item->fingerprint = values.value(QStringLiteral("fingerprint"));
    item->storedByCopy = values.value(QStringLiteral("copied")) == QLatin1String("1");
    return true;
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

        // Without the record beside it, a restart would leave this entry with no
        // way back. Try to undo the move instead of keeping something nobody
        // can find again.
        QString recordError;
        if (!writeSidecar(item, &recordError)) {
            QString backError;
            bool ignoredCopy = false;
            if (moveEntry(entry.storedPath, entry.path, &ignoredCopy, &backError, progress)) {
                result.failed.append(entry.path);
                result.errors.append(recordError);
                continue;
            }
            // Moving it back failed too: the data is safe in the bin, so this
            // session's undo can still restore it even though a restart cannot.
            result.failed.append(entry.path);
            result.errors.append(recordError + QLatin1Char(' ') + backError);
            result.stored.append(item);
            continue;
        }

        result.stored.append(item);

        if (progress.itemDone)
            progress.itemDone();
    }

    result.error = result.errors.join(QLatin1Char('\n'));
    return result;
}

bool restore(const Item &item, QString *error, const FileOps::Progress &progress)
{
    if (item.originalPath.trimmed().isEmpty()) {
        if (error) {
            *error = QObject::tr("This entry has no recorded original location, so it can only "
                                 "be purged or moved by hand.");
        }
        return false;
    }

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
        if (item.fingerprint.isEmpty() || shapeOf(original, nullptr) == item.fingerprint) {
            QFile::remove(sidecarPath(stored));
            return true;
        }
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

    // The entry is back, so its record must not keep it listed.
    QFile::remove(sidecarPath(stored));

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

bool purgeEntry(const Item &item, QString *error)
{
    const QString stored = cleanPath(item.storedPath);
    const QString root = cleanPath(item.binRoot);
    const QString name = QFileInfo(stored).fileName();

    // The dialog hands back records it read itself; still never delete anything
    // a record could point at outside its own bin folder.
    if (stored.isEmpty() || root.isEmpty() || stored == root || !isInside(stored, root)) {
        if (error) {
            *error = QObject::tr("%1 is not inside the recovery bin, so nothing was deleted.")
                         .arg(name.isEmpty() ? stored : name);
        }
        return false;
    }

    if (!existsAsEntry(stored)) {
        QFile::remove(sidecarPath(stored));
        return true;
    }

    const QFileInfo info(stored);
    const bool ok = (info.isDir() && !info.isSymLink()) ? QDir(stored).removeRecursively()
                                                       : QFile::remove(stored);
    if (!ok) {
        if (error) {
            *error = QObject::tr("Could not delete %1 completely; what is left is still listed.")
                         .arg(name);
        }
        return false;
    }

    QFile::remove(sidecarPath(stored));
    return true;
}

namespace {

// The one loop both batch calls use. The only difference is who reports the
// finished item: restore() has the progress object and reports it, purgeEntry()
// does not, so its success is counted here. Reporting it in both places would
// double the item count in the progress dialog and the job report.
RecoveryBin::BatchResult runEach(const QVector<RecoveryBin::Item> &items, bool purge,
                                 const FileOps::Progress &progress)
{
    RecoveryBin::BatchResult result;

    for (const RecoveryBin::Item &item : items) {
        if (progress.cancelled && progress.cancelled())
            break;

        const QString shown
            = QFileInfo(item.originalPath.isEmpty() ? item.storedPath : item.originalPath)
                  .fileName();
        if (progress.current)
            progress.current(shown);

        QString failure;
        if (purge) {
            if (!RecoveryBin::purgeEntry(item, &failure)) {
                result.failed.append(item.originalPath.isEmpty() ? item.storedPath
                                                                 : item.originalPath);
                result.problems.append(failure.isEmpty()
                                           ? QObject::tr("%1 could not be deleted.").arg(shown)
                                           : failure);
                continue;
            }
            ++result.done;
            if (progress.itemDone)
                progress.itemDone();
            continue;
        }

        if (!RecoveryBin::restore(item, &failure, progress)) {
            result.failed.append(item.originalPath.isEmpty() ? item.storedPath
                                                             : item.originalPath);
            result.problems.append(failure.isEmpty()
                                       ? QObject::tr("%1 could not be restored.").arg(shown)
                                       : failure);
            continue;
        }
        ++result.done; // restore() already reported the item
    }

    return result;
}

} // namespace

RecoveryBin::BatchResult restoreEach(const QVector<Item> &items,
                                     const FileOps::Progress &progress)
{
    // Deepest path first: restoring "a" before "a/b" would put the child into a
    // folder that does not exist yet.
    QVector<Item> ordered = items;
    std::sort(ordered.begin(), ordered.end(), [](const Item &a, const Item &b) {
        return a.originalPath.size() > b.originalPath.size();
    });
    return runEach(ordered, false, progress);
}

RecoveryBin::BatchResult purgeEach(const QVector<Item> &items,
                                   const FileOps::Progress &progress)
{
    return runEach(items, true, progress);
}

QVector<StoredEntry> list(const QString &root)
{
    QVector<StoredEntry> entries;

    QStringList folders;
    if (!root.isEmpty()) {
        folders.append(cleanPath(root));
    } else {
        const QFileInfoList sessions = QDir(baseRoot()).entryInfoList(
            QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        for (const QFileInfo &session : sessions) {
            if (!session.isSymLink())
                folders.append(session.absoluteFilePath());
        }
    }

    for (const QString &folder : folders) {
        const QFileInfoList stored = QDir(folder).entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        for (const QFileInfo &info : stored) {
            const QString path = info.absoluteFilePath();
            if (info.fileName().endsWith(QStringLiteral(".entry")))
                continue;

            StoredEntry entry;
            entry.item.storedPath = path;
            entry.item.binRoot = folder;
            entry.bytes = treeSize(path);

            QString problem;
            if (readSidecar(path, &entry.item, &problem)) {
                entry.restorable = true;
                entry.name = QFileInfo(entry.item.originalPath).fileName();
            } else {
                entry.problem = problem;
                entry.name = info.fileName();
            }
            entries.append(entry);
        }
    }

    return entries;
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
            // Every stored entry is one item; its .entry record is not.
            for (const QString &name : QDir(session.absoluteFilePath())
                                           .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                          | QDir::Hidden | QDir::System)) {
                if (!name.endsWith(QStringLiteral(".entry")))
                    ++removed;
            }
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
        for (const QString &name : QDir(session.absoluteFilePath())
                                       .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                      | QDir::Hidden | QDir::System)) {
            if (!name.endsWith(QStringLiteral(".entry")))
                ++count;
        }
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
