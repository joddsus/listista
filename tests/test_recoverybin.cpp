#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

#include "fileops.h"
#include "rawname.h"
#include "recoverybin.h"
#include "testplatform.h"
#include "treesnapshot.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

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
    void takeAcrossFilesystemsCopiesInsteadOfRenaming();
    void restoreAcrossFilesystemsCopiesBack();
    void purgeAcrossFilesystemsRemovesTheStoredCopy();
    void takeRawKeepsTheNameAndRestorePutsItBack();
    void takeRawRefusesANameThatIsNotOneLeaf();
    void purgeAndChangeChecksCoverARawItem();
    void storedBytesCountsNamesThatAreNotUtf8();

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

#if defined(Q_OS_UNIX)
// Qt cannot name a file whose name is not valid UTF-8, so the raw cases use the
// system calls on the bytes, exactly like the bin does.
static bool createRawFile(const QByteArray &path, const QByteArray &content)
{
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    const bool ok = ::write(fd, content.constData(), size_t(content.size())) == content.size();
    ::close(fd);
    return ok;
}

static QByteArray readRawFile(const QByteArray &path)
{
    QByteArray data;
    const int fd = ::open(path.constData(), O_RDONLY);
    if (fd < 0)
        return data;
    char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got <= 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(fd);
    return data;
}
#endif

static QStringList namesIn(const QString &path)
{
    QStringList names = QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                             | QDir::Hidden | QDir::System);
    names.sort();
    return names;
}

// A writable folder on a different filesystem from `source`, which forces the
// rename in the bin to fall back to copy-verify-delete. Empty when the machine
// only has one writable filesystem, so the test can skip honestly.
static QString crossDeviceRoot(const QString &source)
{
#ifdef Q_OS_UNIX
    struct stat from = {};
    if (::stat(QFile::encodeName(source).constData(), &from) != 0)
        return QString();
    const QStringList candidates = {QStringLiteral("/dev/shm"), QStringLiteral("/run/shm")};
    for (const QString &candidate : candidates) {
        const QFileInfo info(candidate);
        if (!info.isDir() || !info.isWritable())
            continue;
        struct stat to = {};
        if (::stat(QFile::encodeName(candidate).constData(), &to) == 0 && to.st_dev != from.st_dev)
            return candidate;
    }
#else
    Q_UNUSED(source);
#endif
    return QString();
}

// A uniquely named folder on another filesystem, removed even when a QVERIFY
// below fails and returns early. A QTemporaryDir cannot be anchored elsewhere.
class ScopedFolder
{
public:
    explicit ScopedFolder(const QString &parent)
    {
        static int counter = 0;
        m_path = parent + QStringLiteral("/listista-test-%1-%2")
                               .arg(QCoreApplication::applicationPid())
                               .arg(++counter);
        QDir().mkpath(m_path);
    }
    ~ScopedFolder() { QDir(m_path).removeRecursively(); }
    QString path() const { return m_path; }

private:
    QString m_path;
};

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
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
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
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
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

void TestRecoveryBin::takeAcrossFilesystemsCopiesInsteadOfRenaming()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString other = crossDeviceRoot(tmp.path());
    if (other.isEmpty())
        QSKIP("no second writable filesystem is available, so the copy path cannot run");
    ScopedFolder binFolder(other);
    const QString bin = binFolder.path() + QStringLiteral("/bin");

    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree + QStringLiteral("/empty")));
    writeFile(tree + QStringLiteral("/inner.txt"), "inner");
    QVERIFY(QFile::link(QStringLiteral("inner.txt"), tree + QStringLiteral("/link")));
    const QString loose = tmp.path() + QStringLiteral("/loose.bin");
    writeFile(loose, QByteArray(4096, 'x'));

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree, loose}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 2);
    // The bin is on another filesystem, so every entry had to be copied and
    // then checked before its original was removed.
    for (const RecoveryBin::Item &item : taken.stored)
        QVERIFY(item.storedByCopy);
    QVERIFY(!QFileInfo::exists(tree));
    QVERIFY(!QFile::exists(loose));

    const QString storedTree = taken.stored.at(0).storedPath;
    const QString storedLoose = taken.stored.at(1).storedPath;
    QVERIFY(QFileInfo(storedTree).isDir());
    QCOMPARE(readFile(storedTree + QStringLiteral("/inner.txt")), QByteArray("inner"));
    QVERIFY(QFileInfo(storedTree + QStringLiteral("/empty")).isDir());
    QVERIFY(QFileInfo(storedTree + QStringLiteral("/link")).isSymLink());
    QCOMPARE(TreeSnapshot::readLinkTarget(storedTree + QStringLiteral("/link")),
             QStringLiteral("inner.txt"));
    QCOMPARE(readFile(storedLoose), QByteArray(4096, 'x'));

    // The record next to the entry remembers that it was a copy, so the Deleted
    // files dialog can still offer it after a restart.
    const QVector<RecoveryBin::StoredEntry> listed = RecoveryBin::list(bin);
    QCOMPARE(listed.size(), 2);
    for (const RecoveryBin::StoredEntry &entry : listed) {
        QVERIFY(entry.restorable);
        QVERIFY(entry.item.storedByCopy);
    }
}

