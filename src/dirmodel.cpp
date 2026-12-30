#include "dirmodel.h"
#include "clipboardtofile.h"
#include "dirworker.h"
#include "dragpayload.h"
#include "fileops.h"
#include "format.h"
#include "sortstate.h"
#include "thumbnails.h"
#include "vfs.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

// The saved sort format names these columns by number, so the two definitions
// must not drift apart.
static_assert(int(SortState::NameColumn) == int(DirModel::NameColumn), "sort column mismatch");
static_assert(int(SortState::SizeColumn) == int(DirModel::SizeColumn), "sort column mismatch");
static_assert(int(SortState::DateColumn) == int(DirModel::DateColumn), "sort column mismatch");
static_assert(int(SortState::TypeColumn) == int(DirModel::TypeColumn), "sort column mismatch");

DirModel::DirModel(QObject *parent)
    : QAbstractListModel(parent)
{
    qRegisterMetaType<QVector<Entry>>("QVector<Entry>");
    qRegisterMetaType<QVector<FolderSizeUpdate>>("QVector<FolderSizeUpdate>");

    m_worker = new DirWorker;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &DirWorker::provisional, this, &DirModel::applyProvisional);
    connect(m_worker, &DirWorker::scanned, this, &DirModel::applyScan);
    connect(m_worker, &DirWorker::folderSizes, this, &DirModel::applyFolderSizes);
    connect(m_worker, &DirWorker::failed, this, &DirModel::applyFailure);

    // A background thumbnail for a remote or archived file arrived: repaint
    // just that row. The delegate keeps showing the generic icon until then.
    // One lookup per arrived thumbnail, not a walk of the whole listing: a
    // folder of a thousand remote photographs paints while they arrive, and a
    // scan per picture would make that quadratic.
    connect(&RemoteThumbnails::instance(), &RemoteThumbnails::ready, this,
            [this](const QString &uri) {
                const int row = rowOfUri(uri);
                if (row < 0)
                    return;
                const QModelIndex changed = index(row, 0);
                emit dataChanged(changed, changed);
            });

    m_thread.start();
}

DirModel::~DirModel()
{
    // Stop a folder-size scan before the thread waits: closing the window or
    // leaving the folder must not wait for a huge tree to be measured.
    m_worker->setCurrentToken(++m_token);
    m_thread.quit();
    m_thread.wait();
    delete m_scanClock;
}

void DirModel::setUri(const QString &uri)
{
    if (uri == m_uri)
        return;

    // Drop the old rows immediately. The scan is asynchronous, and keeping the
    // previous folder's rows visible under the new URI let a command act on a
    // name that belonged to the folder just left.
    beginResetModel();
    m_uri = uri;
    m_provisional = false;
    m_entries.clear();
    m_visible.clear();
    m_rowByUri.clear();
    m_rowByUriDirty = true;
    m_rowByName.clear();
    m_rowByNameDirty = true;
    m_lastError.clear();
    endResetModel();

    emit uriChanged(m_uri);
    emit loaded(0);
    startScan();
}

void DirModel::refresh()
{
    startScan();
}

void DirModel::setShowHidden(bool show)
{
    if (m_showHidden == show)
        return;
    m_showHidden = show;
    startScan();
}

void DirModel::setFolderSizesEnabled(bool enabled)
{
    if (m_folderSizes == enabled)
        return;
    m_folderSizes = enabled;
    // A rescan gives fresh entries, so turning the setting off drops the sizes
    // already shown and turning it on measures them.
    startScan();
}

void DirModel::setFilter(const QString &filter)
{
    if (m_filter == filter)
        return;

    // Reset before the rows change. Rebuilding first and announcing the reset
    // afterwards showed the new rows to a view that reads the row count while
    // the model is being reset, under the old model.
    emit aboutToReload();
    beginResetModel();
    m_filter = filter;
    rebuildVisible();
    endResetModel();
    emit loaded(m_visible.size());
}

void DirModel::setFlat(bool flat)
{
    if (m_flat == flat)
        return;
    m_flat = flat;
    startScan();
}

