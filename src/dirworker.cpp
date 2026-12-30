#include "dirworker.h"
#include "diskusage.h"
#include "flatscan.h"
#include "vfs.h"
#include "vfs_local.h"

#include <QDir>

// Below this many names a normal folder lists almost instantly, and a
// provisional paint would only cause a visible flash and a second reset.
static constexpr int kProvisionalRows = 2000;

void DirWorker::setCurrentToken(quint64 token)
{
    m_currentToken.storeRelaxed(token);
}

void DirWorker::setFolderSizeLimits(int maxFolders, int maxEntries)
{
    m_maxFolders = qMax(0, maxFolders);
    m_maxEntries = qMax(0, maxEntries);
}

void DirWorker::scan(const QString &uri, quint64 token, bool showHidden, bool flat,
                     bool measureSizes)
{
    QVector<Entry> entries;
    QString error;

    if (uri.isEmpty())
        return;

    // A scan whose token is no longer current belongs to a folder the window
    // has already left. It stops at its next check and says nothing, so the
    // newer scan does not wait behind it and no stale result is delivered.
    const auto cancelled = [this, token]() {
        return m_currentToken.loadRelaxed() != token;
    };
    if (cancelled())
        return;

    if (flat) {
        if (!Vfs::isLocal(uri)) {
            emit failed(uri, token, QObject::tr("Flat View works in local folders."));
            return;
        }
        entries = FlatScan::scanLocal(Vfs::localPathOf(uri), showHidden, &error, 20000,
                                      cancelled);
        if (cancelled())
            return;
        if (!error.isEmpty()) {
            emit failed(uri, token, error);
            return;
        }
        emit scanned(uri, token, entries);
        return;
    }

    // A folder with thousands of entries takes seconds to list because every
    // entry is stat'ed for its size, date and kind. The local backend hands
    // over the names from its one directory read before it reads metadata, so
    // the window paints rows instead of an empty list and the same read then
    // finishes the listing. A second directory pass here used to do that, and
    // its separate name decoding could paint a different first row.
    if (Vfs::isLocal(uri)) {
        if (auto *local = dynamic_cast<LocalBackend *>(
                Vfs::instance().backendFor(QStringLiteral("file")))) {
            const bool ok = local->listWithProvisional(
                VfsUri::parse(uri), showHidden, &entries, &error,
                [this, &uri, token](const QVector<Entry> &names) {
                    if (m_currentToken.loadRelaxed() != token)
                        return;
                    if (names.size() >= kProvisionalRows)
                        emit provisional(uri, token, names);
                },
                cancelled);
            if (cancelled())
                return;
            if (!ok) {
                emit failed(uri, token, error);
                return;
            }
            emit scanned(uri, token, entries);
            if (measureSizes)
                measureFolderSizes(uri, token, entries);
            return;
        }
    }

    if (!Vfs::instance().list(uri, showHidden, &entries, &error, cancelled)) {
        if (cancelled())
            return;
        emit failed(uri, token, error);
        return;
    }
    if (cancelled())
        return;

    emit scanned(uri, token, entries);
}

void DirWorker::measureFolderSizes(const QString &uri, quint64 token,
                                   const QVector<Entry> &entries)
{
    QStringList folders;
    for (const Entry &entry : entries) {
        // A link is not followed. A name without a lossless QString form
        // cannot be passed to the scanner, so it keeps no size.
        if (!entry.isDir || entry.isSymLink || entry.unreadable || !entry.rawName.isEmpty())
            continue;
        folders.append(entry.name);
    }
    if (folders.isEmpty() || m_maxFolders <= 0 || m_maxEntries <= 0)
        return;

    const auto cancelled = [this, token]() {
        return m_currentToken.loadRelaxed() != token;
    };
    const QDir root(Vfs::localPathOf(uri));
    QVector<FolderSizeUpdate> batch;
    batch.reserve(16);
    int measured = 0;
    int remainingEntries = m_maxEntries;
    for (const QString &name : folders) {
        // The listing stays complete; only the size pass stops at the limit.
        // The rows not measured keep their empty size cell.
        if (cancelled() || measured >= m_maxFolders || remainingEntries <= 0)
            break;
        DiskUsage::Callbacks callbacks;
        callbacks.cancelled = cancelled;
        callbacks.maxEntries = remainingEntries;
        const DiskUsage::Result result = DiskUsage::scan(root.filePath(name), true, 0, callbacks);
        if (cancelled())
            return;
        remainingEntries -= result.entriesVisited;
        ++measured;
        if (result.truncated)
            break; // partial totals are not shown as a folder size
        FolderSizeUpdate update;
        update.name = name;
        update.bytes = result.totalBytes;
        update.hasSize = result.error.isEmpty() && !result.cancelled;
        batch.append(update);
        if (batch.size() >= 16) {
            emit folderSizes(uri, token, batch, false);
            batch.clear();
        }
    }
    emit folderSizes(uri, token, batch, true);
}
