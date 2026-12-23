#include <QtTest/QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>

#include "foldercompare.h"
#include "rawname.h"
#include "testplatform.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

class TestFolderCompare : public QObject
{
    Q_OBJECT
private slots:
    void identicalTrees();
    void onlyLeftAndRight();
    void sizeChanged();
    void contentChanged();
    void cancel();
    void nestedDirectories();
    void typeChanged();
    void emptyTrees();
    void countsAndBytes();
    void hiddenExcluded();
    void relativeLinksCompareEqual();
    void brokenLinksCompareByText();
    void unreadableSubtreeIsIncomplete();
    void namesThatAreNotUtf8CompareByTheirBytes();
};

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
    f.close();
}

void TestFolderCompare::identicalTrees()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/a.txt"), QByteArray("hello"));
    writeFile(right.path() + QStringLiteral("/a.txt"), QByteArray("hello"));

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QVERIFY(r.error.isEmpty());
    QVERIFY(!r.cancelled);
    QCOMPARE(r.items.size(), 0);
}

void TestFolderCompare::onlyLeftAndRight()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/leftonly.txt"), QByteArray("x"));
    writeFile(right.path() + QStringLiteral("/rightonly.txt"), QByteArray("y"));

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QCOMPARE(r.items.size(), 2);
    bool sawLeft = false, sawRight = false;
    for (const FolderCompare::Item &it : r.items) {
        if (it.kind == FolderCompare::Difference::OnlyLeft) sawLeft = true;
        if (it.kind == FolderCompare::Difference::OnlyRight) sawRight = true;
    }
    QVERIFY(sawLeft);
    QVERIFY(sawRight);
}

void TestFolderCompare::sizeChanged()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/f.txt"), QByteArray("short"));
    writeFile(right.path() + QStringLiteral("/f.txt"), QByteArray("a bit longer"));

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QCOMPARE(r.items.size(), 1);
    QCOMPARE(r.items.first().kind, FolderCompare::Difference::SizeChanged);
}

void TestFolderCompare::contentChanged()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/f.txt"), QByteArray("aaaa"));
    writeFile(right.path() + QStringLiteral("/f.txt"), QByteArray("bbbb"));

    FolderCompare::Options opts;
    opts.compareContents = true;
    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), opts);
    // sizes equal (4 == 4), so content hash differs -> ContentChanged
    QCOMPARE(r.items.size(), 1);
    QCOMPARE(r.items.first().kind, FolderCompare::Difference::ContentChanged);
}

void TestFolderCompare::cancel()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    for (int i = 0; i < 50; ++i)
        writeFile(left.path() + QStringLiteral("/f%1.txt").arg(i), QByteArray(1024, 'a'));

    std::atomic_bool cancelFlag{false};
    // cancel immediately
    cancelFlag.store(true);
    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {}, &cancelFlag);
    QVERIFY(r.cancelled);
}

void TestFolderCompare::nestedDirectories()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    QDir(left.path()).mkpath(QStringLiteral("sub"));
    QDir(right.path()).mkpath(QStringLiteral("sub"));
    writeFile(left.path() + QStringLiteral("/sub/f.txt"), QByteArray("x"));
    writeFile(right.path() + QStringLiteral("/sub/f.txt"), QByteArray("x"));

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.items.size(), 0);
}

void TestFolderCompare::typeChanged()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/x"), QByteArray("data"));
    QDir(right.path()).mkpath(QStringLiteral("x"));

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QCOMPARE(r.items.size(), 1);
    QCOMPARE(r.items.first().kind, FolderCompare::Difference::TypeChanged);
}

void TestFolderCompare::emptyTrees()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QVERIFY(r.error.isEmpty());
    QVERIFY(!r.cancelled);
    QCOMPARE(r.items.size(), 0);
    QCOMPARE(r.filesCompared, 0);
    QCOMPARE(r.directoriesCompared, 0);
}

void TestFolderCompare::countsAndBytes()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/a.txt"), QByteArray("hello"));
    writeFile(right.path() + QStringLiteral("/a.txt"), QByteArray("hello"));

    FolderCompare::Options opts;
    opts.compareContents = true;
    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), opts);
    QCOMPARE(r.filesCompared, 1);
    QVERIFY(r.bytesHashed > 0);
    QCOMPARE(r.items.size(), 0);
}

void TestFolderCompare::hiddenExcluded()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    writeFile(left.path() + QStringLiteral("/.hidden"), QByteArray("x"));
    writeFile(right.path() + QStringLiteral("/.hidden"), QByteArray("y"));
    QVERIFY(TestPlatform::markHidden(left.path() + QStringLiteral("/.hidden")));
    QVERIFY(TestPlatform::markHidden(right.path() + QStringLiteral("/.hidden")));

    FolderCompare::Options opts;
    opts.includeHidden = false;
    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), opts);
    QVERIFY(r.error.isEmpty());
    QCOMPARE(r.items.size(), 0);
}

