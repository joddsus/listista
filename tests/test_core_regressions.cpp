#include <QtTest/QtTest>

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <memory>

#include "command.h"
#include "dirmodel.h"
#include "duplicatefinder.h"
#include "fileops.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "rawname.h"
#include "rawtext.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

#if defined(Q_OS_UNIX)
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

#if defined(Q_OS_UNIX)
bool createRawFile(const QByteArray &path, const QByteArray &content)
{
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    const bool written = ::write(fd, content.constData(), size_t(content.size()))
        == qint64(content.size());
    ::close(fd);
    return written;
}

QByteArray readRawFile(const QByteArray &path)
{
    QByteArray data;
    const int fd = ::open(path.constData(), O_RDONLY);
    if (fd < 0)
        return data;
    char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got <= 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(fd);
    return data;
}

bool canMakeRawName(const QTemporaryDir &folder)
{
    const QByteArray probe = QFile::encodeName(folder.path()) + QByteArrayLiteral("/.raw-probe-\xff");
    if (!createRawFile(probe, QByteArrayLiteral("x")))
        return false;
    ::unlink(probe.constData());
    return true;
}

bool writeSparseTestFile(const QString &path, qint64 size)
{
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    const bool ok = ::pwrite(fd, "head", 4, 0) == 4
        && ::pwrite(fd, "tail", 4, off_t(size - 4)) == 4 && ::ftruncate(fd, off_t(size)) == 0;
    ::close(fd);
    return ok;
}

// A temporary folder whose filesystem stores holes. The default temporary
// folder may sit on a network mount that does not; a tmpfs usually does.
QString chooseSparseRoot(QTemporaryDir &fallback, QTemporaryDir &shm, qint64 size)
{
    for (QTemporaryDir *candidate : {&fallback, &shm}) {
        if (!candidate->isValid())
            continue;
        const QString probe = QDir(candidate->path()).filePath(QStringLiteral("sparse-probe.bin"));
        if (!writeSparseTestFile(probe, size))
            continue;
        struct stat info = {};
        const bool sparse = ::stat(QFile::encodeName(probe).constData(), &info) == 0
            && info.st_blocks * 512 < size / 2;
        QFile::remove(probe);
        if (sparse)
            return candidate->path();
    }
    return QString();
}
#endif

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool written = file.write(data) == data.size();
    file.close();
    return written;
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

int rowOf(Panel *panel, const QString &name)
{
    for (int row = 0; row < panel->model()->rowCount(); ++row) {
        if (panel->model()->index(row, 0).data(Qt::DisplayRole).toString() == name)
            return row;
    }
    return -1;
}

void selectRow(Panel *panel, int row)
{
    QVERIFY(row >= 0);
    panel->view()->selectionModel()->select(panel->model()->index(row, 0),
                                            QItemSelectionModel::ClearAndSelect);
    panel->view()->setCurrentIndex(panel->model()->index(row, 0));
}

void runCommand(const QString &id)
{
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(id, context));
}

// The rename command asks for the new name in a modal box. Answer it from
// inside the dialog's own event loop, like the preview-window suite does.
void answerNextRename(const QString &name)
{
    QTimer::singleShot(0, [name]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QInputDialog *>(widget)) {
                dialog->setTextValue(name);
                dialog->accept();
                return;
            }
        }
    });
}

} // namespace

// Regression cases for core file operations that the older suites did not
// drive through the real window: ordinary move undo, undo of a rename when the
// old name is occupied again, and trash metadata collisions.
class TestCoreRegressions : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void ordinaryMoveUndoPutsTheFileBack();
    void undoRenameRefusesOccupiedOriginalName();
    void trashNameDoesNotOverwriteOrphanInfo();
    void keepBothRawNameFindsNextNameAfterOldLimit();
    void keepBothCopyFindsNextNameAfterOldLimit();
    void restoreFromTrashFindsNextNameAfterOldLimit();
    void rawRestoreFromTrashFindsNextNameAfterOldLimit();
    void copySparseFileStaysSparse();
    void copyRefusesWhenFreeSpaceIsTooLow();
    void rawCopyEntryKeepsSparseFileSparse();
    void rawCopyEntryRefusesWhenFreeSpaceIsTooLow();
    void copySparseFtruncateFailureLeavesNoPartialFile();
    void rawCopyEntryWriteFailureRemovesStagedFile();
    void localVfsCopiesKeepSparseFilesSparse();
    void sparseCopyKeepsHolesAtStartMiddleAndEnd();
    void moveKeepsOriginalWhenCopyStops();
    void rawMoveWriteFailureKeepsOriginalAndEarlierTarget();
    void moveSameVolumeIsADirectRename();
    void moveAcrossFilesystemsKeepsOriginalOnLateChange();
    void moveMergeKeepsExistingFilesAndDetectsLateDestinationChange();
    void rawMoveKeepsOriginalWhenSourceOrDestinationChanges();
    void duplicateFinderChecksWholeFileAfterPrefixMatch();
    void createHardLinkSharesTheFile();
    void createHardLinkRefusesUnsafeTargets();
    void createHardLinkCommandUsesSelectedFile();
    void rawTextReadRoundTripsOnEveryPlatform();
    void rawTextSameSecondMillisecondEditOnEveryPlatform();

private:
    QString sourcePath() const { return QDir(m_root.path()).filePath(QStringLiteral("source")); }
    QString destPath() const { return QDir(m_root.path()).filePath(QStringLiteral("dest")); }

    QTemporaryDir m_config;
    QTemporaryDir m_root;
    QString m_sourceUri;
    QString m_destUri;
};

void TestCoreRegressions::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_root.isValid());
    qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("CoreRegressionsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());

    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("source")));
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("dest")));
    m_sourceUri = QUrl::fromLocalFile(sourcePath()).toString();
    m_destUri = QUrl::fromLocalFile(destPath()).toString();
}

void TestCoreRegressions::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), true);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestCoreRegressions::cleanup()
{
    QDir(QDir(m_config.path()).filePath(QStringLiteral("Trash"))).removeRecursively();
    QDir(QDir(m_config.path()).filePath(QStringLiteral("listista"))).removeRecursively();
    for (const QString &root : {sourcePath(), destPath()}) {
        const QStringList names
            = QDir(root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QString &name : names) {
            const QString path = QDir(root).filePath(name);
            if (QFileInfo(path).isDir() && !QFileInfo(path).isSymLink())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
        }
    }
}

void TestCoreRegressions::ordinaryMoveUndoPutsTheFileBack()
{
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("move-me.txt"));
    const QString destination = QDir(destPath()).filePath(QStringLiteral("move-me.txt"));
    const QByteArray payload("moved by the window, then restored by undo");
    QVERIFY(writeFile(source, payload));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    selectRow(panel, rowOf(panel, QStringLiteral("move-me.txt")));

    runCommand(QStringLiteral("file.move"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(destination), payload, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(source), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(source), payload, 5000);
    QVERIFY2(!QFileInfo::exists(destination),
             qPrintable(window.statusBar()->currentMessage()));
    window.close();
}

void TestCoreRegressions::undoRenameRefusesOccupiedOriginalName()
{
    const QString original = QDir(sourcePath()).filePath(QStringLiteral("old.txt"));
    const QString renamed = QDir(sourcePath()).filePath(QStringLiteral("new.txt"));
    QVERIFY(writeFile(original, "the original file"));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    selectRow(panel, rowOf(panel, QStringLiteral("old.txt")));

    answerNextRename(QStringLiteral("new.txt"));
    runCommand(QStringLiteral("file.rename"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(renamed), QByteArray("the original file"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(original), 5000);

    // Another file takes the old name before the user presses Undo. The undo
    // must refuse, not replace the file that is there now.
    QVERIFY(writeFile(original, "a newer file that took the old name"));

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("already exists")), 5000);
    QCOMPARE(readFile(original), QByteArray("a newer file that took the old name"));
    QCOMPARE(readFile(renamed), QByteArray("the original file"));
    window.close();
}

