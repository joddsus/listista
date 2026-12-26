#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "atomicfile.h"

namespace {

void write(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
    f.close();
}

QByteArray read(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    return f.readAll();
}

// A folder deeper than MAX_PATH, where a rename needs the extended-length form
// on Windows.
QString makeDeepFolder(const QString &root)
{
    QString path = QDir(root).filePath(QStringLiteral("deep"));
    for (int depth = 0; path.size() < 300; ++depth) {
        path = QDir(path).filePath(
            QStringLiteral("deep folder %1").arg(depth, 2, 10, QLatin1Char('0')));
    }
    if (!QDir().mkpath(path))
        return QString();
    return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
}

// A staged copy of a file is a hidden sibling; one left behind is litter that
// only the random name knows about.
QStringList stagedLeftovers(const QString &folder)
{
    return QDir(folder).entryList({QStringLiteral(".listista-*")},
                                  QDir::Files | QDir::Hidden | QDir::System);
}

} // namespace

class TestAtomicFile : public QObject
{
    Q_OBJECT
private slots:
    void publishReplacesExisting();
    void publishRefusesTargetThatAppearsBeforeRename();
    void publishKeepsTargetWhenStagedIsMissing();
    void publishRefusesDirectoryTarget();
    void writeReplacesAndKeepsPermissions();
    void writeFailureKeepsOriginal();
    void writeThroughSymlinkKeepsTheLink();
    void publishIntoADeepFolderReplacesTheTarget();
    void failedPublishInADeepFolderLeavesNothingBehind();
};

void TestAtomicFile::publishReplacesExisting()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/target.txt");
    write(target, "old");
    const QString staged = AtomicFile::stagingPath(target, QStringLiteral("test"));
    write(staged, "new");

    QString error;
    QVERIFY(AtomicFile::publish(staged, target, &error));
    QVERIFY(error.isEmpty());
    QCOMPARE(read(target), QByteArray("new"));
    QVERIFY(!QFileInfo::exists(staged));
}

void TestAtomicFile::publishRefusesTargetThatAppearsBeforeRename()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/target.txt");
    const QString staged = AtomicFile::stagingPath(target, QStringLiteral("test"));
    write(staged, "new");

    // The destination name was free when the copy started. Another program
    // creates a file there just before the staged copy is published. Without
    // the user's approval, publish must refuse and leave that file untouched.
    write(target, "newcomer");

    QString error;
    QVERIFY(!AtomicFile::publish(staged, target, &error, true, true, false));
    QVERIFY(!error.isEmpty());
    QCOMPARE(read(target), QByteArray("newcomer"));
    QVERIFY(!QFileInfo::exists(staged));
}

void TestAtomicFile::publishKeepsTargetWhenStagedIsMissing()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/target.txt");
    write(target, "old");

    QString error;
    QVERIFY(!AtomicFile::publish(tmp.path() + QStringLiteral("/missing.tmp"), target, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(read(target), QByteArray("old"));
}

void TestAtomicFile::publishRefusesDirectoryTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(target));
    const QString staged = tmp.path() + QStringLiteral("/staged");
    write(staged, "new");

    QString error;
    QVERIFY(!AtomicFile::publish(staged, target, &error));
    QVERIFY(QDir(target).exists());
}

void TestAtomicFile::writeReplacesAndKeepsPermissions()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/notes.txt");
    write(target, "old");
    QVERIFY(QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner));

    QString error;
    QVERIFY(AtomicFile::write(target, QByteArray("new"), &error));
    QVERIFY(error.isEmpty());
    QCOMPARE(read(target), QByteArray("new"));
#ifdef Q_OS_WIN
    // Windows has no group/other permission bits to preserve: QFile always
    // reports the user bits and only the read-only attribute is real, so there
    // is nothing here to assert beyond what the replacement already proved.
    QVERIFY((QFileInfo(target).permissions() & QFileDevice::ReadOwner) != 0);
#else
    const QFileDevice::Permissions permissions = QFileInfo(target).permissions();
    QVERIFY((permissions & QFileDevice::ReadOwner) != 0);
    QVERIFY((permissions & QFileDevice::WriteOwner) != 0);
    // The replaced file must not be readable or writable by anyone else.
    QCOMPARE(permissions
                 & (QFileDevice::ReadGroup | QFileDevice::WriteGroup
                    | QFileDevice::ReadOther | QFileDevice::WriteOther),
             QFileDevice::Permissions());
