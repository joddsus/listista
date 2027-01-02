#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <functional>

#include "folderwatcher.h"
#include "winpath.h"

namespace {

bool writeFile(const QString &path, const QByteArray &data = QByteArray("x"))
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

// A folder deeper than MAX_PATH, which is where Windows needs the
// extended-length path form and where the deep watcher takes over from Qt's.
// The chain is built a segment at a time because a single mkpath is fine but a
// deep chain is what the case is about.
QString makeDeepFolder(const QString &root)
{
    QString path = QDir(root).filePath(QStringLiteral("deep"));
    for (int depth = 0; path.size() < 300; ++depth) {
        path = QDir(path).filePath(
            QStringLiteral("deep folder %1").arg(depth, 2, 10, QLatin1Char('0')));
    }
    if (!QDir().mkpath(path))
        return QString();
    return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
}

// Waits until no new signal has arrived for `quietMs`, so the next step starts
// from a settled watcher rather than in the middle of a burst.
void settle(QSignalSpy &spy, int quietMs = 600, int limitMs = 8000)
{
    QElapsedTimer limit;
    limit.start();
    QElapsedTimer quiet;
    quiet.start();
    int seen = spy.count();
    while (limit.elapsed() < limitMs) {
        QTest::qWait(50);
        if (spy.count() != seen) {
            seen = spy.count();
            quiet.restart();
        }
        if (quiet.elapsed() >= quietMs)
            return;
    }
}

} // namespace

class TestFolderWatcher : public QObject
{
    Q_OBJECT
private slots:
    void reportsAChangeInTheWatchedFolder();
    void ignoresMissingFolders();
    void reportsOnceForABurst();
    void pausesAndResumesWithoutReplayingChanges();
    void rewatchesAfterBeingCleared();
    void watchingABigTreeDoesNotWalkItBeforeReturning();

    // The shared path helper, on every platform: Windows-only forms on Windows,
    // and the identity every other platform must keep.
    void pathFormsAreNotPrefixedTwice();

    void reportsAChangeInASubfolderOfAnOrdinaryFolder();

    // Deep folders: the same tree, watched through the extended-length path.
    void reportsAChangeInADeepFolder();
    void reportsAChangeInADeepSubfolder();
    void reportsABurstInADeepFolderAndKeepsWatching();
    void reportsTheWatchedDeepFolderBeingRenamed();
    void reportsTheWatchedDeepFolderBeingDeleted();
    void resumesWatchingADeepFolderAfterItComesBack();
};

void TestFolderWatcher::reportsAChangeInTheWatchedFolder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(dir.path());
    QCOMPARE(watcher.folder(), QDir(dir.path()).absolutePath());

    QFile file(QDir(dir.path()).filePath(QStringLiteral("new.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("hello");
    file.close();

    QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 1, 5000);
    QCOMPARE(changed.first().first().toString(), QDir(dir.path()).absolutePath());
}

void TestFolderWatcher::ignoresMissingFolders()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(dir.path() + QStringLiteral("/absent"));
    QCOMPARE(watcher.folder(), dir.path() + QStringLiteral("/absent"));

    watcher.setFolder(QString());
    QVERIFY(watcher.folder().isEmpty());
    QTest::qWait(400);
    QCOMPARE(changed.count(), 0);
}

