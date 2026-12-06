#include "checksummanifest.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

class TestChecksumManifest : public QObject
{
    Q_OBJECT

private slots:
    void crc32KnownVectors();
    void crc32ChunkingMatchesWhole();
    void sfvRoundTrip();
    void sha256RoundTrip();
    void bsdSha256LineParsed();
    void tamperedAndMissingEntriesFail();
    void unsafeNamesAreRefused();
    void commentsAndBlankLinesAreSkipped();
    void buildSkipsFoldersAndLinks();
    void cancelStopsBothDirections();
};

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(data);
    file.close();
}

void TestChecksumManifest::crc32KnownVectors()
{
    QCOMPARE(ChecksumManifest::crc32(QByteArray()), quint32(0));
    QCOMPARE(ChecksumManifest::crc32(QByteArray("123456789")), quint32(0xCBF43926u));
    QCOMPARE(ChecksumManifest::crc32(QByteArray("abc")), quint32(0x352441C2u));
}

void TestChecksumManifest::crc32ChunkingMatchesWhole()
{
    const QByteArray data = QByteArray("the quick brown fox jumps over the lazy dog");
    quint32 value = 0;
    for (int i = 0; i < data.size(); i += 7)
        value = ChecksumManifest::crc32Update(value, data.mid(i, 7));
    QCOMPARE(value, ChecksumManifest::crc32(data));
}

void TestChecksumManifest::sfvRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("b.txt")), QByteArray("second"));
    writeFile(dir.filePath(QStringLiteral("a.txt")), QByteArray("first"));

    const QStringList files{dir.filePath(QStringLiteral("b.txt")),
                           dir.filePath(QStringLiteral("a.txt"))};
    const ChecksumManifest::BuildResult built
        = ChecksumManifest::build(files, ChecksumManifest::Format::Sfv);
    QCOMPARE(built.count, 2);
    QVERIFY(built.unreadable.isEmpty());
    QVERIFY(built.text.contains(QStringLiteral("a.txt ")));

    // Sorted by name, whatever order the selection was in.
    const QStringList lines = built.text.split(QLatin1Char('\n'));
    QVERIFY(lines.first().startsWith(QLatin1Char(';')));
    QVERIFY(lines.at(1).startsWith(QStringLiteral("a.txt ")));
    QVERIFY(lines.at(2).startsWith(QStringLiteral("b.txt ")));

    const ChecksumManifest::VerifyResult checked
        = ChecksumManifest::verify(dir.path(), built.text);
    QVERIFY(checked.error.isEmpty());
    QCOMPARE(checked.matched, 2);
    QCOMPARE(checked.failed, 0);
    QCOMPARE(checked.skipped, 0);
}

void TestChecksumManifest::sha256RoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("data.txt")), QByteArray("abc"));

    const ChecksumManifest::BuildResult built = ChecksumManifest::build(
        {dir.filePath(QStringLiteral("data.txt"))},
        ChecksumManifest::Format::Sha256);
    QCOMPARE(built.count, 1);
    QVERIFY(built.text.startsWith(
        QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  data.txt")));

    const ChecksumManifest::VerifyResult checked
        = ChecksumManifest::verify(dir.path(), built.text);
    QCOMPARE(checked.matched, 1);
    QCOMPARE(checked.failed, 0);
}

void TestChecksumManifest::bsdSha256LineParsed()
{
    ChecksumManifest::Entry entry;
    QVERIFY(ChecksumManifest::parseLine(
        QStringLiteral("SHA256 (notes.txt) = "
                       "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"),
        &entry));
    QCOMPARE(entry.name, QStringLiteral("notes.txt"));
    QCOMPARE(entry.format, ChecksumManifest::Format::Sha256);
    QCOMPARE(entry.digest,
             QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

void TestChecksumManifest::tamperedAndMissingEntriesFail()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("keep.txt")), QByteArray("keep"));
    writeFile(dir.filePath(QStringLiteral("edit.txt")), QByteArray("before"));

    const QString text = QStringLiteral("keep.txt 00000000\n"
                                       "edit.txt DEADBEEF\n"
                                       "gone.txt 00000000\n");

    const ChecksumManifest::VerifyResult checked
        = ChecksumManifest::verify(dir.path(), text);
    QCOMPARE(checked.matched, 0);
    QCOMPARE(checked.failed, 3);

    bool mismatch = false;
    bool missing = false;
    for (const ChecksumManifest::VerifyItem &item : checked.items) {
        if (item.state == ChecksumManifest::State::Mismatch)
            mismatch = true;
        if (item.state == ChecksumManifest::State::Missing)
            missing = true;
    }
    QVERIFY(mismatch);
    QVERIFY(missing);
}