#endif
}

void TestAtomicFile::writeFailureKeepsOriginal()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString target = tmp.path() + QStringLiteral("/blocked");
    QVERIFY(QDir().mkpath(target));

    QString error;
    QVERIFY(!AtomicFile::write(target, QByteArray("data"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(QDir(target).exists());
}

void TestAtomicFile::writeThroughSymlinkKeepsTheLink()
{
#ifdef Q_OS_WIN
    // QFile::link() creates a .lnk shortcut on Windows, not a filesystem link,
    // so there is no link for a write to follow and keep.
    QSKIP("Windows has no unprivileged symbolic links for QFile::link() to make.");
#endif
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString real = tmp.path() + QStringLiteral("/real.txt");
    write(real, "old");
    const QString link = tmp.path() + QStringLiteral("/link.txt");
    QVERIFY(QFile::link(real, link));

    QString error;
    QVERIFY(AtomicFile::write(link, QByteArray("new"), &error));
    QVERIFY(error.isEmpty());

    // Writing through a link replaces the file it names and keeps the link.
    QVERIFY(QFileInfo(link).isSymLink());
    QCOMPARE(read(real), QByteArray("new"));
    QCOMPARE(read(link), QByteArray("new"));

    // A dangling link has no file to write, and is not replaced either.
    const QString dangling = tmp.path() + QStringLiteral("/dangling.txt");
    QVERIFY(QFile::link(tmp.path() + QStringLiteral("/nowhere.txt"), dangling));
    QVERIFY(!AtomicFile::write(dangling, QByteArray("x"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(QFileInfo(dangling).isSymLink());
}

void TestAtomicFile::publishIntoADeepFolderReplacesTheTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());
    QVERIFY2(deep.size() > 259, qPrintable(QString::number(deep.size())));

    // A first write makes the target, then a second replaces a file that is
    // already there, which is the path a rename over an existing name takes.
    const QString target = QDir(deep).filePath(QStringLiteral("target.txt"));
    QString error;
    QVERIFY2(AtomicFile::write(target, QByteArray("old"), &error), qPrintable(error));
    QCOMPARE(read(target), QByteArray("old"));
    QVERIFY2(AtomicFile::write(target, QByteArray("new"), &error), qPrintable(error));
    QCOMPARE(read(target), QByteArray("new"));
    QVERIFY(error.isEmpty());

    // The same through publish, with the staged copy made here.
    const QString staged = AtomicFile::stagingPath(target, QStringLiteral("deep"));
    write(staged, "newer");
    QVERIFY2(AtomicFile::publish(staged, target, &error), qPrintable(error));
    QCOMPARE(read(target), QByteArray("newer"));
    QVERIFY(!QFileInfo::exists(staged));

    QVERIFY2(stagedLeftovers(deep).isEmpty(), qPrintable(stagedLeftovers(deep).join(',')));
}

void TestAtomicFile::failedPublishInADeepFolderLeavesNothingBehind()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString deep = makeDeepFolder(tmp.path());
    QVERIFY(!deep.isEmpty());

    const QString folderTarget = QDir(deep).filePath(QStringLiteral("taken"));
    QVERIFY(QDir().mkpath(folderTarget));
    const QString staged = AtomicFile::stagingPath(folderTarget, QStringLiteral("deep"));
    write(staged, "new");

    // A rename onto a folder cannot work, and the staged copy must not be left
    // in the deep folder for nobody to find.
    QString error;
    QVERIFY(!AtomicFile::publish(staged, folderTarget, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(QFileInfo(folderTarget).isDir());
    QVERIFY(!QFileInfo::exists(staged));
    QVERIFY2(stagedLeftovers(deep).isEmpty(), qPrintable(stagedLeftovers(deep).join(',')));

    // A write that fails the same way leaves nothing either.
    error.clear();
    QVERIFY(!AtomicFile::write(folderTarget, QByteArray("data"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(QFileInfo(folderTarget).isDir());
    QVERIFY2(stagedLeftovers(deep).isEmpty(), qPrintable(stagedLeftovers(deep).join(',')));
}

QTEST_MAIN(TestAtomicFile)
#include "test_atomicfile.moc"
