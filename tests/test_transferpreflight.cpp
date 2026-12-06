#include "fileops.h"
#include "filehash.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

class TestTransferPreflight : public QObject
{
    Q_OBJECT

private slots:
    void dryRunLeavesDestinationUntouchedAndPlanMatchesRealRun();
    void replacePlanMatchesRealRun();
    void skipPlanMatchesRealRun();
    void dryRunDoesNotCreateMissingDestination();
    void fat32RejectsForbiddenName();
    void fat32WarningsStillCopy();
    void caseCollisionDependsOnDeclaredFilesystem();
    void sameLeafNamesRefusedBeforeWriting();
    void movePlanMatchesRealMove();
};

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(data);
    file.close();
}

static void collectTree(const QString &root, const QString &relative, QStringList *out)
{
    const QDir directory(root);
    const QFileInfoList entries = QDir(relative.isEmpty() ? root
                                                          : root + QLatin1Char('/') + relative)
                                       .entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                          | QDir::Hidden | QDir::System,
                                                      QDir::Name);
    for (const QFileInfo &info : entries) {
        const QString name = relative.isEmpty()
            ? info.fileName()
            : relative + QLatin1Char('/') + info.fileName();
        if (info.isSymLink()) {
            out->append(QStringLiteral("L ") + name);
        } else if (info.isDir()) {
            out->append(QStringLiteral("D ") + name);
            collectTree(root, name, out);
        } else {
            const QString digest = FileHash::hexDigest(info.absoluteFilePath(),
                                                      FileHash::Algorithm::Sha256);
            out->append(QStringLiteral("F ") + name + QLatin1Char(' ')
                        + digest + QLatin1Char(' ')
                        + QString::number(info.size()));
        }
    }
    Q_UNUSED(directory);
}

// Names, kinds, sizes and content digests of a whole tree, sorted, so any
// create, overwrite, rename or metadata change shows up.
static QString treeDigest(const QString &root)
{
    QStringList entries;
    collectTree(root, QString(), &entries);
    entries.sort();
    return QString::fromLatin1(
        QCryptographicHash::hash(entries.join(QLatin1Char('\n')).toUtf8(),
                                 QCryptographicHash::Sha256)
            .toHex());
}

static FileOps::CopyItem itemFor(const QString &path)
{
    FileOps::CopyItem item;
    item.uri = QUrl::fromLocalFile(path).toString();
    item.isDir = QFileInfo(path).isDir();
    return item;
}

static void dryRun(const QVector<FileOps::CopyItem> &items, const QString &targetDir,
                   int conflict, Destination::Filesystem filesystem,
                   QVector<FileOps::PlanItem> *plan, bool moveFiles = false)
{
    FileOps::Progress progress;
    progress.filesystem = filesystem;
    progress.planned = plan;
    progress.conflict = [conflict](const QString &, const QString &) { return conflict; };
    QString error;
    FileOps::copyUrisResult(items, targetDir, moveFiles, &error, progress);
}

static FileOps::Result realRun(const QVector<FileOps::CopyItem> &items,
                               const QString &targetDir, int conflict,
                               Destination::Filesystem filesystem, bool moveFiles = false)
{
    FileOps::Progress progress;
    progress.filesystem = filesystem;
    progress.conflict = [conflict](const QString &, const QString &) { return conflict; };
    QString error;
    return FileOps::copyUrisResult(items, targetDir, moveFiles, &error, progress);
}

void TestTransferPreflight::dryRunLeavesDestinationUntouchedAndPlanMatchesRealRun()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());

    writeFile(source.filePath(QStringLiteral("one.txt")), QByteArray("new one"));
    writeFile(source.filePath(QStringLiteral("two.txt")), QByteArray("new two"));
    writeFile(destination.filePath(QStringLiteral("one.txt")), QByteArray("old one"));

    const QString before = treeDigest(destination.path());
    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("one.txt"))),
        itemFor(source.filePath(QStringLiteral("two.txt")))};

    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictKeepBothAll,
           Destination::Filesystem::None, &plan);

    QCOMPARE(treeDigest(destination.path()), before); // not one byte written
    QCOMPARE(plan.size(), 2);

    const FileOps::PlanItem &first = plan.at(0);
    QCOMPARE(first.action, FileOps::PlanItem::Action::KeepBoth);
    QCOMPARE(first.name, QStringLiteral("one (2).txt"));
    QCOMPARE(plan.at(1).action, FileOps::PlanItem::Action::Create);
    QCOMPARE(plan.at(1).name, QStringLiteral("two.txt"));

    const FileOps::Result real
        = realRun(items, destination.path(), FileOps::ConflictKeepBothAll,
                  Destination::Filesystem::None);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));

    // What the plan named is exactly what the real job created.
    QVERIFY(QFileInfo::exists(destination.filePath(first.name)));
    QVERIFY(QFileInfo::exists(destination.filePath(plan.at(1).name)));
    QCOMPARE(QFile(destination.filePath(QStringLiteral("one.txt"))).size(), qint64(7));
    // The source is left in place by a copy.
    QVERIFY(QFileInfo::exists(source.filePath(QStringLiteral("one.txt"))));
}

