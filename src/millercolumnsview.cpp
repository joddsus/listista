#include "millercolumnsview.h"

#include "dirmodel.h"
#include "millercolumns.h"
#include "listerview.h"
#include "selectionstate.h"
#include "vfs.h"

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

MillerColumnsView::MillerColumnsView(QWidget *parent)
    : QWidget(parent)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_container = new QWidget(m_scroll);
    m_layout = new QHBoxLayout(m_container);
    m_layout->setContentsMargins(4, 4, 4, 4);
    m_layout->setSpacing(6);
    m_layout->addStretch(1);
    m_scroll->setWidget(m_container);

    outer->addWidget(m_scroll);
}

QStringList MillerColumnsView::selectedUris() const
{
    for (int i = m_columns.size() - 1; i >= 0; --i) {
        const Column &column = m_columns.at(i);
        if (!column.view || !column.view->selectionModel())
            continue;
        QStringList uris;
        const QVector<int> rows = SelectionState::selectedRows(column.view->selectionModel());
        for (int row : rows)
            uris.append(column.model->index(row, 0).data(DirModel::UriRole).toString());
        if (!uris.isEmpty())
            return uris;
    }
    return QStringList();
}

MillerColumnsView::Column *MillerColumnsView::activeColumn()
{
    return m_columns.isEmpty() ? nullptr : &m_columns.last();
}

const MillerColumnsView::Column *MillerColumnsView::activeColumn() const
{
    return m_columns.isEmpty() ? nullptr : &m_columns.last();
}

ListerView *MillerColumnsView::visibleListView() const
{
    const Column *column = activeColumn();
    return column ? column->view : nullptr;
}

DirModel *MillerColumnsView::visibleListModel() const
{
    const Column *column = activeColumn();
    return column ? column->model : nullptr;
}

int MillerColumnsView::visibleRowCount() const
{
    const DirModel *model = visibleListModel();
    return model ? model->rowCount() : 0;
}

int MillerColumnsView::visibleSelectionCount() const
{
    for (int i = m_columns.size() - 1; i >= 0; --i) {
        const Column &column = m_columns.at(i);
        if (!column.view || !column.view->selectionModel())
            continue;
        const int count = SelectionState::selectedRows(column.view->selectionModel()).size();
        if (count > 0)
            return count;
    }
    return 0;
}

qint64 MillerColumnsView::visibleSelectionBytes() const
{
    for (int i = m_columns.size() - 1; i >= 0; --i) {
        const Column &column = m_columns.at(i);
        if (!column.view || !column.view->selectionModel() || !column.model)
            continue;
        const QVector<int> rows = SelectionState::selectedRows(column.view->selectionModel());
        qint64 bytes = 0;
        for (int row : rows)
            bytes += column.model->index(row, 0).data(DirModel::SizeBytesRole).toLongLong();
        if (!rows.isEmpty())
            return bytes;
    }
    return 0;
}

void MillerColumnsView::selectAllVisible()
{
    const Column *column = activeColumn();
    if (!column || !column->model || !column->view || !column->view->selectionModel())
        return;
    SelectionState::apply(column->view->selectionModel(),
                          SelectionState::allRows(column->model->rowCount()));
}

void MillerColumnsView::clearVisibleSelection()
{
    const Column *column = activeColumn();
    if (!column || !column->view || !column->view->selectionModel())
        return;
    SelectionState::apply(column->view->selectionModel(), {});
}

void MillerColumnsView::invertVisibleSelection()
{
    const Column *column = activeColumn();
    if (!column || !column->model || !column->view || !column->view->selectionModel())
        return;
    const QVector<int> selected = SelectionState::selectedRows(column->view->selectionModel());
    SelectionState::apply(column->view->selectionModel(),
                          SelectionState::invertedRows(column->model->rowCount(), selected));
}

QStringList MillerColumnsView::selectedNames() const
{
    for (int i = m_columns.size() - 1; i >= 0; --i) {
        const Column &column = m_columns.at(i);
        if (!column.model || !column.view || !column.view->selectionModel())
            continue;
        const QVector<int> rows = SelectionState::selectedRows(column.view->selectionModel());
        QStringList names;
        for (int row : rows)
            names.append(column.model->index(row, 0).data(Qt::DisplayRole).toString());
        if (!names.isEmpty())
            return names;
    }
    return QStringList();
}

QString MillerColumnsView::currentName() const
{
    for (int i = m_columns.size() - 1; i >= 0; --i) {
        const Column &column = m_columns.at(i);
        if (column.view && column.view->currentIndex().isValid())
            return column.view->currentIndex().data(Qt::DisplayRole).toString();
    }
    return QString();
}

QStringList MillerColumnsView::openUris() const
{
    QStringList uris;
    uris.reserve(m_columns.size());
    for (const Column &column : m_columns)
        uris.append(column.uri);
    return uris;
}

void MillerColumnsView::restorePath(const QStringList &uris)
{
    if (uris.isEmpty() || openUris() == uris)
        return;

    // Back can return to a folder with fewer columns than are open now, so
    // rebuild from the remembered root instead of only appending to the stack.
    m_rootUri = uris.first();
    m_navigator.setRoot(m_rootUri);
    rebuild();

    for (int i = 1; i < uris.size(); ++i) {
        if (i - 1 >= m_columns.size())
            break;
        navigate(i - 1, vfsLeafName(uris.at(i)));
    }
}

