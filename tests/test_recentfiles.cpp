#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QTemporaryDir>

#include "rawname.h"
#include "recentfiles.h"
#include "testplatform.h"

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

bool writeFile(const QString &path, const QByteArray &data, const QDateTime &modified)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    // A writable handle: Windows refuses setFileTime on a read-only one.
    if (!file.open(QIODevice::ReadWrite | QIODevice::Truncate))
        return false;
    if (file.write(data) != data.size())
        return false;
    file.flush();
    if (modified.isValid() && !file.setFileTime(modified, QFileDevice::FileModificationTime))
        return false;
    file.close();
    return true;
}

QStringList names(const RecentFiles::Result &result)
{
    QStringList list;
    for (const RecentFiles::Entry &entry : result.entries)
        list.append(entry.name);
    return list;
}

bool runningAsRoot()
{
#ifdef Q_OS_UNIX
    return ::geteuid() == 0;
#else
    return true;
#endif
}

} // namespace

class TestRecentFiles : public QObject
{
    Q_OBJECT
private slots:
    void newestFirstAndCutoff();
    void readingAnOldFileDoesNotMakeItRecent();
    void hiddenEntriesAndLinks();
    void excludedPathsAreNotEntered();
    void maximumKeepsTheNewestRows();
    void unreadableFolderIsReported();
    void cancellationStopsTheScan();
    void timeBudgetStopsTheScan();
    void equalTimesOrderByPath();
    void cutoffAndAge();
    void summaryNamesEveryShortfall();
    void resolvesNamesThatAreNotUtf8();
};

void TestRecentFiles::newestFirstAndCutoff()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();

    QVERIFY(writeFile(dir.filePath(QStringLiteral("old.txt")), "old",
                      now.addDays(-10)));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a/recent.txt")), "recent",
                      now.addSecs(-120)));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("b/middle.txt")), "middle",
                      now.addDays(-2)));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);

    const RecentFiles::Result result = RecentFiles::scan(query);
    QCOMPARE(names(result), QStringList({QStringLiteral("recent.txt"),
                                         QStringLiteral("middle.txt")}));
    QCOMPARE(result.entries.at(0).bytes, qint64(6));
    QCOMPARE(QFileInfo(result.entries.at(0).path).absolutePath(),
             QFileInfo(dir.filePath(QStringLiteral("a/recent.txt"))).absolutePath());
    QCOMPARE(result.entries.at(0).folder,
             QFileInfo(dir.filePath(QStringLiteral("a/recent.txt"))).absolutePath());
    QVERIFY(!result.cancelled);
    QVERIFY(!result.truncated);
    QVERIFY(!result.budgetExhausted);
}

void TestRecentFiles::readingAnOldFileDoesNotMakeItRecent()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();
    const QString path = dir.filePath(QStringLiteral("notes.txt"));
    QVERIFY(writeFile(path, "a copy nobody opened for a week", now.addDays(-8)));

    // Reading the file is what a "recently used" list would notice, and this
    // list deliberately does not: it reports modification times.
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("a copy nobody opened for a week"));
    file.close();

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);
    QVERIFY(RecentFiles::scan(query).entries.isEmpty());
}

void TestRecentFiles::hiddenEntriesAndLinks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();

    QVERIFY(writeFile(dir.filePath(QStringLiteral("visible.txt")), "v", now.addSecs(-60)));
    const QString hiddenDir = dir.filePath(QStringLiteral(".hidden"));
    QVERIFY(writeFile(hiddenDir + QStringLiteral("/inside.txt"), "h", now.addSecs(-60)));
    const QString hiddenFile = dir.filePath(QStringLiteral(".hiddenfile"));
    QVERIFY(writeFile(hiddenFile, "hf", now.addSecs(-60)));
    QVERIFY(TestPlatform::markHidden(hiddenDir));
    QVERIFY(TestPlatform::markHidden(hiddenFile));

    // A link to a folder is never followed: the linked files were not
    // modified, and following a link is how a scan ends up somewhere it was
    // never asked to read. The target lives outside the scanned folder so its
    // files can only appear through the link.
    QTemporaryDir target;
    QVERIFY(target.isValid());
    const QString linkedFolder = target.filePath(QStringLiteral("linked"));
    QVERIFY(writeFile(linkedFolder + QStringLiteral("/linkedfile.txt"), "l",
                      now.addSecs(-60)));
    if (TestPlatform::canCreateSymlinks(dir.path())) {
        QVERIFY(QFile::link(linkedFolder, dir.filePath(QStringLiteral("link-to-folder"))));

        // The target really does hold a recent file, so the only reason it is
        // absent below is that the link was not followed.
        RecentFiles::Query inner;
        inner.root = linkedFolder;
        QVERIFY(!RecentFiles::scan(inner).entries.isEmpty());
    }

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);

    QCOMPARE(names(RecentFiles::scan(query)),
             QStringList({QStringLiteral("visible.txt")}));

    query.includeHidden = true;
    const QStringList all = names(RecentFiles::scan(query));
    QVERIFY(all.contains(QStringLiteral("visible.txt")));
    QVERIFY(all.contains(QStringLiteral(".hiddenfile")));
    QVERIFY(all.contains(QStringLiteral("inside.txt")));
    QVERIFY(!all.contains(QStringLiteral("linkedfile.txt")));
}

