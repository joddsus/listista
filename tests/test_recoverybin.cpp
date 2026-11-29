#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "fileops.h"
#include "recoverybin.h"
#include "treesnapshot.h"

class TestRecoveryBin : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void takesAFileAndKeepsIt();
    void takesAFolderWithAnEmptyFolderAndALink();
    void givesTwoSameNamedFilesDistinctStoredPaths();
    void takesAFolderOnlyOnceWhenAChildIsAlsoSelected();
    void refusesAMissingPathAndTouchesNothing();
    void refusesAPathInsideTheBin();
    void refusesABinThatIsAFile();
    void reportsAPartialFailureAndKeepsWhatItCouldNotTake();
    void restorePutsTheFileBack();
    void restorePutsAFolderBack();
    void restoreIsIdempotent();
    void restoreRefusesAChangedStoredCopy();
    void restoreRefusesWhenTheOriginalPathIsTaken();
    void restoreRefusesWhenTheItemIsGone();
    void restoreCreatesAMissingParentFolder();
    void listsWhatWasStoredWithItsOriginalLocation();
    void listsAnEntryWhoseRecordIsMissingAsNotRestorable();
    void refusesToRestoreAListedEntryThatChanged();
    void doesNotListAnEntryThatIsAlreadyBack();
    void restoreEachCountsEveryEntryOnce();
    void purgeEachCountsEveryEntryOnce();
    void restoreEachStopsAndReportsWhenCancelled();
    void restoreEachKeepsTheUndoErrorPrefix();
    void purgeEntryRemovesOneEntryAndItsRecord();
    void purgeEntryIsIdempotent();
    void purgeEntryRefusesAPathOutsideItsBin();
    void purgeRemovesEverything();

private:
    QTemporaryDir m_home;
};

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(data), qint64(data.size()));
    f.close();
}

static QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    return f.readAll();
}

static QStringList namesIn(const QString &path)
{
    QStringList names = QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                             | QDir::Hidden | QDir::System);
    names.sort();
    return names;
}

void TestRecoveryBin::initTestCase()
{
    QVERIFY(m_home.isValid());
    qputenv("XDG_DATA_HOME", m_home.path().toUtf8());
}

void TestRecoveryBin::init()
{
    // A fresh base folder per test, so purge/storedCount see only this test.
    const QString base = RecoveryBin::baseRoot();
    if (QDir(base).exists())
        QVERIFY(RecoveryBin::purge(nullptr));
}

void TestRecoveryBin::takesAFileAndKeepsIt()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/notes.txt");
    writeFile(file, "important text");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());

    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 1);
    QVERIFY(!QFile::exists(file));
    const RecoveryBin::Item &item = taken.stored.first();
    QVERIFY(QFile::exists(item.storedPath));
    QCOMPARE(readFile(item.storedPath), QByteArray("important text"));
    QCOMPARE(item.originalPath, QFileInfo(file).absoluteFilePath());
    QVERIFY(!item.fingerprint.isEmpty());
    QVERIFY(!item.storedByCopy);
    QCOMPARE(item.binRoot, QDir::cleanPath(bin));
}

void TestRecoveryBin::takesAFolderWithAnEmptyFolderAndALink()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree + QStringLiteral("/empty")));
    writeFile(tree + QStringLiteral("/inner.txt"), "inner");
    writeFile(tmp.path() + QStringLiteral("/outside.txt"), "outside");
    QVERIFY(QFile::link(QStringLiteral("../outside.txt"), tree + QStringLiteral("/link")));
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree}, bin, FileOps::Progress());

    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 1);
    const QString stored = taken.stored.first().storedPath;
    QVERIFY(!QFileInfo::exists(tree));
    QVERIFY(QFileInfo(stored).isDir());
    QCOMPARE(readFile(stored + QStringLiteral("/inner.txt")), QByteArray("inner"));
    QVERIFY(QFileInfo(stored + QStringLiteral("/empty")).isDir());
    QVERIFY(QFileInfo(stored + QStringLiteral("/link")).isSymLink());
    // The link is stored as a link, with its relative text untouched, instead of
    // being followed into a copy of the target.
    QCOMPARE(TreeSnapshot::readLinkTarget(stored + QStringLiteral("/link")),
             QStringLiteral("../outside.txt"));
    // ...and the file it points at was never touched.
    QCOMPARE(readFile(tmp.path() + QStringLiteral("/outside.txt")), QByteArray("outside"));
}

