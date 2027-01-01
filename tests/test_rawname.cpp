#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>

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

QByteArray readRaw(const QByteArray &path)
{
    QByteArray data;
#if defined(Q_OS_UNIX)
    const int fd = ::open(path.constData(), O_RDONLY);
    if (fd < 0)
        return data;
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got <= 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(fd);
#else
    Q_UNUSED(path)
#endif
    return data;
}

// The percent-decoder a URL handler uses, byte for byte.
QByteArray percentDecode(const QByteArray &encoded)
{
    QByteArray out;
    for (int i = 0; i < encoded.size(); ++i) {
        if (encoded.at(i) == '%' && i + 2 < encoded.size()) {
            out += char(encoded.mid(i + 1, 2).toUInt(nullptr, 16));
            i += 2;
        } else {
            out += encoded.at(i);
        }
    }
    return out;
}

// True while no staged sibling (the private name a copy writes before it is
// published) is left in `folder`.
bool noStagedSibling(const QString &folder)
{
#if defined(Q_OS_UNIX)
    const QByteArray root = QFile::encodeName(folder);
    DIR *handle = ::opendir(root.constData());
    if (!handle)
        return false;
    bool clean = true;
    while (const dirent *item = ::readdir(handle)) {
        if (QByteArray(item->d_name).startsWith(".listista-copy-"))
            clean = false;
    }
    ::closedir(handle);
    return clean;
#else
    Q_UNUSED(folder)
    return true;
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
    void openUrlCarriesTheExactBytes();
    void copyKeepsTheBytesAndTheContent();
    void copyRefusesAnExistingDestination();
    void copyLeavesNothingBehindWhenItCannotFinish();
    void moveRemovesTheSourceOnlyAfterTheCopy();
    void trashMovesTheEntryAndRecordsWhereItCameFrom();
    void trashWithTopDirRecordsRelativePathAndRestoresWithoutOverwriting();
    void restorePutsTheExactBytesBack();
    void restoreNeverOverwritesAnExistingName();
    void copyReportsTheDigestItVerified();
    void copyOpenAndTrashRoundTrip();
    void copyAndMoveOntoSamePathAreNoOps();
    void rawFolderUrlCarriesTheExactBytes();
    void unsupportedSaysWhatIsWrong();
    void plainNameIsOneLeafAndNothingElse();
    void clipboardPayloadRoundTripsEveryByte();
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

        // The probe above: macOS encodes é decomposed, so a probe that only
        // knew the composed bytes reported "not UTF-8" on that platform. Both
        // spellings are valid UTF-8 and neither is escaped.
        const QByteArray decomposed = QByteArrayLiteral("cafe\xcc\x81.txt");
        QVERIFY(RawName::isValidUtf8(decomposed));
        QVERIFY(!RawName::isLossy(decomposed));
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

void TestRawName::openUrlCarriesTheExactBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray filePath = join(folder.path(), QByteArrayLiteral("open-\xff\xfe.txt"));
    QVERIFY(createRaw(filePath, QByteArrayLiteral("payload")));

    const QUrl url = RawName::fileUrl(filePath);
    QVERIFY(url.isValid());
    QCOMPARE(url.scheme(), QStringLiteral("file"));
    const QByteArray encoded = url.toEncoded();
    QVERIFY2(encoded.contains("%FF"), encoded.constData());
    QVERIFY2(encoded.contains("%FE"), encoded.constData());

    // What the platform decodes is the path that exists, so opening the URL
    // reaches this file and not a name with replacement characters in it.
    const QByteArray decoded = percentDecode(encoded.mid(encoded.indexOf("file://") + 7));
    QCOMPARE(decoded, filePath);
    QVERIFY(::access(decoded.constData(), F_OK) == 0);
    ::unlink(filePath.constData());
#endif
}

void TestRawName::copyKeepsTheBytesAndTheContent()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(QDir(folder.path()).mkpath(QStringLiteral("dest")));

    QByteArray content;
    content.reserve(700 * 1024);
    for (int i = 0; i < 700 * 1024; ++i)
        content.append(char('a' + (i % 26)));

    const QByteArray name = QByteArrayLiteral("copy-\xff.dat");
    const QByteArray source = join(folder.path(), name);
    QVERIFY(createRaw(source, content));

    const QByteArray destination = join(folder.path() + QStringLiteral("/dest"), name);
    QString error;
    QVERIFY2(RawName::copyEntry(source, destination, FileOps::Progress(), &error),
             qPrintable(error));

    QVERIFY(existsRaw(destination));
    // The name kept every byte, and the content came through unaltered.
    QVERIFY(RawName::isLossy(name));
    QCOMPARE(readRaw(destination), content);
    struct stat info;
    QVERIFY(::lstat(destination.constData(), &info) == 0);
    QVERIFY(S_ISREG(info.st_mode));
    QVERIFY(noStagedSibling(folder.path() + QStringLiteral("/dest")));
    QCOMPARE(readRaw(source), content);

    ::unlink(destination.constData());
    ::unlink(source.constData());