void TestRecentFiles::excludedPathsAreNotEntered()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();

    QVERIFY(writeFile(dir.filePath(QStringLiteral("work/app.conf")), "c", now.addSecs(-60)));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("work/nested/deep.txt")), "d", now.addSecs(-60)));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("work2/keep.txt")), "k", now.addSecs(-60)));
    // Excluding a folder by path must not hide a same-named folder deeper in
    // the tree: only that exact tree is skipped.
    QVERIFY(writeFile(dir.filePath(QStringLiteral("other/work/inside.txt")), "i", now.addSecs(-60)));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);
    query.excludedPaths = QStringList({dir.filePath(QStringLiteral("work"))});

    const QStringList found = names(RecentFiles::scan(query));
    QVERIFY(found.contains(QStringLiteral("keep.txt")));
    QVERIFY(found.contains(QStringLiteral("inside.txt")));
    QVERIFY(!found.contains(QStringLiteral("app.conf")));
    QVERIFY(!found.contains(QStringLiteral("deep.txt")));
}

void TestRecentFiles::maximumKeepsTheNewestRows()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();
    for (int minutes = 1; minutes <= 5; ++minutes)
        QVERIFY(writeFile(dir.filePath(QStringLiteral("f%1.txt").arg(minutes)), "x",
                          now.addSecs(-60 * minutes)));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);
    query.maximumEntries = 2;

    const RecentFiles::Result result = RecentFiles::scan(query);
    QCOMPARE(names(result), QStringList({QStringLiteral("f1.txt"), QStringLiteral("f2.txt")}));
    QVERIFY(result.truncated);
}

void TestRecentFiles::unreadableFolderIsReported()
{
    if (!TestPlatform::hasPosixPermissions() || runningAsRoot())
        QSKIP("Needs POSIX permission bits and a user that is not root.");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(writeFile(dir.filePath(QStringLiteral("seen.txt")), "s", now.addSecs(-60)));
    const QString locked = dir.filePath(QStringLiteral("locked"));
    QVERIFY(writeFile(locked + QStringLiteral("/inner.txt"), "i", now.addSecs(-60)));
    QVERIFY(QFile::setPermissions(locked, QFileDevice::Permissions()));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(7, now);
    const RecentFiles::Result result = RecentFiles::scan(query);

    // Give the temporary folder its permissions back so cleanup can remove it.
    QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                      | QFileDevice::ExeOwner);

    QCOMPARE(names(result), QStringList({QStringLiteral("seen.txt")}));
    QVERIFY2(result.unreadableFolders.contains(locked),
             "a folder that refuses to be listed is reported, not skipped silently");
}

void TestRecentFiles::cancellationStopsTheScan()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a.txt")), "a", QDateTime::currentDateTime()));

    RecentFiles::Query query;
    query.root = dir.path();
    RecentFiles::Callbacks callbacks;
    callbacks.cancelled = []() { return true; };

    const RecentFiles::Result result = RecentFiles::scan(query, callbacks);
    QVERIFY(result.cancelled);
    QVERIFY(result.entries.isEmpty());
}

void TestRecentFiles::timeBudgetStopsTheScan()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime now = QDateTime::currentDateTime();
    QVERIFY(writeFile(dir.filePath(QStringLiteral("one/a.txt")), "a", now.addSecs(-60)));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("two/b.txt")), "b", now.addSecs(-60)));

    RecentFiles::Query query;
    query.root = dir.path();
    query.timeBudgetMs = 5;

    RecentFiles::Callbacks callbacks;
    callbacks.current = [](const QString &) { QThread::msleep(30); };

    const RecentFiles::Result result = RecentFiles::scan(query, callbacks);
    QVERIFY2(result.budgetExhausted, "a scan past its budget says it stopped early");
    QVERIFY(!result.cancelled);
}

