#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QThread>
#include <QVector>

#include "dirworker.h"
#include "entry.h"
#include "fileops.h"

// Holds one listing and the sort state for it. Scanning happens in a worker
// thread; the model only ever mutates on the UI thread.
class DirModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Roles {
        SizeBytesRole = Qt::UserRole + 1,
        SizeTextRole,
        ModifiedRole,
        ModifiedTextRole,
        IsDirRole,
        UriRole,
        // The whole entry, so a command can see the exact bytes of a local
        // name that has no QString form without asking the backend again.
        EntryRole,
    };

    enum Column { NameColumn = 0, SizeColumn = 1, DateColumn = 2, TypeColumn = 3 };

    // The visible listing split into exclusive row kinds. Unreadable wins over
    // the row's nominal kind, so the parts add up to total.
    struct EntryCounts {
        int total = 0;
        int folders = 0;
        int files = 0;
        int symlinks = 0;
        int unreadable = 0;
    };

    explicit DirModel(QObject *parent = nullptr);
    ~DirModel() override;

    QString uri() const { return m_uri; }
    void setUri(const QString &uri);
    void refresh();

    bool showHidden() const { return m_showHidden; }
    void setShowHidden(bool show);

    // Automatic recursive folder sizes in the Size column. Off means the
    // worker does no size pass at all; folder rows show no size.
    bool folderSizesEnabled() const { return m_folderSizes; }
    void setFolderSizesEnabled(bool enabled);

    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);

    bool flat() const { return m_flat; }
    void setFlat(bool flat);

    int sortColumn() const { return m_sortColumn; }
    Qt::SortOrder sortOrder() const { return m_sortOrder; }
    // Sets the sort exactly; choosing the same key and direction again is a
    // no-op, so a menu command is predictable instead of toggling.
    void setSort(int column, Qt::SortOrder order);
    // A header click: a new key keeps the current direction, the same key
    // flips it.
    void setSortColumn(int column);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    const Entry &entry(int row) const { return m_entries.at(row); }
    // The entries behind the given visible rows, in selection order. Used by
    // the selection summary, which must describe what the user sees.
    QVector<Entry> entriesForRows(const QVector<int> &visibleRows) const;
    // The visible row showing `name`, or -1. Uses a hash index built on first
    // use and dropped whenever the visible rows change.
    int indexOf(const QString &name) const;
    EntryCounts visibleCounts() const;
    // True while any row holds a local name that is not valid UTF-8. Used by
    // the views that cannot show such a name, so they can say so instead of
    // pretending the folder is complete.
    bool hasRawNames() const;

    // Drag and drop: dragging out of a lister uses a private MIME type that
    // keeps the URI, and text/uri-list so other applications can accept it.
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    Qt::DropActions supportedDropActions() const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    // The message for a destination that cannot be written. A drop and the
    // F5/copy command both say it in the status line, so they read alike.
    static QString refusalMessage(const QString &targetUri);

    QString lastError() const { return m_lastError; }
    // True while the rows are the names of a large folder and their metadata is
    // still being read. The footer says so instead of describing names as if
    // they were the finished listing.
    bool isProvisional() const { return m_provisional; }

signals:
    void uriChanged(const QString &uri);
    // The names of a large folder, shown before the full listing arrives. No
    // loaded() follows it: a provisional load is not settled, so selection or
    // scroll restoration must wait for the real one.
    void provisionalLoaded(const QString &uri, int count);
    void loaded(int count);
    // An automatic reload (the folder watcher, or the refresh after a
    // completed operation) is about to reset the rows, and with them the
    // selection and current row. The panel captures both by name here.
    void aboutToReload();
    // A drop landed on this listing. The window runs the transfer as a task, so
    // the model never blocks on a copy of several gigabytes.
    void transferRequested(const QVector<FileOps::CopyItem> &items, const QString &targetUri,
                           bool moveFiles);
    // A drop that cannot be performed for a reason worth telling the user,
    // such as a destination that cannot be written. The window shows it.
    void dropRefused(const QString &reason);
    void sortChanged(int column, Qt::SortOrder order);
    void loadFailed(const QString &error);

private slots:
    void applyProvisional(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void applyScan(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void applyFolderSizes(const QString &uri, quint64 token,
                          const QVector<FolderSizeUpdate> &sizes, bool done);
    void applyFailure(const QString &uri, quint64 token, const QString &error);

private:
    void startScan();
    void sortEntries();
    void rebuildVisible();
    // The visible row showing `uri`, or -1. Built on demand and dropped on
    // every rebuilt listing, so a folder of remote thumbnails does not pay for
    // an index it never asks for.
    int rowOfUri(const QString &uri);

    QString m_uri;
    // Only used when LISTISTA_LOG_LOAD_MS is set: how long a listing took, so a
    // slow folder can be measured on the real binary instead of guessed at.
    class QElapsedTimer *m_scanClock = nullptr;
    // The folder whose rows the model holds, so a rescan of the same folder is
    // told apart from a navigation into a different one.
    QString m_loadedUri;
    QString m_lastError;
    QVector<Entry> m_entries;
    QVector<int> m_visible;
    QHash<QString, int> m_rowByUri;
    bool m_rowByUriDirty = true;
    // The visible row showing each name, built on demand. Sorting and
    // restoring a large selection looks up every selected name; walking the
    // listing for each one made that quadratic.
    mutable QHash<QString, int> m_rowByName;
    mutable bool m_rowByNameDirty = true;
    QString m_filter;
    quint64 m_token = 0;
    bool m_showHidden = true;
    bool m_folderSizes = true;
    bool m_flat = false;
    bool m_provisional = false;
    int m_sortColumn = NameColumn;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;

    QThread m_thread;
    DirWorker *m_worker = nullptr;
};
