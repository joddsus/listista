#include "panel.h"
#include "clipboardtofile.h"
#include "dirmodel.h"
#include "folderviews.h"
#include "folderwatcher.h"
#include "format.h"
#include "listerheader.h"
#include "listerview.h"
#include "millercolumnsview.h"
#include "recentfolders.h"
#include "selectionsummary.h"
#include "selectionstate.h"
#include "sortstate.h"
#include "vfs.h"

#include <QAbstractItemView>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include "rawwalk.h"
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QImageReader>
#include <QKeyEvent>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMimeDatabase>
#include <QPixmap>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStorageInfo>
#include <QThreadPool>
#include <QVBoxLayout>

#include <atomic>
#include <memory>

Panel::Panel(QWidget *parent)
    : QWidget(parent)
{
    m_frame = new QFrame(this);
    m_frame->setObjectName(QStringLiteral("listerFrame"));

    m_pathBar = new QLineEdit(m_frame);
    m_pathBar->setFrame(false);
    m_pathBar->setPlaceholderText(tr("Path or address, e.g. ftp://host/folder"));
    m_pathBar->setStyleSheet(QStringLiteral(
        "QLineEdit { padding: 4px 8px; border: none; background: transparent; }"));

    m_filterBar = new QLineEdit(m_frame);
    m_filterBar->setFrame(false);
    m_filterBar->setPlaceholderText(tr("Filter this folder…"));
    m_filterBar->setStyleSheet(QStringLiteral(
        "QLineEdit { padding: 4px 8px; border: none; background: palette(base); }"));
    m_filterBar->hide();
    m_filterBar->installEventFilter(this);

    m_model = new DirModel(this);
    m_view = new ListerView(m_frame);
    m_view->setModel(m_model);
    m_header = new ListerHeader(m_view, m_frame);

    // Miller columns are a view of this panel, not a secondary dock. The same
    // path bar, filter and status line stay in place while the body switches
    // between the flat lister and the column browser.
    m_viewStack = new QStackedWidget(m_frame);
    m_viewStack->addWidget(m_view);
    m_miller = new MillerColumnsView(m_viewStack);
    m_viewStack->addWidget(m_miller);
    m_viewStack->setCurrentWidget(m_view);

    m_status = new QLabel(m_frame);
    // The status line is informational and its text grows with the folder
    // ("12 items · 10 folders · 2 files · sort · free space"). A QLabel reports
    // its text width as its minimum, which would make the whole window
    // unshrinkable on a narrow screen. Ignore that hint and clip the text
    // instead of blocking the layout.
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_status->setMinimumWidth(0);

    m_preview = new QLabel(m_frame);
    m_preview->setObjectName(QStringLiteral("previewPane"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setWordWrap(true);
    m_preview->setMinimumHeight(96);
    m_preview->setMaximumHeight(140);
    m_preview->setStyleSheet(QStringLiteral("QLabel { background: palette(base); border-top: 1px solid palette(mid); }"));
    m_preview->setText(tr("Preview"));
    QFont statusFont = m_status->font();
    statusFont.setPointSizeF(statusFont.pointSizeF() * 0.9);
    m_status->setFont(statusFont);
    m_status->setContentsMargins(8, 3, 8, 3);

    auto *layout = new QVBoxLayout(m_frame);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_pathBar);
    layout->addWidget(m_filterBar);
    layout->addWidget(m_header);
    layout->addWidget(m_viewStack, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_preview);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_frame);

    setFocusProxy(m_view);

    connect(m_pathBar, &QLineEdit::returnPressed, this, [this]() {
        const QString entered = m_pathBar->text().trimmed();
        if (!entered.isEmpty())
            setUri(entered);
        focusLister();
    });
    connect(m_filterBar, &QLineEdit::textChanged, this, &Panel::setFilter);
    connect(m_model, &DirModel::uriChanged, this, [this](const QString &uri) {
        m_pathBar->setText(displayFor(uri));
        m_pathBar->setCursorPosition(m_pathBar->text().size());
        recordHistory(uri);
        emit uriChanged(uri);
    });
    connect(m_model, &DirModel::loaded, this, [this](int count) {
        if (count > 0)
            restorePendingState();
        updateStatus();
    });
    connect(m_model, &DirModel::provisionalLoaded, this, [this](const QString &, int) {
        // The names are rows: an empty-state label left over from the load or
        // the previous folder must not sit on top of them.
        updateEmptyState();
        updateStatus();
    });
    connect(m_model, &DirModel::loadFailed, this, [this](const QString &error) {
        m_status->setText(error);
    });
    connect(m_model, &DirModel::sortChanged, m_header, &ListerHeader::setSortIndicator);
    connect(m_model, &DirModel::sortChanged, this, [this]() { updateStatus(); });
    connect(m_header, &ListerHeader::sortRequested, this, &Panel::setSortColumn);
    connect(m_view, &ListerView::commandRequested, this, &Panel::commandRequested);
    connect(m_view, &ListerView::itemActivated, this, [this](const QModelIndex &) {
        emit commandRequested(QStringLiteral("lister.open"));
    });
    connect(m_miller, &MillerColumnsView::directoryActivated, this, [this](const QString &uri) {
        m_syncingMiller = true;
        setUri(uri);
        m_syncingMiller = false;
    });
    connect(m_miller, &MillerColumnsView::fileActivated, this, [this](const QString &uri) {
        const QString parent = VfsUri::parentUri(uri);
        const QString name = QFileInfo(uri).fileName();
        if (!parent.isEmpty()) {
            m_syncingMiller = true;
            setUri(parent);
            m_syncingMiller = false;
            selectName(name);
        }
        emit commandRequested(QStringLiteral("lister.open"));
    });
    connect(m_view, &ListerView::contextMenuRequested, this, &Panel::contextMenuRequested);
    connect(m_view, &ListerView::dragRefused, this, &Panel::messageRequested);
    connect(m_view, &ListerView::imageDropped, this, [this](const QImage &image) {
        const QString targetDir = Vfs::isLocal(uri()) ? Vfs::localPathOf(uri()) : QString();
        if (targetDir.isEmpty() || !Vfs::writableLocation(uri()))
            return;
        QString written;
        QString error;
        if (ClipboardToFile::saveImage(targetDir, image, &written, &error)) {
            model()->refresh();
            selectName(QFileInfo(written).fileName());
        }
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this](const QItemSelection &, const QItemSelection &) { updateStatus(); updatePreview(); });
    connect(m_miller, &MillerColumnsView::selectionChanged, this, [this]() {
        updateStatus();
        updatePreview();
    });
    connect(m_miller, &MillerColumnsView::visibleListingLoaded, this, [this]() {
        if (m_hasPendingRestore)
            restorePendingState();
        updateStatus();
    });

    // A lister with nothing in it should say so, not look broken.
    m_empty = new QLabel(m_view->viewport());
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setAttribute(Qt::WA_TransparentForMouseEvents);
    QPalette emptyPalette = m_empty->palette();
    emptyPalette.setColor(QPalette::WindowText, emptyPalette.color(QPalette::Mid));
    m_empty->setPalette(emptyPalette);
    m_empty->hide();
    m_view->viewport()->installEventFilter(this);

    connect(m_model, &DirModel::loaded, this, [this](int) {
        updateEmptyState();
        // A new folder has a new selection (usually none) but the selection
        // signal does not always fire, so the pane kept the previous folder's
        // entry. It describes what is under the cursor now, or nothing.
        updatePreview();
    });
    connect(m_model, &DirModel::loadFailed, this, [this](const QString &) {
        updateEmptyState();
        updatePreview();
    });
    connect(m_model, &DirModel::uriChanged, this, [this](const QString &) {
        updateEmptyState();
        updatePreview();
    });

    // An automatic reload resets the model, and with it the selection and
    // the current row. Capture both by name before the scan starts; the load
    // that follows puts them back through the same pending state a
    // navigation restores, so the watcher and the refresh after a completed
    // operation keep the user's place.
    // A reset of the rows the panel is showing would drop the selection and
    // the current row; DirModel announces it right before the reset, so this
    // captures them while they still name the rows the view shows.
    connect(m_model, &DirModel::aboutToReload, this, [this]() {
        m_hasPendingRestore = true;
        m_pendingUri = m_model->uri();
        m_pendingState = ListingState();
        m_pendingState.currentName = currentName();
        m_pendingState.selectedNames = selection();
        if (millerView() && m_miller)
            m_pendingState.millerPath = m_miller->openUris();
    });

    // Local folders refresh themselves when something changes on disk, the way
    // Listi's file monitoring does. A short timer coalesces the burst of
    // notifications a single copy or extraction produces into one rescan.
    m_watcher = new FolderWatcher(this);
    connect(m_watcher, &FolderWatcher::folderChanged, this,
            [this](const QString &) { m_model->refresh(); });
    connect(m_model, &DirModel::uriChanged, this, [this](const QString &) {
        updateWatchPath();
    });

    m_header->setSortIndicator(m_model->sortColumn(), m_model->sortOrder());
    applyActiveStyle();
    updateStatus();
}

