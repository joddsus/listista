#include "duplicatefinder.h"
#include "filehash.h"

#include <QDir>
#include <QHash>
#include <algorithm>
#include <QFileInfo>

#include "rawwalk.h"

namespace DuplicateFinder {

namespace {

struct Candidate
{
    QString path;    // display absolute path
    QByteArray raw;  // exact path bytes on Unix
};

QString hashOf(const Candidate &candidate)
{
#if defined(Q_OS_UNIX)
    // A name that is not valid UTF-8 has no QString path that reaches it, so
    // hash the exact bytes directly.
    const QByteArray digest = RawName::detail::digestFile(candidate.raw);
    return digest.isEmpty() ? QString() : QString::fromLatin1(digest.toHex());
#else
    QString error;
    return FileHash::hexDigest(candidate.path, FileHash::Algorithm::Sha256, &error);
#endif
}

} // namespace

QList<Group> findDuplicates(const QString &root, int minSizeBytes,
                            const std::function<bool()> &cancelled)
{
    QList<Group> result;
    if (minSizeBytes < 1)
        minSizeBytes = 1;
    const auto stop = [&cancelled]() { return cancelled && cancelled(); };

    // First pass: group by size. Files with hidden names are included, as the
    // old QDir::Files | QDir::Hidden filter did.
    QHash<qint64, QVector<Candidate>> bySize;
    RawWalk::Options options;
    options.includeHidden = true;
    options.wantMetadata = true;
    bool stopped = false;
    const QString rootAbs = QDir(root).absolutePath();
    RawWalk::walk(
        rootAbs, options,
        [&](const RawWalk::Item &item) {
            if (stop()) {
                stopped = true;
                return false;
            }
            if (!item.isFile)
                return true;
            if (item.size < minSizeBytes)
                return true;
            Candidate candidate;
            candidate.path = QDir(rootAbs).absoluteFilePath(item.relativePath);
            candidate.raw = item.rawRelativePath.isEmpty()
                ? QFile::encodeName(candidate.path)
                : RawName::path(QFile::encodeName(rootAbs), item.rawRelativePath);
            bySize[item.size].append(candidate);
            return true;
        });
    if (stopped)
        return result;

    // Only sizes with more than one candidate can be duplicates.
    for (auto sizeIt = bySize.constBegin(); sizeIt != bySize.constEnd(); ++sizeIt) {
        if (sizeIt.value().size() < 2)
            continue;

        // Second pass: hash candidates and group by digest.
        QHash<QString, QVector<Candidate>> byDigest;
        for (const Candidate &candidate : sizeIt.value()) {
            if (stop())
                return result;
            const QString digest = hashOf(candidate);
            if (digest.isEmpty())
                continue;
            byDigest[digest].append(candidate);
        }

        for (auto digestIt = byDigest.constBegin(); digestIt != byDigest.constEnd(); ++digestIt) {
            if (digestIt.value().size() < 2)
                continue;
            QVector<Candidate> members = digestIt.value();
            std::sort(members.begin(), members.end(),
                      [](const Candidate &a, const Candidate &b) { return a.path < b.path; });
            Group group;
            group.size = sizeIt.key();
            group.digest = digestIt.key();
            for (const Candidate &member : members) {
                group.paths.append(member.path);
                group.rawPaths.append(member.raw);
            }
            result.append(group);
        }
    }

    // Sort groups by size descending, then digest for determinism.
    std::sort(result.begin(), result.end(), [](const Group &a, const Group &b) {
        if (a.size != b.size)
            return a.size > b.size;
        return a.digest < b.digest;
    });

    return result;
}

} // namespace DuplicateFinder
