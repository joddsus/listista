#pragma once

#include <QVector>

class QItemSelectionModel;

// Selection commands work in rows. This helper is the one place that turns a
// selection model into the row numbers commands act on, excluding duplicate or
// out-of-range rows and keeping All/None/Invert arithmetic testable without a
// window.
namespace SelectionState {

// Every row currently visible in a model, in order.
QVector<int> allRows(int rowCount);

// The visible rows that are not selected. Rows are sorted and de-duplicated so
// a cell selection and a row selection produce the same answer.
QVector<int> invertedRows(int rowCount, const QVector<int> &selectedRows);

// The row numbers of the selection, using column 0 as the row's identity and
// de-duplicating in case a future model selects more than one cell per row.
QVector<int> selectedRows(const QItemSelectionModel *selection);

// Replace the selection with the given rows, selecting whole rows and keeping
// the current row when it still exists. The current row is not moved when the
// selection is cleared, so Select None does not scroll the list.
void apply(QItemSelectionModel *selection, const QVector<int> &rows);

// Replace the selection with the given rows without touching the current row.
// Rows are sorted and grouped into ranges, so a large selection is selected in
// one batch and the selection signal fires once instead of once per row.
void selectRows(QItemSelectionModel *selection, const QVector<int> &rows);

} // namespace SelectionState