QString Panel::displayFor(const QString &uri)
{
    const VfsUri parsed = VfsUri::parse(uri);
    if (parsed.isLocal())
        return parsed.path;
    // The address bar is display text: it must never show a server password,
    // even when the panel's own address still carries it for the connection.
    return VfsUri::redactCredentials(parsed.toString());
}

QString Panel::uri() const
{
    return m_model->uri();
}

void Panel::setUri(const QString &uri)
{
    captureHistoryState();
    navigateTo(uri);
}

void Panel::navigateTo(const QString &uri, const ListingState *restore)
{
    // The restore is armed before the model clears: DirModel reports an empty
    // load immediately and the real rows asynchronously, so restoring has to
    // wait for the load that actually has the remembered names.
    m_hasPendingRestore = restore != nullptr;
    m_pendingUri = uri;
    if (restore)
        m_pendingState = *restore;

    m_model->setUri(uri);
    updateWatchPath();
    // Only a visible column stack is kept in step. A hidden one is brought up
    // to date by setMillerView(), which reads this panel's URI when the stack
    // is shown. Doing it here made every panel scan its folder twice: once for
    // the visible list and once for a Miller column stack nobody was looking
    // at, which doubled the wait on a folder with thousands of entries.
    if (m_miller && !m_syncingMiller && millerView())
        m_miller->setRootUri(uri);

    // A folder whose view was remembered opens that way. Descending inside
    // Miller columns deliberately keeps the column browser, so this only
    // applies to a real navigation.
    FolderViews::Mode remembered = FolderViews::Mode::Details;
    if (!m_syncingMiller && FolderViews::storedMode(uri, &remembered)
        && remembered != viewMode()) {
        setViewMode(remembered);
    }
}

