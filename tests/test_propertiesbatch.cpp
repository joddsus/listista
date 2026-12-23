#include <QtTest/QtTest>

#include <QDir>
#include <QFile>

#include "propertiesbatch.h"
#include "testplatform.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

class TestPropertiesBatch : public QObject
{
    Q_OBJECT
private slots:
    void summarizesFilesAndFolders();
    void reportsMultipleFolders();
    void appliesToSelectionOnly();
    void appliesRecursively();
    void preservesPartiallyChangedBits();
    void appliesOnlyChangedFieldsRecursively();
    void appliesRecursivelyToANameThatIsNotUtf8();
};

namespace {

QString writeFile(const QString &dir, const QString &name, const QByteArray &contents)
{
    const QString path = QDir(dir).filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(contents);
    file.close();
    return path;
}

void setPermissions(const QString &path, QFile::Permissions permissions)
{
    QFile file(path);
    file.setPermissions(permissions);
}

} // namespace

void TestPropertiesBatch::summarizesFilesAndFolders()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString top = writeFile(dir.path(), QStringLiteral("a.txt"), QByteArray("abc"));
    QVERIFY(!top.isEmpty());
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("sub")));
    const QString inner = writeFile(dir.path() + QStringLiteral("/sub"),
                                    QStringLiteral("b.txt"), QByteArray("12345"));
    QVERIFY(!inner.isEmpty());

    const PropertiesBatch::Summary summary =
        PropertiesBatch::summarize({top, dir.path() + QStringLiteral("/sub")});
    QCOMPARE(summary.files, 1);
    QCOMPARE(summary.folders, 1);
    QCOMPARE(summary.totalSize, qint64(3));
    QCOMPARE(summary.location, QDir(dir.path()).absolutePath());
}

void TestPropertiesBatch::reportsMultipleFolders()
{
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(first.isValid());
    QVERIFY(second.isValid());
    const QString a = writeFile(first.path(), QStringLiteral("a"), QByteArray("a"));
    const QString b = writeFile(second.path(), QStringLiteral("b"), QByteArray("b"));
    QVERIFY(!a.isEmpty());
    QVERIFY(!b.isEmpty());

    const PropertiesBatch::Summary summary = PropertiesBatch::summarize({a, b});
    QCOMPARE(summary.files, 2);
    QCOMPARE(summary.folders, 0);
    QCOMPARE(summary.totalSize, qint64(2));
    QVERIFY(summary.location.isEmpty());
}

void TestPropertiesBatch::appliesToSelectionOnly()
{
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a permission change to round-trip.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString top = writeFile(dir.path(), QStringLiteral("top"), QByteArray("top"));
    QVERIFY(!top.isEmpty());
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("sub")));
    const QString inner = writeFile(dir.path() + QStringLiteral("/sub"),
                                    QStringLiteral("inner"), QByteArray("inner"));
    QVERIFY(!inner.isEmpty());
    setPermissions(top, QFile::ReadOwner | QFile::WriteOwner);
    setPermissions(inner, QFile::ReadOwner | QFile::WriteOwner);

    PropertiesBatch::Change change;
    change.set = QFile::ReadOwner;
    change.clear = QFile::WriteOwner;
    const QStringList failures = PropertiesBatch::apply({top}, change, false);
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));

    QVERIFY(QFileInfo(top).permissions() & QFile::ReadOwner);
    QVERIFY(!(QFileInfo(top).permissions() & QFile::WriteOwner));
    // The nested file was not selected, so it keeps its write bit.
    QVERIFY(QFileInfo(inner).permissions() & QFile::WriteOwner);
}

void TestPropertiesBatch::appliesRecursively()
{
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a permission change to round-trip.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("sub/deeper")));
    const QString inner = writeFile(dir.path() + QStringLiteral("/sub/deeper"),
                                    QStringLiteral("inner"), QByteArray("inner"));
    QVERIFY(!inner.isEmpty());
    const QString top = writeFile(dir.path(), QStringLiteral("top"), QByteArray("top"));
    QVERIFY(!top.isEmpty());
    setPermissions(inner, QFile::ReadOwner | QFile::WriteOwner);
    setPermissions(top, QFile::ReadOwner | QFile::WriteOwner);

    PropertiesBatch::Change change;
    change.set = QFile::ReadOwner;
    change.clear = QFile::WriteOwner;
    const QStringList failures = PropertiesBatch::apply({dir.path()}, change, true);
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));

    QVERIFY(!(QFileInfo(inner).permissions() & QFile::WriteOwner));
    QVERIFY(!(QFileInfo(top).permissions() & QFile::WriteOwner));
    QVERIFY(QFileInfo(inner).permissions() & QFile::ReadOwner);

    // Put the tree back so QTemporaryDir can remove read-only entries.
    const QFile::Permissions writable =
        QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
    setPermissions(dir.path(), writable);
    setPermissions(dir.path() + QStringLiteral("/sub"), writable);
    setPermissions(dir.path() + QStringLiteral("/sub/deeper"), writable);
    setPermissions(inner, QFile::ReadOwner | QFile::WriteOwner);
    setPermissions(top, QFile::ReadOwner | QFile::WriteOwner);
}