void MillerColumnsView::restoreSelection(const QString &currentName,
                                         const QStringList &selectedNames)
{
    Column *column = activeColumn();
    if (!column || !column->model || !column->view || !column->view->selectionModel())
        return;

    QItemSelectionModel *selection = column->view->selectionModel();
    selection->clearSelection();
    for (const QString &name : selectedNames) {
        const int row = column->model->indexOf(name);
        if (row >= 0)
            selection->select(column->model->index(row, 0), QItemSelectionModel::Select);
    }

    if (!currentName.isEmpty()) {
        const int row = column->model->indexOf(currentName);
        if (row >= 0) {
            const QModelIndex index = column->model->index(row, 0);
            selection->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
            column->view->scrollTo(index, QAbstractItemView::EnsureVisible);
        }
    }

    emit selectionChanged();
}

void MillerColumnsView::setRootUri(const QString &uri)
{
    if (uri == m_rootUri && !m_columns.isEmpty())
        return;
    m_rootUri = uri;
    m_navigator.setRoot(uri);
    rebuild();
}

void MillerColumnsView::rebuild()
{
    // Drop the old columns and their models.
    for (const Column &column : m_columns) {
        if (column.view)
            column.view->deleteLater();
        if (column.model)
            column.model->deleteLater();
    }
    m_columns.clear();

    // Remove everything except the trailing stretch.
    while (m_layout->count() > 1) {
        QLayoutItem *item = m_layout->takeAt(0);
        if (item && item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    if (!m_rootUri.isEmpty()) {
        m_navigator.setRoot(m_rootUri);
        addColumn(m_navigator.pathAt(0));
    }
}

void MillerColumnsView::addColumn(const QString &uri)
{
    Column column;
    column.uri = uri;
    column.model = new DirModel(this);
    column.view = new ListerView(this);
    column.view->setModel(column.model);
    connect(column.view->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &MillerColumnsView::selectionChanged);
    column.view->setMinimumWidth(200);
    column.view->setMaximumWidth(260);

    const int index = m_columns.size();
    connect(column.model, &DirModel::loaded, this, [this, index](int) {
        // While the column is being set up its model clears itself and reports
        // an empty load. That is not a listing the panel can summarize or
        // restore a cursor into, and re-entering the restore from here would
        // rebuild the column stack endlessly.
        if (m_buildingColumn)
            return;
        if (index == m_columns.size() - 1)
            emit visibleListingLoaded();
    });
    connect(column.view, &ListerView::itemActivated, this, [this, index](const QModelIndex &) {
        if (index < 0 || index >= m_columns.size())
            return;
        const DirModel *model = m_columns.at(index).model;
        const int row = m_columns.at(index).view->currentIndex().row();
        if (!model || row < 0 || row >= model->rowCount())
            return;
        const QString name = model->data(model->index(row, 0), Qt::DisplayRole).toString();
        const bool isDir = model->data(model->index(row, 0), DirModel::IsDirRole).toBool();
        const QString itemUri = VfsUri::childUri(m_columns.at(index).uri, name);
        if (isDir) {
            emit directoryActivated(itemUri);
            navigate(index, name);
        } else {
            emit fileActivated(itemUri);
        }
    });

    m_columns.append(column);
    m_layout->insertWidget(m_layout->count() - 1, column.view);
    m_buildingColumn = true;
    column.model->setSort(m_sortColumn, m_sortOrder);
    column.model->setShowHidden(m_showHidden);
    column.model->setFilter(m_filter);
    column.model->setUri(uri);
    m_buildingColumn = false;
}

void MillerColumnsView::setShowHidden(bool show)
{
    m_showHidden = show;
    for (const Column &column : m_columns) {
        if (column.model)
            column.model->setShowHidden(show);
    }
}

void MillerColumnsView::setFilter(const QString &filter)
{
    m_filter = filter;
    for (const Column &column : m_columns) {
        if (column.model)
            column.model->setFilter(filter);
    }
}

void MillerColumnsView::setSort(int column, Qt::SortOrder order)
{
    m_sortColumn = column;
    m_sortOrder = order;
    for (const Column &columnEntry : m_columns) {
        if (columnEntry.model)
            columnEntry.model->setSort(column, order);
    }
}

void MillerColumnsView::navigate(int columnIndex, const QString &name)
{
    if (columnIndex < 0 || columnIndex >= m_columns.size())
        return;
    const QString childUri = VfsUri::childUri(m_columns.at(columnIndex).uri, name);

    // navigate() is only called for directory activations, so the selected
    // entry is always a directory in the column stack.
    m_navigator.select(columnIndex, childUri, true);

    // Drop every column to the right of the selected one.
    while (m_columns.size() > columnIndex + 1) {
        Column removed = m_columns.takeLast();
        if (removed.view)
            removed.view->deleteLater();
        if (removed.model)
            removed.model->deleteLater();
    }
    addColumn(childUri);
}