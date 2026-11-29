#include "dirmodel.h"
#include "listerdelegate.h"
#include "listergrid.h"
#include "listerview.h"

#include <QApplication>
#include <QListView>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTest>

// Paints the real delegate into a pixmap for each grid mode. The mode has to
// reach the person looking at the window: the cell the view lays out, the size
// the delegate asks for and the pixels it draws all have to change together,
// and the thumbnail grid has to decode a real preview.
class TestListerRender : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void sizeHintMatchesTheLaidOutCell();
    void thumbnailsDrawAPreviewAtTheCellSize();
    void iconGridsDoNotDecodePreviews();
    void detailsKeepsTheRowHeight();
    void everyStylePaintsTheName();
    void viewModeReachesTheGridView();

private:
    QImage paint(ListerGrid::Style style, QRect *cell = nullptr);
    QPixmap render(ListerDelegate &delegate, const QModelIndex &index, QSize cell);

    QStandardItemModel *m_model = nullptr;
    QTemporaryDir m_dir;
    QModelIndex m_index;
    QString m_imagePath;
};

void TestListerRender::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_imagePath = m_dir.filePath(QStringLiteral("photo.png"));

    // A wide, solid-red picture: easy to recognise in the painted pixels.
    QImage picture(200, 100, QImage::Format_RGB32);
    picture.fill(QColor(220, 20, 20));
    QVERIFY(picture.save(m_imagePath));

    m_model = new QStandardItemModel(1, 1, this);
    m_index = m_model->index(0, 0);
    m_model->setData(m_index, QStringLiteral("photo.png"), Qt::DisplayRole);
    m_model->setData(m_index, QStringLiteral("file://") + m_imagePath, DirModel::UriRole);
    m_model->setData(m_index, false, DirModel::IsDirRole);
    m_model->setData(m_index, qint64(1234), DirModel::SizeBytesRole);
}

void TestListerRender::cleanupTestCase()
{
    delete m_model;
    m_model = nullptr;
}

QPixmap TestListerRender::render(ListerDelegate &delegate, const QModelIndex &index, QSize cell)
{
    QPixmap canvas(cell);
    canvas.fill(Qt::white);

    QStyleOptionViewItem option;
    option.font = QApplication::font();
    option.fontMetrics = QFontMetrics(option.font);
    option.palette = QApplication::palette();
    option.rect = QRect(QPoint(0, 0), cell);
    option.state = QStyle::State_Enabled | QStyle::State_Active;

    QPainter painter(&canvas);
    delegate.paint(&painter, option, index);
    painter.end();
    return canvas;
}

QImage TestListerRender::paint(ListerGrid::Style style, QRect *cell)
{
    ListerDelegate delegate;
    delegate.setGridStyle(style);

    QStyleOptionViewItem option;
    option.font = QApplication::font();
    option.fontMetrics = QFontMetrics(option.font);
    const QSize size = delegate.sizeHint(option, m_index);
    if (cell)
        *cell = QRect(QPoint(0, 0), size);
    return render(delegate, m_index, size).toImage();
}

void TestListerRender::sizeHintMatchesTheLaidOutCell()
{
    // The view asks the delegate for the item size and sets the same size as
    // its grid; if these two ever drift the last column or row is cut off.
    ListerDelegate delegate;
    QStyleOptionViewItem option;
    option.font = QApplication::font();
    option.fontMetrics = QFontMetrics(option.font);

    const QVector<ListerGrid::Style> styles
        = {ListerGrid::Style::Icons, ListerGrid::Style::LargeIcons, ListerGrid::Style::Thumbnails};
    QSize previous(0, 0);
    for (ListerGrid::Style style : styles) {
        delegate.setGridStyle(style);
        const QSize hint = delegate.sizeHint(option, m_index);
        QCOMPARE(hint, ListerGrid::cellSize(style, option.fontMetrics.height()));
        QVERIFY(hint.width() > previous.width());
        QVERIFY(hint.height() > previous.height());
        previous = hint;
    }
}

void TestListerRender::thumbnailsDrawAPreviewAtTheCellSize()
{
    QRect cell;
    const QImage image = paint(ListerGrid::Style::Thumbnails, &cell);

    int red = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.red() > 180 && pixel.green() < 90 && pixel.blue() < 90)
                ++red;
        }
    }
    // A 200x100 picture fitted into a 128 px cell is about 128x64 red pixels;
    // anything over a thousand can only be the decoded preview.
    QVERIFY2(red > 1000, qPrintable(QStringLiteral("red pixels: %1").arg(red)));
}

