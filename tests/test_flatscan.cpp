#include <QtTest/QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "flatscan.h"
#include "rawname.h"

class TestFlatScan : public QObject
{
    Q_OBJECT
private slots:
    void listsNestedEntriesWithRelativeNames();
    void hidesHiddenEntriesUnlessRequested();
    void rejectsNonFolderRoots();
    void stopsWhenCancelled();
    void listsNamesThatAreNotUtf8();
#if defined(Q_OS_UNIX)
    void unreadableFolderIsReported();
#endif
};

static void writeFile(const QString &path, const QByteArray &data = QByteArray("x"))
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(data), data.size());
    file.close();
}

void TestFlatScan::listsNestedEntriesWithRelativeNames()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/sub/deep")));
    writeFile(tmp.path() + QStringLiteral("/root.txt"), QByteArray("root"));
    writeFile(tmp.path() + QStringLiteral("/sub/nested.txt"), QByteArray("nested"));
    writeFile(tmp.path() + QStringLiteral("/sub/deep/last.txt"), QByteArray("last"));

    QString error;
    const QVector<Entry> entries = FlatScan::scanLocal(tmp.path(), false, &error);
    QVERIFY(error.isEmpty());

    QStringList names;
    for (const Entry &entry : entries)
        names.append(entry.name);
    names.sort();

    QVERIFY(names.contains(QStringLiteral("root.txt")));
    QVERIFY(names.contains(QStringLiteral("sub")));
    QVERIFY(names.contains(QStringLiteral("sub/nested.txt")));
    QVERIFY(names.contains(QStringLiteral("sub/deep/last.txt")));

    for (const Entry &entry : entries) {
        if (entry.name == QStringLiteral("sub/nested.txt")) {
            QCOMPARE(entry.size, 6);
            QCOMPARE(entry.isDir, false);
        }
        if (entry.name == QStringLiteral("sub"))
            QCOMPARE(entry.isDir, true);
    }
}

void TestFlatScan::hidesHiddenEntriesUnlessRequested()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    writeFile(tmp.path() + QStringLiteral("/visible.txt"));

    // "Hidden" is the platform's own idea of it: a leading dot on Unix, the
    // hidden file attribute on Windows. QDir::Hidden follows the filesystem, so
    // the test has to make a hidden file the way the filesystem understands it.
#ifdef Q_OS_WIN
    const QString hiddenPath = tmp.path() + QStringLiteral("/hidden.txt");
    writeFile(hiddenPath);
    QVERIFY(SetFileAttributesW(
        reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(hiddenPath).utf16()),
        FILE_ATTRIBUTE_HIDDEN));
#else
    const QString hiddenPath = tmp.path() + QStringLiteral("/.hidden.txt");
    writeFile(hiddenPath);
#endif
    const QString hiddenName = QFileInfo(hiddenPath).fileName();

    const QVector<Entry> hiddenOff = FlatScan::scanLocal(tmp.path(), false);
    QStringList names;
    for (const Entry &entry : hiddenOff)
        names.append(entry.name);
    QVERIFY(names.contains(QStringLiteral("visible.txt")));
    QVERIFY(!names.contains(hiddenName));

    const QVector<Entry> hiddenOn = FlatScan::scanLocal(tmp.path(), true);
    names.clear();
    for (const Entry &entry : hiddenOn)
        names.append(entry.name);
    QVERIFY(names.contains(hiddenName));
}

void TestFlatScan::rejectsNonFolderRoots()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + QStringLiteral("/file.txt");
    writeFile(path);

    QString error;
    const QVector<Entry> entries = FlatScan::scanLocal(path, false, &error);
    QVERIFY(entries.isEmpty());
    QVERIFY(!error.isEmpty());
}