void DirModel::setSort(int column, Qt::SortOrder order)
{
    if (!SortState::isValidColumn(column))
        column = SortState::NameColumn;
    if (m_sortColumn == column && m_sortOrder == order)
        return;

    m_sortColumn = column;
    m_sortOrder = order;
    // The rows keep their indexes but change meaning. Without the reset the
    // view would still paint the old order and any persistent index would point
    // at a different file; the panel reselects by name afterwards.
    emit aboutToReload();
    beginResetModel();
    sortEntries();
    rebuildVisible();
    endResetModel();
    emit loaded(m_visible.size());
    emit sortChanged(m_sortColumn, m_sortOrder);
}

void DirModel::setSortColumn(int column)
{
    const Qt::SortOrder order =
        column == m_sortColumn
            ? (m_sortOrder == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder)
            : m_sortOrder;
    setSort(column, order);
}

void DirModel::startScan()
{
    if (m_uri.isEmpty())
        return;

    const quint64 token = ++m_token;
    // Tell the worker before the scan is queued, so a scan already running for
    // the folder just left stops instead of holding up this one.
    m_worker->setCurrentToken(token);
    if (qEnvironmentVariableIsSet("LISTISTA_LOG_LOAD_MS")) {
        if (!m_scanClock)
            m_scanClock = new QElapsedTimer;
        m_scanClock->start();
    }
    QMetaObject::invokeMethod(m_worker, "scan", Qt::QueuedConnection, Q_ARG(QString, m_uri),
                              Q_ARG(quint64, token), Q_ARG(bool, m_showHidden),
                              Q_ARG(bool, m_flat), Q_ARG(bool, m_folderSizes));
}

void DirModel::applyProvisional(const QString &uri, quint64 token, const QVector<Entry> &entries)
{
    // A newer navigation, or a newer rescan, makes this answer stale: the window
    // keeps showing what the newer scan produces instead of rows from the
    // folder that was left.
    if (token != m_token || uri != m_uri)
        return;

    beginResetModel();
    m_provisional = true;
    m_entries = entries;
    m_lastError.clear();
    // Deliberately not sorted: the order of the full listing is what matters,
    // and sorting a few hundred thousand names would delay the first paint by
    // as much as the first paint saves.
    rebuildVisible();
    endResetModel();
    // The rows the panel is showing are these names, so a reset of the full
    // listing has to restore the selection by name from them.
    m_loadedUri = uri;

    if (m_scanClock) {
        qInfo("listista: first rows for %s: %d rows in %lld ms", qPrintable(uri),
              int(m_entries.size()), (long long)m_scanClock->elapsed());
    }
    emit provisionalLoaded(uri, m_entries.size());
}

void DirModel::applyScan(const QString &uri, quint64 token, const QVector<Entry> &entries)
{
    if (token != m_token || uri != m_uri)
        return;

    // The rows already show this folder: the reset discards the selection and
    // current row, so let the panel capture them first. A load of a different
    // folder restores the state its navigation captured instead.
    if (uri == m_loadedUri)
        emit aboutToReload();

    beginResetModel();
    m_provisional = false;
    m_entries = entries;
    m_lastError.clear();
    QElapsedTimer passClock;
    passClock.start();
    sortEntries();
    const qint64 sortMs = passClock.elapsed();
    passClock.restart();
    rebuildVisible();
    const qint64 filterMs = passClock.elapsed();
    endResetModel();
    if (m_scanClock) {
        // Off unless LISTISTA_LOG_LOAD_MS is set. It separates the wait for the
        // scan from the two passes the UI thread runs, which is what tells a
        // slow filesystem apart from a slow model.
        const qint64 totalMs = m_scanClock->elapsed();
        qInfo("listista: listed %s: %d rows in %lld ms (wait %lld, sort %lld, filter %lld)",
              qPrintable(uri), int(m_entries.size()), (long long)totalMs,
              (long long)(totalMs - sortMs - filterMs), (long long)sortMs,
              (long long)filterMs);
    }
    m_loadedUri = uri;

    emit loaded(m_entries.size());
}