void TestCoreRegressions::trashNameDoesNotOverwriteOrphanInfo()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QSKIP("This case checks the freedesktop home trash record layout.");
#endif
    const QString base = QDir(m_config.path()).filePath(QStringLiteral("Trash"));
    QVERIFY(QDir().mkpath(base + QStringLiteral("/files")));
    QVERIFY(QDir().mkpath(base + QStringLiteral("/info")));

    const QString orphanInfo = base + QStringLiteral("/info/same.txt.trashinfo");
    const QByteArray orphanRecord("a record that belongs to an older trash entry");
    QVERIFY(writeFile(orphanInfo, orphanRecord));

    const QString source = QDir(sourcePath()).filePath(QStringLiteral("same.txt"));
    QVERIFY(writeFile(source, "the file being trashed now"));

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({source});
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.errors.join(QLatin1Char('\n'))));
    QCOMPARE(result.trashed.size(), 1);
    QCOMPARE(result.names.size(), 1);
    QVERIFY2(result.names.first() != QStringLiteral("same.txt"),
             "the existing trash record name was reused");

    // The old record, the new record and the stored file must all survive.
    QCOMPARE(readFile(orphanInfo), orphanRecord);
    const QString newInfo = base + QStringLiteral("/info/") + result.names.first()
        + QStringLiteral(".trashinfo");
    QVERIFY2(QFileInfo::exists(newInfo), qPrintable(newInfo));
    // The record stores the path percent-encoded, as the freedesktop format
    // asks (a Windows drive colon becomes %3A). Decode before comparing so the
    // stored form and the decoded path are both checked.
    const QByteArray newRecord = readFile(newInfo);
    const int pathLine = newRecord.indexOf("Path=");
    QVERIFY2(pathLine >= 0, qPrintable(QString::fromUtf8(newRecord)));
    QByteArray encodedPath = newRecord.mid(pathLine + 5);
    const int lineEnd = encodedPath.indexOf('\n');
    if (lineEnd >= 0)
        encodedPath.truncate(lineEnd);
    QCOMPARE(QUrl::fromPercentEncoding(encodedPath), source);
    QCOMPARE(readFile(base + QStringLiteral("/files/") + result.names.first()),
             QByteArray("the file being trashed now"));
}

void TestCoreRegressions::keepBothRawNameFindsNextNameAfterOldLimit()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    if (!canMakeRawName(folder))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    const QByteArray leaf = QByteArrayLiteral("keep-\xff.txt");
    const QByteArray dir = QFile::encodeName(folder.path());
    QVERIFY(createRawFile(dir + '/' + leaf, QByteArrayLiteral("existing")));
    for (int i = 2; i < 10000; ++i) {
        const QByteArray name = QByteArrayLiteral("keep-\xff (") + QByteArray::number(i)
            + QByteArrayLiteral(").txt");
        QVERIFY(createRawFile(dir + '/' + name, QByteArrayLiteral("taken")));
    }

    const QByteArray unique = RawName::uniqueName(dir, leaf);
    QCOMPARE(unique, QByteArrayLiteral("keep-\xff (10000).txt"));

    for (int i = 2; i < 10000; ++i) {
        const QByteArray name = QByteArrayLiteral("keep-\xff (") + QByteArray::number(i)
            + QByteArrayLiteral(").txt");
        ::unlink((dir + '/' + name).constData());
    }
    ::unlink((dir + '/' + leaf).constData());
    ::rmdir(dir.constData());
#endif
}

void TestCoreRegressions::keepBothCopyFindsNextNameAfterOldLimit()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));

    const QString source = QDir(sourceDir).filePath(QStringLiteral("bulk.bin"));
    QVERIFY(writeFile(source, "new data"));
    QVERIFY(writeFile(QDir(targetDir).filePath(QStringLiteral("bulk.bin")), "old data"));
    for (int i = 2; i < 10000; ++i) {
        const QString name = QStringLiteral("bulk (%1).bin").arg(i);
        QVERIFY(writeFile(QDir(targetDir).filePath(name), "taken"));
    }

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictKeepBoth;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(error.isEmpty());

    QCOMPARE(readFile(QDir(targetDir).filePath(QStringLiteral("bulk.bin"))),
             QByteArray("old data"));
    QCOMPARE(readFile(QDir(targetDir).filePath(QStringLiteral("bulk (10000).bin"))),
             QByteArray("new data"));
}

void TestCoreRegressions::restoreFromTrashFindsNextNameAfterOldLimit()
{
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("restore-me.txt"));
    QVERIFY(writeFile(source, "from the trash"));

    const FileOps::TrashResult trashed = FileOps::moveToTrashDetailed({source});
    QVERIFY2(trashed.failed.isEmpty(), qPrintable(trashed.errors.join(QLatin1Char('\n'))));
    QCOMPARE(trashed.names.size(), 1);
    QVERIFY(!QFileInfo::exists(source));

    QVERIFY(writeFile(source, "occupied original"));
    for (int i = 2; i < 10000; ++i) {
        const QString name = QStringLiteral("restore-me (%1).txt").arg(i);
        QVERIFY(writeFile(QDir(sourcePath()).filePath(name), "taken"));
    }

    QVector<FileOps::TrashRef> refs;
    for (int i = 0; i < trashed.names.size(); ++i)
        refs.append({trashed.bases.value(i), trashed.names.at(i)});
    QString error;
    QVERIFY2(FileOps::restoreTrash(refs, &error), qPrintable(error));
    QCOMPARE(readFile(source), QByteArray("occupied original"));
    QCOMPARE(readFile(QDir(sourcePath()).filePath(QStringLiteral("restore-me (10000).txt"))),
             QByteArray("from the trash"));
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    QVERIFY(!QFileInfo::exists(QDir(m_config.path())
                                   .filePath(QStringLiteral("Trash/info/") + trashed.names.first()
                                             + QStringLiteral(".trashinfo"))));
#endif
}

void TestCoreRegressions::rawRestoreFromTrashFindsNextNameAfterOldLimit()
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

    const QByteArray leaf = QByteArrayLiteral("raw-\xff.txt");
    const QByteArray dir = QFile::encodeName(folder.path());
    const QByteArray original = dir + '/' + leaf;
    QVERIFY(createRawFile(original, QByteArrayLiteral("from the trash")));

    QString error;
    QByteArray stored;
    QVERIFY2(RawName::trash(original, QFile::encodeName(base.path()), &error, &stored),
             qPrintable(error));
    QVERIFY(!stored.isEmpty());

    QVERIFY(createRawFile(original, QByteArrayLiteral("occupied original")));
    for (int i = 2; i < 10000; ++i) {
        const QByteArray name = QByteArrayLiteral("raw-\xff (") + QByteArray::number(i)
            + QByteArrayLiteral(").txt");
        QVERIFY(createRawFile(dir + '/' + name, QByteArrayLiteral("taken")));
    }

    QByteArray restored;
    QVERIFY2(RawName::restoreFromTrash(QFile::encodeName(base.path()), stored, &error, &restored),
             qPrintable(error));
    QCOMPARE(restored, dir + QByteArrayLiteral("/raw-\xff (10000).txt"));
    QCOMPARE(readRawFile(original), QByteArrayLiteral("occupied original"));
    QCOMPARE(readRawFile(restored), QByteArrayLiteral("from the trash"));

    for (int i = 2; i < 10000; ++i) {
        const QByteArray name = QByteArrayLiteral("raw-\xff (") + QByteArray::number(i)
            + QByteArrayLiteral(").txt");
        ::unlink((dir + '/' + name).constData());
    }
    ::unlink(dir + QByteArrayLiteral("/raw-\xff (10000).txt").constData());
    ::unlink(original.constData());
    ::rmdir(dir.constData());
#endif
}