#endif
}

void TestRawName::copyRefusesAnExistingDestination()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(QDir(folder.path()).mkpath(QStringLiteral("dest")));

    const QByteArray name = QByteArrayLiteral("taken-\xff.txt");
    const QByteArray source = join(folder.path(), name);
    const QByteArray destination = join(folder.path() + QStringLiteral("/dest"), name);
    QVERIFY(createRaw(source, QByteArrayLiteral("mine")));
    QVERIFY(createRaw(destination, QByteArrayLiteral("theirs")));

    QString error;
    QVERIFY(!RawName::copyEntry(source, destination, FileOps::Progress(), &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(readRaw(destination), QByteArrayLiteral("theirs"));
    QCOMPARE(readRaw(source), QByteArrayLiteral("mine"));
    QVERIFY(noStagedSibling(folder.path() + QStringLiteral("/dest")));

    ::unlink(destination.constData());
    ::unlink(source.constData());
#endif
}

void TestRawName::copyLeavesNothingBehindWhenItCannotFinish()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    const QByteArray name = QByteArrayLiteral("nowhere-\xff.txt");
    const QByteArray source = join(folder.path(), name);
    QVERIFY(createRaw(source, QByteArrayLiteral("data")));

    // The destination folder does not exist, so the staged sibling cannot be
    // created: the copy must fail without leaving anything at the destination.
    const QByteArray destination
        = join(folder.path() + QStringLiteral("/not-there"), name);
    QString error;
    QVERIFY(!RawName::copyEntry(source, destination, FileOps::Progress(), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!existsRaw(destination));
    QVERIFY(!existsRaw(QFile::encodeName(folder.path() + QStringLiteral("/not-there"))));
    QCOMPARE(readRaw(source), QByteArrayLiteral("data"));

    ::unlink(source.constData());
#endif
}

void TestRawName::moveRemovesTheSourceOnlyAfterTheCopy()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(QDir(folder.path()).mkpath(QStringLiteral("moved")));

    QByteArray content;
    content.reserve(1024 * 1024);
    for (int i = 0; i < 1024 * 1024; ++i)
        content.append(char('A' + (i % 26)));

    const QByteArray name = QByteArrayLiteral("move-\xff.bin");
    const QByteArray source = join(folder.path(), name);
    const QByteArray destination = join(folder.path() + QStringLiteral("/moved"), name);
    QVERIFY(createRaw(source, content));

    QString error;
    QVERIFY2(RawName::moveEntry(source, destination, FileOps::Progress(), &error),
             qPrintable(error));
    QVERIFY(!existsRaw(source));
    QVERIFY(existsRaw(destination));
    QCOMPARE(readRaw(destination), content);
    QVERIFY(noStagedSibling(folder.path() + QStringLiteral("/moved")));

    ::unlink(destination.constData());
#endif
}

void TestRawName::trashMovesTheEntryAndRecordsWhereItCameFrom()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QTemporaryDir base;
    QVERIFY(folder.isValid());
    QVERIFY(base.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    const QByteArray source = join(folder.path(), QByteArrayLiteral("trash-\xff.txt"));
    QVERIFY(createRaw(source, QByteArrayLiteral("gone")));

    QString error;
    QVERIFY2(RawName::trash(source, QFile::encodeName(base.path()), &error), qPrintable(error));
    QVERIFY(!existsRaw(source));

    // The file sits under a plain name in the trash, and the record keeps the
    // original path as the bytes it had.
    QDir files(base.path() + QStringLiteral("/files"));
    const QStringList stored = files.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(stored.size(), 1);
    QCOMPARE(readRaw(QFile::encodeName(files.filePath(stored.first()))), QByteArrayLiteral("gone"));

    QDir info(base.path() + QStringLiteral("/info"));
    const QStringList records = info.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(records.size(), 1);
    const QByteArray record = readRaw(QFile::encodeName(info.filePath(records.first())));
    QVERIFY2(record.contains("Path="), record.constData());
    QVERIFY2(record.contains("%FF"), record.constData());
    QVERIFY2(record.contains("DeletionDate="), record.constData());

    const int pathAt = record.indexOf("Path=") + 5;
    const QByteArray recorded
        = record.mid(pathAt, record.indexOf('\n', pathAt) - pathAt);
    QCOMPARE(percentDecode(recorded), source);
#endif
}

