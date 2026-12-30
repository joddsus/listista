// Measures DiskUsage over a synthetic tree and proves the UI thread keeps
// running while the scan is on a worker.
//
//   bench_diskusage <root> <folders> <filesPerFolder> [rounds]
//
// The tool creates the tree under <root> if needed, then runs one warm-up and
// `rounds` timed scans through FileTask while a 5 ms QTimer counts event-loop
// ticks on the calling thread. It prints:
//   ROUND diskusage ms=<value> ticks=<n>
//   MEDIAN diskusage ms=<value> ticks=<n> files=<n> folders=<n>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QTimer>

#include <algorithm>
#include <memory>

#include "diskusage.h"
#include "filetask.h"

namespace {

double median(QVector<double> values)
{
    if (values.isEmpty())
        return -1;
    std::sort(values.begin(), values.end());
    const int n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

int medianInt(QVector<int> values)
{
    if (values.isEmpty())
        return 0;
    std::sort(values.begin(), values.end());
    const int n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 4) {
        qInfo("usage: bench_diskusage <root> <folders> <filesPerFolder> [rounds]");
        return 2;
    }
    const QString root = QString::fromLocal8Bit(argv[1]);
    const int folders = std::max(1, QString::fromLatin1(argv[2]).toInt());
    const int filesPerFolder = std::max(1, QString::fromLatin1(argv[3]).toInt());
    const int rounds = std::max(1, argc > 4 ? QString::fromLatin1(argv[4]).toInt() : 3);
    if (!QDir().mkpath(root)) {
        qInfo("cannot create %s", qPrintable(root));
        return 1;
    }
    const QByteArray data(16, 'x');
    for (int f = 0; f < folders; ++f) {
        const QString sub = QDir(root).filePath(
            QStringLiteral("dir-%1").arg(f, 4, 10, QLatin1Char('0')));
        if (!QDir().mkpath(sub)) {
            qInfo("cannot create %s", qPrintable(sub));
            return 1;
        }
        for (int i = 0; i < filesPerFolder; ++i) {
            const QString path = QDir(sub).filePath(
                QStringLiteral("file-%1.bin").arg(i, 4, 10, QLatin1Char('0')));
            if (QFile::exists(path))
                continue;
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                || file.write(data) != data.size()) {
                qInfo("cannot write %s", qPrintable(path));
                return 1;
            }
        }
    }

    QVector<double> durations;
    QVector<int> ticksPerRound;
    int totalFiles = 0;
    int totalFolders = 0;
    for (int round = -1; round < rounds; ++round) {
        auto result = std::make_shared<DiskUsage::Result>();
        QElapsedTimer clock;
        clock.start();
        int ticks = 0;
        QTimer ticker;
        ticker.setInterval(5);
        QObject::connect(&ticker, &QTimer::timeout, [&ticks]() { ++ticks; });
        ticker.start();

        FileTask *task = FileTask::start(
            QStringLiteral("Measuring disk usage"),
            [root, result](FileOps::Progress &progress, QString *) {
                DiskUsage::Callbacks callbacks;
                callbacks.cancelled = [&progress]() {
                    return progress.cancelled && progress.cancelled();
                };
                callbacks.current = [&progress](const QString &path) {
                    if (progress.current)
                        progress.current(path);
                    if (progress.itemDone)
                        progress.itemDone();
                };
                *result = DiskUsage::scan(root, true, 50, callbacks);
                return QStringList();
            });

        bool done = false;
        QEventLoop loop;
        QTimer guard;
        guard.setSingleShot(true);
        QObject::connect(task, &FileTask::finished, &loop, [&done, &loop]() {
            done = true;
            loop.quit();
        });
        QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
        guard.start(120000);
        loop.exec();

        const double ms = double(clock.nsecsElapsed()) / 1.0e6;
        ticker.stop();
        if (!done || result->cancelled || !result->error.isEmpty()) {
            qInfo("scan failed: %s", qPrintable(result->error));
            return 1;
        }
        totalFiles = result->files;
        totalFolders = result->folders;
        if (round >= 0) {
            durations.append(ms);
            ticksPerRound.append(ticks);
            qInfo("ROUND diskusage ms=%.1f ticks=%d", ms, ticks);
        }
    }

    qInfo("MEDIAN diskusage ms=%.1f ticks=%d files=%d folders=%d", median(durations),
          medianInt(ticksPerRound), totalFiles, totalFolders);
    return 0;
}
