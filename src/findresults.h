#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include "searchscan.h"

class QTableWidget;

namespace Shelf {
class Store;
}

// The Find results table: one row per scan match with Name, Folder, Size and
// Modified. Kept apart from the dialog so tests and the timing guard exercise
// the same fill, sort and action code as the window.
namespace FindResults {

// Adds the rows for every match in `result` and sizes the columns. No sort is
// done here; call enableInitialSort() after this.
void fillTable(QTableWidget *table, const SearchScan::Result &result,
               const QString &root, bool localRoot);

// Turns on sorting and applies the first Name ascending order, sorting once.
void enableInitialSort(QTableWidget *table);

// Reads the stored values for one row.
bool rowData(const QTableWidget *table, int row, QString *uri, QByteArray *raw,
             bool *isDir);

// The paths that Copy path puts on the clipboard for `rows`, with local paths
// in native form and remote addresses without a password.
QStringList copyPaths(const QTableWidget *table, const QList<int> &rows);

// Adds `rows` to `shelf`, skipping entries already there, and returns how many
// were added. Existing entries are checked once so a large selection does not
// scan the Shelf once per row.
int addToShelf(Shelf::Store *shelf, const QTableWidget *table, const QList<int> &rows);

} // namespace FindResults
