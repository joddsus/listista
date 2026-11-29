#include "listergrid.h"

#include <QtGlobal>

namespace ListerGrid {

int iconPixels(Style style)
{
    switch (style) {
    case Style::LargeIcons:
        return 64;
    case Style::Thumbnails:
        return 128;
    case Style::Icons:
        break;
    }
    return 32;
}

QSize cellSize(Style style, int fontHeight)
{
    const int pixels = iconPixels(style);
    // A name is unreadable if its cell is narrower than about ten characters,
    // so the small-icon grid keeps a floor even though its picture is small.
    const int width = qMax(96, pixels + 40);
    const int height = pixels + qMax(1, fontHeight) + 28;
    return QSize(width, height);
}

bool showsThumbnails(Style style)
{
    return style == Style::Thumbnails;
}

} // namespace ListerGrid
