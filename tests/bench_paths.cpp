// The listing, sorting, filtering, deep-path and file-operation numbers in
// docs/TODO.md, measured through the same code the window uses: LocalBackend
// for the listing, DirModel for the sort and the filter, FileOps for copy,
// rename and delete. Not a ctest test, like bench_listing: it measures.
//
//   bench_paths <root> [rounds]
//
// <root> is the folder tools/bench_tree.py built. One line per measurement:
//   LISTISTA <name> ms=<value> [extra]
#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QVector>
#include <QDebug>
#include <QFile>

#include <algorithm>

#include "destinationrules.h"
#include "dirmodel.h"
#include "fileops.h"
#include "listingfixtures.h"
#include "vfs.h"
#include "vfs_local.h"

namespace {

double median(QVector<double> values)
{
    if (values.isEmpty())
        return -1;
    std::sort(values.begin(), values.end());
    const int n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

void report(const char *name, double ms, const QString &extra = QString())
{
    qInfo("LISTISTA %s ms=%.1f%s", name, ms,
          extra.isEmpty() ? "" : qPrintable(QStringLiteral(" ") + extra));
}

struct Opened
{
    double firstRowMs = -1;
    double fullMs = -1;
    int rows = 0;
    QString error;
};

// Opens a folder through the real model and waits for the settled listing.
Opened openFolder(DirModel &model, const QString &path)
{
    Opened out;
    QElapsedTimer clock;
    QObject::connect(&model, &DirModel::provisionalLoaded, &model,
                     [&out, &clock](const QString &, int count) {
                         if (out.firstRowMs < 0) {
                             out.firstRowMs = clock.elapsed();
                             out.rows = count;
                         }
                     });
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
    while (out.fullMs < 0 && clock.elapsed() < 180000)
        QTest::qWait(5);
    if (out.firstRowMs < 0)
        out.firstRowMs = out.fullMs;
    return out;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 2) {
        qInfo("usage: bench_paths <root> [rounds]");
        return 2;
    }
    const QString root = QString::fromLocal8Bit(argv[1]);
    const int rounds = argc > 2 ? QString::fromLatin1(argv[2]).toInt() : 3;
    const QString large = QDir(root).filePath(QStringLiteral("large"));
    // bench_tree.py makes the same twenty levels; the deepest folder is the one
    // whose path the deep case is about.
    QString deep = QDir(root).filePath(QStringLiteral("deep"));
    for (int i = 0; i < 20; ++i)
        deep = QDir(deep).filePath(QStringLiteral("deep folder %1").arg(i, 2, 10, QLatin1Char('0')));
    const QString ops = QDir(root).filePath(QStringLiteral("ops"));

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaBench"));
    QCoreApplication::setApplicationName(QStringLiteral("PathsBench"));

    // One listing through the backend alone: the metadata loop with no model,
    // no sort and no filter, so it can be compared with another engine's
    // directory read.
    LocalBackend backend;
    VfsUri uri;
    uri.scheme = QStringLiteral("file");
    uri.path = large;
    QVector<Entry> entries;
    QString error;
    QElapsedTimer clock;
    clock.start();
    const bool coldOk = backend.list(uri, true, &entries, &error);
    report("backend-cold", double(clock.elapsed()),
           QStringLiteral("rows=%1 ok=%2").arg(entries.size()).arg(coldOk));
    QVector<double> backendWarm;
    for (int i = 0; i < rounds; ++i) {
        clock.restart();
        backend.list(uri, true, &entries, &error);
        backendWarm.append(double(clock.elapsed()));
    }
    report("backend-warm", median(backendWarm),
           QStringLiteral("rows=%1 rounds=%2").arg(entries.size()).arg(rounds));

    // Cold: the first open in this process. Warm: the opens after it.
    QVector<double> firstRows;
    QVector<double> full;
    for (int i = 0; i < rounds; ++i) {
        DirModel model;
        const Opened opened = openFolder(model, large);
        if (!opened.error.isEmpty())
            qInfo("model open failed: %s", qPrintable(opened.error));
        firstRows.append(opened.firstRowMs);
        full.append(opened.fullMs);
        if (i == 0)
            qInfo("LISTISTA model-cold-first-row ms=%.1f rows=%d", opened.firstRowMs,
                  opened.rows);
        if (i == 0)
            qInfo("LISTISTA model-cold-full ms=%.1f rows=%d", opened.fullMs, opened.rows);
    }
    report("model-warm-first-row", median(firstRows.mid(1)),
           QStringLiteral("rounds=%1").arg(rounds - 1));
    report("model-warm-full", median(full.mid(1)),
           QStringLiteral("rounds=%1").arg(rounds - 1));

    // Sort and filter over the settled 100,000 rows. Both run on the UI thread,
    // which is where the model does them, so the call itself is the cost.
    DirModel model;
    const Opened opened = openFolder(model, large);
    qInfo("LISTISTA sorted-model-load ms=%.1f rows=%d", opened.fullMs, opened.rows);

    struct SortCase {
        const char *name;
        int column;
        Qt::SortOrder order;
    };
    const SortCase sorts[] = {
        {"sort-name", DirModel::NameColumn, Qt::AscendingOrder},
        {"sort-size", DirModel::SizeColumn, Qt::AscendingOrder},
        {"sort-date", DirModel::DateColumn, Qt::DescendingOrder},
        {"sort-type", DirModel::TypeColumn, Qt::AscendingOrder},
    };
    for (const SortCase &one : sorts) {
        clock.restart();
        model.setSort(one.column, one.order);
        report(one.name, double(clock.elapsed()), QStringLiteral("rows=%1").arg(model.rowCount()));
    }

    clock.restart();
    model.setFilter(QStringLiteral("file_09"));
    report("filter-apply", double(clock.elapsed()), QStringLiteral("rows=%1").arg(model.rowCount()));
    clock.restart();
    model.setFilter(QString());
    report("filter-clear", double(clock.elapsed()), QStringLiteral("rows=%1").arg(model.rowCount()));

    // A path longer than 300 characters, the deep case the competition also
    // has to open.
    DirModel deepModel;
    const Opened deepOpened = openFolder(deepModel, deep);
    qInfo("LISTISTA deep-open ms=%.1f rows=%d path-length=%d", deepOpened.fullMs,
          deepOpened.rows, int(deep.size()));

    // Copy, rename and delete of a 5,000-file tree, through FileOps, exactly as
    // a panel command runs them.
    QVector<double> copies;
    QVector<double> renames;
    QVector<double> deletes;
    for (int round = 0; round < rounds; ++round) {
        const QString destination = QDir(root).filePath(QStringLiteral("ops-copy-%1").arg(round));
        QDir().mkpath(destination);
        QString copyError;
        clock.restart();
        const FileOps::Result copied = FileOps::copyAllResult({ops}, destination, false, &copyError);
        copies.append(double(clock.elapsed()));
        const QString landed = QDir(destination).filePath(QStringLiteral("ops"));
        if (!copyError.isEmpty() || copied.failed.size() > 0)
            qInfo("copy failed: %s", qPrintable(copyError));

        QString renameError;
        clock.restart();
        int renamed = 0;
        for (int d = 0; d < 50; ++d) {
            const QString folder = QDir(landed).filePath(QStringLiteral("dir_%1").arg(d, 2, 10, QLatin1Char('0')));
            const QStringList names = QDir(folder).entryList(QDir::Files | QDir::NoDotAndDotDot);
            for (const QString &name : names) {
                QString newPath;
                if (FileOps::rename(QDir(folder).filePath(name), QStringLiteral("r_") + name, &newPath,
                                    &renameError))
                    ++renamed;
            }
        }
        renames.append(double(clock.elapsed()));
        if (renamed != 5000)
            qInfo("rename failed for %d of 5000: %s", 5000 - renamed, qPrintable(renameError));

        QString deleteError;
        clock.restart();
        const bool removed = FileOps::removePermanently({landed}, &deleteError);
        deletes.append(double(clock.elapsed()));
        if (!removed)
            qInfo("delete failed: %s", qPrintable(deleteError));
        QDir(destination).removeRecursively();
    }
    report("copy-5000", median(copies), QStringLiteral("rounds=%1").arg(rounds));

    // The transfer preview the window shows: plan 5,000 items into a folder
    // that already holds 5,000. Each item used to read the whole destination,
    // so this took minutes; the plan is what the dialog waits for.
    {
        const QString destination = QDir(root).filePath(QStringLiteral("plan-dst"));
        QDir(destination).removeRecursively();
        QDir().mkpath(destination);
        for (int i = 0; i < 5000; ++i) {
            QFile existing(QDir(destination).filePath(
                QStringLiteral("existing_%1.txt").arg(i, 5, 10, QLatin1Char('0'))));
            (void)existing.open(QIODevice::WriteOnly);
        }
        // A selection of 5,000 different files, which is what a user drags:
        // unique names, so the plan has to look at every item instead of
        // stopping at a duplicate destination.
        const QString source = QDir(root).filePath(QStringLiteral("plan-src"));
        QDir(source).removeRecursively();
        QDir().mkpath(source);
        QVector<FileOps::CopyItem> items;
        items.reserve(5000);
        for (int i = 0; i < 5000; ++i) {
            const QString name = QStringLiteral("source_%1.txt").arg(i, 5, 10, QLatin1Char('0'));
            QFile file(QDir(source).filePath(name));
            if (file.open(QIODevice::WriteOnly))
                file.write("data");
            FileOps::CopyItem item;
            item.uri = ListingFixtures::localUri(QDir(source).filePath(name));
            item.isDir = false;
            items.append(item);
        }
        QVector<double> plans;
        for (int round = 0; round < rounds; ++round) {
            QVector<FileOps::PlanItem> plan;
            FileOps::Progress progress;
            progress.filesystem = Destination::Filesystem::Fat32;
            progress.planned = &plan;
            QString planError;
            clock.restart();
            FileOps::copyUrisResult(items, destination, false, &planError, progress);
            plans.append(double(clock.elapsed()));
            if (clock.elapsed() > 60000)
                break;
            if (plan.size() != items.size())
                qInfo("plan size %d of %d: %s", int(plan.size()), int(items.size()),
                      qPrintable(planError));
        }
        // The same selection copied for real, through the same call the window
        // makes when a user copies 5,000 selected entries.
        QVector<double> itemCopies;
        for (int round = 0; round < rounds; ++round) {
            const QString target = QDir(root).filePath(QStringLiteral("items-copy-%1").arg(round));
            QDir(target).removeRecursively();
            QDir().mkpath(target);
            FileOps::Progress progress;
            QString copyError;
            clock.restart();
            const FileOps::Result copied
                = FileOps::copyUrisResult(items, target, false, &copyError, progress);
            itemCopies.append(double(clock.elapsed()));
            const int landed = QDir(target).entryList(QDir::Files | QDir::NoDotAndDotDot).size();
            qInfo("item copy landed=%d copied=%d skipped=%d failed=%d error=%s", landed,
                  int(copied.itemsCopied), int(copied.itemsSkipped), int(copied.failed.size()),
                  qPrintable(copyError));
            QDir(target).removeRecursively();
        }
        report("copy-items-5000", median(itemCopies),
               QStringLiteral("items=%1 rounds=%2").arg(items.size()).arg(itemCopies.size()));

        report("plan-5000", median(plans),
               QStringLiteral("items=%1 rounds=%2").arg(items.size()).arg(plans.size()));
        QDir(destination).removeRecursively();
    }
    report("rename-5000", median(renames), QStringLiteral("rounds=%1").arg(rounds));
    report("delete-5000", median(deletes), QStringLiteral("rounds=%1").arg(rounds));
    return 0;
}
