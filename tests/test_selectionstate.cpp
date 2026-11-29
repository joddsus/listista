#include <QtTest/QtTest>

#include "selectionstate.h"

// The All/None/Invert commands are row commands, not cell commands. These cases
// pin down the row arithmetic before the real-window test drives the commands.
class TestSelectionState : public QObject
{
    Q_OBJECT
private slots:
    void allRowsFollowsTheVisibleCount();
    void invertedRowsIsTheComplement();
    void invertedRowsIgnoresDuplicatesAndOutOfRangeRows();
    void invertedRowsHandlesBothExtremes();
};

void TestSelectionState::allRowsFollowsTheVisibleCount()
{
    QCOMPARE(SelectionState::allRows(0), QVector<int>());
    QCOMPARE(SelectionState::allRows(3), QVector<int>({0, 1, 2}));
}

void TestSelectionState::invertedRowsIsTheComplement()
{
    QCOMPARE(SelectionState::invertedRows(5, {0, 2, 4}), QVector<int>({1, 3}));
    QCOMPARE(SelectionState::invertedRows(5, {1}), QVector<int>({0, 2, 3, 4}));
    QCOMPARE(SelectionState::invertedRows(5, {0, 1, 2, 3, 4}), QVector<int>());
}

void TestSelectionState::invertedRowsIgnoresDuplicatesAndOutOfRangeRows()
{
    QCOMPARE(SelectionState::invertedRows(3, {1, 1, -4, 7}), QVector<int>({0, 2}));
}

void TestSelectionState::invertedRowsHandlesBothExtremes()
{
    QCOMPARE(SelectionState::invertedRows(0, {}), QVector<int>());
    QCOMPARE(SelectionState::invertedRows(3, {}), QVector<int>({0, 1, 2}));
}

QTEST_MAIN(TestSelectionState)
#include "test_selectionstate.moc"