void TestRecoveryBin::restoreAcrossFilesystemsCopiesBack()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString other = crossDeviceRoot(tmp.path());
    if (other.isEmpty())
        QSKIP("no second writable filesystem is available, so the copy path cannot run");
    ScopedFolder binFolder(other);
    const QString bin = binFolder.path() + QStringLiteral("/bin");

    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree + QStringLiteral("/empty")));
    writeFile(tree + QStringLiteral("/inner.txt"), "inner");
    QVERIFY(QFile::link(QStringLiteral("inner.txt"), tree + QStringLiteral("/link")));
    const QString file = tmp.path() + QStringLiteral("/notes.txt");
    writeFile(file, "important text");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree, file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 2);
    for (const RecoveryBin::Item &item : taken.stored)
        QVERIFY(item.storedByCopy);

    // Undo has to bring both entries back across the same filesystem boundary.
    const RecoveryBin::BatchResult restored
        = RecoveryBin::restoreEach(taken.stored, FileOps::Progress());
    QVERIFY2(restored.failed.isEmpty(), qPrintable(restored.error));
    QCOMPARE(restored.done, 2);
    QCOMPARE(readFile(file), QByteArray("important text"));
    QCOMPARE(readFile(tree + QStringLiteral("/inner.txt")), QByteArray("inner"));
    QVERIFY(QFileInfo(tree + QStringLiteral("/empty")).isDir());
    QVERIFY(QFileInfo(tree + QStringLiteral("/link")).isSymLink());
    QCOMPARE(TreeSnapshot::readLinkTarget(tree + QStringLiteral("/link")),
             QStringLiteral("inner.txt"));
    // The stored copies and their records are gone, so nothing is offered twice.
    for (const RecoveryBin::Item &item : taken.stored) {
        QVERIFY(!QFileInfo::exists(item.storedPath));
        QVERIFY(!QFile::exists(item.storedPath + QStringLiteral(".entry")));
    }
    QVERIFY(RecoveryBin::list(bin).isEmpty());
}

void TestRecoveryBin::purgeAcrossFilesystemsRemovesTheStoredCopy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString other = crossDeviceRoot(tmp.path());
    if (other.isEmpty())
        QSKIP("no second writable filesystem is available, so the copy path cannot run");
    ScopedFolder binFolder(other);
    const QString bin = binFolder.path() + QStringLiteral("/bin");

    const QString tree = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(tree));
    writeFile(tree + QStringLiteral("/inner.txt"), "inner");
    const QString file = tmp.path() + QStringLiteral("/notes.txt");
    writeFile(file, "important text");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({tree, file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 2);

    const RecoveryBin::BatchResult purged
        = RecoveryBin::purgeEach(taken.stored, FileOps::Progress());
    QVERIFY2(purged.failed.isEmpty(), qPrintable(purged.error));
    QCOMPARE(purged.done, 2);
    for (const RecoveryBin::Item &item : taken.stored) {
        QVERIFY(!QFileInfo::exists(item.storedPath));
        QVERIFY(!QFile::exists(item.storedPath + QStringLiteral(".entry")));
    }
    QVERIFY(RecoveryBin::list(bin).isEmpty());
    // Emptying the bin never touches the original locations; they were deleted
    // when the entries were taken.
    QVERIFY(!QFileInfo::exists(tree));
    QVERIFY(!QFile::exists(file));
}

