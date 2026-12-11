#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "rawname.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

QByteArray join(const QString &folder, const QByteArray &name)
{
    return QFile::encodeName(folder) + '/' + name;
}

bool existsRaw(const QByteArray &path)
{
#if defined(Q_OS_UNIX)
    struct stat info;
    return ::lstat(path.constData(), &info) == 0;
#else
    Q_UNUSED(path)
    return false;
#endif
}

bool createRaw(const QByteArray &path, const QByteArray &content = QByteArrayLiteral("x"))
{
#if defined(Q_OS_UNIX)
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    const bool written = ::write(fd, content.constData(), size_t(content.size())) >= 0;
    ::close(fd);
    return written;
#else
    Q_UNUSED(path)
    Q_UNUSED(content)
    return false;
#endif
}

// Some filesystems refuse a name that is not valid UTF-8 (measured on macOS).
// A test that needs one says so and skips, instead of failing on a machine that
// cannot hold it.
bool canMakeRawName(const QTemporaryDir &folder)
{
#if defined(Q_OS_UNIX)
    const QByteArray probe = join(folder.path(), QByteArrayLiteral(".raw-probe-\xff"));
    if (!createRaw(probe))
        return false;
    ::unlink(probe.constData());
    return true;
#else
    Q_UNUSED(folder)
    return false;
#endif
}

} // namespace

// A filename is a byte string, and not every byte string is UTF-8. This suite
// holds the byte-exact corner of the app: the lossless display form, and the
// rename and delete that work where no QString path exists.
class TestRawName : public QObject
{
    Q_OBJECT

private slots:
    void displayLeavesOrdinaryNamesUnchanged();
    void displayTellsUndecodableNamesApart();
    void removeDeletesOnlyTheChosenBytes();
    void removeWalksAFolderWithoutFollowingLinks();
    void removeReportsAMissingEntry();
    void renameGivesTheEntryAnOrdinaryName();
    void renameRefusesAnExistingName();
    void renameRefusesAnUnusableName();
};

void TestRawName::displayLeavesOrdinaryNamesUnchanged()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    // UTF-8 and a plain ASCII name are shown exactly as before, including a
    // name that holds a backslash: the escape is only for names that lost
    // bytes, so it must not touch these. The composed accent matters: macOS
    // encodes every path in NFD, so a round-trip test called this name lossy
    // and escaped it, and the macOS job caught that before it shipped.
    const QByteArray unicode = QByteArrayLiteral("caf\xc3\xa9.txt");
    QVERIFY(!RawName::isLossy(unicode));
    QCOMPARE(RawName::display(unicode), QStringLiteral("café.txt"));

    const QByteArray plain = QByteArrayLiteral("plain.txt");
    QVERIFY(!RawName::isLossy(plain));
    QCOMPARE(RawName::display(plain), QStringLiteral("plain.txt"));

    const QByteArray backslash = QByteArrayLiteral("a\\b.txt");
    QVERIFY(!RawName::isLossy(backslash));
    QCOMPARE(RawName::display(backslash), QStringLiteral("a\\b.txt"));

    // The definition the macOS failure was about: while the system codec is
    // UTF-8, a name is lost only if its bytes are not valid UTF-8. Whatever
    // bytes the platform would write for a composed accent, these are valid, so
    // the name is never escaped.
    if (RawName::localeIsUtf8()) {
        QVERIFY(RawName::isValidUtf8(unicode));
        QVERIFY(!RawName::isLossy(unicode));
    }
#endif
}

void TestRawName::displayTellsUndecodableNamesApart()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    const QByteArray first = QByteArrayLiteral("not-utf8-\xff.txt");
    const QByteArray second = QByteArrayLiteral("not-utf8-\xfe.txt");
    QVERIFY(RawName::isLossy(first));
    QVERIFY(RawName::isLossy(second));

    // Two names that differ only in a byte no decoder accepts used to collapse
    // to one U+FFFD row. They must stay apart, and stay readable.
    QVERIFY(RawName::display(first) != RawName::display(second));
    QCOMPARE(RawName::display(first), QStringLiteral("not-utf8-\\xFF.txt"));
    QCOMPARE(RawName::display(second), QStringLiteral("not-utf8-\\xFE.txt"));

    // A valid part of a lossy name stays readable, and a backslash in it is
    // doubled so an escape cannot be forged.
    QCOMPARE(RawName::display(QByteArrayLiteral("caf\xc3\xa9\xff\\x41")),
             QStringLiteral("café\\xFF\\\\x41"));

    // UTF-8 overlong forms, surrogates and a truncated sequence are not valid
    // UTF-8, so each byte is escaped.
    QVERIFY(RawName::display(QByteArrayLiteral("\xc0\xaf")).contains(QStringLiteral("\\xC0")));
    QVERIFY(RawName::display(QByteArrayLiteral("\xed\xa0\x80")).contains(QStringLiteral("\\xED")));
    QVERIFY(RawName::display(QByteArrayLiteral("\xe2\x98")).contains(QStringLiteral("\\xE2")));
