#include <QtTest/QtTest>

#include <QElapsedTimer>
#include <QFileInfo>

#include "renamebatch.h"

class TestRenameBatch : public QObject
{
    Q_OBJECT
private slots:
    void findReplaceKeepsExtension();
    void prefixAndSuffix();
    void numberingFromStartValue();
    void dropExtension();
    void multiDotName();
    void dotfileHasNoExtension();
    void emptyResultKeepsOriginalName();
    void duplicateNamesFlagged();
    void unchangedNamesCounted();
    void transformationOrder();
    void existingTargetRefused();
    void duplicateTargetsRefused();
    void swappedNamesRefused();
    void renamesRunAfterTheirTargetsMove();
    void failedRenameUndoesTheEarlierOnes();
    void everyRenameRunsInOrder();
    void largeBatchDuplicateCheckStaysFast();
};

void TestRenameBatch::findReplaceKeepsExtension()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("draft");
    options.replace = QStringLiteral("final");

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("draft.txt")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("final.txt")});
    QVERIFY(!plan.unchanged.first());
    QCOMPARE(plan.renameCount(), 1);
}

void TestRenameBatch::prefixAndSuffix()
{
    RenameBatch::Options options;
    options.prefix = QStringLiteral("2026-");
    options.suffix = QStringLiteral("-rev");

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("report.txt")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("2026-report-rev.txt")});
}

void TestRenameBatch::numberingFromStartValue()
{
    RenameBatch::Options options;
    options.numbering = true;
    options.startNumber = 3;

    const RenameBatch::Plan plan = RenameBatch::plan(
        {QStringLiteral("a.txt"), QStringLiteral("b.txt")}, options);
    QCOMPARE(plan.newNames, (QStringList{QStringLiteral("a3.txt"),
                                         QStringLiteral("b4.txt")}));
}

void TestRenameBatch::dropExtension()
{
    RenameBatch::Options options;
    options.keepExtension = false;

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("report.tar.gz")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("report.tar")});
}

void TestRenameBatch::multiDotName()
{
    RenameBatch::Options options;
    options.find = QStringLiteral(".");
    options.replace = QStringLiteral("_");

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("photo.2026.jpg")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("photo_2026.jpg")});
}

void TestRenameBatch::dotfileHasNoExtension()
{
    RenameBatch::Options untouched;
    const RenameBatch::Plan kept
        = RenameBatch::plan({QStringLiteral(".bashrc")}, untouched);
    QCOMPARE(kept.newNames, QStringList{QStringLiteral(".bashrc")});
    QVERIFY(kept.unchanged.first());

    RenameBatch::Options prefixed;
    prefixed.prefix = QStringLiteral("x-");
    const RenameBatch::Plan renamed
        = RenameBatch::plan({QStringLiteral(".bashrc")}, prefixed);
    QCOMPARE(renamed.newNames, QStringList{QStringLiteral("x-.bashrc")});

    const RenameBatch::Plan trailing
        = RenameBatch::plan({QStringLiteral("name.")}, untouched);
    QCOMPARE(trailing.newNames, QStringList{QStringLiteral("name.")});
    QVERIFY(trailing.unchanged.first());

    const RenameBatch::Plan hidden
        = RenameBatch::plan({QStringLiteral("..foo")}, untouched);
    QCOMPARE(hidden.newNames, QStringList{QStringLiteral("..foo")});
    QVERIFY(hidden.unchanged.first());
}

void TestRenameBatch::emptyResultKeepsOriginalName()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("a");
    options.replace = QString();
    options.keepExtension = false;

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("a.txt")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("a.txt")});
    QVERIFY(plan.unchanged.first());
    QCOMPARE(plan.renameCount(), 0);
}

void TestRenameBatch::duplicateNamesFlagged()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("one");
    options.replace = QStringLiteral("two");

    const RenameBatch::Plan plan = RenameBatch::plan(
        {QStringLiteral("one.txt"), QStringLiteral("two.txt")}, options);
    QCOMPARE(plan.newNames, (QStringList{QStringLiteral("two.txt"),
                                         QStringLiteral("two.txt")}));
    QCOMPARE(plan.duplicate, (QVector<bool>{false, true}));
}