void Panel::updateWatchPath()
{
    m_watcher->setFolder(Vfs::isLocal(uri()) ? Vfs::localPathOf(uri()) : QString());
}

void Panel::setWatchPaused(bool paused)
{
    m_watcher->setPaused(paused);
}

void Panel::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    applyActiveStyle();
    updateStatus();
}

FolderViews::Mode Panel::viewMode() const
{
    if (millerView())
        return FolderViews::Mode::Miller;
    return m_view->folderViewMode();
}

void Panel::setViewMode(FolderViews::Mode mode)
{
    if (mode == FolderViews::Mode::Miller) {
        setMillerView(true);
        return;
    }
    setMillerView(false);
    m_view->setFolderViewMode(mode);
    // The column header belongs to the details list; every grid draws its own
    // cells and ignores it.
    m_header->setVisible(mode == FolderViews::Mode::Details);
    updateStatus();
}

int Panel::sortColumn() const
{
    return m_model->sortColumn();
}

Qt::SortOrder Panel::sortOrder() const
{
    return m_model->sortOrder();
}

void Panel::setSort(int column, Qt::SortOrder order)
{
    if (column == m_model->sortColumn() && order == m_model->sortOrder())
        return;

    // Sorting reorders the rows; without this the same row numbers would stay
    // selected and point at different files afterwards.
    const QStringList selected = selection();
    const QString current = currentName();
    m_model->setSort(column, order);
    if (m_miller)
        m_miller->setSort(column, order);
    if (!m_view->selectionModel())
        return;
    QItemSelectionModel *selection = m_view->selectionModel();
    // One batched selection: selecting each name on its own signalled the
    // update of status and preview for every row, which was quadratic for a
    // large selection.
    QVector<int> restored;
    restored.reserve(selected.size());
    for (const QString &name : selected) {
        const int row = m_model->indexOf(name);
        if (row >= 0)
            restored.append(row);
    }
    SelectionState::selectRows(selection, restored);
    // Keep the current file current without letting setCurrentIndex replace the
    // selection that was just restored: sorting must not collapse a
    // multi-selection to one row.
    if (!current.isEmpty()) {
        const int row = m_model->indexOf(current);
        if (row >= 0) {
            const QModelIndex index = m_model->index(row, 0);
            selection->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            m_view->scrollTo(index, QAbstractItemView::EnsureVisible);
        }
    }
    updateStatus();
}

void Panel::setSortColumn(int column)
{
    const Qt::SortOrder order =
        column == sortColumn()
            ? (sortOrder() == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder)
            : sortOrder();
    setSort(column, order);
}

bool Panel::millerView() const
{
    return m_viewStack && m_viewStack->currentWidget() == m_miller;
}

bool Panel::flatView() const
{
    return m_model->flat();
}

void Panel::setFlatView(bool flat)
{
    m_model->setFlat(flat);
    if (flat)
        setMillerView(false);
    updateStatus();
}

void Panel::setMillerView(bool miller)
{
    if (!m_viewStack || !m_miller)
        return;
    m_viewStack->setCurrentWidget(miller ? static_cast<QWidget *>(m_miller)
                                         : static_cast<QWidget *>(m_view));
    m_header->setVisible(!miller && m_view->folderViewMode() == FolderViews::Mode::Details);
    if (miller) {
        m_miller->setShowHidden(m_model->showHidden());
        m_miller->setFilter(m_filterBar->text());
        m_miller->setRootUri(uri());
    }
    updateEmptyState();
    updateStatus();
}

void Panel::setShowHidden(bool show)
{
    m_model->setShowHidden(show);
    if (m_miller)
        m_miller->setShowHidden(show);
}

void Panel::setFolderSizesEnabled(bool enabled)
{
    m_model->setFolderSizesEnabled(enabled);
    if (m_miller)
        m_miller->setFolderSizesEnabled(enabled);
}

