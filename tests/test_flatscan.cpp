#include <QtTest/QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

#include "flatscan.h"

class TestFlatScan : public QObject
{
    Q_OBJECT
private slots:
    void listsNestedEntriesWithRelativeNames();
    void hidesHiddenEntriesUnlessRequested();
    void rejectsNonFolderRoots();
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
