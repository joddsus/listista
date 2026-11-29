#include <QtTest/QtTest>

#include <QSettings>
#include <QTemporaryDir>

#include "sortstate.h"

// Sorting has to survive a restart and a hand-edited configuration. This suite
// covers the saved format; test_sorting covers what the model and the panel do
// with the values it returns.
class TestSortState : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void defaultsToNameAscending();
    void roundTripsThroughSettings();
    void unknownValuesFallBack();
    void toleratesNamesAndLegacyNumbers();
    void orderNamesRoundTrip();
    void labelsNameTheKeyAndDirection();

private:
    QTemporaryDir m_config;
};

void TestSortState::initTestCase()
{
    QVERIFY(m_config.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SortStateTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
}

void TestSortState::init()
{
    QSettings settings;
    settings.clear();
    settings.sync();
}

void TestSortState::defaultsToNameAscending()
{
    const SortState::State state = SortState::load();
    QCOMPARE(state.column, int(SortState::NameColumn));
    QCOMPARE(state.order, Qt::AscendingOrder);
    QVERIFY(SortState::isValidColumn(state.column));
}

void TestSortState::roundTripsThroughSettings()
{
    QSettings settings;
    settings.setValue(QStringLiteral("view/sortColumn"), int(SortState::SizeColumn));
    settings.setValue(QStringLiteral("view/sortOrder"),
                      SortState::orderName(Qt::DescendingOrder));
    settings.sync();

    const SortState::State state = SortState::load();
    QCOMPARE(state.column, int(SortState::SizeColumn));
    QCOMPARE(state.order, Qt::DescendingOrder);
}

void TestSortState::unknownValuesFallBack()
{
    QSettings settings;
    settings.setValue(QStringLiteral("view/sortColumn"), 99);
    settings.setValue(QStringLiteral("view/sortOrder"), QStringLiteral("sideways"));
    settings.sync();
    SortState::State state = SortState::load();
    QCOMPARE(state.column, int(SortState::NameColumn));
    QCOMPARE(state.order, Qt::AscendingOrder);

    settings.setValue(QStringLiteral("view/sortColumn"), QStringLiteral("sideways"));
    settings.setValue(QStringLiteral("view/sortOrder"), 7);
    settings.sync();
    state = SortState::load();
    QCOMPARE(state.column, int(SortState::NameColumn));
    QCOMPARE(state.order, Qt::AscendingOrder);
}

void TestSortState::toleratesNamesAndLegacyNumbers()
{
    QSettings settings;
    // A hand-edited file may use a name, or the old numeric order.
    settings.setValue(QStringLiteral("view/sortColumn"), QStringLiteral("Modified"));
    settings.setValue(QStringLiteral("view/sortOrder"), 0);
    settings.sync();
    SortState::State state = SortState::load();
    QCOMPARE(state.column, int(SortState::DateColumn));
    QCOMPARE(state.order, Qt::AscendingOrder);

    settings.setValue(QStringLiteral("view/sortColumn"), QStringLiteral(" Size "));
    settings.setValue(QStringLiteral("view/sortOrder"), QStringLiteral("DESC"));
    settings.sync();
    state = SortState::load();
    QCOMPARE(state.column, int(SortState::SizeColumn));
    QCOMPARE(state.order, Qt::DescendingOrder);
}

void TestSortState::orderNamesRoundTrip()
{
    QCOMPARE(SortState::name(SortState::NameColumn), QStringLiteral("name"));
    QCOMPARE(SortState::name(SortState::SizeColumn), QStringLiteral("size"));
    QCOMPARE(SortState::name(SortState::DateColumn), QStringLiteral("modified"));
    QCOMPARE(SortState::columnFromName(QStringLiteral("modified")), int(SortState::DateColumn));

    for (Qt::SortOrder order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        Qt::SortOrder parsed = order == Qt::AscendingOrder ? Qt::DescendingOrder
                                                           : Qt::AscendingOrder;
        QVERIFY(SortState::orderFromName(SortState::orderName(order), &parsed));
        QCOMPARE(parsed, order);
    }
    Qt::SortOrder untouched = Qt::AscendingOrder;
    QVERIFY(!SortState::orderFromName(QStringLiteral("sideways"), &untouched));
    QCOMPARE(untouched, Qt::AscendingOrder);
}

void TestSortState::labelsNameTheKeyAndDirection()
{
    const SortState::State state{SortState::SizeColumn, Qt::DescendingOrder};
    QCOMPARE(SortState::describe(state), QStringLiteral("size, descending"));
    QVERIFY(SortState::indicator(state).contains(QStringLiteral("size")));
    QVERIFY(SortState::indicator(state).contains(QStringLiteral("↓")));
    QVERIFY(SortState::indicator({SortState::NameColumn, Qt::AscendingOrder})
                .contains(QStringLiteral("↑")));
}

QTEST_MAIN(TestSortState)
#include "test_sortstate.moc"
