#include "listerdelegate.h"
#include "dirmodel.h"
#include "thumbnails.h"
#include "vfs.h"

#include <QFileIconProvider>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHash>
#include <QIcon>
#include <QImageReader>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPainter>
#include <QPixmap>

namespace {

QIcon iconFor(const QModelIndex &index)
{
    static QFileIconProvider provider;
    static QHash<QString, QIcon> cache;

    const bool isDir = index.data(DirModel::IsDirRole).toBool();
    const QString name = index.data(Qt::DisplayRole).toString();
    const QString key = isDir ? QStringLiteral(":dir")
                              : QStringLiteral(":") + QFileInfo(name).suffix().toLower();

    const auto cached = cache.constFind(key);
    if (cached != cache.constEnd())
        return *cached;

    // Ask the platform for one representative icon per type instead of one per
    // row; that keeps painting cheap in huge directories.
    const QString uri = index.data(DirModel::UriRole).toString();

    QIcon icon;
    if (isDir) {
        icon = provider.icon(QFileIconProvider::Folder);
    } else if (Vfs::isLocal(uri)) {
        // Ask for the generic file icon only. QFileIconProvider::icon(QFileInfo)
        // internally resolves a MIME type and its comment, which on Windows can
        // crash inside Qt's locale handling (qt_localeFromLCID).
        icon = provider.icon(QFileIconProvider::File);
    } else {
        // Remote and archive entries have no local file to ask about, so they
        // share one generic file icon per type.
        icon = provider.icon(QFileIconProvider::File);
    }

    cache.insert(key, icon);
    return icon;
}

// A scaled thumbnail for image files. Reading at the final size keeps this
// cheap even for camera-sized photos, and the cache means scrolling back is
// free. The requested pixel size is part of the cache key, so the icon, large
// icon and thumbnail grids each keep their own preview instead of scaling one
// size up and down. Archive members and remote files are loaded by
// RemoteThumbnails in the background, so the first paint shows the generic icon
// and a repaint follows once the picture has been fetched.
QIcon thumbnailFor(const QModelIndex &index, int pixels)
{
    static QHash<QString, QIcon> cache;
    // Whether a file is a picture is decided from its *contents* (a shared MIME
    // database, then the image readers themselves), and deciding it costs a
    // read of the file's header. Paint happens far more often than a file
    // changes, so the answer is kept per file version: a grid of a thousand
    // documents used to sniff a thousand headers on every repaint.
    static QHash<QString, bool> imageCache;

    const QString uri = index.data(DirModel::UriRole).toString();
    if (!Vfs::isLocal(uri)) {
        const QPixmap pixmap = RemoteThumbnails::instance().pixmap(
            uri, index.data(Qt::DisplayRole).toString(),
            index.data(DirModel::SizeBytesRole).toLongLong());
        return pixmap.isNull() ? iconFor(index) : QIcon(pixmap);
    }

    const QString path = Vfs::localPathOf(uri);
    const QFileInfo info(path);
    if (!info.isFile())
        return iconFor(index);

    const QString fileKey = path + QLatin1Char('|')
        + QString::number(info.lastModified().toSecsSinceEpoch()) + QLatin1Char('|')
        + QString::number(info.size());

    const auto known = imageCache.constFind(fileKey);
    if (known != imageCache.constEnd()) {
        if (!*known)
            return iconFor(index);
    } else {
        static const QMimeDatabase db;
        const QMimeType mime = db.mimeTypeForFile(path);
        bool isImage = mime.name().startsWith(QStringLiteral("image/"));
        if (!isImage && !mime.isValid()) {
            // A minimal system may ship no shared MIME data at all; the image
            // readers can still recognise a header themselves, and losing every
            // preview over a missing database would be worse than one small read.
            isImage = !QImageReader::imageFormat(path).isEmpty();
        }
        if (imageCache.size() > 2000)
            imageCache.clear();
        imageCache.insert(fileKey, isImage);
        if (!isImage)
            return iconFor(index);
    }

    const QString key = fileKey + QLatin1Char('|') + QString::number(pixels);

    const auto cached = cache.constFind(key);
    if (cached != cache.constEnd())
        return *cached;

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid())
        return iconFor(index);