void TestFolderCompare::relativeLinksCompareEqual()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    for (const QString &root : {left.path(), right.path()}) {
        QVERIFY(QDir(root).mkpath(QStringLiteral("sub")));
        writeFile(root + QStringLiteral("/sub/item"), QByteArray("same"));
        // The same relative link text under two different roots is the same
        // link, even though its absolute target differs.
        QVERIFY(QFile::link(QStringLiteral("sub/item"), root + QStringLiteral("/link")));
    }

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QVERIFY(r.error.isEmpty());
    QVERIFY(!r.incomplete);
    QCOMPARE(r.items.size(), 0);
}

void TestFolderCompare::brokenLinksCompareByText()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    if (!TestPlatform::canCreateSymlinks(left.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
    for (const QString &root : {left.path(), right.path()})
        QVERIFY(QFile::link(QStringLiteral("sub/missing"), root + QStringLiteral("/link")));

    FolderCompare::Result same = FolderCompare::run(left.path(), right.path(), {});
    QCOMPARE(same.items.size(), 0);

    QFile::remove(right.path() + QStringLiteral("/link"));
    QVERIFY(QFile::link(QStringLiteral("sub/other"), right.path() + QStringLiteral("/link")));
    FolderCompare::Result different = FolderCompare::run(left.path(), right.path(), {});
    QCOMPARE(different.items.size(), 1);
    QCOMPARE(different.items.first().kind, FolderCompare::Difference::LinkChanged);
}

void TestFolderCompare::unreadableSubtreeIsIncomplete()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    QVERIFY(QDir(left.path()).mkpath(QStringLiteral("sub")));
    QVERIFY(QDir(right.path()).mkpath(QStringLiteral("sub")));
    writeFile(left.path() + QStringLiteral("/sub/only-left.txt"), QByteArray("x"));

    const QString unreadable = left.path() + QStringLiteral("/sub");
    QFile::setPermissions(unreadable, QFile::Permissions());
    if (QFileInfo(unreadable).isReadable()) {
        QFile::setPermissions(unreadable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QSKIP("This user can read a mode-000 folder (running as root), so the incomplete "
              "path cannot be exercised here.");
    }

    FolderCompare::Result r = FolderCompare::run(left.path(), right.path(), {});
    QFile::setPermissions(unreadable, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

    QVERIFY(r.incomplete);
    QVERIFY(!r.unreadable.isEmpty());
    QVERIFY(r.unreadable.first().contains(QStringLiteral("left")));
    // The hidden file inside must not be reported as a match-worthy result.
    QCOMPARE(r.items.size(), 0);
}

// Folder Compare walks both trees with the shared raw walker, so a name that
// is not valid UTF-8 is compared, hashed if needed, and its result carries the
// exact relative bytes that open the file.
void TestFolderCompare::namesThatAreNotUtf8CompareByTheirBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    const QByteArray rawLeaf = QByteArrayLiteral("raw-\xff.txt");
    QByteArray rawLeft;
    QByteArray rawRight;
    for (int side = 0; side < 2; ++side) {
        const QString root = side == 0 ? left.path() : right.path();
        writeFile(root + QStringLiteral("/plain.txt"), QByteArray("plain"));
        const QByteArray raw = QFile::encodeName(root) + '/' + rawLeaf;
        const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0)
            QSKIP("this filesystem does not accept a name that is not valid UTF-8");
        QCOMPARE(::write(fd, "same body", 9), 9);
        ::close(fd);
        (side == 0 ? rawLeft : rawRight) = raw;
    }

    FolderCompare::Options options;
    options.compareContents = true;
    FolderCompare::Result same = FolderCompare::run(left.path(), right.path(), options);
    QVERIFY2(same.error.isEmpty(), qPrintable(same.error));
    QVERIFY(!same.incomplete);
    QCOMPARE(same.items.size(), 0);
    QCOMPARE(same.filesCompared, 2);

    // Change the content behind the odd name on the right only. The size is the
    // same, so the content check has to open the raw path to see the difference.
    const int fd = ::open(rawRight.constData(), O_WRONLY | O_TRUNC, 0644);
    QVERIFY(fd >= 0);
    QCOMPARE(::write(fd, "otherbody", 9), 9);
    ::close(fd);

    FolderCompare::Result changed = FolderCompare::run(left.path(), right.path(), options);
    QVERIFY2(changed.error.isEmpty(), qPrintable(changed.error));
    QCOMPARE(changed.items.size(), 1);
    const FolderCompare::Item item = changed.items.first();
    QCOMPARE(item.kind, FolderCompare::Difference::ContentChanged);
    QCOMPARE(item.relativePath, QStringLiteral("raw-\\xFF.txt"));
    QCOMPARE(item.rawPath, rawLeaf);
    const QByteArray openable = RawName::path(QFile::encodeName(left.path()), item.rawPath);
    QVERIFY2(::access(openable.constData(), F_OK) == 0,
             "the compare result does not lead to the real file");

    ::unlink(rawLeft.constData());
    ::unlink(rawRight.constData());
#endif
}

QTEST_MAIN(TestFolderCompare)
#include "test_foldercompare.moc"