void DirModel::applyFolderSizes(const QString &uri, quint64 token,
                                const QVector<FolderSizeUpdate> &sizes, bool done)
{
    if (token != m_token || uri != m_uri)
        return;

    QHash<QString, int> updateIndex;
    updateIndex.reserve(sizes.size());
    for (int i = 0; i < sizes.size(); ++i)
        updateIndex.insert(sizes.at(i).name, i);

    QStringList changed;
    for (Entry &entry : m_entries) {
        if (!entry.isDir || entry.isSymLink || entry.unreadable || !entry.rawName.isEmpty())
            continue;
        const auto it = updateIndex.constFind(entry.name);
        if (it == updateIndex.constEnd())
            continue;
        const FolderSizeUpdate &update = sizes.at(*it);
        if (entry.hasFolderSize == update.hasSize
            && (!update.hasSize || entry.folderSize == update.bytes))
            continue;
        entry.hasFolderSize = update.hasSize;
        entry.folderSize = update.hasSize ? update.bytes : 0;
        changed.append(entry.name);
    }

    for (const QString &name : changed) {
        const int row = indexOf(name);
        if (row < 0)
            continue;
        const QModelIndex first = index(row, 0);
        emit dataChanged(first, first, {SizeBytesRole, SizeTextRole});
    }

    // Sizes can change the order of a Size sort. Sort once when the last batch
    // arrives and keep the selection and current row through the reset.
    if (done && m_sortColumn == DirModel::SizeColumn && !m_entries.isEmpty()) {
        emit aboutToReload();
        beginResetModel();
        sortEntries();
        rebuildVisible();
        endResetModel();
        emit loaded(m_visible.size());
    }
}

void DirModel::applyFailure(const QString &uri, quint64 token, const QString &error)
{
    if (token != m_token || uri != m_uri)
        return;

    if (uri == m_loadedUri)
        emit aboutToReload();

    // Both lists, not only the entries: rowCount() is the *visible* row count,
    // so leaving it behind after clearing the entries left the view asking for
    // rows that no longer existed. A folder that fails to reload (a share that
    // went away, an archive that was deleted while it was open) then read past
    // the end of an empty list on its next paint.
    beginResetModel();
    m_provisional = false;
    m_entries.clear();
    m_visible.clear();
    m_rowByUri.clear();
    m_rowByUriDirty = true;
    m_rowByName.clear();
    m_rowByNameDirty = true;
    endResetModel();
    m_loadedUri = uri;

    m_lastError = error;
    emit loaded(0);
    emit loadFailed(error);
}

void DirModel::sortEntries()
{
    const int column = m_sortColumn;
    const Qt::SortOrder order = m_sortOrder;

    // One three-way comparison per pair. Asking the key both ways, as this did,
    // doubled the work of a sort that runs on every load and every key press of
    // a sort command.
    const auto compareKeys = [column](const Entry &a, const Entry &b) -> int {
        switch (column) {
        case DirModel::SizeColumn: {
            // A folder sorts by its recursive size once it is known.
            const qint64 sizeA = a.isDir ? (a.hasFolderSize ? a.folderSize : 0) : a.size;
            const qint64 sizeB = b.isDir ? (b.hasFolderSize ? b.folderSize : 0) : b.size;
            if (sizeA != sizeB)
                return sizeA < sizeB ? -1 : 1;
            return 0;
        }
        case DirModel::DateColumn:
            if (a.modified != b.modified)
                return a.modified < b.modified ? -1 : 1;
            return 0;
        case DirModel::TypeColumn:
            return SortState::compareTypes(a.name, b.name);
        default:
            return SortState::compareNames(a.name, b.name);
        }
    };

    // Names are unique inside a folder and the comparator is total (equal keys
    // fall back to the name), so an unstable sort cannot reorder equal rows.
    std::sort(m_entries.begin(), m_entries.end(),
              [order, compareKeys](const Entry &a, const Entry &b) {
                  if (a.isDir != b.isDir)
                      return a.isDir; // directories always first

                  const int key = compareKeys(a, b);
                  if (key == 0) // equal keys: fall back to name order
                      return SortState::nameLess(a.name, b.name);

                  return order == Qt::AscendingOrder ? key < 0 : key > 0;
              });
}

