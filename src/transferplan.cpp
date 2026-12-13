#include "transferplan.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>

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

QString problem(const QString &source, const QString &targetDir, bool moveFiles,
                bool ignoreSelfCopy)
{
    const QFileInfo info(source);
    const QString target = destinationFor(source, targetDir);
    if (target.isEmpty()) {
        return QObject::tr("%1 has no usable name.").arg(source);
    }

    // Moving a file onto itself is a no-op, not a copy followed by a delete of
    // the file that was just published. A destination name that is not there
    // cannot be the source, so the symlink-aware comparison, which resolves
    // both paths, only runs when the name is taken. For a job with a thousand
    // selected files that comparison was most of the validation.
    const QFileInfo targetInfo(target);
    if ((targetInfo.exists() || targetInfo.isSymLink()) && samePath(source, target))
        return QString();

    if (!ignoreSelfCopy && info.isDir() && !info.isSymLink()) {
        if (isInside(targetDir, source)) {
            return moveFiles
                ? QObject::tr("Cannot move the folder \"%1\" into itself.").arg(info.fileName())
                : QObject::tr("Cannot copy the folder \"%1\" into itself.").arg(info.fileName());
        }
    }

    return QString();
}

QStringList validate(const QStringList &sources, const QString &targetDir, bool moveFiles,
                     bool ignoreSelfCopy)
{
    QStringList problems;
    QHash<QString, QString> destinations;
    QStringList targets;

    for (const QString &source : sources) {
        const QString issue = problem(source, targetDir, moveFiles, ignoreSelfCopy);
        if (!issue.isEmpty()) {
            problems.append(issue);
            continue;
        }

        const QString target = destinationFor(source, targetDir);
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

    for (const QString &target : targets) {
        const QString targetKey = normalised(target);
        if (targetKey.isEmpty())
            continue;
        QStringList candidates = sourcesByPath.value(targetKey);
        QString targetInode;
        if (inodeKey(target, &targetInode)) {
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