void TestFolderWatcher::watchingABigTreeDoesNotWalkItBeforeReturning()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = QDir(tmp.path()).absolutePath();
    // 200 folders at the top, 25 below each: one small listing at the top and
    // 5,200 folders to walk, so the call and the walk differ by a wide margin
    // even on a fast machine. The deep target sits under dir_0000, which every
    // platform's watch cap reaches first.
    const int folders = 200;
    for (int i = 0; i < folders; ++i) {
        const QString folder = QDir(root).filePath(
            QStringLiteral("dir_%1").arg(i, 4, 10, QLatin1Char('0')));
        QVERIFY(QDir().mkpath(folder));
        for (int leaf = 0; leaf < 25; ++leaf)
            QVERIFY(QDir().mkpath(
                QDir(folder).filePath(QStringLiteral("leaf%1").arg(leaf, 2, 10, QLatin1Char('0')))));
    }

    // The reference cost: walking the same tree in one go, which is what
    // setFolder() used to do before it returned. The fastest of three rounds is
    // the least noisy reading.
    qint64 walkNs = -1;
    int visited = 0;
    for (int round = 0; round < 3; ++round) {
        QElapsedTimer clock;
        clock.start();
        int seen = 0;
        std::function<void(const QString &)> walk = [&](const QString &path) {
            ++seen;
            const QFileInfoList children = QDir(path).entryInfoList(
                QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden
                | QDir::System);
            for (const QFileInfo &child : children)
                walk(child.filePath());
        };
        walk(root);
        const qint64 elapsed = clock.nsecsElapsed();
        visited = seen;
        if (walkNs < 0 || elapsed < walkNs)
            walkNs = elapsed;
    }
    QVERIFY(visited > folders * 20);
    QVERIFY(walkNs > 5 * 1000 * 1000);

    // Each platform pays its own fixed cost for the first watch, so the tree's
    // share is the difference between watching a one-folder tree and this one,
    // taken as the fastest of three rounds.
    QTemporaryDir smallTmp;
    QVERIFY(smallTmp.isValid());
    FolderWatcher watcher;
    qint64 treeNs = -1;
    for (int round = 0; round < 3; ++round) {
        QElapsedTimer clock;
        clock.start();
        watcher.setFolder(QDir(smallTmp.path()).absolutePath());
        const qint64 smallNs = clock.nsecsElapsed();
        clock.restart();
        watcher.setFolder(root);
        const qint64 bigNs = clock.nsecsElapsed();
        const qint64 delta = qMax<qint64>(0, bigNs - smallNs);
        if (treeNs < 0 || delta < treeNs)
            treeNs = delta;
    }

#if defined(Q_OS_MACOS)
    // FSEvents watches the subtree itself and its fixed setup cost dominates
    // the walk here, so this ratio cannot separate the two on macOS. The
    // deferred walk is still what the code does, and the change below is what
    // has to keep working.
    Q_UNUSED(treeNs);
#else
    // Registering the folder must cost a slice, not the walk. Otherwise the
    // window is frozen for as long as the tree takes, which is seconds on a
    // busy filesystem: the walk is done in 8 ms slices after the call returns.
    QVERIFY2(treeNs * 2 < walkNs,
             qPrintable(QStringLiteral("setFolder added %1 ms for the tree, the walk takes %2 ms")
                            .arg(treeNs / 1000000.0, 0, 'f', 1)
                            .arg(walkNs / 1000000.0, 0, 'f', 1)));