void TestCoreRegressions::copySparseFileStaysSparse()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Sparse holes are checked on Unix.");
#else
    const qint64 size = 16 * 1024 * 1024;
    // The temporary folder may sit on a filesystem that stores no holes (for
    // example a network mount). Try it first, then a tmpfs if one exists.
    QTemporaryDir defaultRoot;
    QTemporaryDir shmRoot(QStringLiteral("/dev/shm/listista-sparse-XXXXXX"));
    QString root;
    for (QTemporaryDir *candidate : {&defaultRoot, &shmRoot}) {
        if (!candidate->isValid())
            continue;
        QVERIFY(QDir(candidate->path()).mkpath(QStringLiteral("probe")));
        const QString probe = QDir(candidate->path()).filePath(QStringLiteral("probe/sparse.bin"));
        const int fd = ::open(QFile::encodeName(probe).constData(),
                              O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0)
            continue;
        ::pwrite(fd, "head", 4, 0);
        ::pwrite(fd, "tail", 4, off_t(size - 4));
        ::ftruncate(fd, off_t(size));
        ::close(fd);
        struct stat probeStat = {};
        const bool sparse = ::stat(QFile::encodeName(probe).constData(), &probeStat) == 0
            && probeStat.st_blocks * 512 < size / 2;
        QFile::remove(probe);
        QDir().rmdir(QDir(candidate->path()).filePath(QStringLiteral("probe")));
        if (sparse) {
            root = candidate->path();
            break;
        }
    }
    if (root.isEmpty())
        QSKIP("No writable filesystem here stores holes in a sparse file.");

    const QString sourceDir = QDir(root).filePath(QStringLiteral("sparse-source"));
    const QString destDir = QDir(root).filePath(QStringLiteral("sparse-dest"));
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(destDir));
    const QString source = QDir(sourceDir).filePath(QStringLiteral("sparse.bin"));
    const int fd = ::open(QFile::encodeName(source).constData(), O_WRONLY | O_CREAT | O_TRUNC,
                          0644);
    QVERIFY(fd >= 0);
    QCOMPARE(::pwrite(fd, "head", 4, 0), ssize_t(4));
    QCOMPARE(::pwrite(fd, "tail", 4, off_t(size - 4)), ssize_t(4));
    QCOMPARE(::ftruncate(fd, off_t(size)), 0);
    ::close(fd);

    struct stat sourceStat = {};
    QCOMPARE(::stat(QFile::encodeName(source).constData(), &sourceStat), 0);

    QByteArray expected(int(size), '\0');
    expected.replace(0, 4, QByteArrayLiteral("head"));
    expected.replace(int(size) - 4, 4, QByteArrayLiteral("tail"));

    // The free-space check counts the blocks the sparse file occupies, so the
    // copy is allowed even when the logical size is far larger than the room.
    FileOps::Progress progress;
    progress.availableBytes = qint64(sourceStat.st_blocks) * 512;
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, destDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(error.isEmpty());

    const QString destination = QDir(destDir).filePath(QStringLiteral("sparse.bin"));
    struct stat destStat = {};
    QCOMPARE(::stat(QFile::encodeName(destination).constData(), &destStat), 0);
    QCOMPARE(qint64(destStat.st_size), size);
    QVERIFY2(destStat.st_blocks * 512 < size / 4,
             qPrintable(QStringLiteral("the copy took %1 bytes on disk for %2 logical bytes")
                            .arg(qint64(destStat.st_blocks) * 512)
                            .arg(size)));
    QCOMPARE(readFile(destination), expected);
#endif
}