void Panel::setFilter(const QString &filter)
{
    m_model->setFilter(filter);
    if (m_miller)
        m_miller->setFilter(filter);
}

QString Panel::filterText() const
{
    return m_filterBar ? m_filterBar->text() : QString();
}

void Panel::setFilterText(const QString &text)
{
    if (m_filterBar)
        m_filterBar->setText(text);
    else
        setFilter(text);
}

void Panel::setPreviewVisible(bool visible)
{
    m_previewVisible = visible;
    if (!m_preview)
        return;
    m_preview->setVisible(visible);
    // The pane is kept up to date while it is hidden only by its own selection
    // signal, so opening it again must not show a stale entry.
    if (visible)
        updatePreview();
}

void Panel::applyActiveStyle()
{
    const QColor accent = palette().color(m_active ? QPalette::Highlight : QPalette::Mid);
    m_frame->setStyleSheet(QStringLiteral("QFrame#listerFrame { border: 1px solid %1; }")
                               .arg(accent.name()));

    QPalette barPalette = m_pathBar->palette();
    barPalette.setColor(QPalette::Base, palette().color(QPalette::Window));
    m_pathBar->setPalette(barPalette);
}

QString Panel::cursorUri() const
{
    if (millerView() && m_miller) {
        const QStringList uris = m_miller->selectedUris();
        return uris.isEmpty() ? QString() : uris.first();
    }
    const QModelIndex index = m_view->currentIndex();
    if (!index.isValid())
        return QString();
    return index.data(DirModel::UriRole).toString();
}

QString Panel::currentName() const
{
    if (millerView() && m_miller)
        return m_miller->currentName();
    return m_view->currentName();
}

QString Panel::currentUri() const
{
    if (millerView() && m_miller) {
        const QStringList uris = m_miller->selectedUris();
        if (!uris.isEmpty())
            return uris.first();
        return uri();
    }
    const QModelIndex index = m_view->currentIndex();
    if (!index.isValid())
        return uri();
    return index.data(DirModel::UriRole).toString();
}

QStringList Panel::selection() const
{
    if (millerView() && m_miller)
        return m_miller->selectedNames();

    // One name per selected row, and no stale cell indexes.
    QStringList names;
    const QVector<int> rows = SelectionState::selectedRows(m_view->selectionModel());
    names.reserve(rows.size());
    for (int row : rows)
        names.append(m_model->index(row, 0).data(Qt::DisplayRole).toString());
    return names;
}

QStringList Panel::selectedUris() const
{
    // In the Miller browser the visible selection lives in its columns; the
    // single-column view is hidden and its old selection must not be used.
    if (millerView() && m_miller)
        return m_miller->selectedUris();

    QStringList uris;
    const QVector<int> rows = SelectionState::selectedRows(m_view->selectionModel());
    uris.reserve(rows.size());
    for (int row : rows)
        uris.append(m_model->index(row, 0).data(DirModel::UriRole).toString());
    return uris;
}

ListerView *Panel::visibleListView() const
{
    if (millerView() && m_miller)
        return m_miller->visibleListView();
    return m_view;
}

DirModel *Panel::visibleListModel() const
{
    if (millerView() && m_miller)
        return m_miller->visibleListModel();
    return m_model;
}

int Panel::visibleRowCount() const
{
    const DirModel *model = visibleListModel();
    return model ? model->rowCount() : 0;
}

int Panel::visibleSelectionCount() const
{
    return selectedEntries().size();
}

QVector<Entry> Panel::selectedEntries() const
{
    if (millerView() && m_miller)
        return m_miller->selectedEntries();
    const QVector<int> rows = SelectionState::selectedRows(m_view->selectionModel());
    return m_model->entriesForRows(rows);
}

Entry Panel::currentEntry() const
{
    if (millerView() && m_miller) {
        const QVector<Entry> entries = m_miller->selectedEntries();
        return entries.isEmpty() ? Entry() : entries.first();
    }
    const QModelIndex index = m_view->currentIndex();
    if (!index.isValid() || !m_model)
        return Entry();
    // entry(row) is the internal index; after a filter it is not the row shown.
    const QVector<Entry> entries = m_model->entriesForRows({index.row()});
    return entries.isEmpty() ? Entry() : entries.first();
}

QString Panel::statusText() const
{
    return m_status->text();
}

void Panel::selectAllVisible()
{
    if (millerView() && m_miller) {
        m_miller->selectAllVisible();
        return;
    }
    SelectionState::apply(m_view->selectionModel(),
                          SelectionState::allRows(m_model->rowCount()));
}

void Panel::clearVisibleSelection()
{
    if (millerView() && m_miller) {
        m_miller->clearVisibleSelection();
        return;
    }
    SelectionState::apply(m_view->selectionModel(), {});
}

