#include "destinationrules.h"

#include <QtTest>
#include <QString>

namespace {

using Destination::Context;
using Destination::Filesystem;
using Destination::Problem;
using Destination::Severity;

Context contextFor(Filesystem filesystem)
{
    Context context;
    context.filesystem = filesystem;
    context.destinationPath = QString(); // the full path is just the name here
    context.fileSize = 1024;
    context.hasPermissions = false;
    context.hasTimestamp = false;
    return context;
}

bool hasErrorFor(Filesystem filesystem, const QString &name, qint64 size = 1024)
{
    Context context = contextFor(filesystem);
    context.fileSize = size;
    return Destination::hasError(Destination::check(context, name));
}

} // namespace

class TestDestinationRules : public QObject
{
    Q_OBJECT

private slots:
    void noneChecksNothing();
    void fat32SizeLimit();
    void exFatAndOthersSizeLimits();
    void fat32NameLength();
    void ext4AndApfsByteNameLength();
    void pathLengths();
    void forbiddenCharacters();
    void backslashIsOnlyForbiddenWhereTheFilesystemForbidsIt();
    void reservedDeviceNames();
    void trailingDotOrSpace();
    void caseInsensitiveSiblings();
    void metadataLossWarnings();
    void labelAndCaseInsensitivity();
};

void TestDestinationRules::noneChecksNothing()
{
    const QVector<Problem> problems
        = Destination::check(contextFor(Filesystem::None), QStringLiteral("a:b"));
    QVERIFY(problems.isEmpty());
}

void TestDestinationRules::fat32SizeLimit()
{
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("big.bin"),
                        Q_INT64_C(0x100000000))); // 4 GiB
    QVERIFY(!hasErrorFor(Filesystem::Fat32, QStringLiteral("ok.bin"),
                         Q_INT64_C(0xFFFFFFFF))); // 4 GiB - 1
}

void TestDestinationRules::exFatAndOthersSizeLimits()
{
    QVERIFY(!hasErrorFor(Filesystem::ExFat, QStringLiteral("big.bin"),
                         Q_INT64_C(1) << 40)); // 1 TiB
    QVERIFY(!hasErrorFor(Filesystem::Ntfs, QStringLiteral("big.bin"), Q_INT64_C(1) << 40));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QStringLiteral("big.bin"), Q_INT64_C(1) << 40));
    QVERIFY(!hasErrorFor(Filesystem::HfsPlus, QStringLiteral("big.bin"), Q_INT64_C(1) << 40));
    QVERIFY(!hasErrorFor(Filesystem::Apfs, QStringLiteral("big.bin"), Q_INT64_C(1) << 40));
}

void TestDestinationRules::fat32NameLength()
{
    QVERIFY(!hasErrorFor(Filesystem::Fat32, QString(255, QLatin1Char('a'))));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QString(256, QLatin1Char('a'))));
}

void TestDestinationRules::ext4AndApfsByteNameLength()
{
    // 130 × 'é' is 260 UTF-8 bytes but only 130 UTF-16 units.
    const QString multibyte(130, QChar(0x00E9));
    QVERIFY(!hasErrorFor(Filesystem::Fat32, multibyte));
    QVERIFY(hasErrorFor(Filesystem::Ext4, multibyte));
    QVERIFY(hasErrorFor(Filesystem::Apfs, multibyte));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QString(127, QChar(0x00E9))));
}

void TestDestinationRules::pathLengths()
{
    Context context = contextFor(Filesystem::Fat32);
    context.destinationPath = QString(230, QLatin1Char('d'));
    QVERIFY(Destination::hasError(
        Destination::check(context, QString(31, QLatin1Char('n'))))); // 262 > 260

    Context roomy = contextFor(Filesystem::Fat32);
    roomy.destinationPath = QString(200, QLatin1Char('d'));
    QVERIFY(!Destination::hasError(
        Destination::check(roomy, QString(30, QLatin1Char('n'))))); // 231

    Context ext4 = contextFor(Filesystem::Ext4);
    ext4.destinationPath = QString(5000, QLatin1Char('d'));
    QVERIFY(Destination::hasError(
        Destination::check(ext4, QStringLiteral("a.txt"))));
}

void TestDestinationRules::forbiddenCharacters()
{
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("a:b.txt")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("a?b.txt")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("a|b.txt")));
    QVERIFY(hasErrorFor(Filesystem::ExFat, QStringLiteral("a*b.txt")));
    QVERIFY(hasErrorFor(Filesystem::Ntfs, QStringLiteral("a<b.txt")));
    QVERIFY(hasErrorFor(Filesystem::HfsPlus, QStringLiteral("a:b.txt")));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QStringLiteral("a:b.txt")));
    QVERIFY(!hasErrorFor(Filesystem::Apfs, QStringLiteral("a:b|c?.txt")));
    QVERIFY(hasErrorFor(Filesystem::Ext4, QStringLiteral("a/b.txt")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("a\tb.txt")));
}

void TestDestinationRules::backslashIsOnlyForbiddenWhereTheFilesystemForbidsIt()
{
    const QString name = QStringLiteral("a\\b.txt");
    QVERIFY(hasErrorFor(Filesystem::Fat32, name));
    QVERIFY(hasErrorFor(Filesystem::ExFat, name));
    QVERIFY(hasErrorFor(Filesystem::Ntfs, name));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, name));
    QVERIFY(!hasErrorFor(Filesystem::HfsPlus, name));
    QVERIFY(!hasErrorFor(Filesystem::Apfs, name));
}

