#pragma once

#include <QSize>

// Geometry for the icon, large-icon and thumbnail grids.
//
// The delegate paints a cell and the view lays one out, so both have to agree on
// its size; keeping the numbers here means a mode cannot promise one cell and
// grid at another. Nothing in this module needs a window, so the sizes a user
// sees can be tested without one.
namespace ListerGrid {

enum class Style { Icons, LargeIcons, Thumbnails };

// Pixel size of the picture inside one cell.
int iconPixels(Style style);

// The cell this style lays out, given the height of one line of the row font.
// The width never falls below a readable name cell, and the height leaves room
// for the picture, one text line and the padding above both.
QSize cellSize(Style style, int fontHeight);

// True for the style that draws real image previews instead of file-type icons.
bool showsThumbnails(Style style);

} // namespace ListerGrid