void TestRawName::trashWithTopDirRecordsRelativePathAndRestoresWithoutOverwriting()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir top;
    QTemporaryDir base;
    QVERIFY(top.isValid());
    QVERIFY(base.isValid());
    const QString volume = QDir(top.path()).filePath(QStringLiteral("volume"));
    QVERIFY(QDir().mkpath(volume));
    const QByteArray probe = QFile::encodeName(volume) + QByteArrayLiteral("/.raw-probe-\xff");
    if (!createRaw(probe))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    ::unlink(probe.constData());

    const QByteArray source = join(volume, QByteArrayLiteral("moved-\xff.txt"));
    QVERIFY(createRaw(source, QByteArrayLiteral("from the volume")));

    QString error;
    QByteArray stored;
    QVERIFY2(RawName::trash(source, QFile::encodeName(base.path()), &error, &stored,
                            QFile::encodeName(top.path())),
             qPrintable(error));
    QVERIFY(!stored.isEmpty());

    // The per-volume record is relative to the volume root, as the spec asks.
    const QByteArray infoPath = join(base.path() + QStringLiteral("/info"),
                                     stored + QByteArrayLiteral(".trashinfo"));
    const QByteArray record = readRaw(infoPath);
    const int pathAt = record.indexOf("Path=") + 5;
    QVERIFY2(pathAt >= 5, record.constData());
    const QByteArray recorded
        = record.mid(pathAt, record.indexOf('\n', pathAt) - pathAt);
    QCOMPARE(percentDecode(recorded), QByteArrayLiteral("volume/moved-\xff.txt"));
    QVERIFY(!percentDecode(recorded).startsWith('/'));

    // The original name is taken; restore must keep it and the exact bytes.
    QVERIFY(createRaw(source, QByteArrayLiteral("newer occupant")));
    QByteArray restored;
    QVERIFY2(RawName::restoreFromTrash(QFile::encodeName(base.path()), stored, &error, &restored,
                                       QFile::encodeName(top.path())),
             qPrintable(error));
    QCOMPARE(restored, join(volume, QByteArrayLiteral("moved-\xff (2).txt")));
    QCOMPARE(readRaw(source), QByteArrayLiteral("newer occupant"));
    QCOMPARE(readRaw(restored), QByteArrayLiteral("from the volume"));

    ::unlink(source.constData());
    ::unlink(restored.constData());
#endif
}

void TestRawName::restorePutsTheExactBytesBack()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QTemporaryDir base;
    QVERIFY(folder.isValid());
    QVERIFY(base.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    const QByteArray source = join(folder.path(), QByteArrayLiteral("restore-\xff.txt"));
    QVERIFY(createRaw(source, QByteArrayLiteral("put me back")));

    QString error;
    QByteArray stored;
    QVERIFY2(RawName::trash(source, QFile::encodeName(base.path()), &error, &stored),
             qPrintable(error));
    QVERIFY(!stored.isEmpty());

    QByteArray restored;
    QVERIFY2(RawName::restoreFromTrash(QFile::encodeName(base.path()), stored, &error, &restored),
             qPrintable(error));

    // The record's bytes are the name that came back, not a lossy decode.
    QCOMPARE(restored, source);
    QVERIFY(existsRaw(source));
    QCOMPARE(readRaw(source), QByteArrayLiteral("put me back"));

    // Nothing is left behind in the trash.
    QCOMPARE(QDir(base.path() + QStringLiteral("/files"))
                 .entryList(QDir::Files | QDir::NoDotAndDotDot)
                 .size(),
             0);
    QCOMPARE(QDir(base.path() + QStringLiteral("/info"))
                 .entryList(QDir::Files | QDir::NoDotAndDotDot)
                 .size(),
             0);

    ::unlink(source.constData());
#endif
}

void TestRawName::restoreNeverOverwritesAnExistingName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QTemporaryDir base;
    QVERIFY(folder.isValid());
    QVERIFY(base.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    const QByteArray source = join(folder.path(), QByteArrayLiteral("again-\xff.txt"));
    QVERIFY(createRaw(source, QByteArrayLiteral("from the trash")));

    QString error;
    QByteArray stored;
    QVERIFY2(RawName::trash(source, QFile::encodeName(base.path()), &error, &stored),
             qPrintable(error));

    // Something new now sits under the old name; the restore must not replace
    // it, and must still keep every byte of the restored name.
    QVERIFY(createRaw(source, QByteArrayLiteral("something else")));

    QByteArray restored;
    QVERIFY2(RawName::restoreFromTrash(QFile::encodeName(base.path()), stored, &error, &restored),
             qPrintable(error));
    QVERIFY(restored != source);
    QVERIFY(restored.startsWith(join(folder.path(), QByteArrayLiteral("again-\xff (2)"))));
    QCOMPARE(readRaw(source), QByteArrayLiteral("something else"));
    QCOMPARE(readRaw(restored), QByteArrayLiteral("from the trash"));

    ::unlink(source.constData());
    ::unlink(restored.constData());
#endif
}

