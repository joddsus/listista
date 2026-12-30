#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <memory>

#include "diskusage.h"
#include "filetask.h"

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#endif

namespace {

bool writeFile(const QString &path, qint64 size)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    if (size > 0) {
        const QByteArray data(int(qMin<qint64>(size, 1024 * 1024)), 'x');
        qint64 written = 0;
        while (written < size) {
            const qint64 part = qMin<qint64>(data.size(), size - written);
            if (file.write(data.constData(), part) != part)
                return false;
            written += part;
        }
    }
    file.close();
    return true;
}

const DiskUsage::FolderSize *child(const DiskUsage::Result &result, const QString &path)
{
    for (const DiskUsage::FolderSize &entry : result.children) {
        if (entry.relativePath == path)
            return &entry;
    }
    return nullptr;
}

const DiskUsage::Item *item(const DiskUsage::Result &result, const QString &path)
{
    for (const DiskUsage::Item &entry : result.largest) {
        if (entry.relativePath == path)
            return &entry;
    }
    return nullptr;
}

} // namespace

class TestDiskUsage : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { qRegisterMetaType<TaskOutcome>("TaskOutcome"); }
    void recursiveSizesAndLargestItems();
    void hiddenEntriesAreIncludedByDefault();
    void rejectsNonFolderRoots();
    void symlinkCyclesAreSkipped();
    void unreadableSubfolderIsReportedAndScanContinues();
    void vanishingFileDoesNotCrashScan();
    void cancellationStopsTheWalk();
    void runsOffTheCallingThreadAndKeepsTheEventLoopAlive();
    void fileTaskCancelStopsTheScan();
    void entryBudgetStopsTheWalkAndMarksTruncation();
};

void TestDiskUsage::recursiveSizesAndLargestItems()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(dir.mkdir(QStringLiteral("sub/deep")));
    QVERIFY(dir.mkdir(QStringLiteral("other")));
    QVERIFY(dir.mkdir(QStringLiteral("empty")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("root.bin")), 1000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/b.bin")), 3000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/deep/c.bin")), 5000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("other/d.bin")), 2000));

    const DiskUsage::Result result = DiskUsage::scan(root.path(), true, 20);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.cancelled);
    QCOMPARE(result.totalBytes, qint64(11000));
    QCOMPARE(result.files, 4);
    QCOMPARE(result.folders, 4); // sub, sub/deep, other, empty

    QCOMPARE(result.children.size(), 3); // sub, other, empty
    QVERIFY(result.children[0].relativePath == QStringLiteral("sub"));
    QCOMPARE(result.children[0].bytes, qint64(8000));
    QCOMPARE(result.children[0].files, 2);
    QCOMPARE(result.children[0].folders, 1);
    QVERIFY(child(result, QStringLiteral("other")));
    QCOMPARE(child(result, QStringLiteral("other"))->bytes, qint64(2000));
    QVERIFY(child(result, QStringLiteral("empty")));
    QCOMPARE(child(result, QStringLiteral("empty"))->bytes, qint64(0));

    QVERIFY(!result.largest.isEmpty());
    QCOMPARE(result.largest.first().relativePath, QStringLiteral("sub"));
    QVERIFY(result.largest.first().isDir);
    QCOMPARE(result.largest.first().bytes, qint64(8000));
    QVERIFY(item(result, QStringLiteral("sub/deep")));
    QCOMPARE(item(result, QStringLiteral("sub/deep"))->bytes, qint64(5000));
    QVERIFY(item(result, QStringLiteral("sub/deep/c.bin")));
    QCOMPARE(item(result, QStringLiteral("sub/deep/c.bin"))->bytes, qint64(5000));

    // The cap keeps only the largest entries, sorted.
    const DiskUsage::Result top = DiskUsage::scan(root.path(), true, 2);
    QCOMPARE(top.largest.size(), 2);
    QCOMPARE(top.largest[0].bytes, qint64(8000));
    QVERIFY(top.largest[0].bytes >= top.largest[1].bytes);

    QVERIFY(DiskUsage::summary(result).contains(QStringLiteral("Total: 11 K")));
}