void DirModel::rebuildVisible()
{
    m_visible.clear();
    m_visible.reserve(m_entries.size());
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_filter.isEmpty()
            || m_entries.at(i).name.contains(m_filter, Qt::CaseInsensitive))
            m_visible.append(i);
    }
    m_rowByUri.clear();
    m_rowByUriDirty = true;
    m_rowByName.clear();
    m_rowByNameDirty = true;
}

int DirModel::rowOfUri(const QString &uri)
{
    if (m_rowByUriDirty) {
        m_rowByUri.clear();
        m_rowByUri.reserve(m_visible.size());
        for (int row = 0; row < m_visible.size(); ++row)
            m_rowByUri.insert(VfsUri::childUri(m_uri, m_entries.at(m_visible.at(row)).name),
                              row);
        m_rowByUriDirty = false;
    }
    return m_rowByUri.value(uri, -1);
}

int DirModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return m_visible.size();
}

QVariant DirModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};

    const Entry &entry = m_entries.at(m_visible.at(index.row()));

    switch (role) {
    case Qt::DisplayRole:
        return entry.name;
    case SizeBytesRole:
        if (entry.isDir)
            return entry.hasFolderSize ? entry.folderSize : qint64(0);
        return entry.size;
    case SizeTextRole:
        // A provisional row has a name and no metadata yet. Say nothing rather
        // than claim the entry is zero bytes. A folder shows its recursive size
        // when it is known, and stays blank while the scan runs.
        if (entry.isDir)
            return entry.hasFolderSize ? humanSize(entry.folderSize) : QString();
        return entry.hasSize ? humanSize(entry.size) : QString();
    case ModifiedRole:
        return entry.modified;
    case ModifiedTextRole:
        return shortDate(entry.modified);
    case IsDirRole:
        return entry.isDir;
    case UriRole:
        return VfsUri::childUri(m_uri, entry.name);
    case EntryRole:
        return QVariant::fromValue(entry);
    case Qt::ToolTipRole:
        // A row's tooltip is the entry it stands for, not the display name
        // alone: the full path says where the file really is.
        return VfsUri::redactCredentials(VfsUri::childUri(m_uri, entry.name));
    default:
        return {};
    }
}

bool DirModel::hasRawNames() const
{
    for (const Entry &entry : m_entries) {
        if (!entry.rawName.isEmpty())
            return true;
    }
    return false;
}

QVector<Entry> DirModel::entriesForRows(const QVector<int> &visibleRows) const
{
    QVector<Entry> entries;
    entries.reserve(visibleRows.size());
    for (int row : visibleRows) {
        if (row < 0 || row >= m_visible.size())
            continue;
        entries.append(m_entries.at(m_visible.at(row)));
    }
    return entries;
}

QStringList DirModel::mimeTypes() const
{
    return {QStringLiteral("application/x-lister-items"), QStringLiteral("text/uri-list")};
}

QMimeData *DirModel::mimeData(const QModelIndexList &indexes) const
{
    auto *data = new QMimeData;
    QVector<DragPayload::Item> items;
    QList<QUrl> urls;

    for (const QModelIndex &index : indexes) {
        if (!index.isValid() || index.column() != 0)
            continue;

        const QString uri = index.data(UriRole).toString();
        const bool isDir = index.data(IsDirRole).toBool();
        items.append({uri, isDir});

        if (Vfs::isLocal(uri))
            urls.append(QUrl::fromLocalFile(Vfs::localPathOf(uri)));
    }

    data->setData(QStringLiteral("application/x-lister-items"), DragPayload::encode(items));
    if (!urls.isEmpty())
        data->setUrls(urls);

    return data;
}

Qt::DropActions DirModel::supportedDropActions() const
{
    return Qt::CopyAction | Qt::MoveAction;
}

Qt::ItemFlags DirModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags base = QAbstractListModel::flags(index);
    base |= Qt::ItemIsDragEnabled;
    if (!index.isValid())
        base |= Qt::ItemIsDropEnabled;

    if (index.isValid() && index.data(IsDirRole).toBool())
        base |= Qt::ItemIsDropEnabled;

    return base;
}

QString DirModel::refusalMessage(const QString &targetUri)
{
    return tr("Cannot write to %1.").arg(VfsUri::redactCredentials(targetUri));
}

