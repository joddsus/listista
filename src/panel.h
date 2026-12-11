#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "entry.h"
#include "folderviews.h"

class DirModel;
class ListerHeader;
class ListerView;
class MillerColumnsView;
class QFrame;
class QStackedWidget;
class QLabel;
class QLineEdit;
class FolderWatcher;

// One side of the window: an address bar, a lister and a status line. Two of
// these make the SRC/DEST pair that is the whole point of the layout.
class Panel : public QWidget
{
    Q_OBJECT

public:
    explicit Panel(QWidget *parent = nullptr);

    DirModel *model() const { return m_model; }
    ListerView *view() const { return m_view; }

    QString uri() const;
    void setUri(const QString &uri);

    void setActive(bool active);
    bool isActive() const { return m_active; }

    void setPreviewVisible(bool visible);
    bool previewVisible() const { return m_previewVisible; }

    // The panel's view as one value, so the window can remember it, compare it
    // and restore it without knowing how Miller columns and the icon grid are
    // built.
    FolderViews::Mode viewMode() const;
    void setViewMode(FolderViews::Mode mode);

    // Sorting is one value for the whole panel and applies in every view, not
    // only the details list where the column header lives.
    int sortColumn() const;
    Qt::SortOrder sortOrder() const;
    void setSort(int column, Qt::SortOrder order);
    void setSortColumn(int column);
    void setShowHidden(bool show);
    // The same filter the Ctrl+F bar applies, kept on the flat model and every
    // open Miller column so both views summarize the same visible rows.
    void setFilter(const QString &filter);
    // The text in the folder filter bar, so a session can remember and
    // restore it. Setting it updates the model and every open Miller column.
    QString filterText() const;
    void setFilterText(const QString &text);

    bool millerView() const;
    void setMillerView(bool miller);
    bool flatView() const;
    void setFlatView(bool flat);
    MillerColumnsView *millerColumnsView() const { return m_miller; }

    QStringList selection() const;
    QStringList selectedUris() const;
    QString currentName() const;
    // The row under the cursor, or empty when no row is current (currentUri()
    // falls back to the folder itself, which is not an entry to preview).
    QString cursorUri() const;
    QString currentUri() const;

    // The list the user is looking at: the single lister, or the rightmost
    // column in Miller mode. Selection commands and their counts use these.
    ListerView *visibleListView() const;
    DirModel *visibleListModel() const;
    int visibleRowCount() const;
    int visibleSelectionCount() const;
    // The entries the selection summary describes: the selected rows of the
    // rightmost Miller column with a selection, or the flat list's selection.
    QVector<Entry> selectedEntries() const;
    // The entry under the cursor, or a default Entry when no row is current.
    // Its rawName is the entry's exact bytes when its name is not valid UTF-8.
    Entry currentEntry() const;
    // The text a person sees in this panel's footer, including the split
    // folder/file/symlink/unreadable counts.
    QString statusText() const;
    void selectAllVisible();
    void clearVisibleSelection();
    void invertVisibleSelection();

    void focusPathBar();
    void focusLister();
    void focusFilterBar();
    void selectName(const QString &name);

    bool canGoBack() const;
    bool canGoForward() const;
    void goBack();
    void goForward();
    // Up is also a place the user came from: entering the parent folder puts
    // the cursor back on the folder that was just left.
    void goUp();
    QStringList recentFolders(int maxEntries = 12) const;

    static QString displayFor(const QString &uri);

signals:
    void commandRequested(const QString &commandId);
    // A click or focus inside this panel means it is the one commands should
    // act on, even if the window's last explicit activation was the other side.
    void activationRequested();
    void uriChanged(const QString &uri);
    void contextMenuRequested(const QPoint &globalPos);
    // A refusal that happens inside the panel itself, such as a drag it will
    // not start, so the window can say why in its status line.
    void messageRequested(const QString &text);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // What the user was looking at in one folder. History keeps this per
    // entry, so Back and Forward return to the same file, not just the path.
    struct ListingState {
        QString currentName;
        QStringList selectedNames;
        // The open Miller columns, root first. Empty for the flat views.
        QStringList millerPath;
    };

    struct HistoryEntry : ListingState {
        QString uri;
    };

    void navigateTo(const QString &uri, const ListingState *restore = nullptr);
    void captureHistoryState();
    void restorePendingState();
    void recordHistory(const QString &uri);
    void updateWatchPath();
    void updateStatus();
    void updateEmptyState();
    void updatePreview();
    void applyActiveStyle();

    QLabel *m_empty = nullptr;
    QLabel *m_preview = nullptr;
    bool m_previewVisible = false;

    QFrame *m_frame = nullptr;
    QLineEdit *m_pathBar = nullptr;
    QLineEdit *m_filterBar = nullptr;
    ListerHeader *m_header = nullptr;
    QStackedWidget *m_viewStack = nullptr;
    ListerView *m_view = nullptr;
    MillerColumnsView *m_miller = nullptr;
    DirModel *m_model = nullptr;
    QLabel *m_status = nullptr;
    bool m_active = false;

    QVector<HistoryEntry> m_history;
    int m_historyIndex = -1;
    bool m_navigatingHistory = false;
    bool m_hasPendingRestore = false;
    QString m_pendingUri;
    ListingState m_pendingState;
    bool m_syncingMiller = false;
    FolderWatcher *m_watcher = nullptr;
};
