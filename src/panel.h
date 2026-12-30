#pragma once

#include <QImage>
#include <QSize>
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

// What the preview pane shows for a file: its picture decoded at the pane's
// size when it is an image, else the text the pane shows for it.
struct PreviewContent
{
    QImage image;
    QString text;
};

// Raise Qt's image allocation limit so that the preview and the thumbnails
// decode very large pictures instead of refusing them. Safe to call more than
// once.
void allowLargePreviewImages();

// The preview of the file at `localPath`, for the pane that is `paneSize`
// large. Touches no widget, so it runs on a worker thread.
PreviewContent previewOfLocalFile(const QString &localPath, const QString &name,
                                  const QSize &paneSize);

// How much of an archive member or a remote file is read for a preview: enough
// for the kind to be recognised and for the text sample the pane shows.
constexpr int kPreviewHeadBytes = 64 * 1024;

// Describe a preview from the first bytes of an entry inside an archive or on
// a server. Returns false when the head is not enough and the entry must be
// read whole first (a picture larger than the head). Touches no widget.
bool previewFromHead(const QString &name, const QByteArray &head, const QSize &paneSize,
                     PreviewContent *content);

// Where the preview of an entry inside an archive or on a server is written
// while it is read. Unique per request; the reader removes it when done.
QString previewTempPath(const QString &name);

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
    // The window pauses the folder watcher while a task runs, so the task's
    // own writes do not trigger repeated full rescans of this panel.
    void setWatchPaused(bool paused);

    void setPreviewVisible(bool visible);
    bool previewVisible() const { return m_previewVisible; }

    // Called by the window when the task that fetches an archive member or a
    // remote file for the pane has finished. A stale generation is ignored,
    // because a newer position already owns the pane.
    void applyPreviewOutcome(int generation, const QImage &image, const QString &text);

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
    // Automatic recursive folder sizes, for this panel and every Miller column.
    void setFolderSizesEnabled(bool enabled);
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
    // The pane needs slow work off the window thread: reading an entry inside
    // an archive or on a server runs as a task in the window, with progress
    // and a stop. The outcome comes back through applyPreviewOutcome.
    void previewFetchRequested(Panel *panel, const QString &uri, const QString &name,
                               int generation, const QSize &paneSize);
    // Preview work that was running for this panel is no longer wanted.
    void previewFetchCancelled(Panel *panel);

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
    void showPreviewContent(const PreviewContent &content);
    void applyActiveStyle();

    QLabel *m_empty = nullptr;
    QLabel *m_preview = nullptr;
    bool m_previewVisible = false;
    // Numbers every preview request, so a result for an older position is
    // dropped. m_previewFetchPending is true while the window's fetch task for
    // this panel is still outstanding.
    int m_previewGeneration = 0;
    bool m_previewFetchPending = false;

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
