#include "listerview.h"
#include "command.h"
#include "dirmodel.h"
#include "entry.h"
#include "listerdelegate.h"
#include "listergrid.h"
#include "rawname.h"
#include "selectionstate.h"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QItemSelectionModel>
#include <QDropEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QSet>

ListerView::ListerView(QWidget *parent)
    : QListView(parent)
{
    setUniformItemSizes(true);
    setAlternatingRowColors(false);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setWordWrap(false);
    setResizeMode(QListView::Adjust);
    setLayoutMode(QListView::Batched);
    setBatchSize(2000);
    m_delegate = new ListerDelegate(this);
    setItemDelegate(m_delegate);

    // Drag files between the two panels (copy by default, move with Shift).
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    // Dragging between two panes is Listi's move; Ctrl (or a cross-device
    // drop) asks for a copy instead, which the model's drop action carries.
    setDefaultDropAction(Qt::MoveAction);

    connect(this, &QAbstractItemView::activated, this, &ListerView::itemActivated);
}

FolderViews::Mode ListerView::folderViewMode() const
{
    if (!m_delegate || !m_delegate->isGrid())
        return FolderViews::Mode::Details;
    switch (m_delegate->gridStyle()) {
    case ListerGrid::Style::LargeIcons:
        return FolderViews::Mode::LargeIcons;
    case ListerGrid::Style::Thumbnails:
        return FolderViews::Mode::Thumbnails;
    case ListerGrid::Style::Icons:
        break;
    }
    return FolderViews::Mode::Icons;
}

void ListerView::setFolderViewMode(FolderViews::Mode mode)
{
    if (!m_delegate || mode == FolderViews::Mode::Miller)
        return;

    // Changing the layout resets the view's own state; keep the selection and
    // current row so choosing a size does not lose the file a command is about
    // to act on.
    const QString current = currentName();
    QSet<QString> selected;
    if (selectionModel()) {
        const QModelIndexList indexes = selectionModel()->selectedIndexes();
        for (const QModelIndex &index : indexes)
            selected.insert(index.data(Qt::DisplayRole).toString());
    }

    if (mode == FolderViews::Mode::Details) {
        m_delegate->clearGridStyle();
        QListView::setViewMode(QListView::ListMode);
        setFlow(QListView::TopToBottom);
        setWrapping(false);
        setIconSize(QSize(ListerDelegate::iconSize, ListerDelegate::iconSize));
        setGridSize(QSize());
        setSpacing(0);
    } else {
        ListerGrid::Style style = ListerGrid::Style::Icons;
        if (mode == FolderViews::Mode::LargeIcons)
            style = ListerGrid::Style::LargeIcons;
        else if (mode == FolderViews::Mode::Thumbnails)
            style = ListerGrid::Style::Thumbnails;

        m_delegate->setGridStyle(style);
        QListView::setViewMode(QListView::IconMode);
        setFlow(QListView::LeftToRight);
        setWrapping(true);
        setResizeMode(QListView::Adjust);
        setMovement(QListView::Static);
        setWordWrap(false);
        setIconSize(QSize(ListerGrid::iconPixels(style), ListerGrid::iconPixels(style)));
        setGridSize(ListerGrid::cellSize(style, fontMetrics().height()));
        setSpacing(4);
        setUniformItemSizes(true);
    }

    reset();

    if (!model() || !selectionModel())
        return;

    // Put the selection back in one batch. Selecting each row on its own
    // signalled the status and preview update for every row, and looking each
    // selected name up in a list made a large selection quadratic.
    QVector<int> selectedRows;
    int currentRow = -1;
    const int rows = model()->rowCount();
    for (int row = 0; row < rows; ++row) {
        const QString name = model()->index(row, 0).data(Qt::DisplayRole).toString();
        if (selected.contains(name))
            selectedRows.append(row);
        if (!current.isEmpty() && name == current)
            currentRow = row;
    }
    SelectionState::selectRows(selectionModel(), selectedRows);
    // QAbstractItemView::setCurrentIndex replaces the selection, which would
    // throw away every restored row; setting the current index with NoUpdate
    // keeps the batched selection and still names the right current file.
    if (currentRow >= 0)
        selectionModel()->setCurrentIndex(model()->index(currentRow, 0),
                                          QItemSelectionModel::NoUpdate);
    if (!current.isEmpty() && currentIndex().isValid())
        scrollTo(currentIndex());
}

QString ListerView::currentName() const
{
    const QModelIndex index = currentIndex();
    return index.isValid() ? index.data(Qt::DisplayRole).toString() : QString();
}

bool ListerView::refuseDragForRawNames()
{
    // Starting the drag anyway would put a URL with replacement characters on
    // the clipboard and paste a different name, so the selection is checked
    // before a drag object exists.
    if (!selectionModel())
        return false;

    const QModelIndexList rows = selectionModel()->selectedIndexes();
    for (const QModelIndex &index : rows) {
        const Entry entry = index.data(DirModel::EntryRole).value<Entry>();
        if (entry.rawName.isEmpty())
            continue;
        emit dragRefused(RawName::unsupported(entry.name, tr("dragging")));
        return true;
    }
    return false;
}

void ListerView::startDrag(Qt::DropActions supportedActions)
{
    if (refuseDragForRawNames())
        return;
    QListView::startDrag(supportedActions);
}

void ListerView::dragEnterEvent(QDragEnterEvent *event)
{
    const QMimeData *mime = event->mimeData();
    if (mime && (mime->hasImage() || mime->hasUrls()))
        event->acceptProposedAction();
    else
        QListView::dragEnterEvent(event);
}

void ListerView::dropEvent(QDropEvent *event)
{
    const QMimeData *mime = event->mimeData();
    if (mime && mime->hasImage() && !mime->hasUrls()) {
        const QImage image = qvariant_cast<QImage>(mime->imageData());
        if (!image.isNull()) {
            emit imageDropped(image);
            event->acceptProposedAction();
            return;
        }
    }
    QListView::dropEvent(event);
}

void ListerView::keyPressEvent(QKeyEvent *event)
{
    const QKeySequence sequence(event->keyCombination());
    const QString commandId = CommandRegistry::instance().commandFor(sequence);
    if (!commandId.isEmpty()) {
        emit commandRequested(commandId);
        event->accept();
        return;
    }

    QListView::keyPressEvent(event);
}

void ListerView::mouseDoubleClickEvent(QMouseEvent *event)
{
    QListView::mouseDoubleClickEvent(event);
}

void ListerView::contextMenuEvent(QContextMenuEvent *event)
{
    QPoint pos = event->pos();
    QPoint global = event->globalPos();

    // Shift+F10 has no cursor on a row: the current item is what a person means
    // by "this file", so the menu opens there instead of on empty space.
    if (event->reason() == QContextMenuEvent::Keyboard && currentIndex().isValid()) {
        pos = visualRect(currentIndex()).center();
        global = viewport()->mapToGlobal(pos);
    }

    const QModelIndex index = indexAt(pos);
    if (index.isValid() && !selectionModel()->isSelected(index))
        setCurrentIndex(index);

    emit contextMenuRequested(global);
    event->accept();
}