// A filename is a byte string on Unix, and not every byte string is UTF-8.
// Flat View walks with raw reads so the row is shown with its escaped name and
// keeps the exact relative bytes, like the ordinary folder view.
// A scan that belongs to a folder the window already left must stop and give
// nothing back: a partial tree would look like a listing.
void TestFlatScan::stopsWhenCancelled()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (int i = 0; i < 8; ++i)
        writeFile(tmp.path() + QStringLiteral("/file%1.txt").arg(i));

    int checks = 0;
    const QVector<Entry> entries = FlatScan::scanLocal(
        tmp.path(), false, nullptr, 20000, [&checks]() { return ++checks >= 2; });
    QVERIFY(checks >= 2);
    QVERIFY2(entries.isEmpty(), "a stopped scan must not look like a listing");
}

void TestFlatScan::listsNamesThatAreNotUtf8()
{
#if defined(Q_OS_UNIX)
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QByteArray root = QFile::encodeName(tmp.path());
    const QByteArray sub = root + "/sub";
    QCOMPARE(::mkdir(sub.constData(), 0755), 0);

    const QByteArray rawLeaf = QByteArrayLiteral("raw-\xff.txt");
    const QByteArray rawPath = sub + '/' + rawLeaf;
    const int fd = ::open(rawPath.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(fd, "data", 4), 4);
    ::close(fd);
    writeFile(tmp.path() + QStringLiteral("/plain.txt"), QByteArray("plain"));
    writeFile(tmp.path() + QStringLiteral("/sub/normal.txt"), QByteArray("normal"));

    QString error;
    const QVector<Entry> entries = FlatScan::scanLocal(tmp.path(), false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QStringList names;
    for (const Entry &entry : entries)
        names.append(entry.name);
    QVERIFY2(names.contains(QStringLiteral("plain.txt")), qPrintable(names.join(QStringLiteral(", "))));
    QVERIFY2(names.contains(QStringLiteral("sub")), qPrintable(names.join(QStringLiteral(", "))));
    QVERIFY2(names.contains(QStringLiteral("sub/normal.txt")),
             qPrintable(names.join(QStringLiteral(", "))));
    QVERIFY2(names.contains(QStringLiteral("sub/raw-\\xFF.txt")),
             qPrintable(names.join(QStringLiteral(", "))));
    QVERIFY2(!names.contains(QFile::decodeName(QByteArrayLiteral("sub/raw-\xff.txt"))),
             "the row was shown with the replacement character");

    bool found = false;
    for (const Entry &entry : entries) {
        if (entry.name == QStringLiteral("plain.txt")
            || entry.name == QStringLiteral("sub/normal.txt")) {
            QVERIFY(entry.rawName.isEmpty());
        }
        if (entry.name != QStringLiteral("sub/raw-\\xFF.txt"))
            continue;
        found = true;
        QCOMPARE(entry.rawName, QByteArrayLiteral("sub/raw-\xff.txt"));
        QVERIFY(!entry.isDir);
        QCOMPARE(entry.size, 4);
        const QByteArray reachable = RawName::path(root, entry.rawName);
        QVERIFY2(::access(reachable.constData(), F_OK) == 0,
                 "the raw relative path does not reach the file");
    }
    QVERIFY2(found, "Flat View dropped the name that is not valid UTF-8");

    ::unlink(rawPath.constData());
#else
    QSKIP("Windows has no byte-only file names");
#endif
}

#if defined(Q_OS_UNIX)
void TestFlatScan::unreadableFolderIsReported()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path() + QStringLiteral("/unreadable");
    QVERIFY(QDir().mkpath(root));
    QFile file(root + QStringLiteral("/x.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write("x"), 1);
    file.close();

    QVERIFY(::chmod(root.toUtf8().constData(), 0000) == 0);
    QDir probe(root);
    if (!probe.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty()) {
        QVERIFY(::chmod(root.toUtf8().constData(), 0755) == 0);
        QSKIP("this user can read a folder with no read bits (root)");
    }
    QString error;
    const QVector<Entry> entries = FlatScan::scanLocal(root, false, &error);
    QVERIFY(::chmod(root.toUtf8().constData(), 0755) == 0);
    QVERIFY(entries.isEmpty());
    QVERIFY(!error.isEmpty());
}
#endif

QTEST_MAIN(TestFlatScan)
#include "test_flatscan.moc"