    // Twice the painted size covers a high-density screen without decoding a
    // camera image at full resolution for a 128 px cell.
    reader.setScaledSize(size.scaled(QSize(pixels * 2, pixels * 2), Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return iconFor(index);

    if (cache.size() > 400)
        cache.clear();

    const QIcon thumbnail(QPixmap::fromImage(image));
    cache.insert(key, thumbnail);
    return thumbnail;
}

} // namespace

ListerDelegate::ListerDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void ListerDelegate::setGridStyle(ListerGrid::Style style)
{
    m_grid = true;
    m_gridStyle = style;
}

void ListerDelegate::clearGridStyle()
{
    m_grid = false;
}

QRect ListerDelegate::columnRect(int column, int width, int height)
{
    switch (column) {
    case DirModel::SizeColumn:
        return QRect(width - dateColumnWidth - sizeColumnWidth - padding, 0, sizeColumnWidth,
                     height);
    case DirModel::DateColumn:
        return QRect(width - dateColumnWidth - padding, 0, dateColumnWidth, height);
    default: {
        const int nameWidth = width - sizeColumnWidth - dateColumnWidth - 2 * padding - iconSize
            - iconGap;
        return QRect(padding + iconSize + iconGap, 0, qMax(0, nameWidth), height);
    }
    }
}

QSize ListerDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    Q_UNUSED(index)
    if (m_grid)
        return ListerGrid::cellSize(m_gridStyle, option.fontMetrics.height());
    return QSize(0, option.fontMetrics.height() + 8);
}

void ListerDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                           const QModelIndex &index) const
{
    painter->save();

    const QRect rect = option.rect;
    const bool selected = option.state & QStyle::State_Selected;
    const bool isDir = index.data(DirModel::IsDirRole).toBool();

    if (m_grid) {
        if (selected)
            painter->fillRect(rect.adjusted(1, 1, -1, -1), option.palette.highlight());

        const int pixels = ListerGrid::iconPixels(m_gridStyle);
        const QRect iconRect(rect.left() + (rect.width() - pixels) / 2, rect.top() + 6,
                             pixels, pixels);
        // Only the thumbnail grid pays for decoding pictures; the two icon
        // grids stay a quick listing even in a folder of raw photos.
        const QIcon icon = ListerGrid::showsThumbnails(m_gridStyle) ? thumbnailFor(index, pixels)
                                                                    : iconFor(index);
        if (!icon.isNull())
            icon.paint(painter, iconRect, Qt::AlignCenter,
                       selected ? QIcon::Selected : QIcon::Normal);

        QColor nameColor = selected ? option.palette.highlightedText().color()
                                    : option.palette.text().color();
        QFont nameFont = option.font;
        nameFont.setBold(isDir);
        painter->setFont(nameFont);
        painter->setPen(nameColor);

        const QFontMetrics metrics(nameFont);
        const QRect nameRect(rect.left() + 5, rect.bottom() - metrics.height() - 5,
                             rect.width() - 10, metrics.height() + 2);
        painter->drawText(nameRect, Qt::AlignHCenter | Qt::AlignVCenter,
                          metrics.elidedText(index.data(Qt::DisplayRole).toString(),
                                             Qt::ElideMiddle, nameRect.width()));
        painter->restore();
        return;
    }

    if (selected) {
        painter->fillRect(rect, option.palette.highlight());
    } else if (index.row() % 2 == 1) {
        QColor stripe = option.palette.base().color();
        stripe = stripe.lightnessF() > 0.5 ? stripe.darker(103) : stripe.lighter(112);
        painter->fillRect(rect, stripe);
    }

    QColor textColor = selected ? option.palette.highlightedText().color()
                                : option.palette.text().color();
    QColor dimColor = textColor;
    dimColor.setAlpha(selected ? 190 : 145);

    const QRect nameRect = columnRect(DirModel::NameColumn, rect.width(), rect.height())
                               .translated(rect.left(), rect.top());
    const QRect sizeRect = columnRect(DirModel::SizeColumn, rect.width(), rect.height())
                               .translated(rect.left(), rect.top());
    const QRect dateRect = columnRect(DirModel::DateColumn, rect.width(), rect.height())
                               .translated(rect.left(), rect.top());

    // Icon sits in the fixed gutter left of the name column.
    const QRect iconRect(rect.left() + padding, rect.top() + (rect.height() - iconSize) / 2,
                         iconSize, iconSize);
    const QIcon icon = iconFor(index);
    if (!icon.isNull())
        icon.paint(painter, iconRect, Qt::AlignCenter, selected ? QIcon::Selected : QIcon::Normal);

    QFont nameFont = option.font;
    nameFont.setBold(isDir);
    painter->setFont(nameFont);
    painter->setPen(textColor);

    const QFontMetrics nameMetrics(nameFont);
    const QString name = index.data(Qt::DisplayRole).toString();
    painter->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
                      nameMetrics.elidedText(name, Qt::ElideMiddle, nameRect.width()));

    painter->setFont(option.font);
    painter->setPen(dimColor);
    painter->drawText(sizeRect, Qt::AlignVCenter | Qt::AlignRight,
                      index.data(DirModel::SizeTextRole).toString());
    painter->drawText(dateRect, Qt::AlignVCenter | Qt::AlignRight,
                      index.data(DirModel::ModifiedTextRole).toString());

    painter->restore();
}