void TestCoreRegressions::copyRefusesWhenFreeSpaceIsTooLow()
{
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("needs-space.bin"));
    const QByteArray payload(4096, 'n');
    QVERIFY(writeFile(source, payload));

    FileOps::Progress progress;
    progress.availableBytes = 100;
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, destPath(), false, &error, progress);
    QVERIFY(result.failed.contains(source));
    QVERIFY2(result.error.contains(QStringLiteral("Not enough free space")),
             qPrintable(result.error));
    QVERIFY(error.contains(QStringLiteral("Not enough free space")));
    QCOMPARE(result.itemsCopied, 0);

    // Nothing was written: no file, no staged sibling, and the source is intact.
    QCOMPARE(QDir(destPath()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
    QCOMPARE(readFile(source), payload);

    // The URI entry point makes the same refusal before it writes anything.
    const FileOps::CopyItem item{QUrl::fromLocalFile(source).toString(), false};
    QString uriError;
    const FileOps::Result uriResult
        = FileOps::copyUrisResult({item}, destPath(), false, &uriError, progress);
    QVERIFY(uriResult.failed.contains(item.uri));
    QVERIFY2(uriResult.error.contains(QStringLiteral("Not enough free space")),
             qPrintable(uriResult.error));
    QCOMPARE(QDir(destPath()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());

    // The same job with room for the file completes.
    progress.availableBytes = payload.size();
    error.clear();
    const FileOps::Result enough
        = FileOps::copyAllResult({source}, destPath(), false, &error, progress);
    QVERIFY2(enough.failed.isEmpty(), qPrintable(enough.error));
    QVERIFY(error.isEmpty());
    QCOMPARE(readFile(QDir(destPath()).filePath(QStringLiteral("needs-space.bin"))), payload);
}

void TestCoreRegressions::rawCopyEntryKeepsSparseFileSparse()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Sparse holes are checked on Unix.");
#else
    const qint64 size = 16 * 1024 * 1024;
    QTemporaryDir fallback;
    QTemporaryDir shm(QStringLiteral("/dev/shm/listista-rawsparse-XXXXXX"));
    const QString root = chooseSparseRoot(fallback, shm, size);
    if (root.isEmpty())
        QSKIP("No writable filesystem here stores holes in a sparse file.");
    QVERIFY(QDir().mkpath(root + QStringLiteral("/src")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/dst")));
    const QString source = root + QStringLiteral("/src/raw.bin");
    const QString destination = root + QStringLiteral("/dst/raw.bin");
    QVERIFY(writeSparseTestFile(source, size));
    struct stat sourceStat = {};
    QCOMPARE(::stat(QFile::encodeName(source).constData(), &sourceStat), 0);

    QByteArray expected(int(size), '\0');
    expected.replace(0, 4, QByteArrayLiteral("head"));
    expected.replace(int(size) - 4, 4, QByteArrayLiteral("tail"));

    FileOps::Progress progress;
    progress.availableBytes = qint64(sourceStat.st_blocks) * 512;
    QString error;
    QVERIFY2(RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(destination),
                                progress, &error),
             qPrintable(error));
    QVERIFY(error.isEmpty());

    struct stat destStat = {};
    QCOMPARE(::stat(QFile::encodeName(destination).constData(), &destStat), 0);
    QCOMPARE(qint64(destStat.st_size), size);
    QVERIFY2(destStat.st_blocks * 512 < size / 4,
             qPrintable(QStringLiteral("the raw copy took %1 bytes on disk for %2 logical bytes")
                            .arg(qint64(destStat.st_blocks) * 512)
                            .arg(size)));
    QCOMPARE(readFile(destination), expected);
#endif
}

void TestCoreRegressions::rawCopyEntryRefusesWhenFreeSpaceIsTooLow()
{
#if !defined(Q_OS_UNIX)
    QSKIP("RawName::copyEntry is Unix-only.");
#else
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/dst")));
    const QString source = root.path() + QStringLiteral("/source.bin");
    const QString destination = root.path() + QStringLiteral("/dst/source.bin");
    const QByteArray payload(4096, 's');
    QVERIFY(writeFile(source, payload));

    FileOps::Progress progress;
    progress.availableBytes = 100;
    QString error;
    QVERIFY(!RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(destination),
                                progress, &error));
    QVERIFY2(error.contains(QStringLiteral("Not enough free space")), qPrintable(error));
    QVERIFY(!QFileInfo::exists(destination));
    QCOMPARE(QDir(root.path() + QStringLiteral("/dst"))
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());

    // The same copy with room for the source blocks completes.
    progress.availableBytes = 64 * 1024;
    error.clear();
    QVERIFY2(RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(destination),
                                progress, &error),
             qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(readFile(destination), payload);
#endif
}

void TestCoreRegressions::copySparseFtruncateFailureLeavesNoPartialFile()
{
#if !defined(Q_OS_UNIX)
    QSKIP("A file-size limit is a Unix control.");
#else
    const qint64 size = 16 * 1024 * 1024;
    QTemporaryDir fallback;
    QTemporaryDir shm(QStringLiteral("/dev/shm/listista-limitsparse-XXXXXX"));
    const QString root = chooseSparseRoot(fallback, shm, size);
    if (root.isEmpty())
        QSKIP("No writable filesystem here stores holes in a sparse file.");
    QVERIFY(QDir().mkpath(root + QStringLiteral("/src")));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/dst")));
    const QString source = root + QStringLiteral("/src/big.bin");
    QVERIFY(writeSparseTestFile(source, size));

    struct rlimit before = {};
    if (::getrlimit(RLIMIT_FSIZE, &before) != 0)
        QSKIP("this process has no file-size limit to make a write fail");
    if (before.rlim_max != RLIM_INFINITY && before.rlim_max < 1024 * 1024)
        QSKIP("this process may not lower its file-size limit");
    ::signal(SIGXFSZ, SIG_IGN);
    struct rlimit small = before;
    small.rlim_cur = 1024 * 1024;
    if (::setrlimit(RLIMIT_FSIZE, &small) != 0)
        QSKIP("this process may not lower its file-size limit");

    // The pre-flight check passes (the source blocks fit easily): the failure
    // comes from the file-size limit while the sparse file is extended.
    FileOps::Progress progress;
    progress.availableBytes = qint64(1) << 40;
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, root + QStringLiteral("/dst"), false, &error, progress);
    ::setrlimit(RLIMIT_FSIZE, &before);

    QVERIFY2(!result.failed.isEmpty(), "a write that stops must fail the item");
    QCOMPARE(result.itemsCopied, 0);
    QVERIFY2(error.contains(QStringLiteral("disk full")), qPrintable(error));
    QCOMPARE(QDir(root + QStringLiteral("/dst"))
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
    struct stat sourceStat = {};
    QCOMPARE(::stat(QFile::encodeName(source).constData(), &sourceStat), 0);
    QCOMPARE(qint64(sourceStat.st_size), size);
#endif
}

void TestCoreRegressions::rawCopyEntryWriteFailureRemovesStagedFile()
{
#if !defined(Q_OS_UNIX)
    QSKIP("A file-size limit is a Unix control.");
#else
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/dst")));
    const QString source = root.path() + QStringLiteral("/dense.bin");
    const QString destination = root.path() + QStringLiteral("/dst/dense.bin");
    QVERIFY(writeFile(source, QByteArray(1024 * 1024, 'd')));

    struct rlimit before = {};
    if (::getrlimit(RLIMIT_FSIZE, &before) != 0)
        QSKIP("this process has no file-size limit to make a write fail");
    if (before.rlim_max != RLIM_INFINITY && before.rlim_max < 64 * 1024)
        QSKIP("this process may not lower its file-size limit");
    ::signal(SIGXFSZ, SIG_IGN);
    struct rlimit small = before;
    small.rlim_cur = 64 * 1024;
    if (::setrlimit(RLIMIT_FSIZE, &small) != 0)
        QSKIP("this process may not lower its file-size limit");

    FileOps::Progress progress;
    progress.availableBytes = qint64(1) << 40;
    QString error;
    const bool ok = RawName::copyEntry(QFile::encodeName(source),
                                       QFile::encodeName(destination), progress, &error);
    ::setrlimit(RLIMIT_FSIZE, &before);

    QVERIFY(!ok);
    QVERIFY2(error.contains(QStringLiteral("disk full")), qPrintable(error));
    QVERIFY(!QFileInfo::exists(destination));
    QCOMPARE(QDir(root.path() + QStringLiteral("/dst"))
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
    QCOMPARE(readFile(source), QByteArray(1024 * 1024, 'd'));
#endif
}

void TestCoreRegressions::localVfsCopiesKeepSparseFilesSparse()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Sparse holes are checked on Unix.");
#else
    const qint64 size = 16 * 1024 * 1024;
    QTemporaryDir fallback;
    QTemporaryDir shm(QStringLiteral("/dev/shm/listista-vfssparse-XXXXXX"));
    const QString root = chooseSparseRoot(fallback, shm, size);
    if (root.isEmpty())
        QSKIP("No writable filesystem here stores holes in a sparse file.");
    const QString srcDir = root + QStringLiteral("/vfs-src");
    const QString fetchedDir = root + QStringLiteral("/vfs-fetch");
    const QString localDir = root + QStringLiteral("/vfs-local");
    const QString putDir = root + QStringLiteral("/vfs-put");
    QVERIFY(QDir().mkpath(srcDir));
    QVERIFY(QDir().mkpath(fetchedDir));
    QVERIFY(QDir().mkpath(localDir));
    QVERIFY(QDir().mkpath(putDir));
    const QString source = srcDir + QStringLiteral("/sparse.bin");
    QVERIFY(writeSparseTestFile(source, size));
    QByteArray expected(int(size), '\0');
    expected.replace(0, 4, QByteArrayLiteral("head"));
    expected.replace(int(size) - 4, 4, QByteArrayLiteral("tail"));

    const QString fetched = fetchedDir + QStringLiteral("/sparse.bin");
    QString error;
    QVERIFY2(Vfs::instance().fetch(QUrl::fromLocalFile(source).toString(), fetched, &error),
             qPrintable(error));
    const QString localFetched = localDir + QStringLiteral("/sparse.bin");
    LocalBackend backend;
    VfsUri sourceUri;
    sourceUri.scheme = QStringLiteral("file");
    sourceUri.path = source;
    QVERIFY2(backend.fetch(sourceUri, localFetched, &error), qPrintable(error));
    const QString put = putDir + QStringLiteral("/sparse.bin");
    VfsUri putUri;
    putUri.scheme = QStringLiteral("file");
    putUri.path = putDir;
    QVERIFY2(backend.putWithReplace(putUri, QStringLiteral("sparse.bin"), source, &error, false),
             qPrintable(error));

    for (const QString &destination : {fetched, localFetched, put}) {
        struct stat info = {};
        QCOMPARE(::stat(QFile::encodeName(destination).constData(), &info), 0);
        QCOMPARE(qint64(info.st_size), size);
        QVERIFY2(info.st_blocks * 512 < size / 4,
                 qPrintable(QStringLiteral("%1 took %2 bytes on disk for %3 logical bytes")
                                .arg(destination)
                                .arg(qint64(info.st_blocks) * 512)
                                .arg(size)));
        QCOMPARE(readFile(destination), expected);
    }
#endif
}

void TestCoreRegressions::sparseCopyKeepsHolesAtStartMiddleAndEnd()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Sparse holes are checked on Unix.");
#else
    const qint64 size = 16 * 1024 * 1024;
    QTemporaryDir fallback;
    QTemporaryDir shm(QStringLiteral("/dev/shm/listista-shapes-XXXXXX"));
    const QString root = chooseSparseRoot(fallback, shm, size);
    if (root.isEmpty())
        QSKIP("No writable filesystem here stores holes in a sparse file.");

    struct Shape {
        const char *name;
        QVector<QPair<qint64, QByteArray>> extents;
    };
    const QVector<Shape> shapes = {
        {"hole-first.bin", {{size - 4, QByteArrayLiteral("tail")}}},
        {"hole-middle.bin",
         {{0, QByteArrayLiteral("head")}, {size - 4, QByteArrayLiteral("tail")}}},
        {"hole-last.bin", {{0, QByteArrayLiteral("head")}}},
        {"dense.bin", {{0, QByteArray(64 * 1024, 'd')}}},
    };

    for (int index = 0; index < shapes.size(); ++index) {
        const Shape &shape = shapes.at(index);
        const bool sparse = index < 3;
        const qint64 fileSize = sparse ? size : qint64(shape.extents.first().second.size());
        const QString base = root + QStringLiteral("/shape-%1").arg(index);
        QVERIFY(QDir().mkpath(base + QStringLiteral("/src")));
        QVERIFY(QDir().mkpath(base + QStringLiteral("/files-copy")));
        QVERIFY(QDir().mkpath(base + QStringLiteral("/raw-copy")));
        QVERIFY(QDir().mkpath(base + QStringLiteral("/vfs-fetch")));
        const QString name = QString::fromLatin1(shape.name);
        const QString source = base + QStringLiteral("/src/") + name;

        QByteArray expected(int(fileSize), '\0');
        for (const auto &extent : shape.extents)
            expected.replace(int(extent.first), extent.second.size(), extent.second);

        const int fd = ::open(QFile::encodeName(source).constData(),
                              O_WRONLY | O_CREAT | O_TRUNC, 0644);
        QVERIFY(fd >= 0);
        for (const auto &extent : shape.extents) {
            QCOMPARE(::pwrite(fd, extent.second.constData(), size_t(extent.second.size()),
                              off_t(extent.first)),
                     ssize_t(extent.second.size()));
        }
        QCOMPARE(::ftruncate(fd, off_t(fileSize)), 0);
        ::close(fd);

        // The original, read back independently, is the reference for both
        // the logical size and every byte of the copies.
        QCOMPARE(readFile(source), expected);
        struct stat sourceStat = {};
        QCOMPARE(::stat(QFile::encodeName(source).constData(), &sourceStat), 0);
        QCOMPARE(qint64(sourceStat.st_size), fileSize);

        const auto checkCopy = [&](const QString &destination) {
            struct stat info = {};
            QCOMPARE(::stat(QFile::encodeName(destination).constData(), &info), 0);
            QCOMPARE(qint64(info.st_size), fileSize);
            if (sparse) {
                QVERIFY2(info.st_blocks * 512 < size / 4,
                         qPrintable(QStringLiteral("%1 took %2 bytes on disk for %3 logical bytes")
                                        .arg(destination)
                                        .arg(qint64(info.st_blocks) * 512)
                                        .arg(size)));
            }
            QCOMPARE(readFile(destination), expected);
            QCOMPARE(readFile(destination), readFile(source));
        };

        FileOps::Progress progress;
        progress.availableBytes = qint64(1) << 40;
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, base + QStringLiteral("/files-copy"), false,
                                     &error, progress);
        QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
        QVERIFY(error.isEmpty());
        checkCopy(base + QStringLiteral("/files-copy/") + name);

        QVERIFY2(RawName::copyEntry(QFile::encodeName(source),
                                    QFile::encodeName(base + QStringLiteral("/raw-copy/") + name),
                                    progress, &error),
                 qPrintable(error));
        QVERIFY(error.isEmpty());
        checkCopy(base + QStringLiteral("/raw-copy/") + name);

        const QString fetched = base + QStringLiteral("/vfs-fetch/") + name;
        QVERIFY2(Vfs::instance().fetch(QUrl::fromLocalFile(source).toString(), fetched, &error),
                 qPrintable(error));
        checkCopy(fetched);
    }