void TestRecoveryBin::givesTwoSameNamedFilesDistinctStoredPaths()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString first = tmp.path() + QStringLiteral("/a/report.txt");
    const QString second = tmp.path() + QStringLiteral("/b/report.txt");
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/a")));
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/b")));
    writeFile(first, "first");
    writeFile(second, "second");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({first, second}, bin, FileOps::Progress());

    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 2);
    QVERIFY(taken.stored.at(0).storedPath != taken.stored.at(1).storedPath);
    QCOMPARE(readFile(taken.stored.at(0).storedPath), QByteArray("first"));
    QCOMPARE(readFile(taken.stored.at(1).storedPath), QByteArray("second"));
}

void TestRecoveryBin::takesAFolderOnlyOnceWhenAChildIsAlsoSelected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree));
    const QString child = tree + QStringLiteral("/child.txt");
    writeFile(child, "child");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree, child}, bin, FileOps::Progress());

    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    // The folder move already carries the child; storing it twice would make a
    // restore ambiguous.
    QCOMPARE(taken.stored.size(), 1);
    QVERIFY(!QFileInfo::exists(tree));
    QCOMPARE(namesIn(taken.stored.first().storedPath),
             QStringList{QStringLiteral("child.txt")});
}

void TestRecoveryBin::refusesAMissingPathAndTouchesNothing()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString present = tmp.path() + QStringLiteral("/present.txt");
    writeFile(present, "keep me");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken = RecoveryBin::take(
        {present, tmp.path() + QStringLiteral("/missing.txt")}, bin, FileOps::Progress());

    QCOMPARE(taken.failed.size(), 2);
    QVERIFY2(taken.error.contains(QStringLiteral("no longer there")), qPrintable(taken.error));
    QVERIFY(taken.stored.isEmpty());
    QCOMPARE(readFile(present), QByteArray("keep me"));
    QVERIFY(!QDir(bin).exists());
}

void TestRecoveryBin::refusesAPathInsideTheBin()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString bin = tmp.path() + QStringLiteral("/bin");
    QVERIFY(QDir().mkpath(bin));
    const QString inside = bin + QStringLiteral("/1-notes.txt");
    writeFile(inside, "in the bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({inside}, bin, FileOps::Progress());

    QCOMPARE(taken.failed.size(), 1);
    QVERIFY2(taken.error.contains(QStringLiteral("inside the recovery bin")), qPrintable(taken.error));
    QCOMPARE(readFile(inside), QByteArray("in the bin"));
}

void TestRecoveryBin::refusesABinThatIsAFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/keep.txt");
    writeFile(file, "keep");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    writeFile(bin, "not a folder"); // the bin path is a regular file

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());

    QCOMPARE(taken.failed.size(), 1);
    QVERIFY2(taken.error.contains(QStringLiteral("is a file")), qPrintable(taken.error));
    QCOMPARE(readFile(file), QByteArray("keep"));
}

void TestRecoveryBin::reportsAPartialFailureAndKeepsWhatItCouldNotTake()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString first = tmp.path() + QStringLiteral("/first.txt");
    const QString second = tmp.path() + QStringLiteral("/second.txt");
    writeFile(first, "first");
    writeFile(second, "second");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    // The second entry disappears between the preflight and its own move, which
    // is the shape of a real mid-way failure.
    FileOps::Progress progress;
    const QString secondPath = second;
    progress.itemDone = [secondPath]() { QFile::remove(secondPath); };

    const RecoveryBin::TakeResult taken = RecoveryBin::take({first, second}, bin, progress);

    QCOMPARE(taken.stored.size(), 1);
    QCOMPARE(taken.failed.size(), 1);
    QVERIFY(!taken.error.isEmpty());
    QVERIFY(!QFile::exists(first));
    QVERIFY(!QFile::exists(second));
    QCOMPARE(readFile(taken.stored.first().storedPath), QByteArray("first"));
}

void TestRecoveryBin::restorePutsTheFileBack()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/notes.txt");
    writeFile(file, "important text");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    QString error;
    QVERIFY2(RecoveryBin::restore(taken.stored.first(), &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("important text"));
    QVERIFY(!QFile::exists(taken.stored.first().storedPath));
}

void TestRecoveryBin::restorePutsAFolderBack()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree + QStringLiteral("/empty")));
    writeFile(tree + QStringLiteral("/inner.txt"), "inner");
    QVERIFY(QFile::link(QStringLiteral("inner.txt"), tree + QStringLiteral("/link")));
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    const RecoveryBin::BatchResult restored
        = RecoveryBin::restoreEach(taken.stored, FileOps::Progress());
    QVERIFY2(restored.failed.isEmpty(), qPrintable(restored.error));
    QCOMPARE(readFile(tree + QStringLiteral("/inner.txt")), QByteArray("inner"));
    QVERIFY(QFileInfo(tree + QStringLiteral("/empty")).isDir());
    QVERIFY(QFileInfo(tree + QStringLiteral("/link")).isSymLink());
    QVERIFY(!QFileInfo::exists(taken.stored.first().storedPath));
}