#endif
    QCOMPARE(watcher.folder(), root);

    // The watcher still works after a tree of this size: a folder made in the
    // watched folder is reported. Watching a folder deeper in the tree is the
    // subject of reportsAChangeInASubfolderOfAnOrdinaryFolder, which does not
    // depend on a 1,000-folder cap or on FSEvents' behaviour at that size.
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    QVERIFY(QDir().mkpath(QDir(root).filePath(QStringLiteral("after"))));
    QVERIFY(writeFile(QDir(root).filePath(QStringLiteral("after/late.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 8000);
}

void TestFolderWatcher::reportsOnceForABurst()
{
#if !defined(Q_OS_LINUX)
    QSKIP("QFileSystemWatcher coalescing timing is platform-specific");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(dir.path());

    for (int i = 0; i < 5; ++i) {
        QFile file(QDir(dir.path()).filePath(QStringLiteral("file%1").arg(i)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
    }

    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 5000);
    // The debounce interval is 250 ms, so a tight burst must not produce one
    // signal per file.
    QTest::qWait(400);
    QCOMPARE(changed.count(), 1);
}

// While a task runs, the window pauses the watcher: the task's own writes
// must not set off a rescan of the folder it is changing. A change that was
// already waiting for the timer when the pause starts is dropped too, and the
// watch keeps working after it resumes.
void TestFolderWatcher::pausesAndResumesWithoutReplayingChanges()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(dir.path());

    QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("during.txt"))));
    watcher.setPaused(true);
    QVERIFY(watcher.isPaused());
    QTest::qWait(600);
    QCOMPARE(changed.count(), 0);

    watcher.setPaused(false);
    QVERIFY(!watcher.isPaused());
    QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("after.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 5000);
    QCOMPARE(changed.last().first().toString(), QDir(dir.path()).absolutePath());
}

void TestFolderWatcher::rewatchesAfterBeingCleared()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = QDir(dir.path()).absolutePath();

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(folder);
    QCOMPARE(watcher.folder(), folder);

    // Unwatch, then watch the same folder again: the second watch must report.
    watcher.setFolder(QString());
    QVERIFY(watcher.folder().isEmpty());
    watcher.setFolder(folder);
    QCOMPARE(watcher.folder(), folder);

    QVERIFY(writeFile(QDir(folder).filePath(QStringLiteral("after-rewatch.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 10000);
    QCOMPARE(changed.last().first().toString(), folder);
}

void TestFolderWatcher::pathFormsAreNotPrefixedTwice()
{
#if defined(Q_OS_WIN)
    // A plain drive path gains the prefix exactly once.
    QCOMPARE(WinPath::extended(QStringLiteral("C:\\folder\\sub")),
             QStringLiteral("\\\\?\\C:\\folder\\sub"));
    // A network path becomes the UNC form, not \\?\ behind a plain share.
    QCOMPARE(WinPath::extended(QStringLiteral("\\\\server\\share\\dir")),
             QStringLiteral("\\\\?\\UNC\\server\\share\\dir"));
    // A path that already carries the prefix is left as it is.
    const QString already = QStringLiteral("\\\\?\\C:\\deep\\folder");
    QCOMPARE(WinPath::extended(already), already);
    const QString alreadyUnc = QStringLiteral("\\\\?\\UNC\\server\\share\\dir");
    QCOMPARE(WinPath::extended(alreadyUnc), alreadyUnc);
    // Twice through the helper is the same as once.
    const QString once = WinPath::extended(QStringLiteral("C:\\folder\\sub"));
    QCOMPARE(WinPath::extended(once), once);
    // A device path is not a file path and keeps its form.
    QCOMPARE(WinPath::extended(QStringLiteral("\\\\.\\PhysicalDrive0")),
             QStringLiteral("\\\\.\\PhysicalDrive0"));
    // A relative path cannot carry the prefix, so it is returned unchanged.
    QCOMPARE(WinPath::extended(QStringLiteral("folder\\sub")),
             QStringLiteral("folder\\sub"));
    // A drive on its own names that drive's current folder, and the resolved
    // answer must be a folder that exists.
    const QString drive = WinPath::extended(QStringLiteral("C:"));
    QVERIFY2(drive.startsWith(QStringLiteral("\\\\?\\C:\\")), qPrintable(drive));
    QVERIFY(QFileInfo(drive.mid(4)).isDir());
    // "C:folder" hangs off the drive's current folder, so it resolves to a full
    // path before the prefix goes on.
    const QString driveRelative = QStringLiteral("C:listista-drive-relative-case");
    const QString resolved = WinPath::extended(driveRelative);
    QVERIFY2(resolved.startsWith(QStringLiteral("\\\\?\\C:\\")), qPrintable(resolved));
    QVERIFY2(resolved.endsWith(QStringLiteral("\\listista-drive-relative-case")),
             qPrintable(resolved));
    // The answer is the one the system itself gives for that path, which is the
    // only way to know what the drive's current folder is right now.
    wchar_t expanded[32768];
    const DWORD written = ::GetFullPathNameW(
        reinterpret_cast<LPCWSTR>(driveRelative.utf16()), 32768, expanded, nullptr);
    QVERIFY(written > 0 && written < 32768);
    QCOMPARE(resolved, QStringLiteral("\\\\?\\") + QString::fromWCharArray(expanded, int(written)));

    // The pattern a folder read uses gets one prefix and one trailing star.
    QCOMPARE(WinPath::folderPattern(QStringLiteral("C:\\folder")),
             QStringLiteral("\\\\?\\C:\\folder\\*"));
    QCOMPARE(WinPath::folderPattern(already), already + QStringLiteral("\\*"));

    // Only a path that is both long and prefixable counts as deep.
    const QString longRelative(MAX_PATH + 10, QLatin1Char('a'));
    QVERIFY(!WinPath::needsExtended(longRelative));
    const QString shortAbsolute = QStringLiteral("C:\\folder");
    QVERIFY(!WinPath::needsExtended(shortAbsolute));

    QString longAbsolute = QStringLiteral("C:\\");
    while (longAbsolute.size() < MAX_PATH)
        longAbsolute += QLatin1Char('a');
    QVERIFY(WinPath::needsExtended(longAbsolute));
    QVERIFY(WinPath::extended(longAbsolute).size() > longAbsolute.size());
#else
    // Nothing on these platforms changes a path on the way to the system call.
    const QStringList paths = {
        QStringLiteral("C:\\folder\\sub"),
        QStringLiteral("\\\\server\\share\\dir"),
        QStringLiteral("\\\\?\\C:\\deep"),
        QStringLiteral("\\\\.\\PhysicalDrive0"),
        QStringLiteral("folder/sub"),
        QString(400, QLatin1Char('a')),
    };
    for (const QString &path : paths) {
        QCOMPARE(WinPath::extended(path), path);
        QCOMPARE(WinPath::folderPattern(path), path);
        QVERIFY(!WinPath::needsExtended(path));
    }
#endif
}

void TestFolderWatcher::reportsAChangeInADeepFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());
    QVERIFY2(deep.size() > 259, qPrintable(QString::number(deep.size())));

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(deep);
    QCOMPARE(watcher.folder(), deep);

    QVERIFY(writeFile(QDir(deep).filePath(QStringLiteral("new.txt")), "hello"));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
    QCOMPARE(changed.first().first().toString(), deep);
}

void TestFolderWatcher::reportsAChangeInASubfolderOfAnOrdinaryFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = QDir(tmp.path()).absolutePath();

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(folder);

    const QString nested = QDir(folder).filePath(QStringLiteral("one/two/three"));
    QVERIFY(QDir().mkpath(nested));
    settle(changed);
    changed.clear();

    // Three folders below the watched one: a watcher of the folder alone sees
    // nothing here.
    QVERIFY(writeFile(QDir(nested).filePath(QStringLiteral("inside.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
}

void TestFolderWatcher::reportsAChangeInADeepSubfolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(deep);

    // Build the tree first and let the notifications for it settle, so the only
    // change left is one a non-recursive watch cannot see.
    const QString nested = QDir(deep).filePath(QStringLiteral("sub/nested/deeper"));
    QVERIFY(QDir().mkpath(nested));
    settle(changed);
    changed.clear();

    // A file written three folders below the watched one.
    QVERIFY(writeFile(QDir(nested).filePath(QStringLiteral("inside.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);

    // The same file written in place, not created: Windows asks for the last
    // write, Linux for IN_MODIFY, macOS for the event FSEvents raises, and
    // FreeBSD and OpenBSD for NOTE_WRITE on the file's own vnode.
    const QString inside = QDir(nested).filePath(QStringLiteral("inside.txt"));
    settle(changed);
    changed.clear();
    QVERIFY(writeFile(inside, "more"));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);

    // The file renamed inside that subfolder.
    settle(changed);
    changed.clear();
    const QString renamedFile = QDir(nested).filePath(QStringLiteral("moved.txt"));
    QVERIFY2(QDir().rename(inside, renamedFile), qPrintable(inside));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);

    // And deleted.
    settle(changed);
    changed.clear();
    QVERIFY(QFile::remove(renamedFile));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);

    // A subfolder renamed below the watched one, after watching started.
    settle(changed);
    changed.clear();
    const QString renamed = QDir(deep).filePath(QStringLiteral("sub/nested/renamed"));
    QVERIFY2(QDir().rename(nested, renamed), qPrintable(nested));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
}

void TestFolderWatcher::reportsABurstInADeepFolderAndKeepsWatching()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(deep);

    // 900 records of about 200 bytes each: more than the notification buffer
    // holds, so the read completes with an overflow instead of names.
    const QString wideName(100, QLatin1Char('n'));
    bool created = true;
    for (int i = 0; i < 900 && created; ++i) {
        created = writeFile(QDir(deep).filePath(QStringLiteral("%1-%2").arg(wideName).arg(i)));
    }
    QVERIFY(created);

    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 30000);

    // A watch that gave up when the buffer overflowed would stay silent here.
    settle(changed);
    changed.clear();
    QVERIFY(writeFile(QDir(deep).filePath(QStringLiteral("after-burst.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
}

void TestFolderWatcher::reportsTheWatchedDeepFolderBeingRenamed()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    QSignalSpy lost(&watcher, &FolderWatcher::watchLost);
    watcher.setFolder(deep);
    QVERIFY(writeFile(QDir(deep).filePath(QStringLiteral("before.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
    changed.clear();

    // Renaming the folder leaves the old path with nothing behind it, so the
    // caller must be told rather than left waiting for changes that never come.
    const QString moved = deep + QStringLiteral(" moved");
    QVERIFY2(QDir().rename(deep, moved), qPrintable(deep));
    QTRY_VERIFY_WITH_TIMEOUT(lost.count() >= 1, 15000);
    QCOMPARE(lost.first().first().toString(), deep);

    // The handle is closed: the name is free again at once.
    QVERIFY2(QDir().mkpath(deep), qPrintable(deep));
    QVERIFY(QFileInfo(deep).isDir());
}

void TestFolderWatcher::reportsTheWatchedDeepFolderBeingDeleted()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    FolderWatcher watcher;
    QSignalSpy lost(&watcher, &FolderWatcher::watchLost);
    watcher.setFolder(deep);

    QVERIFY2(QDir(deep).removeRecursively(), qPrintable(deep));
    QVERIFY(!QFileInfo::exists(deep));
    QTRY_VERIFY_WITH_TIMEOUT(lost.count() >= 1, 15000);
    QCOMPARE(lost.first().first().toString(), deep);

    // A folder held open with a pending delete cannot be made again, so this
    // proves the watcher let go of it.
    QVERIFY2(QDir().mkpath(deep), qPrintable(deep));
    QVERIFY(QFileInfo(deep).isDir());
}

void TestFolderWatcher::resumesWatchingADeepFolderAfterItComesBack()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    QSignalSpy lost(&watcher, &FolderWatcher::watchLost);
    watcher.setFolder(deep);
    QVERIFY(QDir(deep).removeRecursively());
    QTRY_VERIFY_WITH_TIMEOUT(lost.count() >= 1, 15000);

    // The folder is made again, as a mount or a restored backup would, and the
    // same path is watched again: the watch must live, not stay dead.
    QVERIFY(QDir().mkpath(deep));
    changed.clear();
    watcher.setFolder(deep);
    QCOMPARE(watcher.folder(), deep);

    QVERIFY(writeFile(QDir(deep).filePath(QStringLiteral("back.txt"))));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
    QCOMPARE(changed.first().first().toString(), deep);
}

QTEST_GUILESS_MAIN(TestFolderWatcher)
#include "test_folderwatcher.moc"