void TestChecksumManifest::unsafeNamesAreRefused()
{
    ChecksumManifest::Entry entry;
    QVERIFY(!ChecksumManifest::parseLine(QStringLiteral("../outside.txt 00000000"), &entry));
    QVERIFY(!ChecksumManifest::parseLine(QStringLiteral("/etc/passwd 00000000"), &entry));
    QVERIFY(!ChecksumManifest::parseLine(QStringLiteral("sub/file.txt 00000000"), &entry));
    QVERIFY(!ChecksumManifest::parseLine(QStringLiteral("sub\\file.txt 00000000"), &entry));
    QVERIFY(!ChecksumManifest::parseLine(QStringLiteral(".. 00000000"), &entry));

    // A hostile manifest is reported, never followed out of the folder.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const ChecksumManifest::VerifyResult checked = ChecksumManifest::verify(
        dir.path(), QStringLiteral("../../etc/passwd 00000000\n"));
    QCOMPARE(checked.matched, 0);
    QCOMPARE(checked.failed, 0);
    QCOMPARE(checked.skipped, 1);
    QCOMPARE(checked.items.size(), 1);
    QCOMPARE(checked.items.first().state, ChecksumManifest::State::Unsupported);
}

void TestChecksumManifest::commentsAndBlankLinesAreSkipped()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("x.txt")), QByteArray("x"));
    const QString text = QStringLiteral("; generated by a tool\n"
                                       "# another comment\n"
                                       "\n"
                                       "x.txt FFFFFFFF\n");

    const ChecksumManifest::VerifyResult checked
        = ChecksumManifest::verify(dir.path(), text);
    QCOMPARE(checked.items.size(), 1);
    QCOMPARE(checked.skipped, 0);
    QCOMPARE(checked.failed, 1); // wrong checksum, but not a skip

    // Building an empty selection still produces a comment-only SFV file.
    const ChecksumManifest::BuildResult empty
        = ChecksumManifest::build({}, ChecksumManifest::Format::Sfv);
    QCOMPARE(empty.count, 0);
    QVERIFY(empty.text.startsWith(QLatin1Char(';')));
}

void TestChecksumManifest::buildSkipsFoldersAndLinks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("real.txt")), QByteArray("real"));
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("folder")));
#ifndef Q_OS_WIN
    QVERIFY(QFile::link(dir.filePath(QStringLiteral("real.txt")),
                        dir.filePath(QStringLiteral("link.txt"))));
#endif

    const ChecksumManifest::BuildResult built = ChecksumManifest::build(
        {dir.filePath(QStringLiteral("real.txt")),
         dir.filePath(QStringLiteral("folder")),
         dir.filePath(QStringLiteral("link.txt"))},
        ChecksumManifest::Format::Sfv);
    QCOMPARE(built.count, 1);
    QCOMPARE(built.unreadable.size(), 2);
    QVERIFY(built.text.contains(QStringLiteral("real.txt ")));
}

void TestChecksumManifest::cancelStopsBothDirections()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeFile(dir.filePath(QStringLiteral("a.txt")), QByteArray("a"));
    writeFile(dir.filePath(QStringLiteral("b.txt")), QByteArray("b"));

    const ChecksumManifest::BuildResult built = ChecksumManifest::build(
        {dir.filePath(QStringLiteral("a.txt")), dir.filePath(QStringLiteral("b.txt"))},
        ChecksumManifest::Format::Sfv, [] { return true; });
    QVERIFY(built.cancelled);
    QCOMPARE(built.count, 0);

    const QString text = QStringLiteral("a.txt 00000000\nb.txt 00000000\n");
    const ChecksumManifest::VerifyResult checked
        = ChecksumManifest::verify(dir.path(), text, [] { return true; });
    QVERIFY(checked.cancelled);
    QCOMPARE(checked.items.size(), 0);
}

QTEST_MAIN(TestChecksumManifest)
#include "test_checksummanifest.moc"
