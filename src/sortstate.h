#pragma once

#include <QString>
#include <Qt>

// The sort a listing is using: which key and which direction. Widget-free so
// the settings rules can be tested without a window, the same way FolderViews
// is. The column numbers are DirModel's; dirmodel.cpp asserts that they still
// match, so the saved format cannot drift away from the model.
namespace SortState {

enum Column { NameColumn = 0, SizeColumn = 1, DateColumn = 2, TypeColumn = 3, ColumnCount = 4 };

struct State
{
    int column = NameColumn;
    Qt::SortOrder order = Qt::AscendingOrder;

    bool operator==(const State &other) const
    {
        return column == other.column && order == other.order;
    }
    bool operator!=(const State &other) const { return !(*this == other); }
};

bool isValidColumn(int column);

// The type a name is grouped by when sorting by type: the last suffix after a
// dot, case-folded, without the dot. A name with no dot, a name that starts
// with a dot (a hidden name such as ".bashrc") and a name that ends with a dot
// have no type, so they sort before the files that do. This is extension
// grouping, the order Thunar, Dolphin and Nautilus use for "Sort by Type", not
// a MIME lookup.
QString typeKey(const QString &name);
// Compares two names by typeKey only. Equal types fall back to name order in
// the model, so a descending type sort still lists each group by name.
int compareTypes(const QString &a, const QString &b);

// Name comparison for every listing. A run of digits is compared as a number,
// so "file2" sorts before "file10" and "photo 9" before "photo 10" — what
// every other file manager does, and what people expect when they number their
// own files. Letters are compared case-insensitively, with the raw byte order
// as the final tie-break so the order is total and stable ("Abc" before
// "abc"). Returns a negative number, zero or a positive number.
int compareNames(const QString &a, const QString &b);
inline bool nameLess(const QString &a, const QString &b) { return compareNames(a, b) < 0; }

// The sort last chosen, from "view/sortColumn" and "view/sortOrder". A missing,
// unparsable or out-of-range value falls back to name, ascending rather than
// leaving the list in a state the menus cannot describe.
State load();

// Portable names stored in the settings file.
QString name(int column);                 // "name", "size", "modified", "type"
int columnFromName(const QString &name);  // -1 when unknown
QString orderName(Qt::SortOrder order);   // "ascending", "descending"
bool orderFromName(const QString &name, Qt::SortOrder *order);

// Human labels for menus, the status line and messages.
QString title(int column);
QString orderTitle(Qt::SortOrder order);
QString describe(const State &state);  // "size, descending"
QString indicator(const State &state); // "size ↓"

} // namespace SortState