void TestPropertiesBatch::preservesPartiallyChangedBits()
{
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a permission change to round-trip.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writeFile(dir.path(), QStringLiteral("file"), QByteArray("x"));
    QVERIFY(!path.isEmpty());
    setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                           | QFile::ReadGroup | QFile::ReadOther);

    PropertiesBatch::Change change;
    change.set = QFile::ReadOther;
    change.clear = QFile::WriteOwner;
    const QStringList failures = PropertiesBatch::apply({path}, change, false);
    QVERIFY(failures.isEmpty());

    const QFile::Permissions permissions = QFileInfo(path).permissions();
    QVERIFY(!(permissions & QFile::WriteOwner));
    // Bits the dialog showed as partially checked are left exactly as they were.
    QVERIFY(permissions & QFile::ReadOwner);
    QVERIFY(permissions & QFile::ExeOwner);
    QVERIFY(permissions & QFile::ReadGroup);
    QVERIFY(permissions & QFile::ReadOther);
}

void TestPropertiesBatch::appliesOnlyChangedFieldsRecursively()
{
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a permission change to round-trip.");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString top = dir.path() + QStringLiteral("/folder");
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("folder")));
    const QString privateFile = writeFile(top, QStringLiteral("private.txt"), QByteArray("a"));
    const QString sharedFile = writeFile(top, QStringLiteral("shared.txt"), QByteArray("b"));
    QVERIFY(!privateFile.isEmpty() && !sharedFile.isEmpty());

    setPermissions(top, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                           | QFile::ReadGroup | QFile::ExeGroup
                           | QFile::ReadOther | QFile::ExeOther);
    setPermissions(privateFile, QFile::ReadOwner | QFile::WriteOwner);
    setPermissions(sharedFile, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup
                                   | QFile::WriteGroup);

    QVector<QFile::Permissions> bits;
    for (int r = 0; r < 3; ++r) {
        const QFile::Permissions row[3] = {
            r == 0 ? QFile::ReadOwner : r == 1 ? QFile::ReadGroup : QFile::ReadOther,
            r == 0 ? QFile::WriteOwner : r == 1 ? QFile::WriteGroup : QFile::WriteOther,
            r == 0 ? QFile::ExeOwner : r == 1 ? QFile::ExeGroup : QFile::ExeOther,
        };
        for (QFile::Permissions bit : row)
            bits.append(bit);
    }

    // The dialog opened on a 0755 folder: group write is unchecked. The user
    // checks only that box and leaves every other box as it was.
    QVector<PropertiesBatch::BoxState> before;
    QVector<PropertiesBatch::BoxState> after;
    for (int i = 0; i < 9; ++i) {
        const bool on = i != 1 && i != 4 && i != 7; // 0755: no write bits at all
        before.append(on ? PropertiesBatch::BoxState::On : PropertiesBatch::BoxState::Off);
        after.append(i == 4 ? PropertiesBatch::BoxState::On
                            : (on ? PropertiesBatch::BoxState::On
                                  : PropertiesBatch::BoxState::Off));
    }
    QCOMPARE(after.at(4), PropertiesBatch::BoxState::On); // group write

    const PropertiesBatch::Change change =
        PropertiesBatch::changesFromStates(before, after, bits);
    QCOMPARE(change.set, QFile::WriteGroup);
    QCOMPARE(change.clear, QFile::Permissions());

    const QStringList failures = PropertiesBatch::apply({top}, change, true);
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));

    // The folder gains group write, the private child gains exactly one bit
    // (0600 -> 0620), and the group-writable child keeps its own write bit.
    QVERIFY(QFileInfo(top).permissions() & QFile::WriteGroup);
    QVERIFY(QFileInfo(privateFile).permissions() & QFile::WriteGroup);
    QVERIFY(QFileInfo(sharedFile).permissions() & QFile::WriteGroup);
    QVERIFY(!(QFileInfo(privateFile).permissions() & QFile::ReadGroup));
    QVERIFY(!(QFileInfo(privateFile).permissions() & QFile::ExeGroup));
}

// The recursive permission change walks with the shared raw walker, so a name
// that is not valid UTF-8 is included and its mode changes by its exact bytes.
void TestPropertiesBatch::appliesRecursivelyToANameThatIsNotUtf8()
{
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a permission change to round-trip.");
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString normal = writeFile(dir.path(), QStringLiteral("plain.txt"), QByteArray("plain"));
    QVERIFY(!normal.isEmpty());
    setPermissions(normal, QFile::ReadOwner | QFile::WriteOwner);

    const QByteArray raw = QFile::encodeName(dir.path()) + QByteArrayLiteral("/raw-\xff.txt");
    const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    ::close(fd);

    PropertiesBatch::Change change;
    change.clear = QFile::WriteOwner;
    const QStringList failures = PropertiesBatch::apply({dir.path()}, change, true);
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));

    struct stat rawInfo;
    QCOMPARE(::lstat(raw.constData(), &rawInfo), 0);
    QVERIFY2(!(rawInfo.st_mode & S_IWUSR), "the raw name kept its write bit");
    QVERIFY(rawInfo.st_mode & S_IRUSR);
    QVERIFY(!(QFileInfo(normal).permissions() & QFile::WriteOwner));

    // Put the tree back so QTemporaryDir can remove it, then unlink the raw name.
    setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    setPermissions(normal, QFile::ReadOwner | QFile::WriteOwner);
    QCOMPARE(::chmod(raw.constData(), 0600), 0);
    QCOMPARE(::unlink(raw.constData()), 0);
#endif
}

QTEST_MAIN(TestPropertiesBatch)
#include "test_propertiesbatch.moc"