void TestRenameBatch::unchangedNamesCounted()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("old");
    options.replace = QStringLiteral("new");

    const RenameBatch::Plan plan = RenameBatch::plan(
        {QStringLiteral("keep.txt"), QStringLiteral("old.txt")}, options);
    QCOMPARE(plan.unchanged, (QVector<bool>{true, false}));
    QCOMPARE(plan.renameCount(), 1);
    QCOMPARE(plan.currentNames, (QStringList{QStringLiteral("keep.txt"),
                                             QStringLiteral("old.txt")}));
}

void TestRenameBatch::transformationOrder()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("a");
    options.replace = QStringLiteral("b");
    options.prefix = QStringLiteral("p-");
    options.suffix = QStringLiteral("-s");
    options.numbering = true;
    options.startNumber = 2;

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("a.txt")}, options);
    QCOMPARE(plan.newNames, QStringList{QStringLiteral("p-b-s2.txt")});
}

void TestRenameBatch::existingTargetRefused()
{
    RenameBatch::Options options;
    options.prefix = QStringLiteral("new-");

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("report.txt")}, options);
    const RenameBatch::Check check
        = RenameBatch::check(plan, {QStringLiteral("new-report.txt")});
    QVERIFY(!check.ok);
    QVERIFY2(check.reason.contains(QStringLiteral("new-report.txt")),
             qPrintable(check.reason));
    QVERIFY(check.order.isEmpty());
}

void TestRenameBatch::duplicateTargetsRefused()
{
    RenameBatch::Options options;
    options.find = QStringLiteral("one");
    options.replace = QStringLiteral("two");

    // Both files would become two.txt; one would silently overwrite the other.
    const RenameBatch::Plan plan = RenameBatch::plan(
        {QStringLiteral("one.txt"), QStringLiteral("two.txt")}, options);
    const RenameBatch::Check check = RenameBatch::check(
        plan, {QStringLiteral("one.txt"), QStringLiteral("two.txt")});
    QVERIFY(!check.ok);
    QVERIFY2(check.reason.contains(QStringLiteral("two.txt")), qPrintable(check.reason));
}

void TestRenameBatch::swappedNamesRefused()
{
    RenameBatch::Plan plan;
    plan.currentNames = {QStringLiteral("a.txt"), QStringLiteral("b.txt")};
    plan.newNames = {QStringLiteral("b.txt"), QStringLiteral("a.txt")};
    plan.duplicate = {false, false};
    plan.unchanged = {false, false};
    plan.invalid = {false, false};

    // Each target is the other file's name: there is no order that avoids
    // overwriting one of them, so the batch is refused before it starts.
    const RenameBatch::Check check = RenameBatch::check(
        plan, {QStringLiteral("a.txt"), QStringLiteral("b.txt")});
    QVERIFY(!check.ok);
    QVERIFY2(check.reason.contains(QStringLiteral("swap")), qPrintable(check.reason));
}

void TestRenameBatch::renamesRunAfterTheirTargetsMove()
{
    // note2.txt -> note3.txt has to run before note1.txt -> note2.txt, or the
    // second rename would land on the file the first one has not moved yet.
    RenameBatch::Plan plan;
    plan.currentNames = {QStringLiteral("note1.txt"), QStringLiteral("note2.txt")};
    plan.newNames = {QStringLiteral("note2.txt"), QStringLiteral("note3.txt")};
    plan.duplicate = {false, false};
    plan.unchanged = {false, false};
    plan.invalid = {false, false};

    const RenameBatch::Check check = RenameBatch::check(
        plan, {QStringLiteral("note1.txt"), QStringLiteral("note2.txt")});
    QVERIFY2(check.ok, qPrintable(check.reason));
    QCOMPARE(check.order, (QVector<int>{1, 0}));
}

