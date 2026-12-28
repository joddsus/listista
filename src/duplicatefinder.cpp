#include "duplicatefinder.h"
#include "filehash.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QFileInfo>
#include <algorithm>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif

#include "rawwalk.h"

namespace DuplicateFinder {

namespace {

// A candidate is screened by hashing only its first 64 KiB. Two files that
// differ inside that prefix can never be duplicates of each other (the full
// hash later proves the answer for anyone who shares a prefix), and a group of
// same-sized but different files no longer hashes every byte of every file.
// A file no larger than the prefix is hashed whole in the first pass, so its
// first digest is already the answer and it is not read twice.
constexpr qint64 kPartialHashBytes = 64 * 1024;

struct Candidate
{
    QString path;    // display absolute path
    QByteArray raw;  // exact path bytes on Unix
};

// SHA-256 of the file, or of its first `limit` bytes when `limit` > 0.
// `limit` <= 0 hashes the whole file.
QString hashOf(const Candidate &candidate, qint64 limit = 0)
{
#if defined(Q_OS_UNIX)
    // A name that is not valid UTF-8 has no QString path that reaches it, so
    // hash the exact bytes directly.
    const int descriptor = ::open(candidate.raw.constData(), O_RDONLY);
    if (descriptor < 0)
        return QString();
    QCryptographicHash digest(QCryptographicHash::Sha256);
    QByteArray buffer;
    buffer.resize(64 * 1024);
    qint64 total = 0;
    bool ok = true;
    for (;;) {
        qint64 want = buffer.size();
        if (limit > 0 && total + want > limit)
            want = limit - total;
        if (limit > 0 && want <= 0)
            break;
        const ssize_t got = ::read(descriptor, buffer.data(), size_t(want));
        if (got < 0) {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        if (got == 0)
            break;
        digest.addData(QByteArrayView(buffer.constData(), int(got)));
        total += got;
    }
    ::close(descriptor);
    return ok ? QString::fromLatin1(digest.result().toHex()) : QString();
#else
    QFile file(candidate.path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash digest(QCryptographicHash::Sha256);
    QByteArray buffer;
    buffer.resize(64 * 1024);
    qint64 total = 0;
    for (;;) {
        qint64 want = buffer.size();
        if (limit > 0 && total + want > limit)
            want = limit - total;
        if (limit > 0 && want <= 0)
            break;
        const qint64 got = file.read(buffer.data(), want);
        if (got < 0)
            return QString();
        if (got == 0)
            break;
        digest.addData(QByteArrayView(buffer.constData(), int(got)));
        total += got;
    }
    return QString::fromLatin1(digest.result().toHex());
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

        // Second pass: hash candidates and group by digest. A file larger than
        // the prefix is only fully hashed when another same-sized file shares
        // its prefix, which is where a real duplicate is found.
        QHash<QString, QVector<Candidate>> byDigest;
        for (const Candidate &candidate : sizeIt.value()) {
            if (stop())
                return result;
            const bool small = sizeIt.key() <= kPartialHashBytes;
            const QString key = small ? hashOf(candidate) : hashOf(candidate, kPartialHashBytes);
            if (key.isEmpty())
                continue;
            // Small files are already fully hashed; a larger file's prefix
            // group is split by the full hashes below.
            byDigest[key].append(candidate);
        }

        QHash<QString, QVector<Candidate>> verified;
        if (sizeIt.key() <= kPartialHashBytes) {
            verified = byDigest;
        } else {
            for (auto prefixIt = byDigest.constBegin(); prefixIt != byDigest.constEnd();
                 ++prefixIt) {
                if (prefixIt.value().size() < 2)
                    continue;
                for (const Candidate &candidate : prefixIt.value()) {
                    if (stop())
                        return result;
                    const QString digest = hashOf(candidate);
                    if (digest.isEmpty())
                        continue;
                    verified[digest].append(candidate);
                }
            }
        }
        byDigest = verified;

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