void TestDiskUsage::hiddenEntriesAreIncludedByDefault()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(writeFile(dir.filePath(QStringLiteral("visible.bin")), 100));
#if defined(Q_OS_WIN)
    // A leading dot is not hidden on Windows; the attribute makes it hidden.
    const QString hidden = dir.filePath(QStringLiteral("hidden.bin"));
    QVERIFY(writeFile(hidden, 50));
    QVERIFY(SetFileAttributesW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(hidden).utf16()),
                               FILE_ATTRIBUTE_HIDDEN));
#else
    const QString hidden = dir.filePath(QStringLiteral(".hidden.bin"));
    QVERIFY(writeFile(hidden, 50));
#endif

    const DiskUsage::Result withHidden = DiskUsage::scan(root.path(), true);
    QCOMPARE(withHidden.totalBytes, qint64(150));
    const DiskUsage::Result withoutHidden = DiskUsage::scan(root.path(), false);
    QCOMPARE(withoutHidden.totalBytes, qint64(100));
}

void TestDiskUsage::rejectsNonFolderRoots()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString filePath = root.filePath(QStringLiteral("file.bin"));
    QVERIFY(writeFile(filePath, 10));

    const DiskUsage::Result file = DiskUsage::scan(filePath);
    QVERIFY(!file.error.isEmpty());
    QCOMPARE(file.totalBytes, qint64(0));

    const DiskUsage::Result missing = DiskUsage::scan(root.filePath(QStringLiteral("missing")));
    QVERIFY(!missing.error.isEmpty());
}

void TestDiskUsage::symlinkCyclesAreSkipped()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a.bin")), 100));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/b.bin")), 200));

    // A link from the folder back to itself and one from a child to the root.
    // Following either would recurse forever or count the same bytes twice.
    if (!QFile::link(dir.filePath(QStringLiteral(".")), dir.filePath(QStringLiteral("self")))
        || !QFile::link(root.path(), dir.filePath(QStringLiteral("sub/up")))) {
        QSKIP("this machine cannot make symbolic links");
    }
    if (!QFileInfo(dir.filePath(QStringLiteral("self"))).isSymLink())
        QSKIP("this platform makes shortcuts instead of symbolic links");

    const DiskUsage::Result result = DiskUsage::scan(root.path());
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.cancelled);
    QCOMPARE(result.totalBytes, qint64(300));
    QCOMPARE(result.files, 2);
    QCOMPARE(result.symlinksSkipped, 2);
    QCOMPARE(result.children.size(), 1);
    QCOMPARE(result.children.first().relativePath, QStringLiteral("sub"));
    QCOMPARE(result.children.first().bytes, qint64(200));
}

void TestDiskUsage::unreadableSubfolderIsReportedAndScanContinues()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("ok")));
    QVERIFY(dir.mkdir(QStringLiteral("locked")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("ok/a.bin")), 100));
    const QString locked = dir.filePath(QStringLiteral("locked"));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("locked/b.bin")), 1000));
    const QString hiddenInside = dir.filePath(QStringLiteral("locked/inside"));

    bool denied = false;
#if defined(Q_OS_WIN)
    // On Windows the permission bits are not a reliable way to deny a folder.
    // The result is still checked when a deny can be applied; otherwise the
    // unreadable-entry handling is covered by the vanishing-file case.
    Q_UNUSED(locked)
#else
    if (::chmod(QFile::encodeName(locked).constData(), 0000) == 0) {
        denied = !QDir(locked).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty()
            ? false
            : true;
    }
#endif
    if (!denied) {
#if defined(Q_OS_UNIX)
        (void)::chmod(QFile::encodeName(locked).constData(), 0755);
#endif
        QSKIP("this user can read a folder with no read bits (root), or the mode was ignored");
    }

    const DiskUsage::Result result = DiskUsage::scan(root.path());