void TestRenameBatch::failedRenameUndoesTheEarlierOnes()
{
    RenameBatch::Plan plan;
    plan.currentNames = {QStringLiteral("a.txt"), QStringLiteral("b.txt")};
    plan.newNames = {QStringLiteral("b.txt"), QStringLiteral("c.txt")};
    plan.duplicate = {false, false};
    plan.unchanged = {false, false};
    plan.invalid = {false, false};

    const RenameBatch::Check check = RenameBatch::check(
        plan, {QStringLiteral("a.txt"), QStringLiteral("b.txt")});
    QVERIFY2(check.ok, qPrintable(check.reason));
    QCOMPARE(check.order, (QVector<int>{1, 0}));

    // The second rename fails after the first one ran: the file that moved
    // must be put back, so the folder is not left half renamed.
    QStringList calls;
    int attempts = 0;
    const RenameBatch::Outcome outcome = RenameBatch::run(
        {QStringLiteral("/dir/a.txt"), QStringLiteral("/dir/b.txt")}, plan, check,
        [&calls, &attempts](const QString &source, const QString &newName, QString *newUri,
                            QString *error) {
            calls.append(QFileInfo(source).fileName() + QStringLiteral("->") + newName);
            if (attempts++ == 1) {
                if (error)
                    *error = QStringLiteral("permission denied");
                return false;
            }
            if (newUri)
                *newUri = QFileInfo(source).absolutePath() + QLatin1Char('/') + newName;
            return true;
        });

    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.renamed, 0);
    QVERIFY2(outcome.error.contains(QStringLiteral("permission denied")),
             qPrintable(outcome.error));
    QVERIFY2(outcome.error.contains(QStringLiteral("undone")), qPrintable(outcome.error));
    QCOMPARE(calls, (QStringList{QStringLiteral("b.txt->c.txt"),
                                QStringLiteral("a.txt->b.txt"),
                                QStringLiteral("c.txt->b.txt")}));
}

void TestRenameBatch::everyRenameRunsInOrder()
{
    RenameBatch::Options options;
    options.prefix = QStringLiteral("x-");

    const RenameBatch::Plan plan
        = RenameBatch::plan({QStringLiteral("a.txt")}, options);
    const RenameBatch::Check check
        = RenameBatch::check(plan, {QStringLiteral("a.txt")});
    QVERIFY2(check.ok, qPrintable(check.reason));
    QCOMPARE(check.order, (QVector<int>{0}));

    QStringList calls;
    const RenameBatch::Outcome outcome = RenameBatch::run(
        {QStringLiteral("/dir/a.txt")}, plan, check,
        [&calls](const QString &source, const QString &newName, QString *newUri,
                  QString *) {
            calls.append(QFileInfo(source).fileName() + QStringLiteral("->") + newName);
            if (newUri)
                *newUri = QFileInfo(source).absolutePath() + QLatin1Char('/') + newName;
            return true;
        });

    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(outcome.renamed, 1);
    QCOMPARE(calls, QStringList{QStringLiteral("a.txt->x-a.txt")});
}

void TestRenameBatch::largeBatchDuplicateCheckStaysFast()
{
    const int count = 30000;
    QStringList names;
    names.reserve(count);
    for (int i = 0; i < count; ++i)
        names.append(QStringLiteral("file_%1.txt").arg(i, 6, 10, QLatin1Char('0')));

    RenameBatch::Options options;
    options.prefix = QStringLiteral("x-");
    const RenameBatch::Plan plan = RenameBatch::plan(names, options);
    QCOMPARE(plan.newNames.size(), count);

    // The duplicate-target check used to compare every pair of proposed names,
    // so a large batch spent seconds in this one step before any rename ran.
    QElapsedTimer clock;
    clock.start();
    const RenameBatch::Check check = RenameBatch::check(plan, names);
    const qint64 elapsed = clock.elapsed();

    QVERIFY2(check.ok, qPrintable(check.reason));
    QCOMPARE(check.order.size(), count);
    QVERIFY2(elapsed < 1000,
             qPrintable(QStringLiteral("checking %1 renames took %2 ms").arg(count).arg(elapsed)));
}

QTEST_MAIN(TestRenameBatch)
#include "test_renamebatch.moc"
