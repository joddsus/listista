// Measures DuplicateFinder on a tree of same-sized files that are not
// duplicates: every file has the same size but a different first byte.
//
//   bench_duplicates <root> <files> <sizeMiB> [rounds]
//
// The tool creates the files under <root> if they are not there, runs
// findDuplicates once untimed and then `rounds` timed rounds, and prints one
// `MEDIAN duplicates ms=<value> files=<n> sizeMiB=<n> groups=<n>` line.
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>

#include <algorithm>

#include "duplicatefinder.h"

namespace {

double median(QVector<double> values)
{
    if (values.isEmpty())
        return -1;
    std::sort(values.begin(), values.end());
    const int n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 4) {
        qInfo("usage: bench_duplicates <root> <files> <sizeMiB> [rounds]");
        return 2;
    }
    const QString root = QString::fromLocal8Bit(argv[1]);
    const int files = std::max(2, QString::fromLatin1(argv[2]).toInt());
    const qint64 size = qint64(QString::fromLatin1(argv[3]).toInt()) * 1024 * 1024;
    const int rounds = std::max(1, argc > 4 ? QString::fromLatin1(argv[4]).toInt() : 3);
    if (!QDir().mkpath(root)) {
        qInfo("cannot create %s", qPrintable(root));
        return 1;
    }

    const QByteArray chunk(256 * 1024, 'x');
    for (int i = 0; i < files; ++i) {
        const QString path = QDir(root).filePath(QStringLiteral("file_%03d.bin").arg(i));
        QFile file(path);
        if (file.exists() && file.size() == size)
            continue;
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qInfo("cannot write %s", qPrintable(path));
            return 1;
        }
        QByteArray head(8, '\0');
        head.replace(0, 8, QByteArray::number(i).rightJustified(8, '0'));
        file.write(head);
        qint64 written = head.size();
        while (written < size) {
            const qint64 part = qMin<qint64>(chunk.size(), size - written);
            if (file.write(chunk.constData(), part) != part) {
                qInfo("short write on %s", qPrintable(path));
                return 1;
            }
            written += part;
        }
        file.close();
    }

    QElapsedTimer clock;
    clock.start();
    const auto warm = DuplicateFinder::findDuplicates(root);
    const double warmMs = double(clock.nsecsElapsed()) / 1.0e6;
    QVector<double> times;
    int groups = 0;
    for (int round = 0; round < rounds; ++round) {
        clock.start();
        const auto found = DuplicateFinder::findDuplicates(root);
        times.append(double(clock.nsecsElapsed()) / 1.0e6);
        groups = int(found.size());
    }
    qInfo("WARM duplicates ms=%.1f groups=%d", warmMs, int(warm.size()));
    qInfo("MEDIAN duplicates ms=%.1f files=%d sizeMiB=%d groups=%d", median(times), files,
          int(size / (1024 * 1024)), groups);
    return 0;
}