void TestRawName::copyReportsTheDigestItVerified()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(QDir(folder.path()).mkpath(QStringLiteral("dest")));

    const QByteArray content = QByteArrayLiteral("the bytes Undo checks before it acts");
    const QByteArray source = join(folder.path(), QByteArrayLiteral("digest-\xff.txt"));
    const QByteArray destination = join(folder.path() + QStringLiteral("/dest"),
                                        QByteArrayLiteral("digest-\xff.txt"));
    QVERIFY(createRaw(source, content));

    QString error;
    QByteArray digest;
    QVERIFY2(RawName::copyEntry(source, destination, FileOps::Progress(), &error, &digest),
             qPrintable(error));

    // The digest is the plan the copy made and verified, and the destination
    // still hashes to it, which is what Undo compares before removing it.
    QCOMPARE(digest, QCryptographicHash::hash(content, QCryptographicHash::Sha256));
    QCOMPARE(RawName::fileDigest(destination), digest);

    ::unlink(destination.constData());
    ::unlink(source.constData());
#endif
}

void TestRawName::copyOpenAndTrashRoundTrip()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QTemporaryDir base;
    QVERIFY(folder.isValid());
    QVERIFY(base.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(QDir(folder.path()).mkpath(QStringLiteral("dest")));

    const QByteArray content = QByteArrayLiteral("round trip bytes");
    const QByteArray name = QByteArrayLiteral("round-\xff.bin");
    const QByteArray source = join(folder.path(), name);
    const QByteArray destination = join(folder.path() + QStringLiteral("/dest"), name);
    QVERIFY(createRaw(source, content));

    // Copy: bytes and name survive.
    QString error;
    QVERIFY2(RawName::copyEntry(source, destination, FileOps::Progress(), &error),
             qPrintable(error));
    QVERIFY(existsRaw(destination));
    QCOMPARE(readRaw(destination), content);
    QVERIFY(RawName::isLossy(name));

    // Open: the URL carries the exact bytes, so the platform reaches this file.
    const QUrl url = RawName::fileUrl(destination);
    QVERIFY(url.isValid());
    const QByteArray encoded = url.toEncoded();
    const QByteArray decoded = percentDecode(encoded.mid(encoded.indexOf("file://") + 7));
    QCOMPARE(decoded, destination);
    QVERIFY(::access(decoded.constData(), F_OK) == 0);
    QCOMPARE(readRaw(decoded), content);

    // Trash: the source-side copy is removed and recorded by its bytes.
    QVERIFY2(RawName::trash(destination, QFile::encodeName(base.path()), &error),
             qPrintable(error));
    QVERIFY(!existsRaw(destination));
    QDir files(base.path() + QStringLiteral("/files"));
    const QStringList stored = files.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(stored.size(), 1);
    QCOMPARE(readRaw(QFile::encodeName(files.filePath(stored.first()))), content);
    QDir info(base.path() + QStringLiteral("/info"));
    const QStringList records = info.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(records.size(), 1);
    const QByteArray record = readRaw(QFile::encodeName(info.filePath(records.first())));
    QVERIFY(record.contains("%FF"));

    ::unlink(source.constData());
#endif
}

void TestRawName::rawFolderUrlCarriesTheExactBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray name = QByteArrayLiteral("folder-\xff");
    const QByteArray path = join(folder.path(), name);
    QVERIFY(::mkdir(path.constData(), 0755) == 0);
    QVERIFY(RawName::exists(path));
    struct stat st;
    QVERIFY(::stat(path.constData(), &st) == 0);
    QVERIFY(S_ISDIR(st.st_mode));

    const QUrl url = RawName::fileUrl(path);
    QVERIFY(url.isValid());
    const QByteArray encoded = url.toEncoded();
    const QByteArray decoded = percentDecode(encoded.mid(encoded.indexOf("file://") + 7));
    QCOMPARE(decoded, path);
    QVERIFY(::access(decoded.constData(), F_OK) == 0);

    ::rmdir(path.constData());