void Panel::invertVisibleSelection()
{
    if (millerView() && m_miller) {
        m_miller->invertVisibleSelection();
        return;
    }
    const QVector<int> selected = SelectionState::selectedRows(m_view->selectionModel());
    SelectionState::apply(m_view->selectionModel(),
                          SelectionState::invertedRows(m_model->rowCount(), selected));
}

void Panel::focusPathBar()
{
    m_pathBar->setFocus(Qt::OtherFocusReason);
    m_pathBar->selectAll();
}

void Panel::focusLister()
{
    // In Miller mode the hidden single-column view must not take the focus;
    // the rightmost column is where the user is reading and selecting.
    ListerView *view = visibleListView();
    if (!view)
        return;
    view->setFocus(Qt::OtherFocusReason);
    if (!view->currentIndex().isValid() && view->model() && view->model()->rowCount() > 0)
        view->setCurrentIndex(view->model()->index(0, 0));
}

void Panel::focusFilterBar()
{
    m_filterBar->setVisible(true);
    m_filterBar->setFocus(Qt::OtherFocusReason);
    m_filterBar->selectAll();
}

void Panel::selectName(const QString &name)
{
    const int row = m_model->indexOf(name);
    if (row < 0)
        return;

    const QModelIndex index = m_model->index(row, 0);
    m_view->setCurrentIndex(index);
    m_view->scrollTo(index, QAbstractItemView::EnsureVisible);
}

void Panel::recordHistory(const QString &uri)
{
    if (m_navigatingHistory)
        return;

    if (m_historyIndex >= 0 && m_history.value(m_historyIndex).uri == uri)
        return;

    while (m_history.size() > m_historyIndex + 1)
        m_history.removeLast();

    HistoryEntry entry;
    entry.uri = uri;
    m_history.append(entry);
    m_historyIndex = m_history.size() - 1;
}

void Panel::captureHistoryState()
{
    if (m_historyIndex < 0 || m_historyIndex >= m_history.size())
        return;

    HistoryEntry &entry = m_history[m_historyIndex];
    if (entry.uri != uri())
        return;

    entry.currentName = currentName();
    entry.selectedNames = selection();
    entry.millerPath.clear();
    if (millerView() && m_miller)
        entry.millerPath = m_miller->openUris();
}

void Panel::restorePendingState()
{
    if (!m_hasPendingRestore)
        return;

    if (m_model->uri() != m_pendingUri) {
        m_hasPendingRestore = false;
        return;
    }

    if (millerView()) {
        const QStringList &path = m_pendingState.millerPath;
        if (m_miller && !path.isEmpty() && m_miller->openUris() != path) {
            m_miller->restorePath(path);
            if (m_miller->openUris() != path)
                return;
        }

        // Columns load independently; wait for the rightmost one before
        // putting the cursor back into it.
        if (!m_miller || m_miller->visibleRowCount() == 0)
            return;

        m_miller->restoreSelection(m_pendingState.currentName,
                                   m_pendingState.selectedNames);
        // The command focused the panel before its asynchronous restore, so
        // focus the rightmost column that actually holds the restored cursor.
        if (ListerView *visible = m_miller->visibleListView())
            visible->setFocus(Qt::OtherFocusReason);
        m_hasPendingRestore = false;

        if (m_historyIndex >= 0 && m_historyIndex < m_history.size()
            && m_history.at(m_historyIndex).uri == uri()) {
            HistoryEntry &entry = m_history[m_historyIndex];
            entry.currentName = m_pendingState.currentName;
            entry.selectedNames = m_pendingState.selectedNames;
            entry.millerPath = m_pendingState.millerPath;
        }

        updatePreview();
        return;
    }

    // The empty signal that starts every scan is not the folder's final state;
    // leave the restore armed until real rows arrive.
    if (m_model->rowCount() == 0)
        return;

    QItemSelectionModel *selectionModel = m_view->selectionModel();
    if (!selectionModel)
        return;

    QVector<int> restored;
    restored.reserve(m_pendingState.selectedNames.size());
    for (const QString &name : m_pendingState.selectedNames) {
        const int row = m_model->indexOf(name);
        if (row >= 0)
            restored.append(row);
    }
    SelectionState::selectRows(selectionModel, restored);

    bool restoredCurrent = false;
    if (!m_pendingState.currentName.isEmpty()) {
        const int row = m_model->indexOf(m_pendingState.currentName);
        if (row >= 0) {
            const QModelIndex index = m_model->index(row, 0);
            selectionModel->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            m_view->scrollTo(index, QAbstractItemView::EnsureVisible);
            restoredCurrent = true;
        }
    }

    // The file that was current is gone (a refresh after it was moved, trashed
    // or renamed): point the cursor at the first row, as focusLister() would,
    // instead of leaving the pane with none. Names that no longer exist are
    // skipped above, so the selection never names another file.
    if (!restoredCurrent && m_model->rowCount() > 0
        && !selectionModel->currentIndex().isValid()) {
        selectionModel->setCurrentIndex(m_model->index(0, 0),
                                         QItemSelectionModel::NoUpdate);
    }

    m_hasPendingRestore = false;

    // The freshly recorded entry stands for the folder the user returned to,
    // so the cursor and selection just restored are also what Back/Forward
    // should find there next time.
    if (m_historyIndex >= 0 && m_historyIndex < m_history.size()
        && m_history.at(m_historyIndex).uri == uri()) {
        HistoryEntry &entry = m_history[m_historyIndex];
        entry.currentName = m_pendingState.currentName;
        entry.selectedNames = m_pendingState.selectedNames;
        entry.millerPath = m_pendingState.millerPath;
    }

    updatePreview();
}

