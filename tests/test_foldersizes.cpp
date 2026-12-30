#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include "dirmodel.h"
#include "dirworker.h"
#include "format.h"
#include "listingfixtures.h"
#include "sortstate.h"
#include "vfs.h"
#include "vfs_local.h"

#include <memory>

namespace {

using ListingFixtures::localUri;

bool writeFile(const QString &path, qint64 size)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray data(int(qMin<qint64>(size, 1024)), 'x');
    qint64 written = 0;
    while (written < size) {
        const qint64 part = qMin<qint64>(data.size(), size - written);
        if (file.write(data.constData(), part) != part)
            return false;
        written += part;
    }
    file.close();
    return true;
}

int rowOf(const DirModel &model, const QString &name)
{
    for (int row = 0; row < model.rowCount(); ++row) {
        if (model.index(row, 0).data(Qt::DisplayRole).toString() == name)
            return row;
    }
    return -1;
}

QStringList visibleNames(const DirModel &model)
{
    QStringList result;
    for (int row = 0; row < model.rowCount(); ++row)
        result.append(model.index(row, 0).data(Qt::DisplayRole).toString());
    return result;
}

} // namespace

class TestFolderSizes : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void recursiveFolderSizesAppearInTheSizeColumn();
    void sizeSortUsesFolderSizesAndResortsWhenTheyArrive();
    void navigationCancelsAndDiscardsTheOldSizeScan();
    void folderSizeScanKeepsTheEventLoopResponsive();
    void workerStopsMeasuringWhenTheTokenChanges();
    void folderSizesSettingOffSkipsMeasurementAndClearsSizes();
    void workerCapsTheFolderSizeWork();
};

void TestFolderSizes::initTestCase()
{
    qRegisterMetaType<QVector<Entry>>("QVector<Entry>");
    qRegisterMetaType<QVector<FolderSizeUpdate>>("QVector<FolderSizeUpdate>");
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
}