void TestTransferPreflight::replacePlanMatchesRealRun()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("doc.txt")), QByteArray("new"));
    writeFile(destination.filePath(QStringLiteral("doc.txt")), QByteArray("old!"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("doc.txt")))};

    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::None, &plan);
    QCOMPARE(plan.size(), 1);
    QCOMPARE(plan.first().action, FileOps::PlanItem::Action::Overwrite);
    QCOMPARE(QFileInfo(destination.filePath(QStringLiteral("doc.txt"))).size(), qint64(4));

    const FileOps::Result real = realRun(items, destination.path(),
                                        FileOps::ConflictReplaceAll,
                                        Destination::Filesystem::None);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));
    QFile file(destination.filePath(QStringLiteral("doc.txt")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("new"));
}

void TestTransferPreflight::skipPlanMatchesRealRun()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("keep.txt")), QByteArray("source"));
    writeFile(destination.filePath(QStringLiteral("keep.txt")), QByteArray("destination"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("keep.txt")))};
    const QString before = treeDigest(destination.path());

    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictSkipAll,
           Destination::Filesystem::None, &plan);
    QCOMPARE(plan.size(), 1);
    QCOMPARE(plan.first().action, FileOps::PlanItem::Action::Skip);
    QCOMPARE(treeDigest(destination.path()), before);

    const FileOps::Result real
        = realRun(items, destination.path(), FileOps::ConflictSkipAll,
                  Destination::Filesystem::None);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));
    QCOMPARE(treeDigest(destination.path()), before);
}

void TestTransferPreflight::dryRunDoesNotCreateMissingDestination()
{
    QTemporaryDir source;
    QVERIFY(source.isValid());
    writeFile(source.filePath(QStringLiteral("a.txt")), QByteArray("a"));
    const QString missing = source.path() + QStringLiteral("/not-a-folder");

    QVector<FileOps::PlanItem> plan;
    dryRun({itemFor(source.filePath(QStringLiteral("a.txt")))}, missing,
           FileOps::ConflictKeepBothAll, Destination::Filesystem::None, &plan);
    QVERIFY(!QFileInfo::exists(missing));
    QVERIFY(plan.isEmpty()); // nothing could be planned into a missing folder
}

void TestTransferPreflight::fat32RejectsForbiddenName()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("bad:name.txt")), QByteArray("x"));
    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("bad:name.txt")))};

    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::Fat32, &plan);
    QCOMPARE(plan.size(), 1);
    QCOMPARE(plan.first().action, FileOps::PlanItem::Action::Reject);
    QVERIFY(!plan.first().reason.isEmpty());
    QVERIFY(!QFileInfo::exists(destination.filePath(QStringLiteral("bad:name.txt"))));

    // The real job with the same declared filesystem refuses the same item.
    const FileOps::Result real = realRun(items, destination.path(),
                                        FileOps::ConflictReplaceAll,
                                        Destination::Filesystem::Fat32);
    QVERIFY(!QFileInfo::exists(destination.filePath(QStringLiteral("bad:name.txt"))));
    QVERIFY(!real.notes.isEmpty());

    // On a filesystem that allows the character the real copy works normally.
    const FileOps::Result ext4
        = realRun(items, destination.path(), FileOps::ConflictReplaceAll,
                  Destination::Filesystem::Ext4);
    QVERIFY2(ext4.failed.isEmpty(), qPrintable(ext4.error));
    QVERIFY(QFileInfo::exists(destination.filePath(QStringLiteral("bad:name.txt"))));
}

void TestTransferPreflight::fat32WarningsStillCopy()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("notes.txt")), QByteArray("notes"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("notes.txt")))};

    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::Fat32, &plan);
    QCOMPARE(plan.size(), 1);
    QCOMPARE(plan.first().action, FileOps::PlanItem::Action::Create);
    QVERIFY(!plan.first().problems.isEmpty());
    QVERIFY(Destination::hasWarning(plan.first().problems));
    QVERIFY(!QFileInfo::exists(destination.filePath(QStringLiteral("notes.txt"))));

    const FileOps::Result real = realRun(items, destination.path(),
                                        FileOps::ConflictReplaceAll,
                                        Destination::Filesystem::Fat32);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));
    QVERIFY(QFileInfo::exists(destination.filePath(QStringLiteral("notes.txt"))));
    QVERIFY(!real.notes.isEmpty()); // the loss was reported, not hidden
}