// A name that is not valid UTF-8 goes into the bin and comes back from the
// record, not from a decoded QString.
void TestRecoveryBin::takeRawKeepsTheNameAndRestorePutsItBack()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path();
    const QByteArray name = QByteArrayLiteral("raw-bin-\xff.txt");
    const QByteArray file = QFile::encodeName(folder) + '/' + name;
    if (!createRawFile(file, QByteArrayLiteral("bin bytes")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::takeRaw({{folder, name}}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 1);
    const RecoveryBin::Item item = taken.stored.first();
    QCOMPARE(item.rawName, name);
    QCOMPARE(item.originalPath, QDir::cleanPath(folder));
    QVERIFY(!RawName::exists(file));
    QVERIFY(RawName::exists(QFile::encodeName(item.storedPath)));

    // Reading the bin back from disk is what a restart does: the name survives
    // in the record and is shown the way the listing shows it.
    const QVector<RecoveryBin::StoredEntry> listed = RecoveryBin::list(bin);
    QCOMPARE(listed.size(), 1);
    QVERIFY(listed.first().restorable);
    QVERIFY2(listed.first().problem.isEmpty(), qPrintable(listed.first().problem));
    QCOMPARE(listed.first().name, RawName::display(name));

    QString error;
    QVERIFY2(RecoveryBin::restore(listed.first().item, &error), qPrintable(error));
    QVERIFY(RawName::exists(file));
    QCOMPARE(readRawFile(file), QByteArrayLiteral("bin bytes"));
    QVERIFY(!QFile::exists(item.storedPath));
    QVERIFY(!QFile::exists(item.storedPath + QStringLiteral(".entry")));
    QVERIFY(RecoveryBin::list(bin).isEmpty());

    ::unlink(file.constData());
#endif
}

// The bin's size walk uses the shared raw walker, so a stored folder holding a
// name that is not valid UTF-8 reports its real size instead of dropping it.
void TestRecoveryBin::storedBytesCountsNamesThatAreNotUtf8()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QString session = RecoveryBin::baseRoot() + QStringLiteral("/session-raw-size");
    QVERIFY(QDir().mkpath(session));
    writeFile(session + QStringLiteral("/plain.txt"), QByteArray("abc"));
    const QByteArray raw = QFile::encodeName(session) + QByteArrayLiteral("/raw-\xff.txt");
    const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(fd, "12345", 5), 5);
    ::close(fd);

    QCOMPARE(RecoveryBin::storedBytes(), qint64(8));

    ::unlink(raw.constData());
    QDir(session).removeRecursively();
#endif
}

void TestRecoveryBin::takeRawRefusesANameThatIsNotOneLeaf()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString bin = tmp.path() + QStringLiteral("/bin");

    // A name with a separator would escape the folder, so it never reaches the
    // filesystem and the bin folder is not even made.
    const RecoveryBin::TakeResult separator
        = RecoveryBin::takeRaw({{tmp.path(), QByteArrayLiteral("a/b")}}, bin, FileOps::Progress());
    QVERIFY(!separator.error.isEmpty());
    QVERIFY(separator.stored.isEmpty());
    QVERIFY(!QFile::exists(bin));

    const RecoveryBin::TakeResult missing = RecoveryBin::takeRaw(
        {{tmp.path(), QByteArrayLiteral("gone-\xff")}}, bin, FileOps::Progress());
    QVERIFY(!missing.error.isEmpty());
    QVERIFY(missing.stored.isEmpty());
    QVERIFY(!QFile::exists(bin));
#endif
}

// A stored copy that changed is not put back, and the record keeps working for
// the purge that follows.
void TestRecoveryBin::purgeAndChangeChecksCoverARawItem()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path();
    const QByteArray name = QByteArrayLiteral("raw-purge-\xff.txt");
    const QByteArray file = QFile::encodeName(folder) + '/' + name;
    if (!createRawFile(file, QByteArrayLiteral("original")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::takeRaw({{folder, name}}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));
    QCOMPARE(taken.stored.size(), 1);
    const RecoveryBin::Item item = taken.stored.first();

    // Something edited the stored copy, so it must not go back as if untouched.
    QVERIFY(createRawFile(QFile::encodeName(item.storedPath), QByteArrayLiteral("edited")));
    QString error;
    QVERIFY(!RecoveryBin::restore(item, &error));
    QVERIFY2(error.contains(QStringLiteral("changed inside the recovery bin")),
             qPrintable(error));
    QVERIFY(!RawName::exists(file));
    QVERIFY(RawName::exists(QFile::encodeName(item.storedPath)));

    QVERIFY2(RecoveryBin::purgeEntry(item, &error), qPrintable(error));
    QVERIFY(!QFile::exists(item.storedPath));
    QVERIFY(!QFile::exists(item.storedPath + QStringLiteral(".entry")));
    QVERIFY(RecoveryBin::list(bin).isEmpty());
#endif
}

QTEST_MAIN(TestRecoveryBin)
#include "test_recoverybin.moc"
