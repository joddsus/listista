#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "rawname.h"
#include "treesnapshot.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

void write(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
    f.close();
}

} // namespace

class TestTreeSnapshot : public QObject
{
    Q_OBJECT
private slots:
    void completeTreeIsEqual();
    void missingEmptyFileIsDetected();
    void changedContentIsDetected();
    void changedSymlinkTargetIsDetected();
    void missingSymlinkIsDetected();
    void extraItemsAreAllowedForAMerge();
    void fingerprintChangesWithContent();
    void rawNamedChildIsInTheSnapshot();
};

void TestTreeSnapshot::completeTreeIsEqual()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString first = tmp.path() + QStringLiteral("/a");
    const QString second = tmp.path() + QStringLiteral("/b");
    QVERIFY(QDir().mkpath(first + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(second + QStringLiteral("/sub")));
    write(first + QStringLiteral("/sub/f.txt"), "hello");
    write(second + QStringLiteral("/sub/f.txt"), "hello");
    // The same literal link text in both trees: moving a relative link must not
    // rewrite it into an absolute path pointing at the old folder.
    const QString linkText = QStringLiteral("sub/f.txt");
    QVERIFY(QFile::link(linkText, first + QStringLiteral("/link")));
    QVERIFY(QFile::link(linkText, second + QStringLiteral("/link")));

    const TreeSnapshot::Tree a = TreeSnapshot::capture(first);
    const TreeSnapshot::Tree b = TreeSnapshot::capture(second);
    QVERIFY(a.complete);
    QVERIFY(b.complete);
    QVERIFY(TreeSnapshot::compare(a, b).isEmpty());
    QVERIFY(TreeSnapshot::missing(a, b).isEmpty());
}

void TestTreeSnapshot::missingEmptyFileIsDetected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    const QString copy = tmp.path() + QStringLiteral("/copy");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(copy));
    write(source + QStringLiteral("/empty.txt"), QByteArray());
    write(source + QStringLiteral("/data.txt"), "data");
    write(copy + QStringLiteral("/data.txt"), "data");

    // Byte totals are identical, yet a file is missing.
    const QStringList differences
        = TreeSnapshot::missing(TreeSnapshot::capture(source), TreeSnapshot::capture(copy));
    QVERIFY(!differences.isEmpty());
}

void TestTreeSnapshot::changedContentIsDetected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source.txt");
    const QString copy = tmp.path() + QStringLiteral("/copy.txt");
    write(source, "AAAA");
    write(copy, "BBBB");

    const QStringList differences
        = TreeSnapshot::missing(TreeSnapshot::capture(source), TreeSnapshot::capture(copy));
    QVERIFY(!differences.isEmpty());
}

void TestTreeSnapshot::changedSymlinkTargetIsDetected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    const QString copy = tmp.path() + QStringLiteral("/copy");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(copy));
    QVERIFY(QFile::link(QStringLiteral("/tmp/one"), source + QStringLiteral("/link")));
    QVERIFY(QFile::link(QStringLiteral("/tmp/two"), copy + QStringLiteral("/link")));

    const QStringList differences
        = TreeSnapshot::compare(TreeSnapshot::capture(source), TreeSnapshot::capture(copy));
    QVERIFY(!differences.isEmpty());
}

void TestTreeSnapshot::missingSymlinkIsDetected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    const QString copy = tmp.path() + QStringLiteral("/copy");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(copy));
    write(source + QStringLiteral("/f.txt"), "data");
    write(copy + QStringLiteral("/f.txt"), "data");
    QVERIFY(QFile::link(QStringLiteral("f.txt"), source + QStringLiteral("/link")));

    const QStringList differences
        = TreeSnapshot::missing(TreeSnapshot::capture(source), TreeSnapshot::capture(copy));
    QVERIFY(!differences.isEmpty());
}

void TestTreeSnapshot::extraItemsAreAllowedForAMerge()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    const QString copy = tmp.path() + QStringLiteral("/copy");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(copy));
    write(source + QStringLiteral("/f.txt"), "data");
    write(copy + QStringLiteral("/f.txt"), "data");
    write(copy + QStringLiteral("/unrelated.txt"), "stays");

    QVERIFY(TreeSnapshot::missing(TreeSnapshot::capture(source),
                                  TreeSnapshot::capture(copy)).isEmpty());
    QVERIFY(!TreeSnapshot::compare(TreeSnapshot::capture(source),
                                   TreeSnapshot::capture(copy)).isEmpty());
}

void TestTreeSnapshot::fingerprintChangesWithContent()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + QStringLiteral("/file.txt");
    write(path, "one");
    const QString first = TreeSnapshot::fingerprint(path);
    QVERIFY(!first.isEmpty());
    write(path, "two");
    QVERIFY(TreeSnapshot::fingerprint(path) != first);
}

// A child whose name is not valid UTF-8 must be part of the snapshot. Before,
// the snapshot missed it, so a move that left it behind passed verification.
void TestTreeSnapshot::rawNamedChildIsInTheSnapshot()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    const QString copy = tmp.path() + QStringLiteral("/copy");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(copy + QStringLiteral("/sub")));
    write(source + QStringLiteral("/plain.txt"), "plain");
    write(copy + QStringLiteral("/plain.txt"), "plain");

    const QByteArray rawPath
        = QFile::encodeName(source) + QByteArrayLiteral("/sub/raw-\xff.txt");
    const int descriptor = ::open(rawPath.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (descriptor < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(descriptor, "raw", 3), ssize_t(3));
    ::close(descriptor);

    const TreeSnapshot::Tree expected = TreeSnapshot::capture(source);
    QVERIFY2(expected.complete, qPrintable(expected.error));
    bool sawRaw = false;
    for (const TreeSnapshot::Item &item : expected.items) {
        if (item.relative != QStringLiteral("sub/raw-\\xFF.txt"))
            continue;
        sawRaw = true;
        QVERIFY(item.kind == TreeSnapshot::Kind::File);
        QCOMPARE(item.size, qint64(3));
        QVERIFY(!item.digest.isEmpty());
    }
    QVERIFY2(sawRaw, "the snapshot dropped a child whose name is not valid UTF-8");

    const TreeSnapshot::Tree actual = TreeSnapshot::capture(copy);
    QVERIFY(actual.complete);
    const QStringList missing = TreeSnapshot::missing(expected, actual);
    QVERIFY2(!missing.isEmpty(), "a copy without the raw-named child must not verify");
    QVERIFY(missing.first().contains(QStringLiteral("raw-\\xFF.txt")));

    QVERIFY(RawName::removeTree(QFile::encodeName(source), nullptr));
    QVERIFY(RawName::removeTree(QFile::encodeName(copy), nullptr));
#endif
}

QTEST_MAIN(TestTreeSnapshot)
#include "test_treesnapshot.moc"
