// The workload benchmark behind docs/BENCHMARKS.md: the three heavy paths the
// comparison asked for, measured through the classes the window uses.
//
//   bench_workload <root> <rounds>
//
// <root> is the tree tools/bench.py built. One line per round, then the median:
//   ROUND <name> ms=<value> [extra]
//   MEDIAN <name> ms=<value> [extra]
//
// Measured, each after one untimed warm-up round:
//   enum-flat    LocalBackend::list over a folder of 20,000 files, which is
//                readdir plus one stat per entry, the same work a panel does
//                before it sorts.
//   search-name  SearchScan::run with a name query over a tree of 20,000 files
//                in 200 folders, exactly what the Search dialog runs.
//   copy-small   FileOps::copyAllResult of a 5,000-file, 5 MB tree, which is
//                the real copy with its hash check, fsync and atomic publish.
//   copy-large   the same call over four 16 MiB files: throughput of the data
//                path, reported in MB/s as well as ms.
//
// Like bench_paths and bench_listing this is not a ctest test: a slow machine
// records slow numbers instead of failing the suite.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QVector>
#include <QDebug>

#include <algorithm>

#include "fileops.h"
#include "searchscan.h"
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

void report(const char *name, const QVector<double> &rounds, const QString &extra = QString())
{
    for (double one : rounds)
        qInfo("ROUND %s ms=%.1f%s", name, one,
              extra.isEmpty() ? "" : qPrintable(QStringLiteral(" ") + extra));
    qInfo("MEDIAN %s ms=%.1f%s", name, median(rounds),
          extra.isEmpty() ? "" : qPrintable(QStringLiteral(" ") + extra));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        qInfo("usage: bench_workload <root> <rounds>");
        return 2;
    }
    const QString root = QString::fromLocal8Bit(argv[1]);
    const int rounds = std::max(1, QString::fromLatin1(argv[2]).toInt());
    const QString flat = QDir(root).filePath(QStringLiteral("flat"));
    const QString tree = QDir(root).filePath(QStringLiteral("tree"));
    const QString ops = QDir(root).filePath(QStringLiteral("ops"));
    const QString big = QDir(root).filePath(QStringLiteral("big"));

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaBench"));
    QCoreApplication::setApplicationName(QStringLiteral("WorkloadBench"));

    LocalBackend backend;
    VfsUri flatUri;
    flatUri.scheme = QStringLiteral("file");
    flatUri.path = flat;

    // One warm-up round of every measurement, before anything is timed: the
    // first read of a fresh tree pays for cold caches and is not a result.
    QVector<Entry> entries;
    QString error;
    (void)backend.list(flatUri, true, &entries, &error);
    {
        SearchScan::Query warm;
        warm.nameContains = QStringLiteral("needle");
        (void)SearchScan::run(tree, warm);
    }
    QString warmError;
    QDir(QDir(root).filePath(QStringLiteral("warm-copy"))).removeRecursively();
    QDir().mkpath(QDir(root).filePath(QStringLiteral("warm-copy")));
    (void)FileOps::copyAllResult({ops}, QDir(root).filePath(QStringLiteral("warm-copy")), false,
                                 &warmError);
    QDir(QDir(root).filePath(QStringLiteral("warm-copy"))).removeRecursively();

    QElapsedTimer clock;

    // Directory enumeration: names and metadata of 20,000 entries, the listing
    // a panel does before it sorts anything.
    QVector<double> enumRounds;
    int rows = 0;
    for (int round = 0; round < rounds; ++round) {
        clock.start();
        const bool ok = backend.list(flatUri, true, &entries, &error);
        enumRounds.append(double(clock.elapsed()));
        rows = entries.size();
        if (!ok)
            qInfo("enum failed: %s", qPrintable(error));
    }
    report("enum-flat", enumRounds, QStringLiteral("rows=%1").arg(rows));

    // Recursive name search: the same call the Search dialog puts on a worker
    // thread. The tree holds 20,000 files in 200 folders and 20 names that
    // contain "needle", so a finder must read every name and return 20.
    QVector<double> searchRounds;
    int matches = 0;
    for (int round = 0; round < rounds; ++round) {
        SearchScan::Query query;
        query.nameContains = QStringLiteral("needle");
        clock.start();
        const SearchScan::Result found = SearchScan::run(tree, query);
        searchRounds.append(double(clock.elapsed()));
        matches = int(found.matches.size());
        if (found.contentSearchSkipped || found.cancelled)
            qInfo("search ended early: skipped=%d cancelled=%d",
                  int(found.contentSearchSkipped), int(found.cancelled));
    }
    report("search-name", searchRounds, QStringLiteral("matches=%1").arg(matches));

    // Bulk copy of 5,000 small files, through the real copy path with its hash
    // verification, fsync and atomic publish.
    QVector<double> copyRounds;
    for (int round = 0; round < rounds; ++round) {
        const QString destination
            = QDir(root).filePath(QStringLiteral("copy-small-%1").arg(round));
        QDir(destination).removeRecursively();
        QDir().mkpath(destination);
        QString copyError;
        clock.start();
        const FileOps::Result copied
            = FileOps::copyAllResult({ops}, destination, false, &copyError);
        copyRounds.append(double(clock.elapsed()));
        if (!copyError.isEmpty() || !copied.failed.isEmpty())
            qInfo("copy-small failed: %s", qPrintable(copyError));
        QDir(destination).removeRecursively();
    }
    report("copy-small", copyRounds, QStringLiteral("files=5000 bytes=5120000"));

    // Bulk copy of four 16 MiB files: the data path itself.
    QVector<double> bigRounds;
    for (int round = 0; round < rounds; ++round) {
        const QString destination
            = QDir(root).filePath(QStringLiteral("copy-large-%1").arg(round));
        QDir(destination).removeRecursively();
        QDir().mkpath(destination);
        QString copyError;
        clock.start();
        const FileOps::Result copied
            = FileOps::copyAllResult({big}, destination, false, &copyError);
        const double ms = double(clock.elapsed());
        bigRounds.append(ms);
        if (!copyError.isEmpty() || !copied.failed.isEmpty())
            qInfo("copy-large failed: %s", qPrintable(copyError));
        QDir(destination).removeRecursively();
    }
    const double bigMs = median(bigRounds);
    const double megabytes = 64.0;
    report("copy-large", bigRounds,
           QStringLiteral("files=4 megabytes=%1 throughput=%2")
               .arg(int(megabytes))
               .arg(bigMs > 0 ? QString::number(megabytes * 1000.0 / bigMs, 'f', 1)
                              : QStringLiteral("0")));
    return 0;
}