bool Panel::canGoBack() const
{
    return m_historyIndex > 0;
}

bool Panel::canGoForward() const
{
    return m_historyIndex >= 0 && m_historyIndex + 1 < m_history.size();
}

void Panel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_empty)
        m_empty->setGeometry(m_view->viewport()->rect());
}

bool Panel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view->viewport() && event->type() == QEvent::MouseButtonPress)
        emit activationRequested();

    if (m_empty && watched == m_view->viewport() && event->type() == QEvent::Resize)
        m_empty->setGeometry(m_view->viewport()->rect());

    if (watched == m_filterBar && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            m_filterBar->clear();
            m_filterBar->hide();
            m_model->setFilter(QString());
            focusLister();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            focusLister();
            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void Panel::updateEmptyState()
{
    if (!m_empty)
        return;

    const QString error = m_model->lastError();
    if (!error.isEmpty()) {
        m_empty->setText(error);
        m_empty->show();
    } else if (m_model->rowCount() == 0) {
        m_empty->setText(tr("Nothing here"));
        m_empty->show();
    } else {
        m_empty->hide();
    }

    m_empty->setGeometry(m_view->viewport()->rect());
}

QStringList Panel::recentFolders(int maxEntries) const
{
    QStringList uris;
    uris.reserve(m_history.size());
    for (const HistoryEntry &entry : m_history)
        uris.append(entry.uri);
    return RecentFolders::mostRecent(uris, maxEntries, uri());
}

void Panel::goBack()
{
    if (!canGoBack())
        return;

    captureHistoryState();
    const int target = m_historyIndex - 1;
    const HistoryEntry entry = m_history.at(target);

    m_navigatingHistory = true;
    m_historyIndex = target;
    navigateTo(entry.uri, &entry);
    m_navigatingHistory = false;
}

void Panel::goForward()
{
    if (!canGoForward())
        return;

    captureHistoryState();
    const int target = m_historyIndex + 1;
    const HistoryEntry entry = m_history.at(target);

    m_navigatingHistory = true;
    m_historyIndex = target;
    navigateTo(entry.uri, &entry);
    m_navigatingHistory = false;
}

void Panel::goUp()
{
    const QString current = uri();
    const QString parent = VfsUri::parentUri(current);
    if (parent.isEmpty() || parent == current)
        return;

    captureHistoryState();

    const bool wasMiller = millerView();
    ListingState restore;
    restore.currentName = vfsLeafName(current);
    restore.selectedNames = QStringList{restore.currentName};
    if (wasMiller)
        restore.millerPath = QStringList{parent};
    navigateTo(parent, &restore);

    // Going up leaves any deeper Miller columns behind; collapse them even
    // when the parent is already the root column's folder.
    if (wasMiller && millerView() && m_miller)
        m_miller->restorePath(QStringList{parent});
}

void Panel::updateStatus()
{
    const DirModel *visible = visibleListModel();
    const DirModel::EntryCounts counts = visible ? visible->visibleCounts()
                                                 : DirModel::EntryCounts();
    const SelectionSummary selection = SelectionSummary::of(selectedEntries());

    // A large folder paints its names before their sizes and kinds are known.
    // Saying how many names are on screen is true; counting them as files, or
    // as the previous folder's rows, would not be.
    if (visible && visible->isProvisional()) {
        // The sort indicator would claim an order these rows do not have yet.
        m_status->setText(tr("Listing %1 names…")
                              .arg(QLocale().toString(visible->rowCount())));
        return;
    }

    QStringList parts;
    parts << itemCount(counts.total)
          << folderCount(counts.folders)
          << fileCount(counts.files)
          << symlinkCount(counts.symlinks)
          << unreadableCount(counts.unreadable);

    if (!selection.isEmpty())
        parts << selection.describe();

    // The column header only exists in Details, so the footer carries the sort
    // into the grids where it would otherwise be invisible.
    parts << SortState::indicator({m_model->sortColumn(), m_model->sortOrder()});

    if (!Vfs::writableLocation(uri()))
        parts << tr("read-only");

    if (Vfs::isLocal(uri())) {
        const QStorageInfo storage(Vfs::localPathOf(uri()));
        if (storage.isValid() && storage.isReady())
            parts << tr("%1 free").arg(humanSize(storage.bytesAvailable()));
    }

    m_status->setText(parts.join(QStringLiteral("  ·  ")));
}

// Qt refuses to decode a picture that needs more than 128 MB unless the limit
// is raised, and a camera-sized picture then showed only its name and kind in
// the pane. A preview decodes on a worker thread and scales to the pane while
// it decodes, so allow pictures up to 1 GB.
void allowLargePreviewImages()
{
    static const bool once = [] {
        QImageReader::setAllocationLimit(1024);
        return true;
    }();
    Q_UNUSED(once);
}

PreviewContent previewOfLocalFile(const QString &localPath, const QString &name,
                                  const QSize &paneSize)
{
    allowLargePreviewImages();
    PreviewContent content;
    const QFileInfo info(localPath);

    if (!info.exists() && !info.isSymLink()) {
        content.text = Panel::tr("%1\nThis entry is gone").arg(name);
        return content;
    }

    if (info.exists() && !info.isFile() && !info.isDir() && !info.isSymLink()) {
        content.text = Panel::tr("%1\nNot a regular file").arg(name);
        return content;
    }

    QMimeDatabase db;
    const QMimeType mime = db.mimeTypeForFile(localPath);
    if (mime.name().startsWith(QStringLiteral("image/"))) {
        // Decoded at the size the pane can show. A camera-sized picture is
        // never decoded at full size only to be scaled down to a strip.
        QImageReader reader(localPath);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isValid()) {
            if (paneSize.isValid() && !paneSize.isEmpty())
                reader.setScaledSize(size.scaled(paneSize, Qt::KeepAspectRatio));
            content.image = reader.read();
            if (!content.image.isNull())
                return content;
        }
    }

    if (mime.name().startsWith(QStringLiteral("text/")) || name.endsWith(QLatin1String(".txt"))
        || name.endsWith(QLatin1String(".md")) || name.endsWith(QLatin1String(".cpp"))
        || name.endsWith(QLatin1String(".h"))) {
        QFile f(localPath);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString text = QString::fromUtf8(f.read(2048));
            f.close();
            content.text = text.trimmed().isEmpty() ? Panel::tr("Empty file") : text;
            return content;
        }
    }

    if (!info.isReadable() && info.exists()) {
        content.text = Panel::tr("%1\nCannot be read").arg(name);
        return content;
    }

    content.text = Panel::tr("%1\n%2").arg(name, mime.name());
    return content;
}