void TestRecentFiles::equalTimesOrderByPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QDateTime same = QDateTime::currentDateTime().addSecs(-300);
    QVERIFY(writeFile(dir.filePath(QStringLiteral("b.txt")), "b", same));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a.txt")), "a", same));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(1, QDateTime::currentDateTime());

    QCOMPARE(names(RecentFiles::scan(query)),
             QStringList({QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
}

void TestRecentFiles::cutoffAndAge()
{
    const QDateTime now = QDateTime::currentDateTime();
    QCOMPARE(RecentFiles::cutoff(7, now), now.addDays(-7));
    QVERIFY(!RecentFiles::cutoff(0, now).isValid());

    QCOMPARE(RecentFiles::ageSeconds(now.addSecs(-90), now), qint64(90));
    // A clock that ran backwards is never reported as a negative age.
    QCOMPARE(RecentFiles::ageSeconds(now.addSecs(120), now), qint64(0));
}

void TestRecentFiles::summaryNamesEveryShortfall()
{
    RecentFiles::Result result;
    result.entries.append({QStringLiteral("/a"), QStringLiteral("a"), QStringLiteral("/"), 1,
                           QDateTime::currentDateTime()});
    QCOMPARE(RecentFiles::summary(result), QStringLiteral("1 file, newest first."));

    result.entries.append({QStringLiteral("/b"), QStringLiteral("b"), QStringLiteral("/"), 1,
                           QDateTime::currentDateTime()});
    QCOMPARE(RecentFiles::summary(result), QStringLiteral("2 files, newest first."));

    result.truncated = true;
    QVERIFY(RecentFiles::summary(result).contains(QStringLiteral("Only the newest 2")));

    result.budgetExhausted = true;
    QVERIFY(RecentFiles::summary(result).contains(QStringLiteral("time limit")));

    result.unreadableFolders.append(QStringLiteral("/locked"));
    QVERIFY(RecentFiles::summary(result).contains(QStringLiteral("1 folder could not be read")));

    result.cancelled = true;
    QCOMPARE(RecentFiles::summary(result), QStringLiteral("Stopped. The list is incomplete."));
}

// A recent file whose name is not valid UTF-8 must be in the list, with the
// exact bytes that reach it. The same holds for an ordinary file inside a
// raw-named folder. Before, Qt's reader skipped both with no error.
void TestRecentFiles::resolvesNamesThatAreNotUtf8()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray root = QFile::encodeName(dir.path());
    const QByteArray rawLeaf = QByteArrayLiteral("raw-\xff.txt");
    const QByteArray rawFile = root + '/' + rawLeaf;
    const int descriptor = ::open(rawFile.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (descriptor < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(descriptor, "raw-bytes", 9), ssize_t(9));
    ::close(descriptor);

    const QByteArray rawFolder = root + QByteArrayLiteral("/folder-\xfe");
    QCOMPARE(::mkdir(rawFolder.constData(), 0755), 0);
    const QByteArray nestedFile = rawFolder + QByteArrayLiteral("/inside.txt");
    const int nestedDescriptor = ::open(nestedFile.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    QVERIFY(nestedDescriptor >= 0);
    QCOMPARE(::write(nestedDescriptor, "nested", 6), ssize_t(6));
    ::close(nestedDescriptor);
    QVERIFY(writeFile(dir.filePath(QStringLiteral("plain.txt")), "plain",
                      QDateTime::currentDateTime()));

    RecentFiles::Query query;
    query.root = dir.path();
    query.modifiedAfter = RecentFiles::cutoff(1, QDateTime::currentDateTime());
    const RecentFiles::Result result = RecentFiles::scan(query);

    bool sawRaw = false;
    bool sawNested = false;
    bool sawPlain = false;
    for (const RecentFiles::Entry &entry : result.entries) {
        if (entry.rawPath == rawFile) {
            sawRaw = true;
            QCOMPARE(entry.name, RawName::display(rawLeaf));
            QVERIFY(entry.path.contains(QStringLiteral("raw-\\xFF.txt")));
            QCOMPARE(entry.folder, QFileInfo(dir.path()).absoluteFilePath());
            QCOMPARE(entry.bytes, qint64(9));
            QVERIFY(entry.modified.isValid());
        } else if (entry.rawPath == nestedFile) {
            sawNested = true;
            QCOMPARE(entry.name, QStringLiteral("inside.txt"));
            QVERIFY(entry.path.contains(QStringLiteral("folder-\\xFE")));
            QVERIFY(entry.folder.contains(QStringLiteral("folder-\\xFE")));
            QCOMPARE(entry.bytes, qint64(6));
            // The bytes really reach the file on disk.
            QVERIFY(::access(entry.rawPath.constData(), F_OK) == 0);
        } else if (entry.name == QStringLiteral("plain.txt")) {
            sawPlain = true;
            QVERIFY(entry.rawPath.isEmpty());
        }
    }
    QVERIFY2(sawRaw, "RecentFiles dropped a file whose name is not valid UTF-8");
    QVERIFY2(sawNested, "RecentFiles dropped a file inside a folder with byte-only name");
    QVERIFY(sawPlain);

    QVERIFY(RawName::removeTree(root, nullptr));
#endif
}

QTEST_GUILESS_MAIN(TestRecentFiles)
#include "test_recentfiles.moc"
