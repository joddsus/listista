#pragma once

#include <QStyledItemDelegate>

#include "listergrid.h"

// Paints every pixel of a row. Qt still owns selection, scrolling, keyboard
// navigation and accessibility, so we only have to care about appearance.
class ListerDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit ListerDelegate(QObject *parent = nullptr);

    // A grid of icons, large icons or thumbnails, or the details list when no
    // grid style is set. The style decides the picture size and whether real
    // image previews are drawn.
    void setGridStyle(ListerGrid::Style style);
    void clearGridStyle();
    bool isGrid() const { return m_grid; }
    ListerGrid::Style gridStyle() const { return m_gridStyle; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    static constexpr int padding = 8;
    static constexpr int iconSize = 16;
    static constexpr int iconGap = 6;
    static constexpr int sizeColumnWidth = 84;
    static constexpr int dateColumnWidth = 104;

    // Column geometry lives here so the header and the delegate can never
    // drift apart.
    static QRect columnRect(int column, int width, int height);

private:
    bool m_grid = false;
    ListerGrid::Style m_gridStyle = ListerGrid::Style::Thumbnails;
};
