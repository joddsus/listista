#include "transferplan.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QVector>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace {

// One key per file object, so two names for one inode are found without
// comparing every pair of paths.
bool inodeKey(const QString &path, QString *key)
{
#ifdef Q_OS_UNIX
    struct ::stat info;
    if (::stat(QFile::encodeName(path).constData(), &info) != 0)
        return false;
    *key = QStringLiteral("%1:%2").arg(qlonglong(info.st_dev)).arg(qlonglong(info.st_ino));
    return true;
#else
    Q_UNUSED(path)
    Q_UNUSED(key)
    return false;
#endif
}

// One lstat answers "is this name taken" for any entry, including a dangling
// link that exists() reports as missing. Qt asks the filesystem twice for a
// name that is not there, which is the answer for every item of a copy into a
// fresh folder.
bool entryExists(const QString &path)
{
#ifdef Q_OS_UNIX
    struct ::stat info;
    return ::lstat(QFile::encodeName(path).constData(), &info) == 0;
#else
    return QFileInfo::exists(path) || QFileInfo(path).isSymLink();
#endif
}

bool sameInode(const QString &a, const QString &b)
{
#ifdef Q_OS_UNIX
    struct ::stat first;
    struct ::stat second;
    if (::lstat(QFile::encodeName(a).constData(), &first) != 0)
        return false;
    if (::lstat(QFile::encodeName(b).constData(), &second) != 0)
        return false;
    return first.st_dev == second.st_dev && first.st_ino == second.st_ino;
#else
    Q_UNUSED(a)
    Q_UNUSED(b)
    return false;
#endif
}

// Two paths that differ only in case are the same path on Windows. The same
// comparison has to be used for containment, or copying a folder into a
// differently-cased spelling of itself stops being refused.
Qt::CaseSensitivity pathCase()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

} // namespace

