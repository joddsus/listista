#include "selectionstate.h"

#include <QAbstractItemModel>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QModelIndex>

#include <algorithm>

namespace SelectionState {

QVector<int> allRows(int rowCount)
{
    QVector<int> rows;
    if (rowCount <= 0)
        return rows;
    rows.reserve(rowCount);
    for (int row = 0; row < rowCount; ++row)
        rows.append(row);
    return rows;
}

QVector<int> invertedRows(int rowCount, const QVector<int> &selectedRows)
{
    if (rowCount <= 0)
        return {};

    QVector<bool> selected(rowCount, false);
    for (int row : selectedRows) {
        if (row >= 0 && row < rowCount)
            selected[row] = true;
    }

    QVector<int> rows;
    rows.reserve(rowCount);
    for (int row = 0; row < rowCount; ++row) {
        if (!selected.at(row))
            rows.append(row);
    }
    return rows;
}

QVector<int> selectedRows(const QItemSelectionModel *selection)
{
    QVector<int> rows;
    if (!selection)
        return rows;

    const QModelIndexList indexes = selection->selectedIndexes();
    rows.reserve(indexes.size());
    for (const QModelIndex &index : indexes) {
        if (index.column() == 0)
            rows.append(index.row());
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    return rows;
}

void apply(QItemSelectionModel *selection, const QVector<int> &rows)
{
    if (!selection)
        return;

    QAbstractItemModel *model = selection->model();
    if (!model)
        return;

    const QModelIndex current = selection->currentIndex();
    selection->clearSelection();

    const int lastColumn = qMax(0, model->columnCount() - 1);
    int rangeStart = -1;
    int rangeEnd = -1;
    const auto selectRange = [&](int first, int last) {
        if (first < 0 || last < first)
            return;
        const QItemSelection range(model->index(first, 0),
                                   model->index(last, lastColumn));
        selection->select(range, QItemSelectionModel::Select);
    };
    for (int row : rows) {
        if (row < 0 || row >= model->rowCount())
            continue;
        if (rangeStart < 0) {
            rangeStart = row;
            rangeEnd = row;
        } else if (row == rangeEnd + 1) {
            rangeEnd = row;
        } else {
            selectRange(rangeStart, rangeEnd);
            rangeStart = row;
            rangeEnd = row;
        }
    }
    selectRange(rangeStart, rangeEnd);

    if (!current.isValid() || current.row() >= model->rowCount()) {
        if (!rows.isEmpty() && rows.first() < model->rowCount())
            selection->setCurrentIndex(model->index(rows.first(), 0),
                                       QItemSelectionModel::NoUpdate);
    }
}

} // namespace SelectionState
