#pragma once

#include <QWidget>

#include <QVector>

#include "entry.h"
#include "millercolumns.h"

class DirModel;
class ListerView;
class QScrollArea;
class QHBoxLayout;

// A Miller-columns browser: each column shows one folder level, and selecting
// a directory opens the next column to its right. Built on the existing
// DirModel/ListerView so archives and remote folders work too.
class MillerColumnsView : public QWidget
{
    Q_OBJECT
public:
    explicit MillerColumnsView(QWidget *parent = nullptr);

    void setRootUri(const QString &uri);

    // Every column is a DirModel of its own, so a sort has to be handed to all
    // of them and remembered for columns opened later.
    void setSort(int column, Qt::SortOrder order);

    // Each column owns a DirModel, so the panel's hidden-files and name-filter
    // choices must be handed to the existing columns and remembered for later
    // ones.
    void setShowHidden(bool show);
    void setFilter(const QString &filter);

    // The selection in the deepest column that has one. Commands must act on
    // what the Miller browser shows, not on the hidden single-column view.
    QStringList selectedUris() const;
    QStringList selectedNames() const;
    QString currentName() const;

    // Navigation history remembers the whole column stack, not only its root.
    QStringList openUris() const;
    void restorePath(const QStringList &uris);
    void restoreSelection(const QString &currentName, const QStringList &selectedNames);

    // "The visible list" in Miller columns is the rightmost column, where the
    // user is reading and selecting. All/None/Invert act there rather than on
    // every open column at once.
    ListerView *visibleListView() const;
    DirModel *visibleListModel() const;
    int visibleRowCount() const;
    int visibleSelectionCount() const;
    // The selected entries of the deepest column that has a selection, which is
    // the list the selection commands and the panel footer describe.
    QVector<Entry> selectedEntries() const;
    void selectAllVisible();
    void clearVisibleSelection();
    void invertVisibleSelection();

signals:
    // Emitted when a folder is activated in a column.
    void directoryActivated(const QString &uri);
    // Emitted when a file (not a folder) is activated in a column.
    void fileActivated(const QString &uri);
    // The panel's status line follows the selection in whichever column has
    // one, even though the hidden single-column view knows nothing about it.
    void selectionChanged();
    // The rightmost column loaded (even if the result is empty), so a pending
    // history restore can run and the panel can update its visible counts.
    void visibleListingLoaded();

private:
    struct Column {
        QString uri;
        DirModel *model = nullptr;
        ListerView *view = nullptr;
    };

    void rebuild();
    void addColumn(const QString &uri);
    void navigate(int columnIndex, const QString &name);
    Column *activeColumn();
    const Column *activeColumn() const;

    QScrollArea *m_scroll = nullptr;
    QWidget *m_container = nullptr;
    QHBoxLayout *m_layout = nullptr;
    QVector<Column> m_columns;
    QString m_rootUri;
    MillerColumns::Navigator m_navigator;
    // Mirrors DirModel's first column (Name), which is also the default sort.
    int m_sortColumn = 0;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    bool m_showHidden = false;
    QString m_filter;
    // A column clears its model as soon as it is built, which is not a finished
    // listing. Emitting visibleListingLoaded for that empty state would let a
    // pending history restore rebuild the stack from inside its own rebuild.
    bool m_buildingColumn = false;
};