namespace TransferPlan {

QString normalised(const QString &path)
{
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool samePath(const QString &a, const QString &b)
{
    const QString first = normalised(a);
    const QString second = normalised(b);
    if (first.isEmpty() || second.isEmpty())
        return false;
    if (first.compare(second, pathCase()) == 0)
        return true;

    // Different routes to one folder through a symlinked parent.
    // A symlinked parent is a different route to the same folder, even when the
    // file itself does not exist yet.
    const QFileInfo firstInfo(first);
    const QFileInfo secondInfo(second);
    if (!firstInfo.isSymLink() && !secondInfo.isSymLink()) {
        const QFileInfo firstParent(firstInfo.absolutePath());
        const QFileInfo secondParent(secondInfo.absolutePath());
        if (firstParent.exists() && secondParent.exists()) {
            const QString firstParentCanonical = firstParent.canonicalFilePath();
            const QString secondParentCanonical = secondParent.canonicalFilePath();
            if (!firstParentCanonical.isEmpty()
                && firstParentCanonical == secondParentCanonical
                && firstInfo.fileName() == secondInfo.fileName()) {
                return true;
            }
        }
    }
    if (firstInfo.exists() && secondInfo.exists() && !firstInfo.isSymLink()
        && !secondInfo.isSymLink()) {
        const QString firstCanonical = firstInfo.canonicalFilePath();
        const QString secondCanonical = secondInfo.canonicalFilePath();
        if (!firstCanonical.isEmpty() && firstCanonical == secondCanonical)
            return true;
        // Two hard links to the same contents are the same object for the
        // purpose of "do not overwrite the file with itself".
        return sameInode(first, second);
    }
    return false;
}

bool isInside(const QString &child, const QString &parent)
{
    const QString childPath = normalised(child);
    const QString parentPath = normalised(parent);
    if (childPath.isEmpty() || parentPath.isEmpty())
        return false;
    if (childPath.compare(parentPath, pathCase()) == 0)
        return true;
    const QString prefix = parentPath.endsWith(QLatin1Char('/'))
        ? parentPath
        : parentPath + QLatin1Char('/');
    return childPath.startsWith(prefix, pathCase());
}

QString destinationFor(const QString &source, const QString &targetDir)
{
    const QString name = QFileInfo(source).fileName();
    if (name.isEmpty())
        return QString();
    return QDir(targetDir).filePath(name);
}

namespace {

// The checks for one source. The destination name and whether it is taken are
// passed in, so a bulk job asks the filesystem once per item instead of once
// for every question it has about that item.
QString problemFor(const QString &source, const QString &target, bool targetExists,
                   const QString &targetDir, bool moveFiles, bool ignoreSelfCopy)
{
    if (target.isEmpty())
        return QObject::tr("%1 has no usable name.").arg(source);

    // Moving a file onto itself is a no-op, not a copy followed by a delete of
    // the file that was just published. A destination name that is not there
    // cannot be the source, so the symlink-aware comparison, which resolves
    // both paths, only runs when the name is taken. For a job with a thousand
    // selected files that comparison was most of the validation.
    if (targetExists && samePath(source, target))
        return QString();

    // The question only matters for a folder, and a destination folder that is
    // not inside the source cannot be the source's own subfolder. The string
    // test comes first so the ordinary file is never stat'ed for this.
    if (!ignoreSelfCopy && isInside(targetDir, source)) {
        const QFileInfo info(source);
        if (info.isDir() && !info.isSymLink()) {
            return moveFiles
                ? QObject::tr("Cannot move the folder \"%1\" into itself.").arg(info.fileName())
                : QObject::tr("Cannot copy the folder \"%1\" into itself.").arg(info.fileName());
        }
    }

    return QString();
}

} // namespace

QString problem(const QString &source, const QString &targetDir, bool moveFiles,
                bool ignoreSelfCopy)
{
    const QString target = destinationFor(source, targetDir);
    const bool targetExists = !target.isEmpty() && entryExists(target);
    return problemFor(source, target, targetExists, targetDir, moveFiles, ignoreSelfCopy);
}

QStringList validate(const QStringList &sources, const QString &targetDir, bool moveFiles,
                     bool ignoreSelfCopy)
{
    QStringList problems;
    QHash<QString, QString> destinations;
    QStringList targets;
    QVector<bool> targetTaken;
    bool anyTargetExists = false;

    for (const QString &source : sources) {
        const QString name = QFileInfo(source).fileName();
        const QString target = name.isEmpty() ? QString() : QDir(targetDir).filePath(name);
        // One stat of the destination name answers both "is it already there"
        // and "is it the source itself". A job of 5,000 files used to ask the
        // filesystem twice per item for the same answer.
        const bool targetExists = !target.isEmpty() && entryExists(target);
        const QString issue = problemFor(source, target, targetExists, targetDir, moveFiles,
                                          ignoreSelfCopy);
        if (!issue.isEmpty()) {
            problems.append(issue);
            continue;
        }

        if (target.isEmpty())
            continue;

        const QString key = normalised(target);
        const auto existing = destinations.constFind(key);
        if (existing != destinations.constEnd()) {
            problems.append(QObject::tr("\"%1\" and \"%2\" would both be copied to \"%3\".")
                                .arg(QFileInfo(existing.value()).fileName(),
                                     QFileInfo(source).fileName(), QFileInfo(target).fileName()));
            continue;
        }
        destinations.insert(key, source);
        targets.append(target);
        targetTaken.append(targetExists);
        anyTargetExists = anyTargetExists || targetExists;
    }

    if (!problems.isEmpty())
        return problems;

    // The destination of one entry must never be the source of another: that
    // would overwrite a file from the same job before it had been copied.
    //
    // Looking every target up against every source compared paths with the
    // filesystem for each pair, so a 5,000-item transfer did about 25 million
    // path checks and the transfer preview stopped responding. The sources are
    // indexed by their normalised spelling once instead; a real match is still
    // confirmed with the same full comparison, and the index usually has no
    // match at all.
    //
    // A destination name that is not taken cannot be one of the selected files
    // either, and nothing can be identified by an inode that does not exist, so
    // the whole pass below is skipped for a copy into a fresh folder: it used
    // to spell and hash every path of the job twice for an answer that could
    // not be anything but "no".
    if (!anyTargetExists)
        return problems;

    QHash<QString, QStringList> sourcesByPath;
    for (const QString &source : sources) {
        const QString key = normalised(source);
        if (!key.isEmpty())
            sourcesByPath[key].append(source);
        QString inode;
        const bool knownByInode = inodeKey(source, &inode);
        if (knownByInode)
            sourcesByPath[QStringLiteral("inode:") + inode].append(source);
        // A device and inode pair already answers every route to the same file.
        // Without them (Windows) the canonical spelling is the only cross-route
        // identity, so it is resolved there and not on a Unix system, where one
        // realpath per selected file was most of the validation.
        if (!knownByInode) {
            const QString canonical = QFileInfo(source).canonicalFilePath();
            if (!canonical.isEmpty() && canonical != key)
                sourcesByPath[canonical].append(source);
        }
    }

    for (int index = 0; index < targets.size(); ++index) {
        const QString &target = targets.at(index);
        const QString targetKey = normalised(target);
        if (targetKey.isEmpty())
            continue;
        QStringList candidates = sourcesByPath.value(targetKey);
        QString targetInode;
        bool knownByInode = false;
        if (targetTaken.at(index))
            knownByInode = inodeKey(target, &targetInode);
        if (knownByInode) {
            candidates += sourcesByPath.value(QStringLiteral("inode:") + targetInode);
        }
#ifndef Q_OS_UNIX
        else {
            // No device and inode pair on this system, so the canonical
            // spelling is the only cross-route identity and has to be asked for.
            const QString targetCanonical = QFileInfo(target).canonicalFilePath();
            if (!targetCanonical.isEmpty())
                candidates += sourcesByPath.value(targetCanonical);
        }
#endif
        // On Unix the pair fails only when the target does not exist, and then
        // there is no canonical spelling to look up; the sources above were
        // indexed by their pair, not by a path that had to be resolved.
        for (const QString &source : candidates) {
            if (samePath(target, source) && !samePath(source, destinationFor(source, targetDir)))
                problems.append(QObject::tr("The destination \"%1\" would replace another selected item.")
                                    .arg(QFileInfo(target).fileName()));
        }
    }

    return problems;
}

} // namespace TransferPlan