void TestFolderSizes::recursiveFolderSizesAppearInTheSizeColumn()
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
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/.hidden")), 500));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/deep/c.bin")), 5000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("other/d.bin")), 2000));

    // Windows may create a shortcut file instead of a symbolic link, and the
    // file is still a row. Count what the folder really holds on this system.
    const QString link = dir.filePath(QStringLiteral("linkdir"));
    const bool linkCreated = QFile::link(dir.filePath(QStringLiteral("sub")), link);
    const int expectedRows = QDir(root.path())
                                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                            | QDir::Hidden | QDir::System)
                                 .size();
    const bool hasLink = linkCreated && QFileInfo(link).isSymLink();

    DirModel model;
    model.setUri(localUri(root.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), expectedRows, 10000);

    const int subRow = rowOf(model, QStringLiteral("sub"));
    const int otherRow = rowOf(model, QStringLiteral("other"));
    const int emptyRow = rowOf(model, QStringLiteral("empty"));
    const int fileRow = rowOf(model, QStringLiteral("root.bin"));
    QVERIFY(subRow >= 0 && otherRow >= 0 && emptyRow >= 0 && fileRow >= 0);

    // Hidden files count toward the real folder size. The rows stay empty
    // until a size is known, then show the recursive total.
    QTRY_COMPARE_WITH_TIMEOUT(
        model.index(subRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(8500), 15000);
    QCOMPARE(model.index(subRow, 0).data(DirModel::SizeTextRole).toString(), humanSize(8500));
    QCOMPARE(model.index(otherRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(2000));
    QCOMPARE(model.index(otherRow, 0).data(DirModel::SizeTextRole).toString(), humanSize(2000));
    QCOMPARE(model.index(emptyRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(0));
    QCOMPARE(model.index(emptyRow, 0).data(DirModel::SizeTextRole).toString(),
             humanSize(0));
    QCOMPARE(model.index(fileRow, 0).data(DirModel::SizeTextRole).toString(), humanSize(1000));

    // The recursive total is display data. The backend's own size and hasSize
    // stay untouched, so the move and delete checks keep their meaning.
    const Entry &subEntry = model.entry(subRow);
    QVERIFY(subEntry.hasFolderSize);
    QCOMPARE(subEntry.folderSize, qint64(8500));
    QVERIFY(!subEntry.hasSize);
    QCOMPARE(subEntry.size, qint64(0));

    // A link is not followed and gets no recursive size.
    if (hasLink) {
        const int linkRow = rowOf(model, QStringLiteral("linkdir"));
        QVERIFY(linkRow >= 0);
        QVERIFY(model.entry(linkRow).isSymLink);
        QVERIFY(!model.entry(linkRow).hasFolderSize);
        QVERIFY(model.index(linkRow, 0).data(DirModel::SizeTextRole).toString().isEmpty());
    }
}

void TestFolderSizes::sizeSortUsesFolderSizesAndResortsWhenTheyArrive()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("alpha")));
    QVERIFY(dir.mkdir(QStringLiteral("beta")));
    QVERIFY(dir.mkdir(QStringLiteral("gamma")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("alpha/a.bin")), 1000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("beta/b.bin")), 5000));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("gamma/g.bin")), 2500));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("z.txt")), 7000));

    DirModel model;
    // Choose the size sort before the folder is read, so the first sort runs
    // before any recursive folder size is known. The final batch must re-sort.
    model.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    model.setUri(localUri(root.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 4, 10000);

    const int betaRow = rowOf(model, QStringLiteral("beta"));
    QVERIFY(betaRow >= 0);
    QTRY_COMPARE_WITH_TIMEOUT(
        model.index(betaRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(5000), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(
        visibleNames(model),
        QStringList({QStringLiteral("beta"), QStringLiteral("gamma"), QStringLiteral("alpha"),
                     QStringLiteral("z.txt")}),
        5000);

    model.setSort(DirModel::SizeColumn, Qt::AscendingOrder);
    QCOMPARE(visibleNames(model),
             QStringList({QStringLiteral("alpha"), QStringLiteral("gamma"),
                          QStringLiteral("beta"), QStringLiteral("z.txt")}));

    // Files still sort by their own size, after the folders.
    QCOMPARE(model.index(rowOf(model, QStringLiteral("z.txt")), 0)
                 .data(DirModel::SizeBytesRole)
                 .toLongLong(),
             qint64(7000));
}

void TestFolderSizes::navigationCancelsAndDiscardsTheOldSizeScan()
{
    QTemporaryDir rootA;
    QTemporaryDir rootB;
    QVERIFY(rootA.isValid() && rootB.isValid());

    QDir a(rootA.path());
    for (int f = 0; f < 40; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f, 2, 10, QLatin1Char('0'));
        QVERIFY(a.mkdir(sub));
        for (int i = 0; i < 30; ++i)
            QVERIFY(writeFile(a.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }
    QDir b(rootB.path());
    QVERIFY(b.mkdir(QStringLiteral("bdir")));
    QVERIFY(writeFile(b.filePath(QStringLiteral("bdir/b.bin")), 1234));
    QVERIFY(writeFile(b.filePath(QStringLiteral("b.txt")), 10));

    DirModel model;
    model.setUri(localUri(rootA.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 40, 15000);

    // Leave while the old folder is still being measured. The new listing
    // arrives promptly and the old sizes never touch its rows.
    QElapsedTimer clock;
    clock.start();
    model.setUri(localUri(rootB.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2, 10000);
    QVERIFY2(clock.elapsed() < 5000, "navigation waited for the old size scan");

    const int bdirRow = rowOf(model, QStringLiteral("bdir"));
    QVERIFY(bdirRow >= 0);
    QTRY_COMPARE_WITH_TIMEOUT(
        model.index(bdirRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(1234), 15000);

    QTest::qWait(150);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(visibleNames(model),
             QStringList({QStringLiteral("bdir"), QStringLiteral("b.txt")}));
    QCOMPARE(model.index(rowOf(model, QStringLiteral("bdir")), 0)
                 .data(DirModel::SizeBytesRole)
                 .toLongLong(),
             qint64(1234));
}

void TestFolderSizes::folderSizeScanKeepsTheEventLoopResponsive()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    const int folders = 60;
    const int filesPerFolder = 40;
    for (int f = 0; f < folders; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f, 2, 10, QLatin1Char('0'));
        QVERIFY(dir.mkdir(sub));
        for (int i = 0; i < filesPerFolder; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    DirModel model;
    int ticks = 0;
    int ticksAtLoaded = 0;
    QTimer ticker;
    ticker.setInterval(1);
    connect(&ticker, &QTimer::timeout, [&ticks]() { ++ticks; });
    connect(&model, &DirModel::loaded, this, [&](int count) {
        if (count == folders && ticksAtLoaded == 0)
            ticksAtLoaded = ticks;
    });
    ticker.start();

    model.setUri(localUri(root.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), folders, 15000);
    QTRY_VERIFY_WITH_TIMEOUT(ticksAtLoaded > 0 || ticks > 0, 5000);

    const auto allFoldersMeasured = [&]() {
        for (int row = 0; row < model.rowCount(); ++row) {
            if (model.index(row, 0).data(DirModel::SizeBytesRole).toLongLong()
                != qint64(filesPerFolder * 16))
                return false;
        }
        return true;
    };
    QTRY_VERIFY_WITH_TIMEOUT(allFoldersMeasured(), 30000);
    const int ticksAtDone = ticks;
    ticker.stop();

    QVERIFY2(ticksAtDone > ticksAtLoaded,
             "no event-loop timer tick fired while the folder sizes were measured");
}

void TestFolderSizes::workerStopsMeasuringWhenTheTokenChanges()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    const int folders = 80;
    const int filesPerFolder = 40;
    for (int f = 0; f < folders; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f, 2, 10, QLatin1Char('0'));
        QVERIFY(dir.mkdir(sub));
        for (int i = 0; i < filesPerFolder; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    QThread thread;
    auto *worker = new DirWorker;
    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    QObject receiver;
    int scanned = 0;
    int batches = 0;
    bool doneSeen = false;
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    connect(worker, &DirWorker::scanned, &receiver,
            [&](const QString &, quint64, const QVector<Entry> &) {
                ++scanned;
                loop.quit();
            });
    connect(worker, &DirWorker::folderSizes, &receiver,
            [&](const QString &, quint64, const QVector<FolderSizeUpdate> &, bool done) {
                ++batches;
                doneSeen = doneSeen || done;
            });

    const QString uri = localUri(root.path());
    worker->setCurrentToken(1);
    thread.start();
    QMetaObject::invokeMethod(
        worker, [worker, uri]() { worker->scan(uri, 1, true, false, true); }, Qt::QueuedConnection);
    loop.exec();
    if (scanned != 1) {
        thread.quit();
        thread.wait();
        QFAIL("the worker did not finish listing");
    }

    // The listing is done and the size scan is running. A new navigation
    // changes the token, and the worker must stop before sending a final batch.
    QElapsedTimer clock;
    clock.start();
    worker->setCurrentToken(2);
    thread.quit();
    QVERIFY(thread.wait(5000));
    QVERIFY2(clock.elapsed() < 5000, "the worker did not stop measuring promptly");
    QCoreApplication::processEvents();

    QVERIFY2(!doneSeen, "the cancelled size scan still finished and sent a final batch");
    Q_UNUSED(batches)
}

void TestFolderSizes::folderSizesSettingOffSkipsMeasurementAndClearsSizes()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/a.bin")), 4096));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("plain.txt")), 10));

    DirModel model;
    QVERIFY(model.folderSizesEnabled()); // on by default
    model.setUri(localUri(root.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2, 10000);
    const int subRow = rowOf(model, QStringLiteral("sub"));
    QVERIFY(subRow >= 0);
    QTRY_COMPARE_WITH_TIMEOUT(
        model.index(subRow, 0).data(DirModel::SizeBytesRole).toLongLong(), qint64(4096), 15000);

    // Turning the setting off reloads the folder with no size pass: the old
    // recursive size is gone and an Entry has no folder size.
    model.setFolderSizesEnabled(false);
    QVERIFY(!model.folderSizesEnabled());
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        model.index(rowOf(model, QStringLiteral("sub")), 0)
            .data(DirModel::SizeTextRole).toString().isEmpty(),
        10000);
    const int offSubRow = rowOf(model, QStringLiteral("sub"));
    QVERIFY(!model.entry(offSubRow).hasFolderSize);
    QCOMPARE(model.entry(offSubRow).folderSize, qint64(0));

    // The listing itself is unchanged: files keep their own size.
    QCOMPARE(model.index(rowOf(model, QStringLiteral("plain.txt")), 0)
                 .data(DirModel::SizeBytesRole).toLongLong(), qint64(10));

    // Turning it back on measures the folder again.
    model.setFolderSizesEnabled(true);
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(
        model.index(rowOf(model, QStringLiteral("sub")), 0)
            .data(DirModel::SizeBytesRole).toLongLong(), qint64(4096), 15000);
}

void TestFolderSizes::workerCapsTheFolderSizeWork()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir dir(root.path());
    // Five folders; the first holds many files, the others hold one small file.
    for (int f = 0; f < 5; ++f) {
        const QString sub = QStringLiteral("dir-%1").arg(f);
        QVERIFY(dir.mkdir(sub));
        const int files = f == 0 ? 40 : 1;
        for (int i = 0; i < files; ++i)
            QVERIFY(writeFile(dir.filePath(sub + QStringLiteral("/file-%1.bin").arg(i)), 16));
    }

    const auto measure = [&](int maxFolders, int maxEntries) {
        QThread thread;
        auto *worker = new DirWorker;
        worker->moveToThread(&thread);
        worker->setFolderSizeLimits(maxFolders, maxEntries);
        connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
        QObject receiver;
        QVector<FolderSizeUpdate> updates;
        bool doneSeen = false;
        QEventLoop loop;
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        connect(worker, &DirWorker::scanned, &receiver,
                [&](const QString &, quint64, const QVector<Entry> &) {
                    // The listing arrives whole even when the size pass is capped.
                });
        connect(worker, &DirWorker::folderSizes, &receiver,
                [&](const QString &, quint64, const QVector<FolderSizeUpdate> &batch, bool done) {
                    updates.append(batch);
                    if (done) {
                        doneSeen = true;
                        loop.quit();
                    }
                });
        const QString uri = localUri(root.path());
        worker->setCurrentToken(1);
        thread.start();
        QMetaObject::invokeMethod(
            worker, [worker, uri]() { worker->scan(uri, 1, true, false, true); },
            Qt::QueuedConnection);
        loop.exec();
        worker->setCurrentToken(2);
        thread.quit();
        thread.wait();
        QCoreApplication::processEvents();
        return qMakePair(updates, doneSeen);
    };

    // Folder limit: only the first three folders are measured, the last two
    // stay empty, and the pass still reports that it is done.
    {
        const auto result = measure(3, 100000);
        const QVector<FolderSizeUpdate> &updates = result.first;
        QVERIFY(result.second);
        QCOMPARE(updates.size(), 3);
        for (const FolderSizeUpdate &update : updates)
            QVERIFY(update.hasSize);
    }

    // Entry budget: one folder holds more entries than the budget. Its partial
    // total is not shown and the pass ends at once.
    QTemporaryDir big;
    QVERIFY(big.isValid());
    QDir bigDir(big.path());
    QVERIFY(bigDir.mkdir(QStringLiteral("huge")));
    for (int i = 0; i < 40; ++i)
        QVERIFY(writeFile(bigDir.filePath(QStringLiteral("huge/file-%1.bin").arg(i)), 16));

    const auto measureRoot = [&](const QString &rootPath, int maxFolders, int maxEntries) {
        QThread thread;
        auto *worker = new DirWorker;
        worker->moveToThread(&thread);
        worker->setFolderSizeLimits(maxFolders, maxEntries);
        connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
        QObject receiver;
        QVector<FolderSizeUpdate> updates;
        bool doneSeen = false;
        QEventLoop loop;
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        connect(worker, &DirWorker::folderSizes, &receiver,
                [&](const QString &, quint64, const QVector<FolderSizeUpdate> &batch, bool done) {
                    updates.append(batch);
                    if (done) {
                        doneSeen = true;
                        loop.quit();
                    }
                });
        const QString uri = localUri(rootPath);
        worker->setCurrentToken(1);
        thread.start();
        QMetaObject::invokeMethod(
            worker, [worker, uri]() { worker->scan(uri, 1, true, false, true); },
            Qt::QueuedConnection);
        loop.exec();
        worker->setCurrentToken(2);
        thread.quit();
        thread.wait();
        QCoreApplication::processEvents();
        return qMakePair(updates, doneSeen);
    };

    {
        const auto result = measureRoot(big.path(), 100, 10);
        QVERIFY(result.second);
        QVERIFY2(result.first.isEmpty(), "a truncated folder got a size");
    }
}

QTEST_GUILESS_MAIN(TestFolderSizes)
#include "test_foldersizes.moc"