#endif
}

void TestRawName::unsupportedSaysWhatIsWrong()
{
    QCOMPARE(RawName::unsupported(QStringLiteral("bad-\xff.txt"), QStringLiteral("checksums")),
             QStringLiteral("bad-\xff.txt has a name that is not valid UTF-8; checksums is not "
                            "supported for it."));
}

// What a clipboard payload may name: one leaf with no separator and no NUL, so
// a decoded name cannot reach another folder or stop at a different byte.
void TestRawName::plainNameIsOneLeafAndNothingElse()
{
    QVERIFY(RawName::isPlainName(QByteArrayLiteral("ordinary.txt")));
    QVERIFY(RawName::isPlainName(QByteArrayLiteral("raw-\xff.txt")));
    QVERIFY(RawName::isPlainName(QByteArrayLiteral("...")));
    QVERIFY(!RawName::isPlainName(QByteArray()));
    QVERIFY(!RawName::isPlainName(QByteArrayLiteral(".")));
    QVERIFY(!RawName::isPlainName(QByteArrayLiteral("..")));
    QVERIFY(!RawName::isPlainName(QByteArrayLiteral("a/b")));
    QVERIFY(!RawName::isPlainName(QByteArrayLiteral("/abs")));
    QVERIFY(!RawName::isPlainName(QByteArrayLiteral("bad\0name")));

#if defined(Q_OS_UNIX)
    // The destination probe applies the same rule before it creates anything.
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray dir = QFile::encodeName(folder.path());
    QVERIFY(RawName::destinationAcceptsName(dir, QByteArrayLiteral("plain.txt")));
    QVERIFY(!RawName::destinationAcceptsName(dir, QByteArrayLiteral("bad\0name")));
    QVERIFY(!RawName::destinationAcceptsName(dir, QByteArrayLiteral("..")));
    // The probe removes what it made, so the folder is still empty.
    QVERIFY(QDir(folder.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
#endif
}

void TestRawName::copyAndMoveOntoSamePathAreNoOps()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray name = QByteArrayLiteral("self-\xff.txt");
    const QByteArray source = join(folder.path(), name);
    const QByteArray other = join(folder.path(), QByteArrayLiteral("other-\xff.txt"));
    QVERIFY(createRaw(source, QByteArrayLiteral("keep me")));
    QVERIFY(createRaw(other, QByteArrayLiteral("other")));

    QVERIFY(RawName::sameEntry(source, source));
    QVERIFY(!RawName::sameEntry(source, other));

    QString error;
    QVERIFY2(RawName::copyEntry(source, source, FileOps::Progress(), &error),
             qPrintable(error));
    QCOMPARE(readRaw(source), QByteArrayLiteral("keep me"));
    QVERIFY2(RawName::moveEntry(source, source, FileOps::Progress(), &error),
             qPrintable(error));
    QVERIFY(existsRaw(source));
    QCOMPARE(readRaw(source), QByteArrayLiteral("keep me"));

    // A second name for the same inode is the same entry too, so a copy is
    // still a no-op there; a failed link just skips that check.
    const QByteArray linked = join(folder.path(), QByteArrayLiteral("link-\xff.txt"));
    if (::link(source.constData(), linked.constData()) == 0) {
        QVERIFY(RawName::sameEntry(source, linked));
        QVERIFY2(RawName::copyEntry(source, linked, FileOps::Progress(), &error),
                 qPrintable(error));
        QCOMPARE(readRaw(source), QByteArrayLiteral("keep me"));
        ::unlink(linked.constData());
    }

    ::unlink(source.constData());
    ::unlink(other.constData());
#endif
}

// The payload the clipboard carries is percent-encoded bytes, so a name with a
// percent sign or a byte that is not UTF-8 comes back exactly.
void TestRawName::clipboardPayloadRoundTripsEveryByte()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    const QByteArray path = QByteArrayLiteral("/tmp/a%20b/raw-\xff-100%.txt");
    const QByteArray encoded = RawName::encodePath(path);
    QVERIFY(!encoded.contains("\xff"));
    QCOMPARE(RawName::decodePath(encoded), path);
    QCOMPARE(percentDecode(encoded), path);

    // A line break inside a name must not split the payload either.
    const QByteArray withNewline = QByteArrayLiteral("line\nbreak");
    QVERIFY(!RawName::encodePath(withNewline).contains('\n'));
    QCOMPARE(RawName::decodePath(RawName::encodePath(withNewline)), withNewline);
#endif
}

QTEST_GUILESS_MAIN(TestRawName)
#include "test_rawname.moc"