bool DirModel::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                            const QModelIndex &parent)
{
    Q_UNUSED(row)
    Q_UNUSED(column)

    if (!Vfs::isLocal(m_uri))
        return false;

    // Dropping on a folder row means dropping into that folder; a drop on a
    // file row is not a folder the transfer can go into.
    QString targetUri = m_uri;
    if (parent.isValid()) {
        if (!parent.data(IsDirRole).toBool())
            return false;
        targetUri = VfsUri::childUri(m_uri, parent.data(Qt::DisplayRole).toString());
    }

    if (!Vfs::isLocal(targetUri))
        return false;
    const QFileInfo targetInfo(Vfs::localPathOf(targetUri));
    if (!targetInfo.isDir())
        return false;
    if (!Vfs::writableLocation(targetUri)) {
        emit dropRefused(refusalMessage(targetUri));
        return false;
    }

    // A dropped image (from a browser or another application) becomes a PNG in
    // the target folder instead of being ignored.
    if (data->hasImage() && !data->hasUrls()) {
        const QImage image = qvariant_cast<QImage>(data->imageData());
        QString written;
        QString error;
        if (!ClipboardToFile::saveImage(VfsUri::parse(targetUri).toLocalPath(), image, &written,
                                        &error))
            return false;
        refresh();
        return true;
    }

    QVector<FileOps::CopyItem> items;

    const QByteArray custom = data->data(QStringLiteral("application/x-lister-items"));
    if (!custom.isEmpty()) {
        const QStringList lines = QString::fromUtf8(custom).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QVector<DragPayload::Item> dropped = DragPayload::decode(custom);
        for (const DragPayload::Item &entry : dropped) {
            FileOps::CopyItem item;
            item.isDir = entry.isDir;
            item.uri = entry.uri;
            items.append(item);
        }
    } else if (data->hasUrls()) {
        const QList<QUrl> urls = data->urls();
        for (const QUrl &url : urls) {
            if (!url.isLocalFile())
                continue;
            FileOps::CopyItem item;
            item.uri = url.toString();
            // A dropped link to a folder is a link, not the folder it names:
            // copying it as a folder would duplicate the whole tree.
            const QFileInfo dropped(url.toLocalFile());
            item.isDir = dropped.isDir() && !dropped.isSymLink();
            items.append(item);
        }
    }

    // Dropping a folder into itself would recurse, and *moving* an entry
    // back into the folder it lives in would delete it. A copy into that
    // folder is a real duplicate ("copy here"), so only moves are refused
    // for the source folder. Keep the valid items of a mixed selection and
    // reject the drop when none remain.
    const bool moveFiles = action == Qt::MoveAction;
    for (int i = items.size() - 1; i >= 0; --i) {
        const FileOps::CopyItem &item = items.at(i);
        if (item.uri == targetUri)
            items.removeAt(i);
        else if (moveFiles && VfsUri::sameFolder(VfsUri::parentUri(item.uri), targetUri))
            items.removeAt(i);
    }

    if (items.isEmpty())
        return false;

    // Hand the work to the window: a copy belongs in a task with progress and a
    // cancel button, not in the event loop of the model.
    emit transferRequested(items, targetUri, action == Qt::MoveAction);
    return true;
}

int DirModel::indexOf(const QString &name) const
{
    if (m_rowByNameDirty) {
        m_rowByName.clear();
        m_rowByName.reserve(m_visible.size());
        for (int row = 0; row < m_visible.size(); ++row) {
            const QString &shown = m_entries.at(m_visible.at(row)).name;
            // The first row of a name wins, as the linear walk did.
            if (!m_rowByName.contains(shown))
                m_rowByName.insert(shown, row);
        }
        m_rowByNameDirty = false;
    }
    return m_rowByName.value(name, -1);
}

DirModel::EntryCounts DirModel::visibleCounts() const
{
    EntryCounts counts;
    counts.total = m_visible.size();

    for (int row : m_visible) {
        const Entry &entry = m_entries.at(row);
        if (entry.unreadable)
            ++counts.unreadable;
        else if (entry.isSymLink)
            ++counts.symlinks;
        else if (entry.isDir)
            ++counts.folders;
        else
            ++counts.files;
    }

    return counts;
}