#endif
}

void TestRawName::removeDeletesOnlyTheChosenBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray first = join(folder.path(), QByteArrayLiteral("not-utf8-\xff.txt"));
    const QByteArray second = join(folder.path(), QByteArrayLiteral("not-utf8-\xfe.txt"));
    const QString plain = folder.path() + QStringLiteral("/plain.txt");
    QVERIFY(createRaw(first));
    QVERIFY(createRaw(second));
    QFile plainFile(plain);
    QVERIFY(plainFile.open(QIODevice::WriteOnly));
    plainFile.close();

    int removed = 0;
    QString error;
    QVERIFY2(RawName::removeTree(first, &error, &removed), qPrintable(error));
    QVERIFY(!existsRaw(first));
    QVERIFY(existsRaw(second));
    QVERIFY(QFileInfo::exists(plain));
    QCOMPARE(removed, 1);

    // A name with no QString form is also invisible to the folder cleanup.
    ::unlink(second.constData());
#endif
}

void TestRawName::removeWalksAFolderWithoutFollowingLinks()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray directory = join(folder.path(), QByteArrayLiteral("dir-\xff"));
    QVERIFY(::mkdir(directory.constData(), 0755) == 0);
    QVERIFY(createRaw(RawName::path(directory, QByteArrayLiteral("kid-\xfe.txt"))));

    const QString outside = folder.path() + QStringLiteral("/outside.txt");
    QVERIFY(createRaw(QFile::encodeName(outside)));
    const QByteArray link = RawName::path(directory, QByteArrayLiteral("link"));
    QVERIFY(::symlink(QFile::encodeName(outside).constData(), link.constData()) == 0);

    int removed = 0;
    QString error;
    QVERIFY2(RawName::removeTree(directory, &error, &removed), qPrintable(error));
    QVERIFY(!existsRaw(directory));
    // The link went; the file it named is still there.
    QVERIFY(QFileInfo::exists(outside));
    QCOMPARE(removed, 2);
#endif
}

void TestRawName::removeReportsAMissingEntry()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QString error;
    QVERIFY(!RawName::removeTree(join(folder.path(), QByteArrayLiteral("gone-\xff")), &error));
    QVERIFY(!error.isEmpty());
#endif
}

void TestRawName::renameGivesTheEntryAnOrdinaryName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray oldPath = join(folder.path(), QByteArrayLiteral("old-\xff.txt"));
    const QByteArray sibling = join(folder.path(), QByteArrayLiteral("old-\xfe.txt"));
    QVERIFY(createRaw(oldPath));
    QVERIFY(createRaw(sibling));

    QByteArray renamed;
    QString error;
    QVERIFY2(RawName::rename(oldPath, QStringLiteral("usable.txt"), &renamed, &error),
             qPrintable(error));
    QCOMPARE(renamed, join(folder.path(), QByteArrayLiteral("usable.txt")));
    QVERIFY(!existsRaw(oldPath));
    QVERIFY(existsRaw(renamed));
    QVERIFY(existsRaw(sibling));

    // The new name is ordinary, so everything that needs a QString path can
    // reach the file again.
    QFile file(QString::fromUtf8(renamed));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArrayLiteral("x"));
    QVERIFY(!RawName::isLossy(QByteArrayLiteral("usable.txt")));
    ::unlink(sibling.constData());
#endif
}

void TestRawName::renameRefusesAnExistingName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray oldPath = join(folder.path(), QByteArrayLiteral("old-\xff.txt"));
    const QByteArray taken = join(folder.path(), QByteArrayLiteral("taken.txt"));
    QVERIFY(createRaw(oldPath, QByteArrayLiteral("mine")));
    QVERIFY(createRaw(taken, QByteArrayLiteral("theirs")));

    QByteArray renamed;
    QString error;
    QVERIFY(!RawName::rename(oldPath, QStringLiteral("taken.txt"), &renamed, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QVERIFY(existsRaw(oldPath));
    QFile file(QString::fromUtf8(taken));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArrayLiteral("theirs"));
    file.close();
    ::unlink(oldPath.constData());
#endif
}

void TestRawName::renameRefusesAnUnusableName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray oldPath = join(folder.path(), QByteArrayLiteral("old-\xff.txt"));
    QVERIFY(createRaw(oldPath));

    for (const QString &name : {QStringLiteral("a/b.txt"), QStringLiteral(".."),
                                QStringLiteral("."), QString()}) {
        QByteArray renamed;
        QString error;
        QVERIFY2(!RawName::rename(oldPath, name, &renamed, &error), qPrintable(name));
        QVERIFY(!error.isEmpty());
    }
    QVERIFY(existsRaw(oldPath));
    ::unlink(oldPath.constData());
#endif
}

QTEST_GUILESS_MAIN(TestRawName)
#include "test_rawname.moc"
