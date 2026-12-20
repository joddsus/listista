#include "dirworker.h"
#include "flatscan.h"
#include "vfs.h"
#include "vfs_local.h"

// Below this many names a normal folder lists almost instantly, and a
// provisional paint would only cause a visible flash and a second reset.
static constexpr int kProvisionalRows = 2000;

void DirWorker::scan(const QString &uri, quint64 token, bool showHidden, bool flat)
{
    QVector<Entry> entries;
    QString error;

    if (uri.isEmpty())
        return;

    if (flat) {
        if (!Vfs::isLocal(uri)) {
            emit failed(uri, token, QObject::tr("Flat View works in local folders."));
            return;
        }
        entries = FlatScan::scanLocal(Vfs::localPathOf(uri), showHidden, &error);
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
                    if (names.size() >= kProvisionalRows)
                        emit provisional(uri, token, names);
                });
            if (!ok) {
                emit failed(uri, token, error);
                return;
            }
            emit scanned(uri, token, entries);
            return;
        }
    }

    if (!Vfs::instance().list(uri, showHidden, &entries, &error)) {
        emit failed(uri, token, error);
        return;
    }

    emit scanned(uri, token, entries);
}