void TestListerRender::iconGridsDoNotDecodePreviews()
{
    // Icon and Large-icon grid cells read as listings, not photo albums: the
    // image is not decoded there, whatever the platform draws for its file type.
    for (ListerGrid::Style style : {ListerGrid::Style::Icons, ListerGrid::Style::LargeIcons}) {
        QRect cell;
        const QImage image = paint(style, &cell);
        int red = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.red() > 180 && pixel.green() < 90 && pixel.blue() < 90)
                    ++red;
            }
        }
        QVERIFY2(red == 0, qPrintable(QStringLiteral("style %1 drew %2 red pixels")
                                          .arg(int(style))
                                          .arg(red)));
    }
}

void TestListerRender::detailsKeepsTheRowHeight()
{
    ListerDelegate delegate;
    delegate.clearGridStyle();
    QVERIFY(!delegate.isGrid());

    QStyleOptionViewItem option;
    option.font = QApplication::font();
    option.fontMetrics = QFontMetrics(option.font);
    QCOMPARE(delegate.sizeHint(option, m_index).height(),
             option.fontMetrics.height() + 8);
}

void TestListerRender::everyStylePaintsTheName()
{
    // Each cell carries the file name under the picture; a mode that silently
    // dropped the label would be unusable.
    for (ListerGrid::Style style : {ListerGrid::Style::Icons, ListerGrid::Style::LargeIcons,
                                    ListerGrid::Style::Thumbnails}) {
        QRect cell;
        const QImage image = paint(style, &cell);
        int ink = 0;
        const int top = cell.height() - QFontMetrics(QApplication::font()).height() - 8;
        for (int y = qMax(0, top); y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.lightness() < 140)
                    ++ink;
            }
        }
        QVERIFY2(ink > 0, qPrintable(QStringLiteral("style %1 painted no label").arg(int(style))));
    }
}

void TestListerRender::viewModeReachesTheGridView()
{
    // The View menu talks to the panel, the panel talks to this widget; the
    // widget has to lay out the cell the delegate paints and read the mode back
    // so remembering a folder stores what is actually on screen.
    ListerView view;
    QStandardItemModel model(4, 1);
    const QStringList names = {QStringLiteral("alpha"), QStringLiteral("beta"),
                               QStringLiteral("gamma"), QStringLiteral("delta")};
    for (int row = 0; row < names.size(); ++row)
        model.setData(model.index(row, 0), names.at(row), Qt::DisplayRole);
    view.setModel(&model);

    const QVector<QPair<FolderViews::Mode, ListerGrid::Style>> grids = {
        {FolderViews::Mode::Icons, ListerGrid::Style::Icons},
        {FolderViews::Mode::LargeIcons, ListerGrid::Style::LargeIcons},
        {FolderViews::Mode::Thumbnails, ListerGrid::Style::Thumbnails}};
    for (const auto &pair : grids) {
        view.setFolderViewMode(pair.first);
        QCOMPARE(int(view.folderViewMode()), int(pair.first));
        QCOMPARE(view.viewMode(), QListView::IconMode);
        QCOMPARE(view.gridSize(), ListerGrid::cellSize(pair.second, view.fontMetrics().height()));
        QCOMPARE(view.iconSize(),
                 QSize(ListerGrid::iconPixels(pair.second), ListerGrid::iconPixels(pair.second)));
    }

    // The current file survives a size change, so a command that follows the
    // view choice still has the right file to act on.
    view.setCurrentIndex(model.index(2, 0));
    view.setFolderViewMode(FolderViews::Mode::Thumbnails);
    QCOMPARE(view.currentName(), QStringLiteral("gamma"));

    view.setFolderViewMode(FolderViews::Mode::Details);
    QCOMPARE(int(view.folderViewMode()), int(FolderViews::Mode::Details));
    QCOMPARE(view.viewMode(), QListView::ListMode);
    QCOMPARE(view.gridSize(), QSize());

    // Miller columns are the panel's body, not this widget: the lister must not
    // pretend it changed.
    view.setFolderViewMode(FolderViews::Mode::Miller);
    QCOMPARE(view.viewMode(), QListView::ListMode);
}

QTEST_MAIN(TestListerRender)
#include "test_listerrender.moc"
