#include "listergrid.h"
#include "folderviews.h"

#include <QTest>

// The sizes a user actually sees when switching the View menu between Icon,
// Large icons and Thumbnails. The delegate paints a cell and the view lays one
// out from these numbers, so this is the one place the promise is checked.
class TestListerGrid : public QObject
{
    Q_OBJECT

private slots:
    void iconPixelsGrowWithTheMode();
    void cellsAreDistinctAndSizedForTheirPicture();
    void aTallerFontOnlyAddsHeight();
    void onlyThumbnailsDecodePreviews();
    void gridNamesRoundTripThroughFolderViews();
};

void TestListerGrid::iconPixelsGrowWithTheMode()
{
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::Icons), 32);
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::LargeIcons), 64);
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::Thumbnails), 128);
}

void TestListerGrid::cellsAreDistinctAndSizedForTheirPicture()
{
    const int font = 17;
    const QSize icons = ListerGrid::cellSize(ListerGrid::Style::Icons, font);
    const QSize large = ListerGrid::cellSize(ListerGrid::Style::LargeIcons, font);
    const QSize thumbs = ListerGrid::cellSize(ListerGrid::Style::Thumbnails, font);

    // Three modes, three cell sizes: switching the menu has to change something
    // a person can see.
    QVERIFY(icons != large);
    QVERIFY(large != thumbs);
    QVERIFY(icons != thumbs);
    QVERIFY(icons.width() < large.width());
    QVERIFY(large.width() < thumbs.width());
    QVERIFY(icons.height() < large.height());
    QVERIFY(large.height() < thumbs.height());

    // The cell always fits its picture plus one text line (with the 6 px gap
    // above the picture and the 5 px below the name).
    for (QSize cell : {icons, large, thumbs}) {
        QVERIFY(cell.width() >= 96);
        QVERIFY(cell.height() > 0);
    }
    QCOMPARE(icons.height(), 32 + font + 28);
    QCOMPARE(large.height(), 64 + font + 28);
    QCOMPARE(thumbs.height(), 128 + font + 28);
    QCOMPARE(icons.width(), 96);
    QCOMPARE(large.width(), 104);
    QCOMPARE(thumbs.width(), 168);
}

void TestListerGrid::aTallerFontOnlyAddsHeight()
{
    const QSize small = ListerGrid::cellSize(ListerGrid::Style::Thumbnails, 14);
    const QSize large = ListerGrid::cellSize(ListerGrid::Style::Thumbnails, 24);
    QCOMPARE(small.width(), large.width());
    QCOMPARE(large.height() - small.height(), 10);
}

void TestListerGrid::onlyThumbnailsDecodePreviews()
{
    QVERIFY(ListerGrid::showsThumbnails(ListerGrid::Style::Thumbnails));
    QVERIFY(!ListerGrid::showsThumbnails(ListerGrid::Style::Icons));
    QVERIFY(!ListerGrid::showsThumbnails(ListerGrid::Style::LargeIcons));
}

void TestListerGrid::gridNamesRoundTripThroughFolderViews()
{
    // The View menu stores folder modes by name; each grid style has to survive
    // being written and read back as the same mode.
    const QVector<QPair<ListerGrid::Style, FolderViews::Mode>> pairs = {
        {ListerGrid::Style::Icons, FolderViews::Mode::Icons},
        {ListerGrid::Style::LargeIcons, FolderViews::Mode::LargeIcons},
        {ListerGrid::Style::Thumbnails, FolderViews::Mode::Thumbnails}};
    for (const auto &pair : pairs) {
        FolderViews::Mode parsed = FolderViews::Mode::Details;
        QVERIFY(FolderViews::fromName(FolderViews::name(pair.second), &parsed));
        QCOMPARE(int(parsed), int(pair.second));
    }
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::Icons), 32);
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::LargeIcons), 64);
    QCOMPARE(ListerGrid::iconPixels(ListerGrid::Style::Thumbnails), 128);
}

QTEST_MAIN(TestListerGrid)
#include "test_listergrid.moc"