void TestDestinationRules::reservedDeviceNames()
{
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("CON")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("con.txt")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("COM1.log")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral(" LPT9.txt")));
    QVERIFY(!hasErrorFor(Filesystem::Fat32, QStringLiteral("console.txt")));
    QVERIFY(hasErrorFor(Filesystem::Ntfs, QStringLiteral("NUL")));
    QVERIFY(hasErrorFor(Filesystem::ExFat, QStringLiteral("aux")));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QStringLiteral("CON")));
    QVERIFY(!hasErrorFor(Filesystem::HfsPlus, QStringLiteral("PRN.txt")));
}

void TestDestinationRules::trailingDotOrSpace()
{
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("note.")));
    QVERIFY(hasErrorFor(Filesystem::Fat32, QStringLiteral("note ")));
    QVERIFY(hasErrorFor(Filesystem::Ntfs, QStringLiteral("note.")));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QStringLiteral("note.")));
    QVERIFY(!hasErrorFor(Filesystem::Ext4, QStringLiteral("note ")));
    QVERIFY(!hasErrorFor(Filesystem::Apfs, QStringLiteral("note.")));
    QVERIFY(!hasErrorFor(Filesystem::HfsPlus, QStringLiteral("note.")));
}

void TestDestinationRules::caseInsensitiveSiblings()
{
    Context fat32 = contextFor(Filesystem::Fat32);
    fat32.siblings.add(QStringLiteral("Report.txt"));
    QVERIFY(Destination::hasError(
        Destination::check(fat32, QStringLiteral("report.txt"))));

    // The same name is an ordinary conflict, not a case collision.
    QVERIFY(!Destination::hasError(
        Destination::check(fat32, QStringLiteral("Report.txt"))));

    Context ext4 = contextFor(Filesystem::Ext4);
    ext4.siblings.add(QStringLiteral("Report.txt"));
    QVERIFY(!Destination::hasError(
        Destination::check(ext4, QStringLiteral("report.txt"))));

    Context apfs = contextFor(Filesystem::Apfs);
    apfs.siblings.add(QStringLiteral("Report.txt"));
    QVERIFY(Destination::hasError(
        Destination::check(apfs, QStringLiteral("report.txt"))));
}

void TestDestinationRules::metadataLossWarnings()
{
    Context fat32 = contextFor(Filesystem::Fat32);
    fat32.hasPermissions = true;
    fat32.hasTimestamp = true;
    const QVector<Problem> fatProblems
        = Destination::check(fat32, QStringLiteral("notes.txt"));
    QVERIFY(!Destination::hasError(fatProblems));
    QCOMPARE(int(fatProblems.size()), 2); // permissions + 2-second timestamp
    QVERIFY(Destination::hasWarning(fatProblems));
    QCOMPARE(fatProblems.first().severity, Severity::Warning);

    Context exfat = contextFor(Filesystem::ExFat);
    exfat.hasPermissions = true;
    QVERIFY(Destination::hasWarning(Destination::check(exfat, QStringLiteral("a.txt"))));

    Context ntfs = contextFor(Filesystem::Ntfs);
    ntfs.hasPermissions = true;
    QVERIFY(Destination::hasWarning(Destination::check(ntfs, QStringLiteral("a.txt"))));

    Context hfs = contextFor(Filesystem::HfsPlus);
    hfs.hasTimestamp = true;
    QVERIFY(Destination::hasWarning(Destination::check(hfs, QStringLiteral("a.txt"))));

    Context ext4 = contextFor(Filesystem::Ext4);
    ext4.hasPermissions = true;
    ext4.hasTimestamp = true;
    QVERIFY(Destination::check(ext4, QStringLiteral("a.txt")).isEmpty());

    Context apfs = contextFor(Filesystem::Apfs);
    apfs.hasPermissions = true;
    apfs.hasTimestamp = true;
    QVERIFY(Destination::check(apfs, QStringLiteral("a.txt")).isEmpty());
}

void TestDestinationRules::labelAndCaseInsensitivity()
{
    QCOMPARE(Destination::label(Filesystem::Fat32), QStringLiteral("FAT32"));
    QCOMPARE(Destination::label(Filesystem::ExFat), QStringLiteral("exFAT"));
    QCOMPARE(Destination::label(Filesystem::Ntfs), QStringLiteral("NTFS"));
    QCOMPARE(Destination::label(Filesystem::Ext4), QStringLiteral("ext4"));
    QCOMPARE(Destination::label(Filesystem::HfsPlus), QStringLiteral("HFS+"));
    QCOMPARE(Destination::label(Filesystem::Apfs), QStringLiteral("APFS"));

    QVERIFY(Destination::caseInsensitive(Filesystem::Fat32));
    QVERIFY(Destination::caseInsensitive(Filesystem::Ntfs));
    QVERIFY(Destination::caseInsensitive(Filesystem::Apfs));
    QVERIFY(!Destination::caseInsensitive(Filesystem::Ext4));
    QCOMPARE(Destination::maxFileSize(Filesystem::Fat32), Q_INT64_C(0xFFFFFFFF));
}

QTEST_MAIN(TestDestinationRules)
#include "test_destinationrules.moc"