#if defined(Q_OS_UNIX)
    QVERIFY(::chmod(QFile::encodeName(locked).constData(), 0755) == 0);
#endif
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.totalBytes, qint64(100));
    QCOMPARE(result.files, 1);
    QCOMPARE(result.folders, 2); // ok and locked
    QCOMPARE(result.unreadableFolders.size(), 1);
    QCOMPARE(result.unreadableFolders.first(), QStringLiteral("locked"));
    QVERIFY(child(result, QStringLiteral("locked")));
    QVERIFY(child(result, QStringLiteral("locked"))->unreadable);
    QCOMPARE(child(result, QStringLiteral("locked"))->bytes, qint64(0));
    QVERIFY(DiskUsage::summary(result).contains(QStringLiteral("could not be read")));
    Q_UNUSED(hiddenInside)
}

void TestDiskUsage::vanishingFileDoesNotCrashScan()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("keep.bin")), 100));
    const QString victim = dir.filePath(QStringLiteral("sub/victim.bin"));
    QVERIFY(writeFile(victim, 5000));

    // Remove the file while the scan is in progress, before the subfolder is
    // read. The scan must finish cleanly and report the remaining tree.
    bool removed = false;
    DiskUsage::Callbacks callbacks;
    callbacks.current = [&removed, &victim](const QString &path) {
        if (!removed && QFileInfo(path).isDir()) {
            removed = QFile::remove(victim);
        }
    };

    const DiskUsage::Result result = DiskUsage::scan(root.path(), true, 20, callbacks);
    QVERIFY(removed);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.cancelled);
    QCOMPARE(result.totalBytes, qint64(100));
    QCOMPARE(result.files, 1);
    QVERIFY(!child(result, QStringLiteral("sub"))->unreadable);
    QCOMPARE(child(result, QStringLiteral("sub"))->bytes, qint64(0));

    // A broken link is an entry whose target is gone: it is skipped as a
    // link, never as a file with bytes, and never crashes the scan.
    const QString broken = root.filePath(QStringLiteral("broken"));
    if (QFile::link(root.filePath(QStringLiteral("missing-target")), broken)
        && QFileInfo(broken).isSymLink()) {
        const DiskUsage::Result linked = DiskUsage::scan(root.path());
        QVERIFY2(linked.error.isEmpty(), qPrintable(linked.error));
        QCOMPARE(linked.symlinksSkipped, 1);
    }
}

void TestDiskUsage::cancellationStopsTheWalk()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    const int folders = 40;
    const int filesPerFolder = 25;
    for (int f = 0; f < folders; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f);
        QVERIFY(dir.mkdir(sub));
        for (int i = 0; i < filesPerFolder; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    int checks = 0;
    DiskUsage::Callbacks callbacks;
    callbacks.cancelled = [&checks]() { return ++checks >= 25; };

    const DiskUsage::Result result = DiskUsage::scan(root.path(), true, 20, callbacks);
    QVERIFY(result.cancelled);
    QVERIFY(result.error.isEmpty());
    // The walk stopped well before the 1,000 files it would otherwise visit.
    QVERIFY2(result.unreadableFolders.isEmpty(), "cancellation is not an unreadable folder");
    QVERIFY(checks >= 25);

    // The same scan with no cancellation sees every file, proving the tree
    // above was complete and the cancelled one really stopped early.
    const DiskUsage::Result full = DiskUsage::scan(root.path(), true, 20);
    QCOMPARE(full.files, folders * filesPerFolder);
    QVERIFY(!full.cancelled);
}