#endif
}

void TestCoreRegressions::moveKeepsOriginalWhenCopyStops()
{
#if !defined(Q_OS_UNIX)
    QSKIP("RawName moves are Unix controls.");
#else
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QByteArray payload(1024 * 1024, 'm');
    const QByteArray earlier("earlier target");

    // 1. The source ends early while it is copied (a short read). The raw move
    // must keep the original and publish nothing.
    {
        const QString source = root.path() + QStringLiteral("/short.bin");
        const QByteArray sourceBytes = QFile::encodeName(source);
        QVERIFY(writeFile(source, payload));
        const QString destDir = root.path() + QStringLiteral("/short-dst");
        QVERIFY(QDir().mkpath(destDir));
        bool cut = false;
        FileOps::Progress progress;
        progress.step = [&](qint64) {
            if (!cut) {
                cut = true;
                ::truncate(sourceBytes.constData(), 128);
            }
        };
        QString error;
        const QByteArray destination = QFile::encodeName(destDir + QStringLiteral("/short.bin"));
        QVERIFY(!RawName::moveEntry(sourceBytes, destination, progress, &error));
        QVERIFY2(error.contains(QStringLiteral("changed while it was being copied")),
                 qPrintable(error));
        QVERIFY(cut);
        QVERIFY(QFileInfo::exists(source));
        QCOMPARE(readFile(source).size(), 128);
        QVERIFY(!QFileInfo::exists(destDir + QStringLiteral("/short.bin")));
        QCOMPARE(QDir(destDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList());
    }

    // 2. The same short read through the ordinary move with an earlier target
    // and an approved replace: the source stays and the earlier target is intact.
    {
        const QString source = root.path() + QStringLiteral("/short-files.bin");
        QVERIFY(writeFile(source, payload));
        const QString destDir = root.path() + QStringLiteral("/short-files");
        QVERIFY(QDir().mkpath(destDir));
        const QString destination = destDir + QStringLiteral("/short-files.bin");
        QVERIFY(writeFile(destination, earlier));
        bool cut = false;
        FileOps::Progress progress;
        progress.step = [&](qint64) {
            if (!cut) {
                cut = true;
                ::truncate(QFile::encodeName(source).constData(), 128);
            }
        };
        progress.conflict = [](const QString &, const QString &) {
            return int(FileOps::ConflictReplace);
        };
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, destDir, true, &error, progress);
        QVERIFY(!result.failed.isEmpty());
        QVERIFY2(result.error.contains(QStringLiteral("changed while it was being copied")),
                 qPrintable(result.error));
        QVERIFY(cut);
        QVERIFY(QFileInfo::exists(source));
        QCOMPARE(readFile(source).size(), 128);
        QCOMPARE(readFile(destination), earlier);
        QCOMPARE(QDir(destDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList({QStringLiteral("short-files.bin")}));
    }

    // 3. An abort after the first chunk: the whole original stays.
    {
        const QString source = root.path() + QStringLiteral("/cancel.bin");
        QVERIFY(writeFile(source, payload));
        const QString destDir = root.path() + QStringLiteral("/cancel-dst");
        QVERIFY(QDir().mkpath(destDir));
        int polls = 0;
        FileOps::Progress progress;
        progress.cancelled = [&]() { return ++polls > 1; };
        QString error;
        QVERIFY(!RawName::moveEntry(QFile::encodeName(source),
                                    QFile::encodeName(destDir + QStringLiteral("/cancel.bin")),
                                    progress, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(QFileInfo::exists(source));
        QCOMPARE(readFile(source), payload);
        QVERIFY(!QFileInfo::exists(destDir + QStringLiteral("/cancel.bin")));
        QCOMPARE(QDir(destDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList());
    }
#endif
}

void TestCoreRegressions::rawMoveWriteFailureKeepsOriginalAndEarlierTarget()
{
#if !defined(Q_OS_UNIX)
    QSKIP("A file-size limit is a Unix control.");
#else
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QByteArray payload(1024 * 1024, 'w');
    const QByteArray earlier("earlier target");
    const QString source = root.path() + QStringLiteral("/move-full.bin");
    QVERIFY(writeFile(source, payload));
    const QString destDir = root.path() + QStringLiteral("/move-full-dst");
    QVERIFY(QDir().mkpath(destDir));
    const QString destination = destDir + QStringLiteral("/move-full.bin");
    QVERIFY(writeFile(destination, earlier));

    struct rlimit before = {};
    if (::getrlimit(RLIMIT_FSIZE, &before) != 0)
        QSKIP("this process has no file-size limit to make a write fail");
    if (before.rlim_max != RLIM_INFINITY && before.rlim_max < 64 * 1024)
        QSKIP("this process may not lower its file-size limit");
    ::signal(SIGXFSZ, SIG_IGN);
    struct rlimit small = before;
    small.rlim_cur = 64 * 1024;
    if (::setrlimit(RLIMIT_FSIZE, &small) != 0)
        QSKIP("this process may not lower its file-size limit");

    FileOps::Progress progress;
    progress.availableBytes = qint64(1) << 40;
    QString error;
    const bool ok = RawName::moveEntry(QFile::encodeName(source),
                                       QFile::encodeName(destination), progress, &error,
                                       nullptr, true);
    ::setrlimit(RLIMIT_FSIZE, &before);

    QVERIFY(!ok);
    QVERIFY2(error.contains(QStringLiteral("disk full")), qPrintable(error));
    QVERIFY(QFileInfo::exists(source));
    QCOMPARE(readFile(source), payload);
    QCOMPARE(readFile(destination), earlier);
    QCOMPARE(QDir(destDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList({QStringLiteral("move-full.bin")}));
#endif
}

void TestCoreRegressions::moveSameVolumeIsADirectRename()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString source = root.path() + QStringLiteral("/direct.bin");
    const QByteArray payload("direct rename bytes");
    QVERIFY(writeFile(source, payload));
    const QString destDir = root.path() + QStringLiteral("/landed");
    QVERIFY(QDir().mkpath(destDir));
#if defined(Q_OS_UNIX)
    struct stat before = {};
    QCOMPARE(::lstat(QFile::encodeName(source).constData(), &before), 0);
#endif

    int steps = 0;
    int items = 0;
    FileOps::Progress progress;
    progress.step = [&](qint64) { ++steps; };
    progress.itemDone = [&]() { ++items; };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, destDir, true, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    const QString destination = destDir + QStringLiteral("/direct.bin");
    QVERIFY(!QFileInfo::exists(source));
    QCOMPARE(readFile(destination), payload);
    QCOMPARE(steps, 0);
    QCOMPARE(items, 1);
#if defined(Q_OS_UNIX)
    struct stat after = {};
    QCOMPARE(::lstat(QFile::encodeName(destination).constData(), &after), 0);
    QVERIFY2(before.st_dev == after.st_dev && before.st_ino == after.st_ino,
             "the same-volume file move copied bytes instead of renaming");
#endif

    // A folder on the same filesystem is renamed as itself too.
    const QString folder = root.path() + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(folder + QStringLiteral("/inner")));
    QVERIFY(writeFile(folder + QStringLiteral("/inner/a.txt"), QByteArray("inside")));
#if defined(Q_OS_UNIX)
    struct stat folderBefore = {};
    QCOMPARE(::lstat(QFile::encodeName(folder).constData(), &folderBefore), 0);
#endif
    const QString folderDest = root.path() + QStringLiteral("/landed-folder");
    QVERIFY(QDir().mkpath(folderDest));
    error.clear();
    const FileOps::Result folderResult
        = FileOps::copyAllResult({folder}, folderDest, true, &error, FileOps::Progress());
    QVERIFY2(folderResult.failed.isEmpty(), qPrintable(folderResult.error));
    QVERIFY(!QFileInfo::exists(folder));
    QCOMPARE(readFile(folderDest + QStringLiteral("/folder/inner/a.txt")), QByteArray("inside"));
#if defined(Q_OS_UNIX)
    struct stat folderAfter = {};
    QCOMPARE(::lstat(QFile::encodeName(folderDest + QStringLiteral("/folder")).constData(),
                     &folderAfter),
             0);
    QVERIFY2(folderBefore.st_dev == folderAfter.st_dev && folderBefore.st_ino == folderAfter.st_ino,
             "the same-volume folder move copied instead of renaming");
#endif
}

void TestCoreRegressions::moveAcrossFilesystemsKeepsOriginalOnLateChange()
{
#if !defined(Q_OS_UNIX)
    QSKIP("The cross-filesystem fallback is a Unix path.");
#else
    QTemporaryDir main;
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-move-b4-XXXXXX"));
    if (!main.isValid() || !other.isValid())
        QSKIP("this machine has no second filesystem to move across");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(main.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the temporary folders are on the same filesystem");
    }

    const QByteArray original("original bytes 1234");
    const QByteArray tampered("tampered bytes 4321");
    QCOMPARE(original.size(), tampered.size());

    // 1. The destination is replaced after publishing. The source must stay.
    {
        const QString source = other.path() + QStringLiteral("/across-dest.bin");
        QVERIFY(writeFile(source, original));
        const QString destDir = main.path() + QStringLiteral("/landed-dest");
        QVERIFY(QDir().mkpath(destDir));
        const QString destination = destDir + QStringLiteral("/across-dest.bin");
        bool mutated = false;
        FileOps::Progress progress;
        progress.itemDone = [&]() {
            if (!mutated)
                mutated = writeFile(destination, tampered);
        };
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, destDir, true, &error, progress);
        QVERIFY(mutated);
        QVERIFY2(!result.failed.isEmpty(),
                 "a changed destination after publish still reported a finished move");
        QVERIFY2(result.error.contains(QStringLiteral("did not deliver everything")),
                 qPrintable(result.error));
        QVERIFY2(QFileInfo::exists(source), "the source was removed after the destination changed");
        QCOMPARE(readFile(source), original);
    }

    // 2. The source changes after publishing, with the same size and mtime.
    {
        const QString source = other.path() + QStringLiteral("/across-source.bin");
        QVERIFY(writeFile(source, original));
        struct stat originalStat = {};
        QCOMPARE(::lstat(QFile::encodeName(source).constData(), &originalStat), 0);
        const QString destDir = main.path() + QStringLiteral("/landed-source");
        QVERIFY(QDir().mkpath(destDir));
        const QString destination = destDir + QStringLiteral("/across-source.bin");
        bool mutated = false;
        FileOps::Progress progress;
        progress.itemDone = [&]() {
            if (mutated)
                return;
            mutated = writeFile(source, tampered);
            if (mutated) {
                struct timespec times[2];
#if defined(Q_OS_MACOS)
                times[0] = originalStat.st_atimespec;
                times[1] = originalStat.st_mtimespec;
#else
                times[0] = originalStat.st_atim;
                times[1] = originalStat.st_mtim;
#endif
                ::utimensat(AT_FDCWD, QFile::encodeName(source).constData(), times, 0);
            }
        };
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, destDir, true, &error, progress);
        QVERIFY(mutated);
        QVERIFY2(!result.failed.isEmpty(),
                 "a changed source after publish still reported a finished move");
        QVERIFY2(result.error.contains(QStringLiteral("changed while it was being moved")),
                 qPrintable(result.error));
        QVERIFY2(QFileInfo::exists(source), "the source was removed after it changed");
        QCOMPARE(readFile(source), tampered);
        QCOMPARE(readFile(destination), original);
    }
#endif
}

void TestCoreRegressions::moveMergeKeepsExistingFilesAndDetectsLateDestinationChange()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QByteArray original("merge original !");
    const QByteArray tampered("merge tampered !");
    QCOMPARE(original.size(), tampered.size());

    // A successful merge keeps the destination's own file and removes the source.
    {
        const QString source = root.path() + QStringLiteral("/merge-ok");
        QVERIFY(QDir().mkpath(source));
        QVERIFY(writeFile(source + QStringLiteral("/a.txt"), original));
        const QString destDir = root.path() + QStringLiteral("/merge-ok-target");
        QVERIFY(QDir().mkpath(destDir + QStringLiteral("/merge-ok")));
        QVERIFY(writeFile(destDir + QStringLiteral("/merge-ok/keep.txt"), QByteArray("keep me")));
        FileOps::Progress progress;
        progress.conflict = [](const QString &, const QString &) {
            return int(FileOps::ConflictReplace);
        };
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, destDir, true, &error, progress);
        QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
        QVERIFY(!QFileInfo::exists(source));
        QCOMPARE(readFile(destDir + QStringLiteral("/merge-ok/a.txt")), original);
        QCOMPARE(readFile(destDir + QStringLiteral("/merge-ok/keep.txt")), QByteArray("keep me"));
    }

    // The merged destination changes after publishing. The source folder stays.
    {
        const QString source = root.path() + QStringLiteral("/merge-bad");
        QVERIFY(QDir().mkpath(source));
        QVERIFY(writeFile(source + QStringLiteral("/a.txt"), original));
        const QString destDir = root.path() + QStringLiteral("/merge-bad-target");
        QVERIFY(QDir().mkpath(destDir + QStringLiteral("/merge-bad")));
        QVERIFY(writeFile(destDir + QStringLiteral("/merge-bad/keep.txt"), QByteArray("keep me")));
        const QString destination = destDir + QStringLiteral("/merge-bad/a.txt");
        bool mutated = false;
        FileOps::Progress progress;
        progress.conflict = [](const QString &, const QString &) {
            return int(FileOps::ConflictReplace);
        };
        progress.itemDone = [&]() {
            if (!mutated)
                mutated = writeFile(destination, tampered);
        };
        QString error;
        const FileOps::Result result
            = FileOps::copyAllResult({source}, destDir, true, &error, progress);
        QVERIFY(mutated);
        QVERIFY2(!result.failed.isEmpty(),
                 "a changed merge destination still reported a finished move");
        QVERIFY2(result.error.contains(QStringLiteral("did not deliver everything")),
                 qPrintable(result.error));
        QVERIFY2(QFileInfo::exists(source),
                 "the merged source was removed after the destination changed");
        QCOMPARE(readFile(source + QStringLiteral("/a.txt")), original);
        QCOMPARE(readFile(destDir + QStringLiteral("/merge-bad/keep.txt")), QByteArray("keep me"));
    }
}