void TestRecoveryBin::restoreIsIdempotent()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/again.txt");
    writeFile(file, "again");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    QString error;
    QVERIFY2(RecoveryBin::restore(taken.stored.first(), &error), qPrintable(error));
    // A second attempt must not report a failure that blocks the whole undo.
    QVERIFY2(RecoveryBin::restore(taken.stored.first(), &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("again"));
}

void TestRecoveryBin::restoreRefusesAChangedStoredCopy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/changed.txt");
    writeFile(file, "original");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    writeFile(taken.stored.first().storedPath, "edited while deleted");

    QString error;
    QVERIFY(!RecoveryBin::restore(taken.stored.first(), &error));
    QVERIFY2(error.contains(QStringLiteral("changed inside the recovery bin")), qPrintable(error));
    QVERIFY(!QFile::exists(file));
    QCOMPARE(readFile(taken.stored.first().storedPath), QByteArray("edited while deleted"));
}

void TestRecoveryBin::restoreRefusesWhenTheOriginalPathIsTaken()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/taken.txt");
    writeFile(file, "deleted version");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    writeFile(file, "newer version");

    QString error;
    QVERIFY(!RecoveryBin::restore(taken.stored.first(), &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("newer version"));
    QCOMPARE(readFile(taken.stored.first().storedPath), QByteArray("deleted version"));
}

void TestRecoveryBin::restoreRefusesWhenTheItemIsGone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/gone.txt");
    writeFile(file, "gone");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    QVERIFY(QFile::remove(taken.stored.first().storedPath));

    QString error;
    QVERIFY(!RecoveryBin::restore(taken.stored.first(), &error));
    QVERIFY2(error.contains(QStringLiteral("no longer")), qPrintable(error));
    QVERIFY(!QFile::exists(file));
}

void TestRecoveryBin::restoreCreatesAMissingParentFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path() + QStringLiteral("/inner");
    QVERIFY(QDir().mkpath(folder));
    const QString file = folder + QStringLiteral("/child.txt");
    writeFile(file, "child");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    QVERIFY(QDir().rmdir(folder));

    QString error;
    QVERIFY2(RecoveryBin::restore(taken.stored.first(), &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("child"));
}

void TestRecoveryBin::listsWhatWasStoredWithItsOriginalLocation()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/listed.txt");
    writeFile(file, "listed content");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    // Reading the bin from disk is what a restart does: no journal required.
    const QVector<RecoveryBin::StoredEntry> entries = RecoveryBin::list(bin);
    QCOMPARE(entries.size(), 1);
    const RecoveryBin::StoredEntry &entry = entries.first();
    QVERIFY(entry.restorable);
    QVERIFY2(entry.problem.isEmpty(), qPrintable(entry.problem));
    QCOMPARE(entry.name, QStringLiteral("listed.txt"));
    QCOMPARE(entry.item.originalPath, QFileInfo(file).absoluteFilePath());
    QCOMPARE(entry.item.binRoot, QDir::cleanPath(bin));
    QVERIFY(entry.bytes > 0);

    // Restoring from a listed record puts it back and clears the listing.
    QString error;
    QVERIFY2(RecoveryBin::restore(entry.item, &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("listed content"));
    QVERIFY(RecoveryBin::list(bin).isEmpty());
}

void TestRecoveryBin::listsAnEntryWhoseRecordIsMissingAsNotRestorable()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString bin = tmp.path() + QStringLiteral("/bin");
    QVERIFY(QDir().mkpath(bin));
    // An entry from a build that did not write records, or one copied in by hand.
    writeFile(bin + QStringLiteral("/1-older.txt"), "no record");

    const QVector<RecoveryBin::StoredEntry> entries = RecoveryBin::list(bin);
    QCOMPARE(entries.size(), 1);
    QVERIFY(!entries.first().restorable);
    QVERIFY2(entries.first().problem.contains(QStringLiteral("no record")),
             qPrintable(entries.first().problem));
    QCOMPARE(entries.first().name, QStringLiteral("1-older.txt"));

    QString error;
    QVERIFY(!RecoveryBin::restore(entries.first().item, &error));
    QVERIFY2(error.contains(QStringLiteral("no recorded original location")), qPrintable(error));
    QCOMPARE(readFile(bin + QStringLiteral("/1-older.txt")), QByteArray("no record"));
    // It still counts as something the bin holds, so purging can free it.
    QVERIFY(!RecoveryBin::list(bin).isEmpty());
}