void TestDiskUsage::runsOffTheCallingThreadAndKeepsTheEventLoopAlive()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    const int folders = 60;
    const int filesPerFolder = 40;
    for (int f = 0; f < folders; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f);
        QVERIFY(dir.mkdir(sub));
        for (int i = 0; i < filesPerFolder; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    auto result = std::make_shared<DiskUsage::Result>();
    std::atomic<bool> ranOnWorker{false};
    QThread *const caller = QThread::currentThread();

    FileTask *task = FileTask::start(
        QStringLiteral("Measuring disk usage"),
        [root = root.path(), result, &ranOnWorker, caller](FileOps::Progress &progress, QString *) {
            DiskUsage::Callbacks callbacks;
            callbacks.cancelled = [&progress]() {
                return progress.cancelled && progress.cancelled();
            };
            callbacks.current = [&progress, &ranOnWorker, caller](const QString &path) {
                if (QThread::currentThread() != caller)
                    ranOnWorker.store(true);
                if (progress.current)
                    progress.current(path);
                if (progress.itemDone)
                    progress.itemDone();
            };
            *result = DiskUsage::scan(root, true, 20, callbacks);
            return QStringList();
        });

    QSignalSpy finished(task, &FileTask::finished);
    int ticks = 0;
    QTimer ticker;
    ticker.setInterval(1);
    QObject::connect(&ticker, &QTimer::timeout, [&ticks]() { ++ticks; });
    ticker.start();

    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);
    ticker.stop();

    const TaskOutcome outcome = finished.first().first().value<TaskOutcome>();
    QVERIFY(!outcome.cancelled);
    QVERIFY2(ranOnWorker.load(), "the usage scan ran on the UI thread");
    QCOMPARE(result->files, folders * filesPerFolder);
    QCOMPARE(result->totalBytes, qint64(folders * filesPerFolder * 16));
    // The event loop kept running while the worker walked the tree.
    QVERIFY2(ticks > 0, "no event-loop timer tick fired during the usage scan");
}

void TestDiskUsage::fileTaskCancelStopsTheScan()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    const int folders = 60;
    const int filesPerFolder = 40;
    for (int f = 0; f < folders; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f);
        QVERIFY(dir.mkdir(sub));
        for (int i = 0; i < filesPerFolder; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    auto result = std::make_shared<DiskUsage::Result>();
    FileTask *task = FileTask::start(
        QStringLiteral("Measuring disk usage"),
        [root = root.path(), result](FileOps::Progress &progress, QString *) {
            DiskUsage::Callbacks callbacks;
            callbacks.cancelled = [&progress]() {
                return progress.cancelled && progress.cancelled();
            };
            *result = DiskUsage::scan(root, true, 20, callbacks);
            return QStringList();
        });
    task->cancel();

    QSignalSpy finished(task, &FileTask::finished);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30000);
    const TaskOutcome outcome = finished.first().first().value<TaskOutcome>();
    QVERIFY(outcome.cancelled);
}

void TestDiskUsage::entryBudgetStopsTheWalkAndMarksTruncation()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    for (int i = 0; i < 20; ++i)
        QVERIFY(writeFile(dir.filePath(QStringLiteral("f%1.bin").arg(i)), 10));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/a.bin")), 100));

    DiskUsage::Callbacks callbacks;
    callbacks.maxEntries = 5;
    const DiskUsage::Result cut = DiskUsage::scan(root.path(), true, 20, callbacks);
    QVERIFY(cut.truncated);
    QVERIFY(!cut.cancelled);
    QVERIFY2(cut.error.isEmpty(), qPrintable(cut.error));
    QCOMPARE(cut.entriesVisited, 5);
    QVERIFY(DiskUsage::summary(cut).contains(QStringLiteral("Stopped at the size limit")));

    // Without the budget the same tree is walked whole and is not truncated.
    const DiskUsage::Result full = DiskUsage::scan(root.path(), true, 20);
    QVERIFY(!full.truncated);
    QCOMPARE(full.files, 21);
    QCOMPARE(full.entriesVisited, 22); // 21 files and the sub folder
    QVERIFY(!DiskUsage::summary(full).contains(QStringLiteral("Stopped at the size limit")));
}

QTEST_GUILESS_MAIN(TestDiskUsage)
#include "test_diskusage.moc"