void TestCoreRegressions::rawMoveKeepsOriginalWhenSourceOrDestinationChanges()
{
#if !defined(Q_OS_UNIX)
    QSKIP("RawName moves are Unix controls.");
#else
    QTemporaryDir root;
    QVERIFY(root.isValid());
    if (!canMakeRawName(root))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    const QByteArray rawName = QByteArrayLiteral("raw-move-\xff.bin");
    const QByteArray sourceBytes = QFile::encodeName(root.path()) + '/' + rawName;
    const QByteArray original("raw original 1234");
    const QByteArray tampered("raw tampered 4321");
    QCOMPARE(original.size(), tampered.size());

    // 1. The published destination bytes are replaced before removal.
    {
        QVERIFY(createRawFile(sourceBytes, original));
        const QString destDir = root.path() + QStringLiteral("/raw-dest");
        QVERIFY(QDir().mkpath(destDir));
        const QByteArray destBytes = QFile::encodeName(destDir) + '/' + rawName;
        bool mutated = false;
        FileOps::Progress progress;
        progress.itemDone = [&]() {
            if (!mutated)
                mutated = createRawFile(destBytes, tampered);
        };
        QString error;
        QVERIFY(!RawName::moveEntry(sourceBytes, destBytes, progress, &error));
        QVERIFY(mutated);
        QVERIFY2(error.contains(QStringLiteral("was not copied whole")), qPrintable(error));
        QVERIFY2(::access(sourceBytes.constData(), F_OK) == 0,
                 "the source was removed after the published destination changed");
        QCOMPARE(readRawFile(sourceBytes), original);
        ::unlink(sourceBytes.constData());
        ::unlink(destBytes.constData());
    }

    // 2. The source bytes change after publishing, with the same size.
    {
        QVERIFY(createRawFile(sourceBytes, original));
        const QString destDir = root.path() + QStringLiteral("/raw-dest-source");
        QVERIFY(QDir().mkpath(destDir));
        const QByteArray destBytes = QFile::encodeName(destDir) + '/' + rawName;
        bool mutated = false;
        FileOps::Progress progress;
        progress.itemDone = [&]() {
            if (!mutated)
                mutated = createRawFile(sourceBytes, tampered);
        };
        QString error;
        QVERIFY(!RawName::moveEntry(sourceBytes, destBytes, progress, &error));
        QVERIFY(mutated);
        QVERIFY2(error.contains(QStringLiteral("changed while it was being moved")),
                 qPrintable(error));
        QVERIFY2(::access(sourceBytes.constData(), F_OK) == 0,
                 "the source was removed after it changed");
        QCOMPARE(readRawFile(sourceBytes), tampered);
        QCOMPARE(readRawFile(destBytes), original);
        ::unlink(sourceBytes.constData());
        ::unlink(destBytes.constData());
    }

    // 3. A child inside a raw-named folder changes after publishing.
    {
        const QByteArray rawFolder = QByteArrayLiteral("raw-dir-\xfe");
        const QByteArray sourceDir = QFile::encodeName(root.path()) + '/' + rawFolder;
        QCOMPARE(::mkdir(sourceDir.constData(), 0755), 0);
        const QByteArray child = sourceDir + "/child.txt";
        QVERIFY(createRawFile(child, original));
        const QString destDir = root.path() + QStringLiteral("/raw-dir-dest");
        QVERIFY(QDir().mkpath(destDir));
        const QByteArray destDirBytes = QFile::encodeName(destDir) + '/' + rawFolder;
        bool mutated = false;
        FileOps::Progress progress;
        progress.itemDone = [&]() {
            if (!mutated)
                mutated = createRawFile(child, tampered);
        };
        QString error;
        QVERIFY(!RawName::moveEntry(sourceDir, destDirBytes, progress, &error));
        QVERIFY2(mutated, qPrintable(error));
        QVERIFY2(error.contains(QStringLiteral("changed while it was being moved")),
                 qPrintable(error));
        QVERIFY2(::access(sourceDir.constData(), F_OK) == 0,
                 "the raw folder was removed after a child changed");
        QCOMPARE(readRawFile(child), tampered);
        QCOMPARE(readRawFile(destDirBytes + "/child.txt"), original);
        RawName::removeTree(sourceDir, nullptr);
        RawName::removeTree(destDirBytes, nullptr);
    }
#endif
}

