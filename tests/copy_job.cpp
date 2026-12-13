// A copy job that a test can kill: the driver behind tools/crashcopy.py.
//
//   copy_job <list-file> <target-folder> [--hold-ms N]
//
// The list file holds one source file path per line. Every path becomes its own
// source of one FileOps::copyAllResult call, so the job is the real bulk copy,
// with its hash check, fsync and atomic publish. copyAllResult handles its
// sources in order, so the n-th item it reports complete is the n-th line of
// the list file.
//
// For every item the job reports complete, this prints one flushed line:
//
//   DONE <index> <destination name>
//
// and at the end:
//
//   JOB-OK items=<n> copied=<n> bytes=<n>
//   JOB-FAIL error=<text>
//
// A parent that reads these lines knows exactly which files the job called
// complete. It can then send SIGKILL, and check the destination on disk. With
// --hold-ms the process stays alive for that long after JOB-OK, so the parent
// can also kill it after the whole job reported success.
//
// Like the benchmarks this is not a ctest test: the script, not the suite,
// decides when to kill it.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QThread>

#include <cstdio>

#include "fileops.h"

namespace {

void reportLine(const QString &line)
{
    std::fputs(line.toLocal8Bit().constData(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: copy_job <list-file> <target-folder> [--hold-ms N]\n");
        return 2;
    }
    const QString listFile = QString::fromLocal8Bit(argv[1]);
    const QString targetDir = QString::fromLocal8Bit(argv[2]);
    int holdMs = 0;
    for (int i = 3; i + 1 < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--hold-ms"))
            holdMs = QString::fromLatin1(argv[i + 1]).toInt();
    }

    QStringList sources;
    {
        QFile list(listFile);
        if (!list.open(QIODevice::ReadOnly | QIODevice::Text)) {
            std::fprintf(stderr, "could not read %s\n", qPrintable(listFile));
            return 2;
        }
        while (!list.atEnd()) {
            const QString line = QString::fromLocal8Bit(list.readLine()).trimmed();
            if (!line.isEmpty())
                sources.append(line);
        }
    }
    if (!QFileInfo(targetDir).isDir()) {
        std::fprintf(stderr, "%s is not a folder\n", qPrintable(targetDir));
        return 2;
    }

    int reported = 0;
    // The name of the entry being worked on. A job that fails part way through
    // does not report every source, so counting positions into the list would
    // label the wrong file; the name the job last announced is the one that
    // just completed. (A line of the list can also be a folder; the files
    // inside it announce themselves, which is what the line then names.)
    QString currentName;
    FileOps::Progress progress;
    progress.current = [&currentName](const QString &name) { currentName = name; };
    progress.itemDone = [&reported, &currentName]() {
        reportLine(QStringLiteral("DONE %1 %2")
                       .arg(reported)
                       .arg(currentName.isEmpty() ? QStringLiteral("(unknown)") : currentName));
        currentName.clear();
        ++reported;
    };

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult(sources, targetDir, false, &error, progress);

    if (!error.isEmpty() || !result.failed.isEmpty()) {
        reportLine(QStringLiteral("JOB-FAIL error=%1 failed=%2")
                 .arg(error.isEmpty() ? QStringLiteral("(none)") : error)
                 .arg(result.failed.size()));
        return 1;
    }
    reportLine(QStringLiteral("JOB-OK items=%1 copied=%2 bytes=%3")
             .arg(sources.size())
             .arg(result.itemsCopied)
             .arg(result.bytesCopied));

    // Stay alive so a parent can kill this process after the whole job
    // reported success, with no further writes of its own.
    if (holdMs > 0)
        QThread::msleep(unsigned(holdMs));
    return 0;
}