void TestRecoveryBin::refusesToRestoreAListedEntryThatChanged()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/edited.txt");
    writeFile(file, "original");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    const QVector<RecoveryBin::StoredEntry> entries = RecoveryBin::list(bin);
    QCOMPARE(entries.size(), 1);
    writeFile(entries.first().item.storedPath, "edited after the delete, longer");

    QString error;
    QVERIFY(!RecoveryBin::restore(entries.first().item, &error));
    QVERIFY2(error.contains(QStringLiteral("changed inside the recovery bin")), qPrintable(error));
    QVERIFY(!QFile::exists(file));
    // The entry stays listed so it can be inspected or purged.
    QCOMPARE(RecoveryBin::list(bin).size(), 1);
}

void TestRecoveryBin::doesNotListAnEntryThatIsAlreadyBack()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/back.txt");
    writeFile(file, "back again");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    const QVector<RecoveryBin::StoredEntry> entries = RecoveryBin::list(bin);
    QCOMPARE(entries.size(), 1);

    QString error;
    QVERIFY2(RecoveryBin::restore(entries.first().item, &error), qPrintable(error));
    QVERIFY(RecoveryBin::list(bin).isEmpty());

    // Restoring the same record again is not a refusal: the entry is back and
    // still what was deleted, so a retry must not look like a failure.
    QVERIFY2(RecoveryBin::restore(entries.first().item, &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("back again"));
    QVERIFY(RecoveryBin::list(bin).isEmpty());
}

void TestRecoveryBin::restoreEachCountsEveryEntryOnce()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    for (int i = 0; i < 3; ++i) {
        const QString path = tmp.path() + QStringLiteral("/each-%1.txt").arg(i);
        writeFile(path, QByteArray("entry ") + QByteArray::number(i));
        files.append(path);
    }
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take(files, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 3);

    int reported = 0;
    FileOps::Progress progress;
    progress.itemDone = [&reported]() { ++reported; };

    const RecoveryBin::BatchResult batch = RecoveryBin::restoreEach(taken.stored, progress);
    QCOMPARE(batch.done, 3);
    QVERIFY2(batch.problems.isEmpty(), qPrintable(batch.problems.join(QLatin1Char('\n'))));
    // The batch loop is the only reporter, so the progress dialog and the job
    // report count the same three entries.
    QCOMPARE(reported, batch.done);
    QVERIFY(RecoveryBin::list(bin).isEmpty());
    for (const QString &file : files)
        QVERIFY(QFile::exists(file));
}

void TestRecoveryBin::purgeEachCountsEveryEntryOnce()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    for (int i = 0; i < 2; ++i) {
        const QString path = tmp.path() + QStringLiteral("/drop-%1.txt").arg(i);
        writeFile(path, QByteArray("drop ") + QByteArray::number(i));
        files.append(path);
    }
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take(files, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    int reported = 0;
    FileOps::Progress progress;
    progress.itemDone = [&reported]() { ++reported; };

    const RecoveryBin::BatchResult batch = RecoveryBin::purgeEach(taken.stored, progress);
    QCOMPARE(batch.done, 2);
    QVERIFY2(batch.problems.isEmpty(), qPrintable(batch.problems.join(QLatin1Char('\n'))));
    // A purge goes through the same loop, so its count matches too.
    QCOMPARE(reported, 2);
    QVERIFY(RecoveryBin::list(bin).isEmpty());
    for (const QString &file : files)
        QVERIFY(!QFile::exists(file));
}

void TestRecoveryBin::restoreEachStopsAndReportsWhenCancelled()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    for (int i = 0; i < 3; ++i) {
        const QString path = tmp.path() + QStringLiteral("/stop-%1.txt").arg(i);
        writeFile(path, QByteArray("stop ") + QByteArray::number(i));
        files.append(path);
    }
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take(files, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    int reported = 0;
    bool stopped = false;
    FileOps::Progress progress;
    progress.itemDone = [&reported, &stopped]() {
        ++reported;
        stopped = true; // ask for a stop as soon as one entry is back
    };
    progress.cancelled = [&stopped]() { return stopped; };

    const RecoveryBin::BatchResult batch = RecoveryBin::restoreEach(taken.stored, progress);
    // One entry handled, and the report says exactly one rather than claiming
    // everything was restored.
    QCOMPARE(batch.done, 1);
    QCOMPARE(reported, 1);
    QVERIFY2(batch.failed.isEmpty(), qPrintable(batch.failed.join(QLatin1Char('\n'))));
    QCOMPARE(RecoveryBin::list(bin).size(), 2);
}