void TestCoreRegressions::duplicateFinderChecksWholeFileAfterPrefixMatch()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QByteArray prefix(64 * 1024, 'P');
    const QByteArray same = prefix + QByteArray(192 * 1024, 'A');
    const QByteArray otherTail = prefix + QByteArray(192 * 1024, 'B');
    const QByteArray thirdTail = prefix + QByteArray(192 * 1024, 'C');
    const QByteArray differentHead = QByteArray("different") + QByteArray(192 * 1024 + 64 * 1024 - 9, 'A');
    QVERIFY(writeFile(root.filePath(QStringLiteral("a.bin")), same));
    QVERIFY(writeFile(root.filePath(QStringLiteral("b.bin")), same));
    QVERIFY(writeFile(root.filePath(QStringLiteral("c.bin")), otherTail));
    QVERIFY(writeFile(root.filePath(QStringLiteral("d.bin")), thirdTail));
    QVERIFY(writeFile(root.filePath(QStringLiteral("e.bin")), differentHead));

    const auto groups = DuplicateFinder::findDuplicates(root.path());
    QCOMPARE(groups.size(), 1);
    const DuplicateFinder::Group group = groups.first();
    QCOMPARE(group.size, qint64(same.size()));
    QStringList names;
    for (const QString &path : group.paths)
        names.append(QFileInfo(path).fileName());
    names.sort();
    QCOMPARE(names, QStringList({QStringLiteral("a.bin"), QStringLiteral("b.bin")}));
    QCOMPARE(group.digest, QString::fromLatin1(
                              QCryptographicHash::hash(same, QCryptographicHash::Sha256).toHex()));
}

void TestCoreRegressions::createHardLinkSharesTheFile()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString original = QDir(folder.path()).filePath(QStringLiteral("original.txt"));
    const QString linked = QDir(folder.path()).filePath(QStringLiteral("second-name.txt"));
    QVERIFY(writeFile(original, QByteArrayLiteral("first contents")));

    QString error;
    QVERIFY2(FileOps::createHardLink(original, linked, &error), qPrintable(error));
    QVERIFY(!QFileInfo(linked).isSymLink());
    QCOMPARE(readFile(linked), QByteArrayLiteral("first contents"));

    // A hard link is another name for the same file: a write through one name
    // is visible through the other, and the data is not copied.
    QVERIFY(writeFile(original, QByteArrayLiteral("changed through the first name")));
    QCOMPARE(readFile(linked), QByteArrayLiteral("changed through the first name"));
    QVERIFY(writeFile(linked, QByteArrayLiteral("changed through the second name")));
    QCOMPARE(readFile(original), QByteArrayLiteral("changed through the second name"));
#if !defined(Q_OS_WIN)
    QVERIFY(QFileInfo(original).size() > 0);
#endif
}

