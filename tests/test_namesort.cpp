#include <QtTest/QtTest>

#include <algorithm>
#include <QStringList>

#include "sortstate.h"

// The name column's order: numbers inside names are numbers, letters ignore
// case, and the order is total so two listings never disagree.
class TestNameSort : public QObject
{
    Q_OBJECT

private slots:
    void numbersSortByValue();
    void leadingZerosAreTheSameNumber();
    void caseIsIgnoredButTheOrderIsTotal();
    void shorterNameComesFirst();
    void orderIsIndependentOfTheListingOrder();
    void veryLongDigitRunsDoNotOverflow();
    void pathsAndExtensionsSortNaturally();
    void nonAsciiDigitsSortByValue();
};

void TestNameSort::numbersSortByValue()
{
    // What every other file manager does: file2 before file10.
    QVERIFY(SortState::compareNames(QStringLiteral("file2"), QStringLiteral("file10")) < 0);
    QVERIFY(SortState::compareNames(QStringLiteral("file10"), QStringLiteral("file2")) > 0);
    QVERIFY(SortState::nameLess(QStringLiteral("photo 9.jpg"), QStringLiteral("photo 10.jpg")));
    QVERIFY(SortState::nameLess(QStringLiteral("Track 2"), QStringLiteral("Track 12")));
    QCOMPARE(SortState::compareNames(QStringLiteral("same7"), QStringLiteral("same7")), 0);
}

void TestNameSort::leadingZerosAreTheSameNumber()
{
    // 02 and 2 are one number, so the shorter spelling wins and both names keep
    // one fixed place in the list.
    QVERIFY(SortState::nameLess(QStringLiteral("a2"), QStringLiteral("a02")));
    QVERIFY(SortState::nameLess(QStringLiteral("a02"), QStringLiteral("a3")));
    QVERIFY(SortState::nameLess(QStringLiteral("a2"), QStringLiteral("a10")));
}

void TestNameSort::caseIsIgnoredButTheOrderIsTotal()
{
    QVERIFY(SortState::compareNames(QStringLiteral("abc"), QStringLiteral("ABC")) != 0);
    QCOMPARE(SortState::compareNames(QStringLiteral("abc"), QStringLiteral("ABC")),
             -SortState::compareNames(QStringLiteral("ABC"), QStringLiteral("abc")));
    // Same letters, different case: raw byte order decides, so the capitalised
    // spelling is first and the two never swap places between listings.
    QVERIFY(SortState::nameLess(QStringLiteral("README.md"), QStringLiteral("readme.md")));
    QVERIFY(!SortState::nameLess(QStringLiteral("readme.md"), QStringLiteral("README.md")));
}

void TestNameSort::shorterNameComesFirst()
{
    QVERIFY(SortState::nameLess(QStringLiteral("abc"), QStringLiteral("abcd")));
    QVERIFY(SortState::nameLess(QStringLiteral("abc"), QStringLiteral("abc1")));
}

void TestNameSort::orderIsIndependentOfTheListingOrder()
{
    QStringList names = {
        QStringLiteral("file10"), QStringLiteral("file2"),  QStringLiteral("File1"),
        QStringLiteral("archive.tar.gz"), QStringLiteral("a.txt"), QStringLiteral("a-2.txt"),
        QStringLiteral("a-10.txt"),
    };
    QStringList expected = names;
    std::sort(expected.begin(), expected.end(), SortState::nameLess);

    for (int round = 0; round < 4; ++round) {
        std::shuffle(names.begin(), names.end(), *QRandomGenerator::global());
        std::sort(names.begin(), names.end(), SortState::nameLess);
        QCOMPARE(names, expected);
    }
}

void TestNameSort::veryLongDigitRunsDoNotOverflow()
{
    const QString big = QStringLiteral("backup-123456789012345678901234567890.tar");
    const QString bigger = QStringLiteral("backup-123456789012345678901234567891.tar");
    QVERIFY(SortState::nameLess(big, bigger));
    QVERIFY(!SortState::nameLess(bigger, big));
}

void TestNameSort::pathsAndExtensionsSortNaturally()
{
    QStringList names = {QStringLiteral("part1.zip"), QStringLiteral("part10.zip"),
                         QStringLiteral("part2.zip")};
    std::sort(names.begin(), names.end(), SortState::nameLess);
    QCOMPARE(names, QStringList({QStringLiteral("part1.zip"), QStringLiteral("part2.zip"),
                                 QStringLiteral("part10.zip")}));
}

void TestNameSort::nonAsciiDigitsSortByValue()
{
    // isDigit() is true for every Unicode decimal digit, so the natural-sort
    // walk treats these names as numbered. Their numeric value decides the
    // order, not the code point of the character: 2 is before 10 whichever
    // script writes the digits.
    const QChar arabicTwo(0x0662);
    const QChar arabicOne(0x0661);
    const QChar arabicZero(0x0660);

    QVERIFY(SortState::nameLess(QStringLiteral("file") + arabicTwo, QStringLiteral("file9")));
    QVERIFY(SortState::nameLess(QStringLiteral("file") + arabicZero + arabicOne,
                                QStringLiteral("file2")));
    QVERIFY(SortState::nameLess(QStringLiteral("file\uFF12"), QStringLiteral("file9")));
    // A non-ASCII zero is still a leading zero, so "٠١" and "1" are the same
    // number and the shorter spelling comes first.
    QVERIFY(SortState::nameLess(QStringLiteral("a1"),
                                QStringLiteral("a") + arabicZero + arabicOne));
}

QTEST_GUILESS_MAIN(TestNameSort)
#include "test_namesort.moc"
