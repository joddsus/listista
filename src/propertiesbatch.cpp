#include "propertiesbatch.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

#include "rawwalk.h"
#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

namespace {

// Qt exposes each owner permission twice (ReadOwner/ReadUser and friends) but
// both map to the same Unix bit. Reading a file reports both aliases, while
// setPermissions() must be given both for a bit to come out right; clearing
// only QFile::WriteOwner would leave QFile::WriteUser behind and the file
// writable. Expand every change and every read to the full pair.
QFile::Permissions withOwnerAliases(QFile::Permissions permissions)
{
    struct Pair
    {
        QFile::Permission owner;
        QFile::Permission user;
    };
    static const Pair pairs[] = {
        {QFile::ReadOwner, QFile::ReadUser},
        {QFile::WriteOwner, QFile::WriteUser},
        {QFile::ExeOwner, QFile::ExeUser},
    };
    for (const Pair &pair : pairs) {
        if (permissions & pair.owner)
            permissions |= pair.user;
        if (permissions & pair.user)
            permissions |= pair.owner;
    }
    return permissions;
}

bool applyOne(const QString &path, const QByteArray &rawPath,
              const PropertiesBatch::Change &change, QString *why)
{
    if (!rawPath.isEmpty()) {
#if defined(Q_OS_UNIX)
        // A name that is not valid UTF-8 has no QString path, so read and set
        // the mode on its exact bytes.
        struct stat info;
        if (::lstat(rawPath.constData(), &info) != 0) {
            *why = QStringLiteral("does not exist");
            return false;
        }
        if (S_ISLNK(info.st_mode))
            return true;
        const auto modeFromPermissions = [](QFile::Permissions p) {
            mode_t mode = 0;
            if (p & (QFile::ReadOwner | QFile::ReadUser))
                mode |= S_IRUSR;
            if (p & (QFile::WriteOwner | QFile::WriteUser))
                mode |= S_IWUSR;
            if (p & (QFile::ExeOwner | QFile::ExeUser))
                mode |= S_IXUSR;
            if (p & QFile::ReadGroup)
                mode |= S_IRGRP;
            if (p & QFile::WriteGroup)
                mode |= S_IWGRP;
            if (p & QFile::ExeGroup)
                mode |= S_IXGRP;
            if (p & QFile::ReadOther)
                mode |= S_IROTH;
            if (p & QFile::WriteOther)
                mode |= S_IWOTH;
            if (p & QFile::ExeOther)
                mode |= S_IXOTH;
            return mode;
        };
        const auto permissionsFromMode = [](mode_t mode) {
            QFile::Permissions p;
            if (mode & S_IRUSR)
                p |= QFile::ReadOwner;
            if (mode & S_IWUSR)
                p |= QFile::WriteOwner;
            if (mode & S_IXUSR)
                p |= QFile::ExeOwner;
            if (mode & S_IRGRP)
                p |= QFile::ReadGroup;
            if (mode & S_IWGRP)
                p |= QFile::WriteGroup;
            if (mode & S_IXGRP)
                p |= QFile::ExeGroup;
            if (mode & S_IROTH)
                p |= QFile::ReadOther;
            if (mode & S_IWOTH)
                p |= QFile::WriteOther;
            if (mode & S_IXOTH)
                p |= QFile::ExeOther;
            return p;
        };
        const QFile::Permissions current = withOwnerAliases(permissionsFromMode(info.st_mode));
        const QFile::Permissions next = (current & ~withOwnerAliases(change.clear))
            | withOwnerAliases(change.set);
        if (next == current)
            return true;
        const mode_t mode = (info.st_mode & ~mode_t(0777)) | modeFromPermissions(next);
        if (::chmod(rawPath.constData(), mode) != 0) {
            *why = QStringLiteral("permissions could not be changed");
            return false;
        }
        return true;
#else
        return true;
#endif
    }

    const QFileInfo info(path);
    if (!info.exists()) {
        *why = QStringLiteral("does not exist");
        return false;
    }
    if (info.isSymLink())
        return true;

    QFile file(path);
    const QFile::Permissions current = withOwnerAliases(file.permissions());
    const QFile::Permissions next = (current & ~withOwnerAliases(change.clear))
        | withOwnerAliases(change.set);
    if (next == current)
        return true;
    if (!file.setPermissions(next)) {
        *why = QStringLiteral("permissions could not be changed");
        return false;
    }
    return true;
}

} // namespace

namespace PropertiesBatch {

Change changesFromStates(const QVector<BoxState> &before, const QVector<BoxState> &after,
                         const QVector<QFile::Permissions> &bits)
{
    Change change;
    if (before.size() != after.size() || before.size() != bits.size())
        return change;

    for (int i = 0; i < bits.size(); ++i) {
        if (before.at(i) == after.at(i))
            continue;
        if (after.at(i) == BoxState::Mixed)
            continue;
        if (after.at(i) == BoxState::On)
            change.set |= bits.at(i);
        else
            change.clear |= bits.at(i);
    }
    return change;
}

Summary summarize(const QStringList &localPaths)
{
    Summary summary;
    QString location;
    bool first = true;

    for (const QString &path : localPaths) {
        const QFileInfo info(path);
        if (info.isDir())
            ++summary.folders;
        else
            ++summary.files;
        if (info.isFile())
            summary.totalSize += info.size();

        const QString parent = info.absolutePath();
        if (first) {
            location = parent;
            first = false;
        } else if (location != parent) {
            location.clear();
        }
    }

    summary.location = location;
    return summary;
}

QStringList apply(const QStringList &localPaths, const Change &change, bool recursive)
{
    QStringList failures;
    if (change.isEmpty())
        return failures;

    struct Target
    {
        QString path;
        QByteArray rawPath;
        int depth = 0;
    };
    QVector<Target> targets;
    for (const QString &path : localPaths) {
        targets.append({path, QByteArray(), int(path.count(QLatin1Char('/')))});
        if (!recursive || !QFileInfo(path).isDir())
            continue;

        // Collect first, then change from the deepest entries upwards. Taking
        // away read or execute permission on a folder before reading its
        // children would make the rest of the tree unreachable. The shared raw
        // walker keeps a name that is not valid UTF-8, so its mode can change
        // by its exact bytes.
        RawWalk::Options options;
        options.includeHidden = true;
        // Only the names, the exact bytes and the folder kind are needed to
        // collect the targets. The kind comes from d_type on Unix, so the walk
        // does not stat each file in a large tree.
        options.wantMetadata = false;
        RawWalk::walk(path, options, [&](const RawWalk::Item &item) {
            const QString child = QDir::cleanPath(path) == QLatin1String("/")
                ? QLatin1Char('/') + item.relativePath
                : QDir::cleanPath(path) + QLatin1Char('/') + item.relativePath;
            const QByteArray raw = item.rawRelativePath.isEmpty() ? QByteArray()
                                                                 : item.rawFullPath;
            targets.append({child, raw, int(child.count(QLatin1Char('/')))});
            return true;
        });
    }
    std::sort(targets.begin(), targets.end(), [](const Target &a, const Target &b) {
        return a.depth > b.depth;
    });

    QSet<QByteArray> seen;
    for (const Target &target : targets) {
        const QByteArray key = target.rawPath.isEmpty() ? QFile::encodeName(target.path)
                                                        : target.rawPath;
        if (seen.contains(key))
            continue;
        seen.insert(key);
        QString why;
        if (!applyOne(target.path, target.rawPath, change, &why))
            failures.append(QStringLiteral("%1: %2").arg(target.path, why));
    }
    return failures;
}

} // namespace PropertiesBatch