void TestCoreRegressions::createHardLinkRefusesUnsafeTargets()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString original = QDir(folder.path()).filePath(QStringLiteral("original.txt"));
    const QString occupied = QDir(folder.path()).filePath(QStringLiteral("occupied.txt"));
    const QString subdir = QDir(folder.path()).filePath(QStringLiteral("folder"));
    QVERIFY(writeFile(original, QByteArrayLiteral("original")));
    QVERIFY(writeFile(occupied, QByteArrayLiteral("keep me")));
    QVERIFY(QDir().mkpath(subdir));

    QString error;
    QVERIFY(!FileOps::createHardLink(original, occupied, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(readFile(occupied), QByteArrayLiteral("keep me"));

    error.clear();
    QVERIFY(!FileOps::createHardLink(subdir, QDir(folder.path()).filePath(QStringLiteral("dir-link")),
                                     &error));
    QVERIFY2(error.contains(QStringLiteral("regular files")), qPrintable(error));
    QVERIFY(!QFileInfo::exists(QDir(folder.path()).filePath(QStringLiteral("dir-link"))));

    error.clear();
    QVERIFY(!FileOps::createHardLink(QDir(folder.path()).filePath(QStringLiteral("missing.txt")),
                                     QDir(folder.path()).filePath(QStringLiteral("missing-link")),
                                     &error));
    QVERIFY2(error.contains(QStringLiteral("does not exist")), qPrintable(error));

    // A symlink is not a regular file source, so a hard link cannot silently
    // attach to the symlink or to what it points at.
    const QString symlink = QDir(folder.path()).filePath(QStringLiteral("sym.lnk"));
    error.clear();
    QVERIFY2(FileOps::createSymbolicLink(original, symlink, &error), qPrintable(error));
#if !defined(Q_OS_WIN)
    QVERIFY(QFileInfo(symlink).isSymLink());
    QCOMPARE(QFileInfo(symlink).symLinkTarget(), original);
#endif
    error.clear();
    QVERIFY(!FileOps::createHardLink(symlink,
                                     QDir(folder.path()).filePath(QStringLiteral("from-sym")),
                                     &error));
    QVERIFY2(error.contains(QStringLiteral("regular files")), qPrintable(error));

    // The symbolic link command refuses an occupied name, including a
    // dangling symlink, and never replaces what is there.
    error.clear();
    QVERIFY(!FileOps::createSymbolicLink(original, occupied, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(readFile(occupied), QByteArrayLiteral("keep me"));
#if !defined(Q_OS_WIN)
    // Windows QFile::link creates a shortcut rather than a POSIX symlink, so
    // the dangling-link case is meaningful only where symlinks exist.
    const QString dangling = QDir(folder.path()).filePath(QStringLiteral("dangling.lnk"));
    error.clear();
    QVERIFY2(FileOps::createSymbolicLink(QDir(folder.path()).filePath(QStringLiteral("gone.txt")),
                                         dangling, &error),
             qPrintable(error));
    error.clear();
    QVERIFY(!FileOps::createSymbolicLink(original, dangling, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QFile::remove(dangling);
#endif
}

void TestCoreRegressions::createHardLinkCommandUsesSelectedFile()
{
    const QString original = QDir(sourcePath()).filePath(QStringLiteral("hardlink-source.txt"));
    const QString linked = QDir(sourcePath()).filePath(QStringLiteral("hardlink-second.txt"));
    const QByteArray payload("the file behind two names");
    QVERIFY(writeFile(original, payload));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    selectRow(panel, rowOf(panel, QStringLiteral("hardlink-source.txt")));

    answerNextRename(QStringLiteral("hardlink-second.txt"));
    runCommand(QStringLiteral("file.hardlink"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(linked), payload, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("Hard link created")), 5000);
    QVERIFY2(!QFileInfo(linked).isSymLink(), "the command made a symbolic link instead of a hard link");

    QVERIFY(writeFile(original, QByteArrayLiteral("edited after linking")));
    QCOMPARE(readFile(linked), QByteArrayLiteral("edited after linking"));
    window.close();
}

void TestCoreRegressions::rawTextReadRoundTripsOnEveryPlatform()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());

    const QString utf8Path = QDir(folder.path()).filePath(QStringLiteral("utf8.txt"));
    const QByteArray utf8Data = QByteArrayLiteral("Hei, verden\nlinje to\n");
    QVERIFY(writeFile(utf8Path, utf8Data));

    QString content;
    TextDiff::Encoding encoding = TextDiff::Encoding::Latin1;
    bool crlf = true;
    QDateTime modified;
    qint64 size = -1;
    QVERIFY(RawText::readRawFileText(QFile::encodeName(utf8Path), &content, &encoding,
                                     &crlf, &modified, &size));
    QCOMPARE(content, QStringLiteral("Hei, verden\nlinje to\n"));
    QVERIFY(encoding == TextDiff::Encoding::Utf8);
    QCOMPARE(crlf, false);
    QCOMPARE(size, qint64(utf8Data.size()));
    QVERIFY(modified.isValid());
    QVERIFY(qAbs(modified.msecsTo(QFileInfo(utf8Path).lastModified())) <= 20);

    const QString latin1Path = QDir(folder.path()).filePath(QStringLiteral("latin1.txt"));
    const QByteArray latin1Data("caf\xe9\r\n");
    QVERIFY(writeFile(latin1Path, latin1Data));
    encoding = TextDiff::Encoding::Utf8;
    crlf = false;
    size = -1;
    QVERIFY(RawText::readRawFileText(QFile::encodeName(latin1Path), &content, &encoding,
                                     &crlf, &modified, &size));
    QCOMPARE(content, QString::fromLatin1("caf\xe9\r\n"));
    QVERIFY(encoding == TextDiff::Encoding::Latin1);
    QCOMPARE(crlf, true);
    QCOMPARE(size, qint64(latin1Data.size()));

    const QString missingPath = QDir(folder.path()).filePath(QStringLiteral("missing.txt"));
    QVERIFY(!RawText::readRawFileText(QFile::encodeName(missingPath), &content, &encoding,
                                      &crlf, &modified, &size));
    qint64 missingSize = -1;
    QVERIFY(!RawText::statRawFile(QFile::encodeName(missingPath), &modified, &missingSize));
}

void TestCoreRegressions::rawTextSameSecondMillisecondEditOnEveryPlatform()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = QDir(folder.path()).filePath(QStringLiteral("edited.txt"));
    const QByteArray rawPath = QFile::encodeName(path);
    QVERIFY(writeFile(path, QByteArrayLiteral("first")));

    // Both times fall in the same second and differ only in milliseconds:
    // an edit that quick is missed if the time is cut to whole seconds.
    const qint64 firstMs = 1767225600123LL;
    const qint64 secondMs = 1767225600456LL;
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(firstMs, Qt::UTC),
                             QFileDevice::FileModificationTime));
    file.close();
    const qint64 storedFirst = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    if (qAbs(storedFirst - firstMs) > 2)
        QSKIP("This filesystem does not keep sub-second modification times.");

    QString content;
    TextDiff::Encoding encoding = TextDiff::Encoding::Utf8;
    bool crlf = false;
    QDateTime modified;
    qint64 size = -1;
    QVERIFY(RawText::readRawFileText(rawPath, &content, &encoding, &crlf, &modified, &size));
    QCOMPARE(content, QStringLiteral("first"));
    QVERIFY2(qAbs(modified.toMSecsSinceEpoch() - firstMs) <= 2,
             qPrintable(QStringLiteral("read modification time %1, expected %2")
                            .arg(modified.toMSecsSinceEpoch())
                            .arg(firstMs)));

    // A second write in the same second, like a quick external edit.
    QVERIFY(writeFile(path, QByteArrayLiteral("second")));
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(secondMs, Qt::UTC),
                             QFileDevice::FileModificationTime));
    file.close();
    if (qAbs(QFileInfo(path).lastModified().toMSecsSinceEpoch() - secondMs) > 2)
        QSKIP("This filesystem rounds modification times to the second.");

    QDateTime nowModified;
    qint64 nowSize = -1;
    QVERIFY(RawText::statRawFile(rawPath, &nowModified, &nowSize));
    QCOMPARE(nowSize, qint64(6));
    QVERIFY(nowModified.toMSecsSinceEpoch() != modified.toMSecsSinceEpoch());
    QVERIFY2(qAbs(nowModified.toMSecsSinceEpoch() - secondMs) <= 2,
             qPrintable(QStringLiteral("stat modification time %1, expected %2")
                            .arg(nowModified.toMSecsSinceEpoch())
                            .arg(secondMs)));

    QVERIFY(RawText::readRawFileText(rawPath, &content, &encoding, &crlf, &modified, &size));
    QCOMPARE(content, QStringLiteral("second"));
    QCOMPARE(size, qint64(6));
    QVERIFY2(qAbs(modified.toMSecsSinceEpoch() - secondMs) <= 2,
             qPrintable(QStringLiteral("reread modification time %1, expected %2")
                            .arg(modified.toMSecsSinceEpoch())
                            .arg(secondMs)));
}

QTEST_MAIN(TestCoreRegressions)
#include "test_core_regressions.moc"