bool previewFromHead(const QString &name, const QByteArray &head, const QSize &paneSize,
                     PreviewContent *content)
{
    allowLargePreviewImages();
    QMimeDatabase db;
    const QMimeType mime = db.mimeTypeForFileNameAndData(name, head);
    // Fewer bytes than were asked for means the head is the whole entry.
    const bool whole = head.size() < kPreviewHeadBytes;

    if (mime.name().startsWith(QStringLiteral("image/"))) {
        if (!whole)
            return false; // a picture to decode has to be read whole
        QBuffer buffer;
        buffer.setData(head);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isValid()) {
            if (paneSize.isValid() && !paneSize.isEmpty())
                reader.setScaledSize(size.scaled(paneSize, Qt::KeepAspectRatio));
            content->image = reader.read();
            if (!content->image.isNull())
                return true;
        }
        // Nothing could be decoded: shown by its name and kind below.
    }

    if (mime.name().startsWith(QStringLiteral("text/")) || name.endsWith(QLatin1String(".txt"))
        || name.endsWith(QLatin1String(".md")) || name.endsWith(QLatin1String(".cpp"))
        || name.endsWith(QLatin1String(".h"))) {
        const QString text = QString::fromUtf8(head.left(2048));
        content->text = text.trimmed().isEmpty() ? Panel::tr("Empty file") : text;
        return true;
    }

    content->text = Panel::tr("%1\n%2").arg(name, mime.name());
    return true;
}

QString previewTempPath(const QString &name)
{
    static std::atomic<int> counter{0};
    return QDir(QDir::tempPath())
        .filePath(QStringLiteral("lister-preview-%1-%2-%3")
                      .arg(QCoreApplication::applicationPid())
                      .arg(counter.fetch_add(1))
                      .arg(name));
}

void Panel::showPreviewContent(const PreviewContent &content)
{
    if (!m_preview)
        return;
    if (!content.image.isNull()) {
        m_preview->setText(QString());
        m_preview->setPixmap(QPixmap::fromImage(content.image));
        return;
    }
    m_preview->setPixmap(QPixmap());
    m_preview->setText(content.text);
}

void Panel::applyPreviewOutcome(int generation, const QImage &image, const QString &text)
{
    if (generation != m_previewGeneration)
        return;
    m_previewFetchPending = false;
    PreviewContent content;
    content.image = image;
    content.text = text;
    showPreviewContent(content);
}