void TestTransferPreflight::caseCollisionDependsOnDeclaredFilesystem()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("report.txt")), QByteArray("new"));
    writeFile(destination.filePath(QStringLiteral("Report.txt")), QByteArray("old"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("report.txt")))};

    QVector<FileOps::PlanItem> fat;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::Fat32, &fat);
    QCOMPARE(fat.first().action, FileOps::PlanItem::Action::Reject);

    QVector<FileOps::PlanItem> apfs;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::Apfs, &apfs);
    QCOMPARE(apfs.first().action, FileOps::PlanItem::Action::Reject);

    QVector<FileOps::PlanItem> ext4;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::Ext4, &ext4);
    QCOMPARE(ext4.first().action, FileOps::PlanItem::Action::Create);

    // The real job with ext4 declared creates the second, differently-cased name.
    const FileOps::Result real
        = realRun(items, destination.path(), FileOps::ConflictReplaceAll,
                  Destination::Filesystem::Ext4);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));
    QVERIFY(QFileInfo::exists(destination.filePath(QStringLiteral("report.txt"))));
    QVERIFY(QFileInfo::exists(destination.filePath(QStringLiteral("Report.txt"))));
}

void TestTransferPreflight::sameLeafNamesRefusedBeforeWriting()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    QVERIFY(QDir(source.path()).mkpath(QStringLiteral("a")));
    QVERIFY(QDir(source.path()).mkpath(QStringLiteral("b")));
    writeFile(source.filePath(QStringLiteral("a/photo.jpg")), QByteArray("first"));
    writeFile(source.filePath(QStringLiteral("b/photo.jpg")), QByteArray("second"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("a/photo.jpg"))),
        itemFor(source.filePath(QStringLiteral("b/photo.jpg")))};

    // Two sources with one leaf name cannot be started by the real job, so
    // the preview also reports nothing and writes nothing instead of inventing
    // an order the real job would not follow.
    const QString before = treeDigest(destination.path());
    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictReplaceAll,
           Destination::Filesystem::None, &plan);
    QVERIFY(plan.isEmpty());
    QCOMPARE(treeDigest(destination.path()), before);

    const FileOps::Result real
        = realRun(items, destination.path(), FileOps::ConflictReplaceAll,
                  Destination::Filesystem::None);
    QVERIFY(!real.error.isEmpty());
    QCOMPARE(treeDigest(destination.path()), before);
}

void TestTransferPreflight::movePlanMatchesRealMove()
{
    QTemporaryDir source;
    QTemporaryDir destination;
    QVERIFY(source.isValid() && destination.isValid());
    writeFile(source.filePath(QStringLiteral("one.txt")), QByteArray("moving"));
    writeFile(destination.filePath(QStringLiteral("one.txt")), QByteArray("old"));

    const QVector<FileOps::CopyItem> items{
        itemFor(source.filePath(QStringLiteral("one.txt")))};

    // A move is previewed with the same planning code as the real move, and
    // the dry run may not even remove the source.
    QVector<FileOps::PlanItem> plan;
    dryRun(items, destination.path(), FileOps::ConflictKeepBothAll,
           Destination::Filesystem::None, &plan, true);
    QCOMPARE(plan.size(), 1);
    QCOMPARE(plan.first().action, FileOps::PlanItem::Action::KeepBoth);
    QVERIFY(QFileInfo::exists(source.filePath(QStringLiteral("one.txt"))));
    QVERIFY(!QFileInfo::exists(destination.filePath(plan.first().name)));

    const FileOps::Result real = realRun(
        items, destination.path(), FileOps::ConflictKeepBothAll,
        Destination::Filesystem::None, true);
    QVERIFY2(real.failed.isEmpty(), qPrintable(real.error));

    // The move happened, and the name it used is exactly the planned one.
    QVERIFY(!QFileInfo::exists(source.filePath(QStringLiteral("one.txt"))));
    QVERIFY(QFileInfo::exists(destination.filePath(plan.first().name)));
    QCOMPARE(plan.first().name, QStringLiteral("one (2).txt"));
    QFile moved(destination.filePath(plan.first().name));
    QVERIFY(moved.open(QIODevice::ReadOnly));
    QCOMPARE(moved.readAll(), QByteArray("moving"));
}

QTEST_MAIN(TestTransferPreflight)
#include "test_transferpreflight.moc"