void TestRecoveryBin::restoreEachKeepsTheUndoErrorPrefix()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString lost = tmp.path() + QStringLiteral("/lost.txt");
    const QString kept = tmp.path() + QStringLiteral("/kept.txt");
    writeFile(lost, "lost");
    writeFile(kept, "kept");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({lost, kept}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    // One entry really vanished, so the batch has to report a partial undo.
    QVERIFY(QFile::remove(taken.stored.at(0).storedPath));

    int reported = 0;
    FileOps::Progress progress;
    progress.itemDone = [&reported]() { ++reported; };

    // This is the contract Undo relies on: its own heading leads, then the
    // per-entry reason, and only the entry that came back is counted.
    const RecoveryBin::BatchResult batch = RecoveryBin::restoreEach(
        taken.stored, progress, QStringLiteral("The deleted entries were not all put back."));
    QCOMPARE(batch.done, 1);
    QCOMPARE(reported, 1);
    QCOMPARE(batch.failed.size(), 1);
    QVERIFY2(batch.error.startsWith(QStringLiteral("The deleted entries were not all put "
                                                    "back.\n")),
             qPrintable(batch.error));
    QCOMPARE(batch.problems.size(), 1);
    QVERIFY2(batch.error.contains(batch.problems.first()), qPrintable(batch.error));
    QVERIFY(QFile::exists(kept));
    QVERIFY(!QFile::exists(lost));
}

void TestRecoveryBin::purgeEntryRemovesOneEntryAndItsRecord()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString one = tmp.path() + QStringLiteral("/one.txt");
    const QString two = tmp.path() + QStringLiteral("/two.txt");
    writeFile(one, "one");
    writeFile(two, "two");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({one, two}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(RecoveryBin::list(bin).size(), 2);

    QString error;
    QVERIFY2(RecoveryBin::purgeEntry(taken.stored.at(0), &error), qPrintable(error));
    QVERIFY(!QFile::exists(taken.stored.at(0).storedPath));
    QVERIFY(!QFile::exists(taken.stored.at(0).storedPath + QStringLiteral(".entry")));
    // Exactly one entry is left, and its record still makes it restorable.
    const QVector<RecoveryBin::StoredEntry> left = RecoveryBin::list(bin);
    QCOMPARE(left.size(), 1);
    QVERIFY(left.first().restorable);
    QCOMPARE(left.first().item.originalPath, taken.stored.at(1).originalPath);
}

void TestRecoveryBin::purgeEntryIsIdempotent()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/gone.txt");
    writeFile(file, "gone");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    QString error;
    QVERIFY2(RecoveryBin::purgeEntry(taken.stored.first(), &error), qPrintable(error));
    QVERIFY2(RecoveryBin::purgeEntry(taken.stored.first(), &error), qPrintable(error));
    QVERIFY(RecoveryBin::list(bin).isEmpty());
    // Purging never touches the original location.
    QVERIFY(!QFile::exists(file));
}

void TestRecoveryBin::purgeEntryRefusesAPathOutsideItsBin()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString outside = tmp.path() + QStringLiteral("/keep.txt");
    writeFile(outside, "keep me");
    const QString bin = tmp.path() + QStringLiteral("/bin");
    QVERIFY(QDir().mkpath(bin));

    // A record that points outside the bin folder it claims to belong to.
    RecoveryBin::Item item;
    item.storedPath = outside;
    item.binRoot = bin;
    item.originalPath = outside;

    QString error;
    QVERIFY(!RecoveryBin::purgeEntry(item, &error));
    QVERIFY2(error.contains(QStringLiteral("not inside the recovery bin")), qPrintable(error));
    QCOMPARE(readFile(outside), QByteArray("keep me"));
}

void TestRecoveryBin::purgeRemovesEverything()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString first = tmp.path() + QStringLiteral("/one.txt");
    const QString second = tmp.path() + QStringLiteral("/two.txt");
    writeFile(first, "one");
    writeFile(second, "two");
    const QString bin = RecoveryBin::sessionRoot();

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({first, second}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(RecoveryBin::storedCount(), 2);
    QVERIFY(RecoveryBin::storedBytes() >= 6);

    int removed = 0;
    QString error;
    QVERIFY2(RecoveryBin::purge(&error, &removed), qPrintable(error));
    QCOMPARE(removed, 2);
    QCOMPARE(RecoveryBin::storedCount(), 0);
    QVERIFY(!QDir(bin).exists());
    QVERIFY(!QFile::exists(first));
}

QTEST_MAIN(TestRecoveryBin)
#include "test_recoverybin.moc"