void Panel::updatePreview()
{
    if (!m_preview)
        return;

    // A new position supersedes any preview work still on its way: the old
    // fetch is stopped by the window, and a result that still arrives from
    // either is ignored because its number is old.
    const int generation = ++m_previewGeneration;
    const bool hadFetch = m_previewFetchPending;
    m_previewFetchPending = false;
    if (hadFetch)
        emit previewFetchCancelled(this);

    // The row under the cursor is what the pane describes. A reload or a
    // rename can leave the cursor on a row with an empty selection, and the
    // pane used to go blank while the cursor still pointed at an entry.
    QStringList uris = selectedUris();
    if (uris.isEmpty() && !cursorUri().isEmpty())
        uris = QStringList{cursorUri()};
    if (uris.isEmpty()) {
        m_preview->setPixmap(QPixmap());
        m_preview->setText(tr("Preview"));
        return;
    }

    // A name with no QString form cannot be read by path, so say why the
    // pane is empty instead of claiming a file that is there has gone. The
    // first selected entry is the one the pane describes; with no selection it
    // is the row under the cursor.
    const QVector<Entry> chosen = selectedEntries();
    const Entry subject = chosen.isEmpty() ? currentEntry() : chosen.first();
    if (!subject.rawName.isEmpty()) {
        m_preview->setPixmap(QPixmap());
        m_preview->setText(
            tr("%1\nThis name is not valid UTF-8, so the preview cannot read it.")
                .arg(subject.name));
        return;
    }

    const QString uri = uris.first();
    const QString name = QFileInfo(uri).fileName();

    // A file inside an archive or on a server is fetched before it can be
    // shown. Reading an archive member or a remote file can take a long time,
    // so it runs as a task in the window on a worker thread: the pane says it
    // is loading, the task shows progress and can be paused or stopped, and
    // the outcome arrives through applyPreviewOutcome.
    if (!Vfs::isLocal(uri)) {
        m_previewFetchPending = true;
        m_preview->setPixmap(QPixmap());
        m_preview->setText(tr("%1\nLoading preview…").arg(name));
        emit previewFetchRequested(this, uri, name, generation, m_preview->size());
        return;
    }

    const QString localPath = Vfs::localPathOf(uri);
    const QFileInfo localInfo(localPath);

    // ranger and lf show what a folder holds under the cursor. Only a bounded
    // number of names is read, so pointing at a folder of 100,000 entries is
    // as cheap as pointing at an empty one; the folder is not walked whole.
    if (localInfo.isDir()) {
        constexpr int kShown = 20;
        constexpr int kRead = 200;
        QStringList names;
        bool more = false;
        QVector<RawWalk::Item> entries;
        if (RawWalk::readFolder(localPath, true, false, &entries)) {
            for (const RawWalk::Item &entry : entries) {
                if (names.size() >= kRead) {
                    more = true;
                    break;
                }
                names.append(entry.isDir && !entry.isSymLink
                                 ? entry.name + QLatin1Char('/')
                                 : entry.name);
            }
        }
        if (names.isEmpty()) {
            m_preview->setPixmap(QPixmap());
            m_preview->setText(tr("%1\nEmpty folder").arg(name));
            return;
        }
        names.sort(Qt::CaseInsensitive);
        const QStringList shown = names.mid(0, kShown);
        QString text = tr("%1\n%2").arg(name, shown.join(QLatin1Char('\n')));
        if (more || names.size() > kShown)
            text += QStringLiteral("\n\u2026");
        m_preview->setPixmap(QPixmap());
        m_preview->setText(text);
        return;
    }

    // A pipe, socket or device in a local folder would block the preview while
    // the MIME database sniffs it, so it is named instead of opened.
    QMimeDatabase db;
    const QMimeType mime = db.mimeTypeForFile(localPath);
    if (mime.name().startsWith(QStringLiteral("image/"))) {
        // Decoding a picture also happens off the window thread: a very large
        // image held the window thread until it was done. The decode is
        // short and silent (no progress window for every photo), and its
        // result is dropped when the cursor has already moved on.
        const QSize paneSize = m_preview->size();
        auto content = std::make_shared<PreviewContent>();
        m_preview->setPixmap(QPixmap());
        m_preview->setText(tr("%1\nLoading preview…").arg(name));
        QThreadPool::globalInstance()->start(QRunnable::create(
            [this, localPath, name, paneSize, content, generation]() {
                *content = previewOfLocalFile(localPath, name, paneSize);
                // Back on the window thread, and dropped if the pane has
                // moved on or the panel is gone.
                QMetaObject::invokeMethod(
                    this,
                    [this, content, generation]() {
                        if (generation != m_previewGeneration)
                            return;
                        showPreviewContent(*content);
                    },
                    Qt::QueuedConnection);
            }));
        return;
    }

    showPreviewContent(previewOfLocalFile(localPath, name, m_preview->size()));
}
