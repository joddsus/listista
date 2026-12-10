#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>

#include "dirmodel.h"
#include "listingfixtures.h"
#include "vfs.h"
#include "vfs_local.h"

// How long a folder takes to open and to finish listing, on the two shapes that
// hurt: a folder of twenty thousand entries, and a tree deeper than MAX_PATH.
//
// The first-row number is what a person sees first: the model publishes the
// names of a large folder from one directory read before it stats anything, so
// this is the wait before the window stops looking empty. The full-listing
// number is the wait until sizes, dates and kinds are all there.
//
// The output lines are what CI keeps, one per measurement, in a form a grep can
// find:
//   BENCH folder=large entries=20000 first-row-ms=.. full-ms=..
//   BENCH folder=deep depth=20 path-length=.. entries=200 first-row-ms=.. full-ms=..
//   BENCH folder=large-second ... (the same folder opened again, warm)
class BenchListing : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void opensAFolderOfManyEntries();
    void opensADeepTree();
};

namespace {

struct Measured {
    qint64 firstRowMs = -1;
    qint64 fullMs = -1;
    int rows = 0;
    QString error;
};

// Opens the folder through the real model, exactly as the panel does, and
// returns the two waits. The event loop runs because the scan happens on the
// worker thread the model owns.
Measured openFolder(const QString &path)
{
    DirModel model;
    Measured out;
    QElapsedTimer clock;
    QObject::connect(&model, &DirModel::provisionalLoaded, &model,
                     [&out, &clock](const QString &, int count) {
                         if (out.firstRowMs < 0) {
                             out.firstRowMs = clock.elapsed();
                             out.rows = count;
                         }
                     });
    // setUri() announces an empty listing before the scan starts, so only a
    // load that carries rows is the end of the wait.
    QObject::connect(&model, &DirModel::loaded, &model, [&out, &clock](int count) {
        if (out.fullMs < 0 && count > 0) {
            out.fullMs = clock.elapsed();
            out.rows = count;
        }
    });
    QObject::connect(&model, &DirModel::loadFailed, &model, [&out, &clock](const QString &error) {
        if (out.fullMs < 0)
            out.fullMs = clock.elapsed();
        out.error = error;
    });

    clock.start();
    model.setUri(ListingFixtures::localUri(path));
    while (out.fullMs < 0 && clock.elapsed() < 120000)
        QTest::qWait(5);

    // A folder below the provisional threshold is painted once, so its first
    // row and its complete listing are the same wait.
    if (out.firstRowMs < 0)
        out.firstRowMs = out.fullMs;
    return out;
}

void report(const char *shape, const QString &path, const Measured &measured)
{
    qInfo("BENCH folder=%s entries=%d first-row-ms=%lld full-ms=%lld path-length=%d%s%s",
          shape, measured.rows, (long long)measured.firstRowMs, (long long)measured.fullMs,
          int(path.size()), measured.error.isEmpty() ? "" : " error=",
          qPrintable(measured.error));
}

} // namespace

void BenchListing::initTestCase()
{
    // The model lists through the VFS, so the local backend has to be there,
    // exactly as it is in the running application.
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
}

void BenchListing::opensAFolderOfManyEntries()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString large = QDir(root.path()).filePath(QStringLiteral("large"));
    QVERIFY(QDir().mkpath(large));
    QVERIFY(ListingFixtures::createManyFiles(large, 20000));

    const Measured cold = openFolder(large);
    report("large", large, cold);
    QVERIFY2(cold.fullMs >= 0, "the folder never finished listing");
    QCOMPARE(cold.rows, 20000);

    // The same folder again: a second open of a folder the system has already
    // read, which is what a person sees when they come back to it.
    const Measured warm = openFolder(large);
    QVERIFY2(warm.fullMs >= 0, "the folder never finished listing on the second open");
    report("large-second", large, warm);
}

void BenchListing::opensADeepTree()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString deep = ListingFixtures::makeDeepFolder(root.path());
    QVERIFY(!deep.isEmpty());
    QVERIFY2(deep.size() > 259, qPrintable(QString::number(deep.size())));
    QVERIFY(ListingFixtures::createManyFilesRaw(deep, 200));

    const Measured measured = openFolder(deep);
    report("deep", deep, measured);
    QVERIFY2(measured.fullMs >= 0, "the deep folder never finished listing");
    QCOMPARE(measured.rows, 200);
}

QTEST_GUILESS_MAIN(BenchListing)
#include "bench_listing.moc"
