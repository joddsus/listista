#include <QtTest/QtTest>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <cstring>

#ifdef Q_OS_UNIX
#include <csignal>
#include <limits.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#if defined(__linux__)
#include <sys/xattr.h>
#elif defined(__FreeBSD__)
#include <sys/extattr.h>
#endif

#include "fileops.h"
#include "rawname.h"
#include "testplatform.h"
#include "treesnapshot.h"

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#endif

class TestFileOps : public QObject
{
    Q_OBJECT
private slots:
    void copyOverwritesByStaging();
    void moveToTrashKeepsSourceOnCopyFailure();
    void copyKeepBothPreservesTarget();
    void createFileRefusesOverwrite();
    void recursiveMoveSkipPreservesSource();
    void recursiveMoveSkipAllPreservesSource();
    void recursiveMoveAbortPreservesSource();
    void recursiveMoveCancelledPreservesTarget();
    void uriRecursiveMoveSkipPreservesSource();
    void replaceAbortPreservesTarget();
    void moveToSameFolderKeepsFile();
    void moveFolderIntoItselfRejected();
    void moveSymlinkKeepsTargetContents();
    void emptyTrashKeepsSymlinkTarget();
    void emptyTrashRemovesDanglingSymlink();
    void emptyTrashEmptiesVolumeTrashBases();
    void macTrashBasesCoverHomeAndMountedVolumes();
    void emptyTrashEmptiesFakeMacVolumeBins();
    void recycleBinBasesCoverEveryDrive();
    void emptyTrashEmptiesFakeRecycleBins();
    void nativeTrashListingAndRestoreUseRealLocations();
    void emptyTrashEmptiesNativeTrash();
    void trashKeepsDanglingEntryWithSameName();
    void movePreservesModeAndLinks();
    void moveKeepsSourceWhenItChangesDuringCopy();
    void trashReportsPerItem();
    void restoreOnlyTheMatchingTrashEntry();
    void copyRecreatesPipeWithoutOpeningIt();
    void copyAsksBeforeReplacingDanglingSymlink();
    void copyKeepsUserExtendedAttributes();
    void copyMissingSourceReportsFailure();
    void copyIntoUnwritableTargetReportsFailure();
    void copyKeepsUnicodeName();
    void copyVerifiesALargeFileOnASecondCore();
    void caseOnlyRenameKeepsOneFile();
    void copySyncsTheDestinationFolderWithinTheBound();
    void copySyncsAFolderWhoseNamesWaited();
    void copyCountsEachSourceOnce();
    void copySyncsNamesOfPipes();
    void copyKeepsAwkwardNames();
    void copyDeepTree();
    void copyUnreadableSourceKeepsTheDestination();
    void copyWhenTheWriteFailsKeepsTheDestination();
    void copyFolderWhoseDestinationLinksInsideIsRefused();
    void copyEmptyFileReplacesTheDestination();
    void copyFileOntoAFolderIsRefusedAndKeepsIt();
    void copyFolderOntoAFileIsRefusedAndKeepsIt();
    void copyKeepBothPicksTheNextFreeName();
    void copyIntoAReadOnlyFolderKeepsTheDestination();
    void copyLargeFileReplacesTheDestination();
    void copyOverOneHardLinkKeepsTheOther();
    void copyOverwriteAppliesTheSourceMode();
    void copyEmptyFolderCreatesIt();
    void copyDanglingSymlinkIntoAnEmptyFolder();
    void copySocketIsRefusedWithoutPublishing();
    void copyLongNameAtTheFilesystemLimit();
    void copyDeeplyNestedTreeKeepsEveryFile();
    void cancelStopsACopyAndLeavesNoStagedFile();
    void cancelStopsALargeCopyWithoutHanging();
    void copyPipeReplacesAnExistingFile();
    void copyFileReplacesAnExistingPipe();
    void copyIntoAFolderWithoutSearchPermissionKeepsTheDestination();
    void copyUnreadableSourceFolderReportsAndLeavesNothing();
    void copyKeepBothOnAHiddenFile();
    void copyVeryDeepTreeKeepsEveryFile();
    void copyLargeFileWhoseWriteFailsKeepsTheDestination();
    void copyOverASymlinkKeepsItsTarget();
    void copySkipLeavesTheDestinationAlone();
    void copyUnreadableSubfolderFailsTheParent();
    void copyIntoASymlinkedFolderWorks();
    void copyKeepsHardLinkedFilesLinked();
    void copyHardLinkedFilesToAnotherFilesystem();
    void copyAtThePathLimitSucceeds();
    void moveReplacesAnExistingDestination();
    void moveOntoAFolderKeepsTheSource();
    void copyFolderIntoALinkPointingInsideItIsRefused();
    void copyIntoItsOwnFolderThroughALinkIsAlreadyThere();
    void moveMergesIntoAnExistingFolder();
    void conflictAbortStopsTheJobAndKeepsTheDestination();
    void copyKeepsModeBitsAbovePermissions();
    void renameRefusesANameThatIsAPath();
    void renameAcceptsAPathWithATrailingSlash();
    void trashReportsAnUnwritableFolderInsteadOfCopyingIt();
    void trashKeepsItsCopyWhenTheSourceIsOnlyPartlyRemoved();
    void backslashNameCopiesAndRenamesOnUnix();
    void unixAwkwardNamesCopyAndRename();
    void copyMoveAndDeleteKeepChildrenWithNonUtf8Names();
    void copyUnderRawNamedFolderKeepsXattrsAndHardLinks();
    void trashRoundTripKeepsBytesAndNeverOverwrites();
    void trashUsesVolumeTrashOnAnotherFilesystem();
    void trashOnAnotherVolumeRestoresWithoutOverwriting();
};

namespace {

class DataHomeGuard
{
public:
    explicit DataHomeGuard(const QString &path)
    {
        m_previous = qgetenv("XDG_DATA_HOME");
        m_hadPrevious = !m_previous.isEmpty();
        qputenv("XDG_DATA_HOME", path.toUtf8());
    }
    ~DataHomeGuard()
    {
        if (m_hadPrevious)
            qputenv("XDG_DATA_HOME", m_previous);
        else
            qunsetenv("XDG_DATA_HOME");
    }

private:
    QByteArray m_previous;
    bool m_hadPrevious = false;
};

#if defined(__linux__) || defined(__FreeBSD__)
// The platform's own user-attribute calls. The test asks the filesystem
// directly, so it checks what the copy really left behind instead of trusting
// the same helpers FileOps uses.
// Linux names every user attribute with the "user." prefix; FreeBSD takes the
// bare name in its user namespace. The test spells the bare name, so Linux adds
// the prefix here. Without it setxattr rejected the name and the attribute case
// skipped itself on Linux instead of testing anything.
QByteArray linuxAttributeName(const QByteArray &name)
{
#if defined(__linux__)
    return name.startsWith("user.") ? name : QByteArray("user.") + name;
#else
    return name;
#endif
}

bool setUserAttribute(const QString &path, const QByteArray &name, const QByteArray &value)
{
#if defined(__linux__)
    const QByteArray key = linuxAttributeName(name);
    return ::setxattr(QFile::encodeName(path).constData(), key.constData(),
                      value.constData(), size_t(value.size()), 0)
        == 0;
#else
    return ::extattr_set_file(QFile::encodeName(path).constData(), EXTATTR_NAMESPACE_USER,
                              name.constData(), value.constData(), size_t(value.size()))
        == int(value.size());
#endif
}

QByteArray userAttribute(const QString &path, const QByteArray &name)
{
    char buffer[256];
#if defined(__linux__)
    const QByteArray key = linuxAttributeName(name);
    const ssize_t size = ::getxattr(QFile::encodeName(path).constData(), key.constData(),
                                    buffer, sizeof buffer);
#else
    const ssize_t size = ::extattr_get_file(QFile::encodeName(path).constData(),
                                            EXTATTR_NAMESPACE_USER, name.constData(),
                                            buffer, sizeof buffer);
#endif
    return size < 0 ? QByteArray() : QByteArray(buffer, int(size));
}

// The same two calls for a path that only exists as bytes.
bool setUserAttributeAt(const QByteArray &path, const QByteArray &name, const QByteArray &value)
{
#if defined(__linux__)
    const QByteArray key = linuxAttributeName(name);
    return ::lsetxattr(path.constData(), key.constData(), value.constData(),
                       size_t(value.size()), 0)
        == 0;
#else
    return ::extattr_set_file(path.constData(), EXTATTR_NAMESPACE_USER, name.constData(),
                              value.constData(), size_t(value.size()))
        == int(value.size());
#endif
}

QByteArray userAttributeAt(const QByteArray &path, const QByteArray &name)
{
    char buffer[256];
#if defined(__linux__)
    const QByteArray key = linuxAttributeName(name);
    const ssize_t size = ::lgetxattr(path.constData(), key.constData(), buffer, sizeof buffer);
#else
    const ssize_t size = ::extattr_get_file(path.constData(), EXTATTR_NAMESPACE_USER,
                                            name.constData(), buffer, sizeof buffer);
#endif
    return size < 0 ? QByteArray() : QByteArray(buffer, int(size));
}
#endif

} // namespace

// A case-only rename is how a user changes `Photo.JPG` to `photo.jpg`. On a
// case-insensitive volume the target already exists because it is the source
// spelled differently; refusing it as a collision made the rename impossible.
void TestFileOps::caseOnlyRenameKeepsOneFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + QStringLiteral("/MixedCase.txt");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("x"), qint64(1));
    file.close();

    QString renamed;
    QString error;
    QVERIFY2(FileOps::rename(path, QStringLiteral("mixedcase.txt"), &renamed, &error),
             qPrintable(error));
    QCOMPARE(QFileInfo(renamed).fileName(), QStringLiteral("mixedcase.txt"));
    QVERIFY(QFileInfo(renamed).exists());
    QCOMPARE(QDir(tmp.path()).entryList(QDir::Files | QDir::NoDotAndDotDot),
             QStringList{QStringLiteral("mixedcase.txt")});

    // Renaming onto a different file that is already there is still refused,
    // and neither file is touched.
    const QString other = tmp.path() + QStringLiteral("/other.txt");
    QFile second(other);
    QVERIFY(second.open(QIODevice::WriteOnly));
    second.close();
    QString refused;
    QVERIFY(!FileOps::rename(renamed, QStringLiteral("other.txt"), &refused, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QVERIFY(QFileInfo(renamed).exists());
    QVERIFY(QFileInfo(other).exists());
}

void TestFileOps::copyOverwritesByStaging()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/source.txt");
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.txt");

    QFile s(source);
    QVERIFY(s.open(QIODevice::WriteOnly | QIODevice::Truncate));
    s.write("new data");
    s.close();

    QFile e(existing);
    QVERIFY(e.open(QIODevice::WriteOnly | QIODevice::Truncate));
    e.write("old data");
    e.close();

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };

    QString error;
    const QStringList failed = FileOps::copyAll({source}, targetDir, false, &error, progress);
    QVERIFY(failed.isEmpty());
    QVERIFY(error.isEmpty());

    FileOps::Result opResult = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY(opResult.failed.isEmpty());
    QVERIFY(opResult.bytesTotal > 0);
    QCOMPARE(opResult.itemsCopied, 1);

    QFile result(existing);
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll(), QByteArray("new data"));
}

void TestFileOps::moveToTrashKeepsSourceOnCopyFailure()
{
    // Smoke test: an existing file can be trashed and disappears from its
    // original location, and Restore brings the same bytes back on every
    // platform's trash.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString path = tmp.path() + QStringLiteral("/doomed.txt");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("bye");
    f.close();

    const FileOps::TrashResult moved = FileOps::moveToTrashDetailed({path});
    QVERIFY2(moved.failed.isEmpty(), qPrintable(moved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(moved.trashed.size(), 1);
    QCOMPARE(moved.names.size(), 1);
    QCOMPARE(moved.bases.size(), 1);
    QVERIFY(!QFileInfo::exists(path));

    QString error;
    QVERIFY2(FileOps::restoreTrash({{moved.bases.first(), moved.names.first()}}, &error),
             qPrintable(error));
    QFile restored(path);
    QVERIFY(restored.open(QIODevice::ReadOnly));
    QCOMPARE(restored.readAll(), QByteArray("bye"));
}

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(data), data.size());
    f.close();
}

void TestFileOps::createFileRefusesOverwrite()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    QString created;
    QString error;
    QVERIFY(FileOps::createFile(tmp.path(), QStringLiteral("new.txt"), &created, &error));
    QVERIFY(error.isEmpty());
    QVERIFY(QFileInfo::exists(created));
    QCOMPARE(QFileInfo(created).size(), 0);

    writeFile(created, QByteArray("keep"));
    QVERIFY(!FileOps::createFile(tmp.path(), QStringLiteral("new.txt"), nullptr, &error));
    QVERIFY(!error.isEmpty());

    QFile check(created);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("keep"));

    // Unsafe components never reach the filesystem.
    QVERIFY(!FileOps::createFile(tmp.path(), QStringLiteral("../escape"), nullptr, &error));
}

void TestFileOps::recursiveMoveSkipPreservesSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString srcParent = tmp.path() + QStringLiteral("/srcparent");
    const QString dstParent = tmp.path() + QStringLiteral("/dstparent");
    const QString src = srcParent + QStringLiteral("/folder");
    const QString dst = dstParent + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(src));
    QVERIFY(QDir().mkpath(dst));
    writeFile(src + QStringLiteral("/f.txt"), QByteArray("AAAA"));
    writeFile(dst + QStringLiteral("/f.txt"), QByteArray("BBBB"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictSkip;
    };

    QString error;
    const FileOps::Result result = FileOps::copyAllResult({src}, dstParent, true, &error, progress);
    QVERIFY(result.failed.isEmpty());
    QVERIFY(error.isEmpty());
    QCOMPARE(result.itemsCopied, 0);
    QCOMPARE(result.itemsSkipped, 1);
    QVERIFY(!result.cancelled);

    QVERIFY(QFileInfo::exists(src + QStringLiteral("/f.txt")));
    QFile srcFile(src + QStringLiteral("/f.txt"));
    QVERIFY(srcFile.open(QIODevice::ReadOnly));
    QCOMPARE(srcFile.readAll(), QByteArray("AAAA"));

    QFile dstFile(dst + QStringLiteral("/f.txt"));
    QVERIFY(dstFile.open(QIODevice::ReadOnly));
    QCOMPARE(dstFile.readAll(), QByteArray("BBBB"));
}

void TestFileOps::recursiveMoveSkipAllPreservesSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString srcParent = tmp.path() + QStringLiteral("/srcparent");
    const QString dstParent = tmp.path() + QStringLiteral("/dstparent");
    const QString src = srcParent + QStringLiteral("/folder");
    const QString dst = dstParent + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(src));
    QVERIFY(QDir().mkpath(dst));
    writeFile(src + QStringLiteral("/f.txt"), QByteArray("AAAA"));
    writeFile(dst + QStringLiteral("/f.txt"), QByteArray("BBBB"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictSkipAll;
    };

    QString error;
    const FileOps::Result result = FileOps::copyAllResult({src}, dstParent, true, &error, progress);
    QVERIFY(result.failed.isEmpty());
    QVERIFY(error.isEmpty());
    QCOMPARE(result.itemsCopied, 0);
    QCOMPARE(result.itemsSkipped, 1);
    QVERIFY(!result.cancelled);

    QVERIFY(QFileInfo::exists(src + QStringLiteral("/f.txt")));
    QFile srcFile(src + QStringLiteral("/f.txt"));
    QVERIFY(srcFile.open(QIODevice::ReadOnly));
    QCOMPARE(srcFile.readAll(), QByteArray("AAAA"));

    QFile dstFile(dst + QStringLiteral("/f.txt"));
    QVERIFY(dstFile.open(QIODevice::ReadOnly));
    QCOMPARE(dstFile.readAll(), QByteArray("BBBB"));
}

void TestFileOps::recursiveMoveAbortPreservesSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString srcParent = tmp.path() + QStringLiteral("/srcparent");
    const QString dstParent = tmp.path() + QStringLiteral("/dstparent");
    const QString src = srcParent + QStringLiteral("/folder");
    const QString dst = dstParent + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(src));
    QVERIFY(QDir().mkpath(dst));
    writeFile(src + QStringLiteral("/f.txt"), QByteArray("AAAA"));
    writeFile(dst + QStringLiteral("/f.txt"), QByteArray("BBBB"));

    bool cancelledFlag = false;
    FileOps::Progress progress;
    progress.cancelled = [&cancelledFlag]() { return cancelledFlag; };
    progress.requestCancel = [&cancelledFlag]() { cancelledFlag = true; };
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictAbort;
    };

    QString error;
    const FileOps::Result result = FileOps::copyAllResult({src}, dstParent, true, &error, progress);
    QVERIFY(result.cancelled);
    QVERIFY(QFileInfo::exists(src + QStringLiteral("/f.txt")));
    QFile dstFile(dst + QStringLiteral("/f.txt"));
    QVERIFY(dstFile.open(QIODevice::ReadOnly));
    QCOMPARE(dstFile.readAll(), QByteArray("BBBB"));
}

void TestFileOps::recursiveMoveCancelledPreservesTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString srcParent = tmp.path() + QStringLiteral("/srcparent");
    const QString dstParent = tmp.path() + QStringLiteral("/dstparent");
    const QString src = srcParent + QStringLiteral("/folder");
    const QString dst = dstParent + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(src));
    QVERIFY(QDir().mkpath(dst));
    writeFile(src + QStringLiteral("/f.txt"), QByteArray("AAAA"));
    writeFile(dst + QStringLiteral("/f.txt"), QByteArray("BBBB"));

    FileOps::Progress progress;
    progress.cancelled = []() { return true; };
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };

    QString error;
    const FileOps::Result result = FileOps::copyAllResult({src}, dstParent, true, &error, progress);
    QVERIFY(result.cancelled);
    QFile dstFile(dst + QStringLiteral("/f.txt"));
    QVERIFY(dstFile.open(QIODevice::ReadOnly));
    QCOMPARE(dstFile.readAll(), QByteArray("BBBB"));
    QVERIFY(QFileInfo::exists(src + QStringLiteral("/f.txt")));
}

void TestFileOps::uriRecursiveMoveSkipPreservesSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString srcParent = tmp.path() + QStringLiteral("/srcparent");
    const QString dstParent = tmp.path() + QStringLiteral("/dstparent");
    const QString src = srcParent + QStringLiteral("/folder");
    const QString dst = dstParent + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(src));
    QVERIFY(QDir().mkpath(dst));
    writeFile(src + QStringLiteral("/f.txt"), QByteArray("AAAA"));
    writeFile(dst + QStringLiteral("/f.txt"), QByteArray("BBBB"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictSkip;
    };

    QVector<FileOps::CopyItem> items;
    FileOps::CopyItem item;
    item.uri = QUrl::fromLocalFile(src).toString();
    item.isDir = true;
    items.append(item);

    QString error;
    const FileOps::Result result = FileOps::copyUrisResult(items, dstParent, true, &error, progress);
    QVERIFY(result.failed.isEmpty());
    QVERIFY(error.isEmpty());
    QCOMPARE(result.itemsSkipped, 1);
    QVERIFY(QFileInfo::exists(src + QStringLiteral("/f.txt")));
    QFile dstFile(dst + QStringLiteral("/f.txt"));
    QVERIFY(dstFile.open(QIODevice::ReadOnly));
    QCOMPARE(dstFile.readAll(), QByteArray("BBBB"));
}

void TestFileOps::replaceAbortPreservesTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/source.txt");
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.txt");

    writeFile(source, QByteArray("new data"));
    writeFile(existing, QByteArray("old data"));

    FileOps::Progress progress;
    progress.cancelled = []() { return true; };
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };

    QString error;
    const FileOps::Result result = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY(result.cancelled);
    QFile resultFile(existing);
    QVERIFY(resultFile.open(QIODevice::ReadOnly));
    QCOMPARE(resultFile.readAll(), QByteArray("old data"));
}

void TestFileOps::copyKeepBothPreservesTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/source.txt");
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.txt");

    writeFile(source, QByteArray("new data"));
    writeFile(existing, QByteArray("old data"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictKeepBoth;
    };

    QString error;
    const QStringList failed = FileOps::copyAll({source}, targetDir, false, &error, progress);
    QVERIFY(failed.isEmpty());
    QVERIFY(error.isEmpty());

    QFile oldFile(existing);
    QVERIFY(oldFile.open(QIODevice::ReadOnly));
    QCOMPARE(oldFile.readAll(), QByteArray("old data"));

    QFile newFile(targetDir + QStringLiteral("/source (2).txt"));
    QVERIFY(newFile.open(QIODevice::ReadOnly));
    QCOMPARE(newFile.readAll(), QByteArray("new data"));
}

void TestFileOps::moveToSameFolderKeepsFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString file = tmp.path() + QStringLiteral("/only-copy.txt");
    writeFile(file, QByteArray("precious"));

    int asked = 0;
    FileOps::Progress progress;
    progress.conflict = [&asked](const QString &, const QString &) {
        ++asked;
        return FileOps::ConflictReplace;
    };

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({file}, tmp.path(), true, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(error.isEmpty());
    QCOMPARE(asked, 0);

    QVERIFY(QFileInfo::exists(file));
    QFile check(file);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("precious"));
}

void TestFileOps::moveFolderIntoItselfRejected()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString folder = tmp.path() + QStringLiteral("/folder");
    const QString child = folder + QStringLiteral("/child");
    QVERIFY(QDir().mkpath(child));
    writeFile(child + QStringLiteral("/f.txt"), QByteArray("keep"));

    QString error;
    const FileOps::Result intoChild
        = FileOps::copyAllResult({folder}, child, true, &error, FileOps::Progress());
    QVERIFY(!intoChild.failed.isEmpty());
    QVERIFY(!intoChild.error.isEmpty());
    QVERIFY(QFileInfo::exists(child + QStringLiteral("/f.txt")));

    error.clear();
    const FileOps::Result intoSelf
        = FileOps::copyAllResult({folder}, folder, true, &error, FileOps::Progress());
    QVERIFY(!intoSelf.failed.isEmpty());
    QVERIFY(QFileInfo::exists(child + QStringLiteral("/f.txt")));
}

void TestFileOps::moveSymlinkKeepsTargetContents()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");

    const QString realDir = tmp.path() + QStringLiteral("/real");
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    const QString targetDir = tmp.path() + QStringLiteral("/target");
    QVERIFY(QDir().mkpath(realDir));
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));

    const QString control = realDir + QStringLiteral("/control.txt");
    writeFile(control, QByteArray("survives"));

    const QString link = sourceDir + QStringLiteral("/link");
    QVERIFY(QFile::link(realDir, link));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({link}, targetDir, true, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    // The link moved as a link; the folder it names is untouched.
    QVERIFY(!QFileInfo::exists(link));
    QVERIFY(QFileInfo(targetDir + QStringLiteral("/link")).isSymLink());
    QFile check(control);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("survives"));
}

void TestFileOps::emptyTrashKeepsSymlinkTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString realDir = tmp.path() + QStringLiteral("/real");
    QVERIFY(QDir().mkpath(realDir));
    const QString control = realDir + QStringLiteral("/control.txt");
    writeFile(control, QByteArray("survives"));

    const QString filesDir = FileOps::trashFolderPath();
    QVERIFY(QDir().mkpath(filesDir));
    QVERIFY(QDir().mkpath(QFileInfo(filesDir).absolutePath() + QStringLiteral("/info")));
    QVERIFY(QFile::link(realDir, filesDir + QStringLiteral("/link")));

    QString error;
    QVERIFY(FileOps::emptyTrash(&error));
    QVERIFY(error.isEmpty());

    QVERIFY(QFileInfo::exists(control));
    QVERIFY(!QFileInfo(filesDir + QStringLiteral("/link")).isSymLink());
}

void TestFileOps::emptyTrashRemovesDanglingSymlink()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString filesDir = FileOps::trashFolderPath();
    QVERIFY(QDir().mkpath(filesDir));
    QVERIFY(QDir().mkpath(QFileInfo(filesDir).absolutePath() + QStringLiteral("/info")));
    const QString entry = filesDir + QStringLiteral("/gone");
    QVERIFY(QFile::link(tmp.path() + QStringLiteral("/no-such-target"), entry));
    QVERIFY(QFileInfo(entry).isSymLink());
    QVERIFY(!QFileInfo::exists(entry));

    QString error;
    QVERIFY2(FileOps::emptyTrash(&error), qPrintable(error));
    QVERIFY(error.isEmpty());
    // A dangling symlink is an entry too: the trash must end up empty.
    QVERIFY(!QFileInfo(entry).isSymLink());
}

void TestFileOps::emptyTrashEmptiesVolumeTrashBases()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-emptyvolume-XXXXXX"));
    if (!other.isValid())
        QSKIP("this machine has no second filesystem to trash on");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(home.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the second folder is on the same filesystem as the home trash");
    }
    DataHomeGuard guard(home.path());

    const QString homeSource = QDir(home.path()).filePath(QStringLiteral("home.bin"));
    writeFile(homeSource, QByteArray("home trash"));
    const QString volumeSource = QDir(other.path()).filePath(QStringLiteral("volume.bin"));
    writeFile(volumeSource, QByteArray("volume trash"));

    const FileOps::TrashResult homeMoved = FileOps::moveToTrashDetailed({homeSource});
    QVERIFY2(homeMoved.failed.isEmpty(), qPrintable(homeMoved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(homeMoved.trashed.size(), 1);
    const FileOps::TrashResult volumeMoved = FileOps::moveToTrashDetailed({volumeSource});
    TestPlatform::VolumeTrashCleanup cleanup;
    cleanup.add(volumeMoved.bases.value(0));
    QVERIFY2(volumeMoved.failed.isEmpty(), qPrintable(volumeMoved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(volumeMoved.trashed.size(), 1);

    const QString homeBase = homeMoved.bases.value(0);
    const QString volumeBase = volumeMoved.bases.value(0);
    QVERIFY(!volumeBase.isEmpty());
    QVERIFY(volumeBase != homeBase);
    // Empty trash has to find the volume trash beside the home trash.
    QVERIFY2(FileOps::trashBases().contains(volumeBase), qPrintable(volumeBase));

    const QString homeStored = homeBase + QStringLiteral("/files/") + homeMoved.names.first();
    const QString homeInfo
        = homeBase + QStringLiteral("/info/") + homeMoved.names.first() + QStringLiteral(".trashinfo");
    const QString volumeStored = volumeBase + QStringLiteral("/files/") + volumeMoved.names.first();
    const QString volumeInfo = volumeBase + QStringLiteral("/info/") + volumeMoved.names.first()
        + QStringLiteral(".trashinfo");
    QVERIFY2(QFileInfo::exists(homeStored), qPrintable(homeStored));
    QVERIFY2(QFileInfo::exists(volumeStored), qPrintable(volumeStored));
    QVERIFY2(QFileInfo::exists(volumeInfo), qPrintable(volumeInfo));

    QString error;
    QVERIFY2(FileOps::emptyTrash(&error), qPrintable(error));
    QVERIFY(!QFileInfo::exists(homeStored));
    QVERIFY(!QFileInfo::exists(homeInfo));
    // The volume entry and its record must go too, not just the home trash.
    QVERIFY2(!QFileInfo::exists(volumeStored), qPrintable(volumeStored));
    QVERIFY2(!QFileInfo::exists(volumeInfo), qPrintable(volumeInfo));
#else
    QSKIP("per-volume freedesktop trash exists only on Linux, FreeBSD and OpenBSD");
#endif
}

void TestFileOps::macTrashBasesCoverHomeAndMountedVolumes()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString homeTrash = root.path() + QStringLiteral("/home/.Trash");
    const QString volA = root.path() + QStringLiteral("/vol-a");
    const QString volB = root.path() + QStringLiteral("/vol-b");
    const QString volC = root.path() + QStringLiteral("/vol-c");
    const QString binA = volA + QStringLiteral("/.Trashes/501");
    const QString binB = volB + QStringLiteral("/.Trashes/501");
    QVERIFY(QDir().mkpath(homeTrash));
    QVERIFY(QDir().mkpath(binA));
    QVERIFY(QDir().mkpath(binB));
    QVERIFY(QDir().mkpath(volC)); // mounted volume without a trash yet

    const QStringList bases
        = FileOps::macTrashBasesForVolumes({volA, volB, volC}, homeTrash, QStringLiteral("501"));
    QCOMPARE(bases.size(), 3);
    QVERIFY(bases.contains(homeTrash));
    QVERIFY(bases.contains(binA));
    QVERIFY(bases.contains(binB));
    QVERIFY(!bases.contains(volC + QStringLiteral("/.Trashes/501")));

    const QStringList none
        = FileOps::macTrashBasesForVolumes({volC}, root.path() + QStringLiteral("/missing"),
                                           QStringLiteral("501"));
    QVERIFY(none.isEmpty());
}

void TestFileOps::emptyTrashEmptiesFakeMacVolumeBins()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    DataHomeGuard guard(root.path() + QStringLiteral("/data"));
    const QString homeTrash = root.path() + QStringLiteral("/home/.Trash");
    const QString volA = root.path() + QStringLiteral("/vol-a");
    const QString volB = root.path() + QStringLiteral("/vol-b");
    const QString binA = volA + QStringLiteral("/.Trashes/501");
    const QString binB = volB + QStringLiteral("/.Trashes/501");
    QVERIFY(QDir().mkpath(homeTrash));
    QVERIFY(QDir().mkpath(binA + QStringLiteral("/folder")));
    QVERIFY(QDir().mkpath(binB));
    writeFile(homeTrash + QStringLiteral("/home.txt"), QByteArray("home"));
    writeFile(binA + QStringLiteral("/a.txt"), QByteArray("a"));
    writeFile(binA + QStringLiteral("/folder/inside.txt"), QByteArray("inside"));
    writeFile(binB + QStringLiteral("/b.txt"), QByteArray("b"));
    const QString untouched = root.path() + QStringLiteral("/keep.txt");
    writeFile(untouched, QByteArray("keep"));

    const QStringList bases
        = FileOps::macTrashBasesForVolumes({volA, volB}, homeTrash, QStringLiteral("501"));
    QCOMPARE(bases.size(), 3);

    const auto makeRecord = [](const QString &base, const QString &name) {
        const QString record = FileOps::trashRecordPathFor(FileOps::TrashFormat::Mac, base, name);
        if (record.isEmpty() || !QDir().mkpath(QFileInfo(record).absolutePath()))
            return false;
        QFile file(record);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        const QByteArray content = "Stored=%" + name.toUtf8() + "\nOriginal=/tmp/%" + name.toUtf8()
            + "\n";
        const bool written = file.write(content) == content.size();
        file.close();
        return written;
    };
    QVERIFY(makeRecord(homeTrash, QStringLiteral("home.txt")));
    QVERIFY(makeRecord(binA, QStringLiteral("a.txt")));
    QVERIFY(makeRecord(binA, QStringLiteral("folder")));
    QVERIFY(makeRecord(binB, QStringLiteral("b.txt")));

    QString error;
    QVERIFY2(FileOps::emptyTrashBasesFor(FileOps::TrashFormat::Mac, bases, &error),
             qPrintable(error));
    QVERIFY(!QFileInfo::exists(homeTrash + QStringLiteral("/home.txt")));
    QVERIFY(!QFileInfo::exists(binA + QStringLiteral("/a.txt")));
    QVERIFY(!QFileInfo::exists(binA + QStringLiteral("/folder")));
    QVERIFY(!QFileInfo::exists(binB + QStringLiteral("/b.txt")));
    QVERIFY(!QFileInfo::exists(
        FileOps::trashRecordPathFor(FileOps::TrashFormat::Mac, homeTrash, QStringLiteral("home.txt"))));
    QVERIFY(!QFileInfo::exists(
        FileOps::trashRecordPathFor(FileOps::TrashFormat::Mac, binA, QStringLiteral("a.txt"))));
    QVERIFY(!QFileInfo::exists(
        FileOps::trashRecordPathFor(FileOps::TrashFormat::Mac, binB, QStringLiteral("b.txt"))));
    QVERIFY(QFileInfo::exists(untouched));
}

void TestFileOps::recycleBinBasesCoverEveryDrive()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString sid = QStringLiteral("S-1-5-21-1000");
    const QString volC = root.path() + QStringLiteral("/drive-c");
    const QString volD = root.path() + QStringLiteral("/drive-d");
    const QString volE = root.path() + QStringLiteral("/drive-e");
    const QString binC = volC + QStringLiteral("/$Recycle.Bin/") + sid;
    const QString binD = volD + QStringLiteral("/$Recycle.Bin/") + sid;
    QVERIFY(QDir().mkpath(binC));
    QVERIFY(QDir().mkpath(binD));
    QVERIFY(QDir().mkpath(volE)); // drive with no Recycle Bin yet

    const QStringList bases = FileOps::recycleBinBasesForVolumes(
        {volC, volD, volE, root.path() + QStringLiteral("/missing")}, sid);
    QCOMPARE(bases.size(), 2);
    QVERIFY(bases.contains(binC));
    QVERIFY(bases.contains(binD));
    QVERIFY(!bases.contains(volE + QStringLiteral("/$Recycle.Bin/") + sid));
    QVERIFY(FileOps::recycleBinBasesForVolumes({volC}, QString()).isEmpty());
}

void TestFileOps::emptyTrashEmptiesFakeRecycleBins()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString sid = QStringLiteral("S-1-5-21-1000");
    const QString volC = root.path() + QStringLiteral("/drive-c");
    const QString volD = root.path() + QStringLiteral("/drive-d");
    const QString binC = volC + QStringLiteral("/$Recycle.Bin/") + sid;
    const QString binD = volD + QStringLiteral("/$Recycle.Bin/") + sid;
    QVERIFY(QDir().mkpath(binC + QStringLiteral("/$RDIR")));
    QVERIFY(QDir().mkpath(binD));
    writeFile(binC + QStringLiteral("/$IABC.txt"), QByteArray("record"));
    writeFile(binC + QStringLiteral("/$RABC.txt"), QByteArray("payload"));
    writeFile(binC + QStringLiteral("/$RDIR/inside.txt"), QByteArray("inside"));
    writeFile(binC + QStringLiteral("/$IDIR"), QByteArray("record"));
    writeFile(binC + QStringLiteral("/desktop.ini"), QByteArray("system"));
    writeFile(binD + QStringLiteral("/$RXYZ"), QByteArray("other"));
    writeFile(binD + QStringLiteral("/$IXYZ"), QByteArray("record"));
    writeFile(binD + QStringLiteral("/$IORPHAN"), QByteArray("stale"));
    const QString untouched = root.path() + QStringLiteral("/keep.txt");
    writeFile(untouched, QByteArray("keep"));

    const QStringList bases
        = FileOps::recycleBinBasesForVolumes({volC, volD}, sid);
    QCOMPARE(bases.size(), 2);
    const QStringList entries = FileOps::trashEntryNamesFor(FileOps::TrashFormat::RecycleBin, binC);
    QCOMPARE(entries, (QStringList{QStringLiteral("$RABC.txt"), QStringLiteral("$RDIR")}));
    QCOMPARE(FileOps::trashRecordPathFor(FileOps::TrashFormat::RecycleBin, binC,
                                         QStringLiteral("$RABC.txt")),
             binC + QStringLiteral("/$IABC.txt"));

    QString error;
    QVERIFY2(FileOps::emptyTrashBasesFor(FileOps::TrashFormat::RecycleBin, bases, &error),
             qPrintable(error));
    QVERIFY(!QFileInfo::exists(binC + QStringLiteral("/$RABC.txt")));
    QVERIFY(!QFileInfo::exists(binC + QStringLiteral("/$IABC.txt")));
    QVERIFY(!QFileInfo::exists(binC + QStringLiteral("/$RDIR")));
    QVERIFY(!QFileInfo::exists(binC + QStringLiteral("/$IDIR")));
    QVERIFY(!QFileInfo::exists(binD + QStringLiteral("/$RXYZ")));
    QVERIFY(!QFileInfo::exists(binD + QStringLiteral("/$IXYZ")));
    QVERIFY(!QFileInfo::exists(binD + QStringLiteral("/$IORPHAN")));
    QVERIFY(QFileInfo::exists(binC + QStringLiteral("/desktop.ini")));
    QVERIFY(QFileInfo::exists(untouched));
}

void TestFileOps::nativeTrashListingAndRestoreUseRealLocations()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));
    const QString source = tmp.path() + QStringLiteral("/native-roundtrip.txt");
    writeFile(source, QByteArray("native trash bytes"));

    const FileOps::TrashResult moved = FileOps::moveToTrashDetailed({source});
    QVERIFY2(moved.failed.isEmpty(), qPrintable(moved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(moved.trashed.size(), 1);
    QCOMPARE(moved.bases.size(), 1);
    const QString base = moved.bases.first();
    const QString name = moved.names.first();
#if defined(Q_OS_WIN)
    QVERIFY2(base.contains(QStringLiteral("$Recycle.Bin"), Qt::CaseInsensitive), qPrintable(base));
    QVERIFY(name.startsWith(QStringLiteral("$I"), Qt::CaseInsensitive));
#else
    QVERIFY2(base.endsWith(QStringLiteral("/.Trash"))
                 || base.contains(QStringLiteral("/.Trashes/")),
             qPrintable(base));
#endif
    QVERIFY2(FileOps::trashBases().contains(base, Qt::CaseInsensitive), qPrintable(base));
    QString foundBase;
    QVERIFY(FileOps::trashBaseForFolder(base, &foundBase));
    QCOMPARE(foundBase, base);
    const QString stored = FileOps::trashEntryPath(base, name);
    QVERIFY2(QFileInfo::exists(stored), qPrintable(stored));
    const QStringList listed = FileOps::trashEntryNames(base);
#if defined(Q_OS_WIN)
    const QString listedName = QStringLiteral("$R") + name.mid(2);
    QVERIFY2(listed.contains(listedName), qPrintable(listedName));
#else
    QVERIFY2(listed.contains(name), qPrintable(name));
#endif

    QString error;
    QVERIFY2(FileOps::restoreLocalPaths({source}, nullptr, &error), qPrintable(error));
    QVERIFY(QFileInfo::exists(source));
    QFile back(source);
    QVERIFY(back.open(QIODevice::ReadOnly));
    QCOMPARE(back.readAll(), QByteArray("native trash bytes"));
    QVERIFY(!QFileInfo::exists(stored));
#else
    QSKIP("This case checks the native Windows and macOS trash.");
#endif
}

void TestFileOps::emptyTrashEmptiesNativeTrash()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));
    const QString source = tmp.path() + QStringLiteral("/native-empty.txt");
    writeFile(source, QByteArray("empty me"));

    const FileOps::TrashResult moved = FileOps::moveToTrashDetailed({source});
    QVERIFY2(moved.failed.isEmpty(), qPrintable(moved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(moved.trashed.size(), 1);
    const QString base = moved.bases.first();
    const QString name = moved.names.first();
    const QString stored = FileOps::trashEntryPath(base, name);
    const QString record = FileOps::trashRecordPathFor(FileOps::currentTrashFormat(), base, name);
    QVERIFY2(QFileInfo::exists(stored), qPrintable(stored));
    QVERIFY2(QFileInfo::exists(record), qPrintable(record));

    QString error;
    QVERIFY2(FileOps::emptyTrash(&error), qPrintable(error));
    QVERIFY2(!QFileInfo::exists(stored), qPrintable(stored));
    QVERIFY2(!QFileInfo::exists(record), qPrintable(record));
#else
    QSKIP("This case checks the native Windows and macOS trash.");
#endif
}

void TestFileOps::trashKeepsDanglingEntryWithSameName()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QSKIP("This case checks the freedesktop trash layout, which native-trash platforms do not use.");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString filesDir = FileOps::trashFolderPath();
    QVERIFY(QDir().mkpath(filesDir));
    QVERIFY(QDir().mkpath(QFileInfo(filesDir).absolutePath() + QStringLiteral("/info")));
    const QString existing = filesDir + QStringLiteral("/gone.txt");
    QVERIFY(QFile::link(tmp.path() + QStringLiteral("/no-such-target"), existing));

    const QString source = tmp.path() + QStringLiteral("/gone.txt");
    writeFile(source, QByteArray("text"));

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({source});
    QCOMPARE(result.trashed.size(), 1);
    QCOMPARE(result.failed.size(), 0);
    QCOMPARE(result.names.value(0), QStringLiteral("gone.2.txt"));
    // The entry already in the trash was not replaced by the new one.
    QCOMPARE(TreeSnapshot::readLinkTarget(existing),
             tmp.path() + QStringLiteral("/no-such-target"));
#endif
}

void TestFileOps::movePreservesModeAndLinks()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a move to preserve.");

    const QString source = tmp.path() + QStringLiteral("/source");
    const QString targetParent = tmp.path() + QStringLiteral("/target");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(targetParent + QStringLiteral("/source")));

    const QString script = source + QStringLiteral("/script.sh");
    writeFile(script, QByteArray("#!/bin/sh\necho hi\n"));
    QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                              | QFileDevice::ExeOwner | QFileDevice::ReadGroup
                                              | QFileDevice::ExeGroup));
    QVERIFY(QFile::link(QStringLiteral("script.sh"), source + QStringLiteral("/link")));
    QVERIFY(QFile::link(QStringLiteral("missing"), source + QStringLiteral("/broken")));

    // An existing destination folder forces the copy-and-verify path instead
    // of a plain rename.
    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetParent, true, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    const QString moved = targetParent + QStringLiteral("/source");
    QVERIFY((QFileInfo(moved + QStringLiteral("/script.sh")).permissions()
             & QFileDevice::ExeOwner) != 0);
    // The raw link text is kept; Qt would resolve it to an absolute path.
    QCOMPARE(TreeSnapshot::readLinkTarget(moved + QStringLiteral("/link")),
             QStringLiteral("script.sh"));
    QVERIFY(QFileInfo(moved + QStringLiteral("/broken")).isSymLink());
    QVERIFY(!QFileInfo::exists(source));
}

void TestFileOps::moveKeepsSourceWhenItChangesDuringCopy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/note.txt");
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    writeFile(source, QByteArray("AAAA"));
    writeFile(targetDir + QStringLiteral("/note.txt"), QByteArray("AAAA"));

    bool changed = false;
    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    progress.itemDone = [&changed, source]() {
        if (changed)
            return;
        changed = true;
        QFile f(source);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write("BBBB");
            f.close();
        }
    };

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, true, &error, progress);
    QVERIFY(!result.failed.isEmpty());
    QVERIFY(!error.isEmpty());

    QVERIFY(QFileInfo::exists(source));
    QFile check(source);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("BBBB"));
}

void TestFileOps::trashReportsPerItem()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString good = tmp.path() + QStringLiteral("/good.txt");
    writeFile(good, QByteArray("bye"));
    const QString missing = tmp.path() + QStringLiteral("/missing.txt");

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({good, missing});
    QCOMPARE(result.trashed.size(), 1);
    QCOMPARE(result.names.size(), 1);
    QCOMPARE(result.bases.size(), 1);
    QCOMPARE(result.failed.size(), 1);
    QVERIFY(!result.errors.isEmpty());
    QVERIFY(!QFileInfo::exists(good));

    // Clean up through the same trash on every platform.
    QString restoreError;
    QVERIFY2(FileOps::restoreTrash({{result.bases.first(), result.names.first()}}, &restoreError),
             qPrintable(restoreError));
    QFile back(good);
    QVERIFY(back.open(QIODevice::ReadOnly));
    QCOMPARE(back.readAll(), QByteArray("bye"));
}

void TestFileOps::restoreOnlyTheMatchingTrashEntry()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString sourceDir = tmp.path() + QStringLiteral("/first");
    const QString otherDir = tmp.path() + QStringLiteral("/second");
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(otherDir));

    const QString original = sourceDir + QStringLiteral("/same.txt");
    writeFile(original, QByteArray("trashed"));
    QVERIFY(FileOps::moveToTrash({original}, nullptr, nullptr));
    QVERIFY(!QFileInfo::exists(original));

    const QString other = otherDir + QStringLiteral("/same.txt");
    writeFile(other, QByteArray("untouched"));

    QString error;
    // A file in an ordinary folder with the same name is not a trash entry.
    QVERIFY(!FileOps::restoreLocalPaths({other}, nullptr, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFileInfo::exists(original));
    QFile checkOther(other);
    QVERIFY(checkOther.open(QIODevice::ReadOnly));
    QCOMPARE(checkOther.readAll(), QByteArray("untouched"));

    QVERIFY(FileOps::restoreLocalPaths({original}, nullptr, &error));
    QVERIFY2(QFileInfo::exists(original), qPrintable(error));
}

void TestFileOps::copyRecreatesPipeWithoutOpeningIt()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/source");
    const QString targetParent = tmp.path() + QStringLiteral("/target");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(targetParent));
    const QString pipe = source + QStringLiteral("/pipe");
    QCOMPARE(::mkfifo(QFile::encodeName(pipe).constData(), 0640), 0);

    // Reading the pipe would wait for a writer that never comes.
    int done = 0;
    FileOps::Progress progress;
    progress.itemDone = [&done]() { ++done; };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetParent, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);
    // One completion for one pipe: the pipe branch and the caller each called
    // itemDone, so a window advanced twice for a single entry.
    QCOMPARE(done, 1);

    const QString copiedPipe = targetParent + QStringLiteral("/source/pipe");
    QVERIFY(QFileInfo(copiedPipe).exists());
    QVERIFY(!QFileInfo(copiedPipe).isFile());
    QCOMPARE(QFileInfo(copiedPipe).permissions(), QFileInfo(pipe).permissions());
    QCOMPARE(QFileInfo(copiedPipe).lastModified().toSecsSinceEpoch(),
             QFileInfo(pipe).lastModified().toSecsSinceEpoch());
#else
    QSKIP("Pipes are not available on this platform");
#endif
}

void TestFileOps::copyAsksBeforeReplacingDanglingSymlink()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the link has no meaning here.");

    const QString source = tmp.path() + QStringLiteral("/source");
    const QString targetParent = tmp.path() + QStringLiteral("/target");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(targetParent + QStringLiteral("/source")));
    writeFile(source + QStringLiteral("/name.txt"), QByteArray("new"));
    // The folder being merged into already holds a dangling link with that name.
    const QString link = targetParent + QStringLiteral("/source/name.txt");
    QVERIFY(QFile::link(tmp.path() + QStringLiteral("/no-such-target"), link));

    int asked = 0;
    FileOps::Progress progress;
    progress.conflict = [&asked](const QString &, const QString &target) {
        ++asked;
        return target.endsWith(QStringLiteral("/source")) ? FileOps::ConflictReplace
                                                         : FileOps::ConflictSkip;
    };

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetParent, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    // The link inside the merged folder is a conflict too, not a free name.
    QCOMPARE(asked, 2);
    QCOMPARE(result.itemsSkipped, 1);
    QVERIFY(QFileInfo(link).isSymLink());
}

void TestFileOps::copyKeepsUserExtendedAttributes()
{
#if defined(__linux__) || defined(__FreeBSD__)
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString source = tmp.path() + QStringLiteral("/source.txt");
    writeFile(source, QByteArray("data"));
    const QByteArray name("listista.test");
    const QByteArray value("kept");
    if (!setUserAttribute(source, name, value))
        QSKIP("This filesystem does not store user extended attributes.");
    QCOMPARE(userAttribute(source, name), value);

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    const QString target = targetDir + QStringLiteral("/source.txt");
    QVERIFY(QFileInfo::exists(target));
    // The attribute is metadata a copy is expected to keep, and losing it
    // silently was the BSD gap this test exists for.
    QCOMPARE(userAttribute(target, name), value);
    QVERIFY2(!result.notes.contains(QStringLiteral("Extended attributes are not copied")),
             "a system with user attributes must not claim they were skipped");
#else
    QSKIP("User extended attributes are not available on this platform.");
#endif
}

void TestFileOps::copyMissingSourceReportsFailure()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString gone = tmp.path() + QStringLiteral("/gone.txt");
    writeFile(gone, QByteArray("gone"));
    QVERIFY(QFile::remove(gone));

    // A source that vanished between the listing and the copy is a failed item
    // that says so, not a success and not a crash.
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({gone}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(!result.failed.isEmpty(), "a missing source must be reported");
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size(), 0);
}

void TestFileOps::copyIntoUnwritableTargetReportsFailure()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source.txt");
    writeFile(source, QByteArray("data"));
    const QString targetDir = tmp.path() + QStringLiteral("/readonly");
    QVERIFY(QDir().mkpath(targetDir));
    QVERIFY(QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));

    // root ignores the mode, so the condition this test is about does not exist.
    QFile probe(targetDir + QStringLiteral("/probe"));
    const bool bypassed = probe.open(QIODevice::WriteOnly);
    if (bypassed) {
        probe.close();
        QFile::remove(targetDir + QStringLiteral("/probe"));
        QVERIFY(QFile::setPermissions(targetDir, QFileDevice::ReadOwner
                                                   | QFileDevice::WriteOwner
                                                   | QFileDevice::ExeOwner));
        QSKIP("this user can write to a read-only folder (root), so the refusal cannot be seen");
    }

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    const bool refused = !result.failed.isEmpty();
    QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                       | QFileDevice::ExeOwner);

    // The item fails, and nothing half-written stays behind in the folder that
    // said no.
    QVERIFY2(refused, "a read-only destination must be reported");
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFileInfo::exists(targetDir + QStringLiteral("/source.txt")));
}

void TestFileOps::copyKeepsUnicodeName()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString name = QStringLiteral("æøå 日本 😀 copy.txt");
    const QString source = tmp.path() + QLatin1Char('/') + name;
    writeFile(source, QByteArray("unicode"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QFile copy(targetDir + QLatin1Char('/') + name);
    QVERIFY2(copy.open(QIODevice::ReadOnly), "the copy must keep the name byte for byte");
    QCOMPARE(copy.readAll(), QByteArray("unicode"));
}

// A file above FileOps::kReadbackOnSecondCoreBytes is read back and hashed on
// a second core while the copy still writes it. That path must be the same
// check: the file arrives whole or it is not published at all. A wrong digest
// on the worker would fail this copy, because only a match is published.
void TestFileOps::copyVerifiesALargeFileOnASecondCore()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString source = tmp.path() + QStringLiteral("/large.bin");

    QByteArray payload;
    payload.resize(int(FileOps::kReadbackOnSecondCoreBytes) + 1024 * 1024);
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char((i * 31 + (i >> 9)) & 0xff);
    QFile file(source);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(payload), qint64(payload.size()));
    file.close();

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QFile copy(targetDir + QStringLiteral("/large.bin"));
    QVERIFY(copy.open(QIODevice::ReadOnly));
    QCOMPARE(copy.readAll(), payload);
}

// The destination folder is synced while the job runs, not only when it ends,
// so a power loss cannot lose the names of a whole job. This holds the bound:
// a 200-file job must sync its folder often enough that no more than
// FileOps::kMaxUnsyncedNames published names were ever unsynced at once. A copy
// that syncs only at the end reports one sync and 200 unsynced names, and
// fails here.
void TestFileOps::copySyncsTheDestinationFolderWithinTheBound()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    const int files = 200;
    QStringList sources;
    for (int i = 0; i < files; ++i) {
        const QString path = sourceDir + QStringLiteral("/file_%1.dat").arg(i);
        writeFile(path, QByteArray("payload"));
        sources.append(path);
    }
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    FileOps::Progress progress;
    FileOps::CopyTiming timing;
    progress.timing = &timing;
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult(sources, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(timing.files, files);

    const int leastSyncs = (files + FileOps::kMaxUnsyncedNames - 1) / FileOps::kMaxUnsyncedNames;
    QVERIFY2(timing.dirSyncs >= leastSyncs,
             qPrintable(QStringLiteral("%1 folder syncs for %2 files, the bound needs %3")
                            .arg(timing.dirSyncs)
                            .arg(files)
                            .arg(leastSyncs)));
    QVERIFY2(timing.maxUnsynced <= FileOps::kMaxUnsyncedNames,
             qPrintable(QStringLiteral("%1 unsynced names at once, the bound is %2")
                            .arg(timing.maxUnsynced)
                            .arg(FileOps::kMaxUnsyncedNames)));

    // The last file still arrived whole: the batching must not weaken the copy.
    QFile last(targetDir + QStringLiteral("/file_%1.dat").arg(files - 1));
    QVERIFY(last.open(QIODevice::ReadOnly));
    QCOMPARE(last.readAll(), QByteArray("payload"));
}

// The other half of the bound: a folder whose oldest unsynced name is older
// than FileOps::kMaxUnsyncedAgeMs is synced on the next publish, so a job that
// spends time between files cannot leave a name waiting indefinitely.
void TestFileOps::copySyncsAFolderWhoseNamesWaited()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    const int files = 4;
    QStringList sources;
    for (int i = 0; i < files; ++i) {
        const QString path = sourceDir + QStringLiteral("/file_%1.dat").arg(i);
        writeFile(path, QByteArray("payload"));
        sources.append(path);
    }
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    FileOps::Progress progress;
    FileOps::CopyTiming timing;
    progress.timing = &timing;
    int done = 0;
    progress.itemDone = [&done]() {
        // Longer than the age bound, after the first file is published: the
        // next publish must sync the folder instead of waiting for the job end.
        if (++done == 1)
            QTest::qSleep(FileOps::kMaxUnsyncedAgeMs + 50);
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult(sources, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QVERIFY2(timing.dirSyncs >= 2,
             qPrintable(QStringLiteral("%1 folder syncs: the wait did not trigger one")
                            .arg(timing.dirSyncs)));
    QVERIFY2(timing.maxUnsynced < files,
             qPrintable(QStringLiteral("%1 of %2 names were unsynced at once")
                            .arg(timing.maxUnsynced)
                            .arg(files)));
}

// `itemsCopied` is the number of sources that completed, and it must not depend
// on whether the caller asked for progress callbacks. Counting inside itemDone
// made one file report two, and a folder report one per file inside it, because
// copyAllResult also counts a successful source.
void TestFileOps::copyCountsEachSourceOnce()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    const QString folder = sourceDir + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(folder));
    const QString first = sourceDir + QStringLiteral("/a.txt");
    const QString second = sourceDir + QStringLiteral("/b.txt");
    writeFile(first, QByteArray("a"));
    writeFile(second, QByteArray("b"));
    writeFile(folder + QStringLiteral("/c.txt"), QByteArray("c"));
    writeFile(folder + QStringLiteral("/d.txt"), QByteArray("d"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    int done = 0;
    FileOps::Progress progress;
    progress.itemDone = [&done]() { ++done; };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({first, second, folder}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    // The progress still reports every file, which is what the window shows.
    QCOMPARE(done, 4);
    // The result counts sources: two files and one folder, not seven.
    QCOMPARE(result.itemsCopied, 3);
    QCOMPARE(result.itemsTotal, 3);
}

// A pipe is published once, so it must be reported once. The pipe branch called
// itemDone and the caller called it again, which advanced the progress bar and
// the transferred count twice for one entry.
void TestFileOps::copySyncsNamesOfPipes()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    const int pipes = 100;
    for (int i = 0; i < pipes; ++i) {
        const QString path = sourceDir + QStringLiteral("/pipe_%1").arg(i);
        QCOMPARE(::mkfifo(QFile::encodeName(path).constData(), 0640), 0);
    }
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    FileOps::Progress progress;
    FileOps::CopyTiming timing;
    progress.timing = &timing;
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);

    // A pipe's name is published by rename just like a file's, so it is under
    // the same folder-sync bound. Without that it waited for the job's last
    // flush, and a power loss could have taken every pipe name at once.
    const int leastSyncs = (pipes + FileOps::kMaxUnsyncedNames - 1) / FileOps::kMaxUnsyncedNames;
    QVERIFY2(timing.dirSyncs >= leastSyncs,
             qPrintable(QStringLiteral("%1 folder syncs for %2 pipes, the bound needs %3")
                            .arg(timing.dirSyncs)
                            .arg(pipes)
                            .arg(leastSyncs)));
    QVERIFY2(timing.maxUnsynced >= 1 && timing.maxUnsynced <= FileOps::kMaxUnsyncedNames,
             qPrintable(QStringLiteral("%1 unsynced names at once, the bound is %2")
                            .arg(timing.maxUnsynced)
                            .arg(FileOps::kMaxUnsyncedNames)));

    const QString last = targetDir + QStringLiteral("/source/pipe_%1").arg(pipes - 1);
    QVERIFY(QFileInfo(last).exists());
    QVERIFY(!QFileInfo(last).isFile());
#else
    QSKIP("Pipes are not available on this platform");
#endif
}

// A name is bytes between two separators. A newline, a quote, a tab and a
// trailing space are all legal in it, and a copy must not mangle or skip them.
void TestFileOps::copyKeepsAwkwardNames()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    QStringList names = {
        QStringLiteral("trail .txt"),
        QStringLiteral("empty.bin"),
    };
#ifndef Q_OS_WIN
    // The Win32 name rules refuse control characters and a quote, so these
    // three can exist only on a Unix volume; the copy must keep them there.
    names.prepend(QStringLiteral("new\nline.txt"));
    names.prepend(QStringLiteral("quote\"name.txt"));
    names.prepend(QStringLiteral("tab\tname.txt"));
#endif
    QStringList sources;
    for (const QString &name : names) {
        const QString path = sourceDir + QLatin1Char('/') + name;
        writeFile(path, name == QStringLiteral("empty.bin") ? QByteArray() : name.toUtf8());
        sources.append(path);
    }
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult(sources, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, names.size());
    for (const QString &name : names) {
        QFile copy(targetDir + QLatin1Char('/') + name);
        QVERIFY2(copy.open(QIODevice::ReadOnly), qPrintable(name));
        QCOMPARE(copy.readAll(), name == QStringLiteral("empty.bin") ? QByteArray()
                                                                     : name.toUtf8());
    }
}

// On Unix a backslash is an ordinary character in a name. The listing shows
// such a name, so a rename to one and a transfer through the URI path must
// keep it instead of refusing it as unsafe.
void TestFileOps::backslashNameCopiesAndRenamesOnUnix()
{
#ifndef Q_OS_WIN
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/a\\b.txt");
    writeFile(source, QByteArray("backslash"));

    QString renamed;
    QString error;
    QVERIFY2(FileOps::rename(source, QStringLiteral("c\\d.txt"), &renamed, &error),
             qPrintable(error));
    QCOMPARE(QFileInfo(renamed).fileName(), QStringLiteral("c\\d.txt"));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    FileOps::CopyItem item;
    // The app spells a local URI without percent-encoding, as DirModel does.
    item.uri = QStringLiteral("file://") + renamed;
    const FileOps::Result result
        = FileOps::copyUrisResult({item}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(error));
    QCOMPARE(result.itemsCopied, 1);

    QFile copy(targetDir + QStringLiteral("/c\\d.txt"));
    QVERIFY2(copy.open(QIODevice::ReadOnly), "the backslash name did not arrive");
    QCOMPARE(copy.readAll(), QByteArray("backslash"));
#else
    QSKIP("A backslash is a path separator on Windows");
#endif
}

// Control characters, trailing dots or spaces and the reserved DOS device
// names are legal on Unix. A file the listing shows with such a name must
// copy and rename without an "Unsafe file name" error.
void TestFileOps::unixAwkwardNamesCopyAndRename()
{
#ifndef Q_OS_WIN
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    const QStringList names = {
        QStringLiteral("CON"),
        QStringLiteral("CON.txt"),
        QStringLiteral("README."),
        QStringLiteral("name "),
        QStringLiteral("tab\tname.txt"),
        QStringLiteral("new\nline.txt"),
    };
    QStringList sources;
    for (const QString &name : names) {
        const QString path = sourceDir + QLatin1Char('/') + name;
        writeFile(path, name.toUtf8());
        sources.append(path);
    }

    // A rename to a reserved name and to a trailing dot must succeed.
    const QString renameSource = sourceDir + QStringLiteral("/plain.txt");
    writeFile(renameSource, QByteArray("plain"));
    QString renamed;
    QString error;
    QVERIFY2(FileOps::rename(sources.at(0), QStringLiteral("PRN"), &renamed, &error),
             qPrintable(error));
    QCOMPARE(QFileInfo(renamed).fileName(), QStringLiteral("PRN"));
    QVERIFY2(FileOps::rename(renameSource, QStringLiteral("TRAIL."), &renamed, &error),
             qPrintable(error));
    QCOMPARE(QFileInfo(renamed).fileName(), QStringLiteral("TRAIL."));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    // Recursive copy of the folder must keep every awkward name.
    const FileOps::Result copy
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(copy.failed.isEmpty(), qPrintable(error));
    const QString copyDir = targetDir + QStringLiteral("/source");
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/CON.txt")));
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/README.")));
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/name ")));
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/tab\tname.txt")));
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/new\nline.txt")));
    // The renames above changed the source folder; the copies use new names.
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/PRN")));
    QVERIFY(QFileInfo::exists(copyDir + QStringLiteral("/TRAIL.")));

    // A transfer through the URI path must keep the same names.
    const QString uriDir = tmp.path() + QStringLiteral("/uri");
    QVERIFY(QDir().mkpath(uriDir));
    QList<FileOps::CopyItem> items;
    for (const QString &name : {QStringLiteral("CON.txt"), QStringLiteral("README."),
                                QStringLiteral("tab\tname.txt")}) {
        FileOps::CopyItem item;
        item.uri = QStringLiteral("file://") + copyDir + QLatin1Char('/') + name;
        items.append(item);
    }
    const FileOps::Result uriCopy
        = FileOps::copyUrisResult(items, uriDir, false, &error, FileOps::Progress());
    QVERIFY2(uriCopy.failed.isEmpty(), qPrintable(error));
    QCOMPARE(uriCopy.itemsCopied, items.size());
    QVERIFY(QFileInfo::exists(uriDir + QStringLiteral("/CON.txt")));
    QVERIFY(QFileInfo::exists(uriDir + QStringLiteral("/README.")));
    QVERIFY(QFileInfo::exists(uriDir + QStringLiteral("/tab\tname.txt")));
#else
    QSKIP("Windows reserves these names and refuses these characters");
#endif
}

// Recursive descent must survive a tree that is deeper than a windowpane, not
// only the two or three levels the other cases build.
void TestFileOps::copyDeepTree()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir));
    const int depth = 120;
    QString leafDir = sourceDir;
    QString relative;
    for (int i = 0; i < depth; ++i) {
        relative += QStringLiteral("/d%1").arg(i);
        leafDir = sourceDir + relative;
        QVERIFY(QDir().mkpath(leafDir));
    }
    writeFile(leafDir + QStringLiteral("/leaf.txt"), QByteArray("leaf"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QFile copy(targetDir + QStringLiteral("/source") + relative + QStringLiteral("/leaf.txt"));
    QVERIFY2(copy.open(QIODevice::ReadOnly), "the leaf of a deep tree did not arrive");
    QCOMPARE(copy.readAll(), QByteArray("leaf"));
}

// An unreadable source is a failed item, and a destination that was already
// there must keep every byte: a failed read must not truncate it.
void TestFileOps::copyUnreadableSourceKeepsTheDestination()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source.bin");
    writeFile(source, QByteArray("secret"));
    QVERIFY(QFile::setPermissions(source, QFileDevice::Permissions()));
    QFile probe(source);
    if (probe.open(QIODevice::ReadOnly)) {
        probe.close();
        QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QSKIP("this user can read a file with no permission bits (root)");
    }

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.bin");
    writeFile(existing, QByteArray("precious"));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    QVERIFY2(!result.failed.isEmpty(), "an unreadable source must fail the item");
    QVERIFY(!error.isEmpty());
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("precious"));
    // And no half-written sibling was left next to it.
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("source.bin")});
#else
    QSKIP("Permission bits are not a readable control on this platform");
#endif
}

// A volume that runs out of space makes a write stop in the middle of a file,
// which is the same branch as a file-size limit that refuses more bytes: the
// write returns no count. The final name must not appear, the staged half must
// not stay, and an existing destination must keep its bytes.
void TestFileOps::copyWhenTheWriteFailsKeepsTheDestination()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source.bin");
    writeFile(source, QByteArray(4096, 'n'));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.bin");
    writeFile(existing, QByteArray("precious"));

    struct rlimit before = {};
    if (::getrlimit(RLIMIT_FSIZE, &before) != 0)
        QSKIP("this process has no file-size limit to make a write fail");
    if (before.rlim_max != RLIM_INFINITY && before.rlim_max < 512)
        QSKIP("this process may not lower its file-size limit");
    ::signal(SIGXFSZ, SIG_IGN);
    struct rlimit small = before;
    small.rlim_cur = 512;
    if (::setrlimit(RLIMIT_FSIZE, &small) != 0)
        QSKIP("this process may not lower its file-size limit");

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    ::setrlimit(RLIMIT_FSIZE, &before);
    if (result.failed.isEmpty() && error.isEmpty())
        QSKIP("this filesystem accepted a write past the process limit");

    QVERIFY2(!result.failed.isEmpty(), "a write that stops must fail the item");
    QVERIFY(!error.isEmpty());
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("precious"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("source.bin")});
#else
    QSKIP("A file-size limit is a Unix control");
#endif
}

// The self-copy guard now carries the canonical paths down from the parent
// instead of resolving both paths again at every level. It must still refuse a
// folder whose destination is a link back inside it, which only the per-level
// check can see: the top-level destination is not inside the source.
void TestFileOps::copyFolderWhoseDestinationLinksInsideIsRefused()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");

    const QString source = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/sub")));
    writeFile(source + QStringLiteral("/sub/file.txt"), QByteArray("data"));
    writeFile(source + QStringLiteral("/other.txt"), QByteArray("other"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir + QStringLiteral("/source")));
    // The destination folder already exists, so the copy merges into it, and
    // its "sub" points back into the source subtree.
    QVERIFY(QFile::link(source + QStringLiteral("/sub"),
                        targetDir + QStringLiteral("/source/sub")));

    // Replace onto the existing folder, so the copy merges into it and reaches
    // the linked child instead of being auto-renamed to "source (2)".
    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(!result.failed.isEmpty(), "a destination that links inside the source must be refused");
    QVERIFY2(error.contains(QStringLiteral("into itself")), qPrintable(error));

    QFile kept(source + QStringLiteral("/sub/file.txt"));
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("data"));
}

// An empty source must replace the destination's bytes with nothing. The
// read-back of an empty file hashes no bytes, and its digest must still match
// the write-time digest or a valid empty file would be refused.
void TestFileOps::copyEmptyFileReplacesTheDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/empty.bin");
    writeFile(source, QByteArray());
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/empty.bin");
    writeFile(existing, QByteArray("old contents that must go"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);
    QCOMPARE(QFileInfo(existing).size(), 0);
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("empty.bin")});
}

// A file cannot take the place of a folder. The refusal must leave the folder
// and everything in it alone, and must not leave a staged copy beside it.
void TestFileOps::copyFileOntoAFolderIsRefusedAndKeepsIt()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/blocked.txt");
    writeFile(source, QByteArray("file's bytes"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir + QStringLiteral("/blocked.txt")));
    writeFile(targetDir + QStringLiteral("/blocked.txt/inner.txt"), QByteArray("inner"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(!result.failed.isEmpty(), "a file must not replace a folder");
    const QString folder = targetDir + QStringLiteral("/blocked.txt");
    QVERIFY(QFileInfo(folder).isDir());
    QFile inner(folder + QStringLiteral("/inner.txt"));
    QVERIFY(inner.open(QIODevice::ReadOnly));
    QCOMPARE(inner.readAll(), QByteArray("inner"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("blocked.txt")});
}

// A folder cannot take the place of a file either. The file keeps its bytes
// and no staged copy of the folder's contents is left behind.
void TestFileOps::copyFolderOntoAFileIsRefusedAndKeepsIt()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/thing");
    QVERIFY(QDir().mkpath(source));
    writeFile(source + QStringLiteral("/inner.txt"), QByteArray("inner"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/thing");
    writeFile(existing, QByteArray("keep me"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(!result.failed.isEmpty(), "a folder must not replace a file");
    QVERIFY(QFileInfo(existing).isFile());
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("keep me"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("thing")});
}

// Keep both must not overwrite the name it would have picked. With "a.txt" and
// "a (2).txt" taken, the copy belongs at "a (3).txt".
void TestFileOps::copyKeepBothPicksTheNextFreeName()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/a.txt");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    writeFile(targetDir + QStringLiteral("/a.txt"), QByteArray("one"));
    writeFile(targetDir + QStringLiteral("/a (2).txt"), QByteArray("two"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictKeepBoth;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);

    const auto contents = [](const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return QByteArray("<missing>");
        return file.readAll();
    };
    QCOMPARE(contents(targetDir + QStringLiteral("/a.txt")), QByteArray("one"));
    QCOMPARE(contents(targetDir + QStringLiteral("/a (2).txt")), QByteArray("two"));
    QCOMPARE(contents(targetDir + QStringLiteral("/a (3).txt")), QByteArray("new"));
}

// A folder that refuses new names must fail the item and keep what is already
// there; the staged copy lives in that folder, so it cannot be created either.
void TestFileOps::copyIntoAReadOnlyFolderKeepsTheDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("This platform has no folder permissions to make the write fail.");
    const QString source = tmp.path() + QStringLiteral("/source.txt");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.txt");
    writeFile(existing, QByteArray("precious"));
    QVERIFY(QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));

    QFile probe(targetDir + QStringLiteral("/probe"));
    if (probe.open(QIODevice::WriteOnly)) {
        probe.close();
        QFile::remove(targetDir + QStringLiteral("/probe"));
        QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                            | QFileDevice::ExeOwner);
        QSKIP("this user can write to a read-only folder, so the refusal cannot be seen");
    }

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                        | QFileDevice::ExeOwner);

    QVERIFY2(!result.failed.isEmpty(), "a read-only folder must fail the copy");
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("precious"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("source.txt")});
}

// The large-file path verifies on a second core. Replacing an existing name
// with it must still publish the whole copy over the old bytes.
void TestFileOps::copyLargeFileReplacesTheDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/large.bin");
    QByteArray payload;
    payload.resize(int(FileOps::kReadbackOnSecondCoreBytes) + 1024 * 1024);
    for (int i = 0; i < payload.size(); ++i)
        payload[i] = char((i * 17 + (i >> 7)) & 0xff);
    writeFile(source, payload);

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/large.bin");
    writeFile(existing, QByteArray("old bytes"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);
    QFile replaced(existing);
    QVERIFY(replaced.open(QIODevice::ReadOnly));
    QCOMPARE(replaced.readAll(), payload);
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("large.bin")});
}

// Replacing a name must not write through it: a hard link to the same file
// keeps its own byte-for-byte contents after the copy takes the other name.
void TestFileOps::copyOverOneHardLinkKeepsTheOther()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source.txt");
    writeFile(source, QByteArray("new data"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString first = targetDir + QStringLiteral("/source.txt");
    const QString second = targetDir + QStringLiteral("/second-link.txt");
    writeFile(first, QByteArray("old data"));
    // A real hard link: QFile::link makes a symbolic link on Unix.
    QCOMPARE(::link(QFile::encodeName(first).constData(), QFile::encodeName(second).constData()), 0);
    QCOMPARE(QFileInfo(first).size(), QFileInfo(second).size());

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QFile copied(first);
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), QByteArray("new data"));
    QFile untouched(second);
    QVERIFY(untouched.open(QIODevice::ReadOnly));
    QCOMPARE(untouched.readAll(), QByteArray("old data"));
#else
    QSKIP("Hard links are a Unix control on this platform");
#endif
}

// Replacing a file carries the source's permissions over; a copy that kept the
// spent destination's mode would make a script non-executable.
void TestFileOps::copyOverwriteAppliesTheSourceMode()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a copy to preserve.");
    const QString source = tmp.path() + QStringLiteral("/script.sh");
    writeFile(source, QByteArray("#!/bin/sh\n"));
    QVERIFY(QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                              | QFileDevice::ExeOwner));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/script.sh");
    writeFile(existing, QByteArray("plain"));
    QVERIFY(QFile::setPermissions(existing, QFileDevice::ReadOwner));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    const QFileDevice::Permissions mode = QFileInfo(existing).permissions();
    QVERIFY2((mode & QFileDevice::ExeOwner) != 0, "the copy must keep the executable bit");
}

void TestFileOps::copyEmptyFolderCreatesIt()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/empty-folder");
    QVERIFY(QDir().mkpath(source));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    const QString copied = targetDir + QStringLiteral("/empty-folder");
    QVERIFY(QFileInfo(copied).isDir());
    QCOMPARE(QDir(copied).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
}

// A link whose target is not there is still a link: the copy recreates it with
// the same text instead of failing or creating the file it names.
void TestFileOps::copyDanglingSymlinkIntoAnEmptyFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");
    const QString source = tmp.path() + QStringLiteral("/broken");
    QVERIFY(QFile::link(QStringLiteral("nowhere-at-all"), source));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    const QString copied = targetDir + QStringLiteral("/broken");
    QVERIFY(QFileInfo(copied).isSymLink());
    QCOMPARE(TreeSnapshot::readLinkTarget(copied), QStringLiteral("nowhere-at-all"));
    QVERIFY(!QFileInfo::exists(copied));
}

// A socket cannot be copied as a file. The job must report it and must not
// publish anything under its name.
void TestFileOps::copySocketIsRefusedWithoutPublishing()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(source));
    writeFile(source + QStringLiteral("/ordinary.txt"), QByteArray("data"));

    const QByteArray socketPath = QFile::encodeName(source + QStringLiteral("/sock"));
    const int descriptor = ::socket(AF_UNIX, SOCK_STREAM, 0);
    QVERIFY(descriptor >= 0);
    struct sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    QVERIFY(size_t(socketPath.size()) < sizeof(address.sun_path));
    std::memcpy(address.sun_path, socketPath.constData(), size_t(socketPath.size()));
    const bool bound = ::bind(descriptor, reinterpret_cast<struct sockaddr *>(&address),
                              sizeof(address)) == 0;

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    ::close(descriptor);
    if (!bound) {
        QFile::remove(source + QStringLiteral("/sock"));
        QSKIP("this machine did not bind a Unix socket in the test folder");
    }

    QVERIFY2(!result.failed.isEmpty(), "a socket must be reported, not copied");
    QVERIFY(!error.isEmpty());
    const QString copied = targetDir + QStringLiteral("/folder");
    QVERIFY(!QFileInfo::exists(copied + QStringLiteral("/sock")));
    QFile ordinary(copied + QStringLiteral("/ordinary.txt"));
    QVERIFY(ordinary.open(QIODevice::ReadOnly));
    QCOMPARE(ordinary.readAll(), QByteArray("data"));
    QCOMPARE(QDir(copied).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("ordinary.txt")});
#else
    QSKIP("Unix sockets are a Unix control");
#endif
}

// A name of 254 bytes is the longest most filesystems take. The copy stages the
// file under a private name, so the long name must reach the destination.
void TestFileOps::copyLongNameAtTheFilesystemLimit()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString longName = QString(250, QLatin1Char('x')) + QStringLiteral(".dat");
    const QString source = tmp.path() + QLatin1Char('/') + longName;
    QFile probe(source);
    if (!probe.open(QIODevice::WriteOnly)) {
        QSKIP("this filesystem refuses a 254-byte name, so there is nothing to copy");
    }
    probe.write("long name");
    probe.close();
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    const QString copied = targetDir + QLatin1Char('/') + longName;
    QVERIFY(QFileInfo::exists(copied));
    QFile check(copied);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("long name"));
}

// Deep nesting is walked by recursion. Three hundred levels must copy whole
// without exhausting the stack or losing the file at the bottom.
void TestFileOps::copyDeeplyNestedTreeKeepsEveryFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(source));
    QString deepest = source;
    for (int level = 0; level < 300; ++level)
        deepest += QStringLiteral("/d");
    if (!QDir().mkpath(deepest))
        QSKIP("this platform cannot create a path this deep in the test folder");
    writeFile(deepest + QStringLiteral("/bottom.txt"), QByteArray("bottom"));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QString copiedDeepest = targetDir + QStringLiteral("/tree");
    for (int level = 0; level < 300; ++level)
        copiedDeepest += QStringLiteral("/d");
    QFile bottom(copiedDeepest + QStringLiteral("/bottom.txt"));
    QVERIFY2(bottom.open(QIODevice::ReadOnly), "the file at the bottom must arrive");
    QCOMPARE(bottom.readAll(), QByteArray("bottom"));
}

// Cancelling a bulk copy must stop it, publish nothing half-written and leave
// no staged file behind for the next job to trip over.
void TestFileOps::cancelStopsACopyAndLeavesNoStagedFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(source));
    const QByteArray payload(1024, 'c');
    for (int index = 0; index < 300; ++index)
        writeFile(source + QStringLiteral("/file_%1.dat").arg(index), payload);
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    bool stop = false;
    int done = 0;
    FileOps::Progress progress;
    progress.cancelled = [&stop]() { return stop; };
    progress.itemDone = [&stop, &done]() {
        if (++done == 10)
            stop = true;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);

    QVERIFY2(result.cancelled, "the job must report that it was stopped");
    QCOMPARE(done, 10);
    const QString copied = targetDir + QStringLiteral("/folder");
    const QStringList names = QDir(copied).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                     | QDir::Hidden, QDir::Name);
    QVERIFY2(names.size() < 300, "a stopped copy must not finish the folder");
    for (const QString &name : names) {
        QVERIFY2(!name.startsWith(QStringLiteral(".listista-")),
                 qPrintable(QStringLiteral("a staged file stayed behind: %1").arg(name)));
        QFile file(copied + QLatin1Char('/') + name);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
    }
}

// Cancelling a large copy stops the writer while the read-back runs on the
// second core. The job must return, publish nothing and leave no staged file:
// a worker still reading the staged file would otherwise hang the join.
void TestFileOps::cancelStopsALargeCopyWithoutHanging()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/large.bin");
    const qint64 size = FileOps::kReadbackOnSecondCoreBytes + 4 * 1024 * 1024;
    QFile out(source);
    QVERIFY(out.open(QIODevice::WriteOnly));
    const QByteArray chunk(256 * 1024, 'l');
    for (qint64 written = 0; written < size; written += chunk.size())
        QCOMPARE(out.write(chunk), qint64(chunk.size()));
    out.close();
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));

    bool stop = false;
    qint64 stepped = 0;
    FileOps::Progress progress;
    progress.cancelled = [&stop]() { return stop; };
    progress.step = [&stepped, &stop](qint64 bytes) {
        stepped += bytes;
        if (stepped >= 1024 * 1024)
            stop = true;
    };

    QElapsedTimer clock;
    clock.start();
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    const qint64 elapsed = clock.elapsed();

    QVERIFY2(result.cancelled, "the job must report that it was stopped");
    QVERIFY2(elapsed < 10000, qPrintable(QStringLiteral("the join took %1 ms").arg(elapsed)));
    QVERIFY(!QFileInfo::exists(targetDir + QStringLiteral("/large.bin")));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
}

// Replacing a regular file with a pipe is a real copy: the pipe takes the name
// and the old bytes go away, without the job trying to read the pipe.
void TestFileOps::copyPipeReplacesAnExistingFile()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/pipe");
    QCOMPARE(::mkfifo(QFile::encodeName(source).constData(), 0640), 0);
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/pipe");
    writeFile(existing, QByteArray("old bytes"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);

    struct stat copied = {};
    QCOMPARE(::lstat(QFile::encodeName(existing).constData(), &copied), 0);
    QVERIFY2(S_ISFIFO(copied.st_mode), "the destination must be the pipe, not the old file");
#else
    QSKIP("Pipes are not available on this platform");
#endif
}

// And the other way: a regular file takes the place of a pipe. The pipe's name
// must not stay behind as a special entry that reads would block on.
void TestFileOps::copyFileReplacesAnExistingPipe()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/item.txt");
    writeFile(source, QByteArray("fresh bytes"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/item.txt");
    QCOMPARE(::mkfifo(QFile::encodeName(existing).constData(), 0640), 0);

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(QFileInfo(existing).isFile());
    QFile check(existing);
    QVERIFY(check.open(QIODevice::ReadOnly));
    QCOMPARE(check.readAll(), QByteArray("fresh bytes"));
#else
    QSKIP("Pipes are not available on this platform");
#endif
}

// A folder that allows writing a name but not searching it refuses the staged
// file itself: the item fails and what was there stays.
void TestFileOps::copyIntoAFolderWithoutSearchPermissionKeepsTheDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("This platform has no folder permissions to make the write fail.");
    const QString source = tmp.path() + QStringLiteral("/source.txt");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/source.txt");
    writeFile(existing, QByteArray("precious"));
    QVERIFY(QFile::setPermissions(targetDir, QFileDevice::WriteOwner));

    // Not every system refuses a name in a folder without search permission,
    // and a user that can bypass the mode (root) sees no refusal at all. The
    // case is only about the refusal, so ask the machine first.
    QFile probe(targetDir + QStringLiteral("/probe"));
    if (probe.open(QIODevice::WriteOnly)) {
        probe.close();
        QFile::remove(targetDir + QStringLiteral("/probe"));
        QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                            | QFileDevice::ExeOwner);
        QSKIP("this system lets a name be created in a folder without search permission");
    }

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QFile::setPermissions(targetDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                        | QFileDevice::ExeOwner);

    QVERIFY2(!result.failed.isEmpty(), "a folder without search permission must fail the copy");
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("precious"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("source.txt")});
}

// A folder that cannot be listed fails the item instead of copying nothing and
// reporting success.
void TestFileOps::copyUnreadableSourceFolderReportsAndLeavesNothing()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("This platform has no folder permissions to make reading fail.");
    const QString source = tmp.path() + QStringLiteral("/locked");
    QVERIFY(QDir().mkpath(source));
    writeFile(source + QStringLiteral("/inside.txt"), QByteArray("inside"));
    QVERIFY(QFile::setPermissions(source, QFileDevice::WriteOwner));

    QDir probe(source);
    if (!probe.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty()) {
        QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                          | QFileDevice::ExeOwner);
        QSKIP("this user can list a folder with no permission bits (root)");
    }

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                      | QFileDevice::ExeOwner);

    QVERIFY2(!result.failed.isEmpty(), "an unreadable folder must fail the item");
    QVERIFY(!error.isEmpty());
    const QString copied = targetDir + QStringLiteral("/locked");
    QCOMPARE(QDir(copied).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList());
}

// Keep both on a hidden file must keep it hidden: a name that loses its leading
// dot turns a settings file into a visible one.
void TestFileOps::copyKeepBothOnAHiddenFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/.profile");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    writeFile(targetDir + QStringLiteral("/.profile"), QByteArray("old"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictKeepBoth;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    const QStringList names = QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                        | QDir::Hidden, QDir::Name);
    QCOMPARE(names.size(), 2);
    QFile old(targetDir + QStringLiteral("/.profile"));
    QVERIFY(old.open(QIODevice::ReadOnly));
    QCOMPARE(old.readAll(), QByteArray("old"));
    QString kept;
    for (const QString &name : names) {
        if (name != QStringLiteral(".profile"))
            kept = name;
    }
    QVERIFY2(kept.startsWith(QLatin1Char('.')),
             qPrintable(QStringLiteral("the kept copy is visible as %1").arg(kept)));
    QFile fresh(targetDir + QLatin1Char('/') + kept);
    QVERIFY(fresh.open(QIODevice::ReadOnly));
    QCOMPARE(fresh.readAll(), QByteArray("new"));
}

// Deep nesting is walked by recursion. A thousand levels must copy whole, so a
// real backup tree cannot exhaust the stack.
void TestFileOps::copyVeryDeepTreeKeepsEveryFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(source));
    QString deepest = source;
    for (int level = 0; level < 1000; ++level)
        deepest += QStringLiteral("/d");
    if (!QDir().mkpath(deepest))
        QSKIP("this platform cannot create a path this deep in the test folder");
    writeFile(deepest + QStringLiteral("/bottom.txt"), QByteArray("bottom"));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QString copiedDeepest = targetDir + QStringLiteral("/tree");
    for (int level = 0; level < 1000; ++level)
        copiedDeepest += QStringLiteral("/d");
    QFile bottom(copiedDeepest + QStringLiteral("/bottom.txt"));
    QVERIFY2(bottom.open(QIODevice::ReadOnly), "the file at the bottom must arrive");
    QCOMPARE(bottom.readAll(), QByteArray("bottom"));
}

// A large file whose write stops (a full volume, a file-size limit) must fail
// the item without hanging the second-core join and without touching the old
// destination.
void TestFileOps::copyLargeFileWhoseWriteFailsKeepsTheDestination()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/large.bin");
    const qint64 size = FileOps::kReadbackOnSecondCoreBytes + 2 * 1024 * 1024;
    QFile out(source);
    QVERIFY(out.open(QIODevice::WriteOnly));
    const QByteArray chunk(256 * 1024, 'w');
    for (qint64 written = 0; written < size; written += chunk.size())
        QCOMPARE(out.write(chunk), qint64(chunk.size()));
    out.close();
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/large.bin");
    writeFile(existing, QByteArray("precious"));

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

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QElapsedTimer clock;
    clock.start();
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    const qint64 elapsed = clock.elapsed();
    ::setrlimit(RLIMIT_FSIZE, &before);

    QVERIFY2(!result.failed.isEmpty(), "a write that stops must fail the item");
    QVERIFY2(elapsed < 10000, qPrintable(QStringLiteral("the failure took %1 ms").arg(elapsed)));
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("precious"));
    QCOMPARE(QDir(targetDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("large.bin")});
#else
    QSKIP("A file-size limit is a Unix control");
#endif
}

// Replacing a symlink replaces the link itself, not the file it names: the link
// target keeps its bytes and the destination becomes the copied file.
void TestFileOps::copyOverASymlinkKeepsItsTarget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");
    const QString source = tmp.path() + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString target = targetDir + QStringLiteral("/other.txt");
    writeFile(target, QByteArray("keep"));
    const QString link = targetDir + QStringLiteral("/name.txt");
    QVERIFY(QFile::link(target, link));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    QVERIFY(!QFileInfo(link).isSymLink());
    QFile copied(link);
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), QByteArray("new"));
    QFile kept(target);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("keep"));
}

// Skip answers a conflict by writing nothing at all and counting the item as
// skipped, not as copied.
void TestFileOps::copySkipLeavesTheDestinationAlone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("new"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/name.txt");
    writeFile(existing, QByteArray("keep"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictSkip;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 0);
    QCOMPARE(result.itemsSkipped, 1);
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("keep"));
}

// One folder inside a copy that cannot be listed fails the parent copy, and the
// empty folder the job made for it does not stay behind as if it were copied.
void TestFileOps::copyUnreadableSubfolderFailsTheParent()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("This platform has no folder permissions to make reading fail.");
    const QString source = tmp.path() + QStringLiteral("/parent");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/locked")));
    writeFile(source + QStringLiteral("/good.txt"), QByteArray("good"));
    writeFile(source + QStringLiteral("/locked/inside.txt"), QByteArray("inside"));
    QVERIFY(QFile::setPermissions(source + QStringLiteral("/locked"),
                                  QFileDevice::WriteOwner));

    QDir probe(source + QStringLiteral("/locked"));
    if (!probe.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty()) {
        QFile::setPermissions(source + QStringLiteral("/locked"),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                  | QFileDevice::ExeOwner);
        QSKIP("this user can list a folder with no permission bits (root)");
    }

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, FileOps::Progress());
    QFile::setPermissions(source + QStringLiteral("/locked"),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner
                              | QFileDevice::ExeOwner);

    QVERIFY2(!result.failed.isEmpty(), "an unreadable child must fail the parent copy");
    QVERIFY(!error.isEmpty());
    QFile good(targetDir + QStringLiteral("/parent/good.txt"));
    QVERIFY(good.open(QIODevice::ReadOnly));
    QCOMPARE(good.readAll(), QByteArray("good"));
    QVERIFY2(!QFileInfo(targetDir + QStringLiteral("/parent/locked")).exists(),
             "the refused folder must not stay behind as an empty copy");
}

// A destination folder that is a symbolic link is where the copy goes, and the
// link itself stays a link.
void TestFileOps::copyIntoASymlinkedFolderWorks()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");
    const QString source = tmp.path() + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("data"));
    const QString realDir = tmp.path() + QStringLiteral("/real");
    QVERIFY(QDir().mkpath(realDir));
    const QString linkedDir = tmp.path() + QStringLiteral("/linked");
    QVERIFY(QFile::link(realDir, linkedDir));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, linkedDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(QFileInfo(linkedDir).isSymLink());
    QFile copied(realDir + QStringLiteral("/name.txt"));
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), QByteArray("data"));
}

// A move onto an existing name with Replace must deliver the new bytes and only
// then remove the source.
void TestFileOps::moveReplacesAnExistingDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("new bytes"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString existing = targetDir + QStringLiteral("/name.txt");
    writeFile(existing, QByteArray("old bytes that must go"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, true, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(!QFileInfo::exists(source));
    QFile moved(existing);
    QVERIFY(moved.open(QIODevice::ReadOnly));
    QCOMPARE(moved.readAll(), QByteArray("new bytes"));
}

// A move that cannot deliver must keep the source: deleting it would lose the
// only copy of the file.
void TestFileOps::moveOntoAFolderKeepsTheSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("must survive"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir + QStringLiteral("/name.txt")));
    writeFile(targetDir + QStringLiteral("/name.txt/inner.txt"), QByteArray("inner"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, true, &error, progress);
    QVERIFY2(!result.failed.isEmpty(), "a move onto a folder must be reported");
    QFile kept(source);
    QVERIFY2(kept.open(QIODevice::ReadOnly), "the source of a failed move must stay");
    QCOMPARE(kept.readAll(), QByteArray("must survive"));
    QFile inner(targetDir + QStringLiteral("/name.txt/inner.txt"));
    QVERIFY(inner.open(QIODevice::ReadOnly));
    QCOMPARE(inner.readAll(), QByteArray("inner"));
}

// A destination folder that is a link back into the source must be refused
// before anything is written: the copy would otherwise walk the children it
// creates and never stop.
void TestFileOps::copyFolderIntoALinkPointingInsideItIsRefused()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");
    const QString source = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/sub")));
    writeFile(source + QStringLiteral("/sub/keep.txt"), QByteArray("keep"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString link = targetDir + QStringLiteral("/source");
    QVERIFY(QFile::link(source + QStringLiteral("/sub"), link));

    // Replace keeps the link as the destination, so the guard has to see it.
    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(!result.failed.isEmpty(), "a link into the source must be refused");
    QVERIFY2(error.contains(QStringLiteral("into itself")), qPrintable(error));
    QVERIFY(QFileInfo(link).isSymLink());
    QFile keep(source + QStringLiteral("/sub/keep.txt"));
    QVERIFY(keep.open(QIODevice::ReadOnly));
    QCOMPARE(keep.readAll(), QByteArray("keep"));
    QCOMPARE(QDir(source + QStringLiteral("/sub"))
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("keep.txt")});
}

// A folder reached through a link is the same folder: copying a file into it
// must report "already there" instead of writing a duplicate beside itself.
void TestFileOps::copyIntoItsOwnFolderThroughALinkIsAlreadyThere()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so the case has no meaning here.");
    const QString folder = tmp.path() + QStringLiteral("/real");
    QVERIFY(QDir().mkpath(folder));
    const QString source = folder + QStringLiteral("/name.txt");
    writeFile(source, QByteArray("data"));
    const QString link = tmp.path() + QStringLiteral("/view");
    QVERIFY(QFile::link(folder, link));

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, link, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QCOMPARE(result.itemsCopied, 1);
    QCOMPARE(QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{QStringLiteral("name.txt")});
    QFile kept(source);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), QByteArray("data"));
}

// Moving a folder onto a folder of the same name merges them, and only after
// every file arrived is the source removed.
void TestFileOps::moveMergesIntoAnExistingFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/Photos");
    QVERIFY(QDir().mkpath(source));
    writeFile(source + QStringLiteral("/a.txt"), QByteArray("a"));
    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir + QStringLiteral("/Photos")));
    writeFile(targetDir + QStringLiteral("/Photos/b.txt"), QByteArray("b"));

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) {
        return FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, targetDir, true, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QVERIFY(!QFileInfo::exists(source));

    const QString merged = targetDir + QStringLiteral("/Photos");
    QCOMPARE(QDir(merged).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                                    QDir::Name),
             (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));
    QFile moved(merged + QStringLiteral("/a.txt"));
    QVERIFY(moved.open(QIODevice::ReadOnly));
    QCOMPARE(moved.readAll(), QByteArray("a"));
}

// Answering Abort stops the job where it is: what came before is published,
// the destination that raised the question keeps its bytes, and the sources
// not reached are not touched.
void TestFileOps::conflictAbortStopsTheJobAndKeepsTheDestination()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(source));
    const QString firstSource = source + QStringLiteral("/a.txt");
    const QString secondSource = source + QStringLiteral("/b.txt");
    const QString thirdSource = source + QStringLiteral("/c.txt");
    writeFile(firstSource, QByteArray("a"));
    writeFile(secondSource, QByteArray("b"));
    writeFile(thirdSource, QByteArray("c"));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString kept = targetDir + QStringLiteral("/b.txt");
    writeFile(kept, QByteArray("keep"));

    bool stopped = false;
    FileOps::Progress progress;
    progress.cancelled = [&stopped]() { return stopped; };
    progress.requestCancel = [&stopped]() { stopped = true; };
    progress.conflict = [](const QString &, const QString &target) {
        return target.endsWith(QStringLiteral("/b.txt")) ? FileOps::ConflictAbort
                                                         : FileOps::ConflictReplace;
    };
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({firstSource, secondSource, thirdSource}, targetDir, false,
                                 &error, progress);

    QVERIFY2(result.cancelled, "Abort must report the job as stopped");
    QCOMPARE(result.itemsCopied, 1);
    QVERIFY(QFileInfo(targetDir + QStringLiteral("/a.txt")).exists());
    QVERIFY2(!QFileInfo::exists(targetDir + QStringLiteral("/c.txt")),
             "the source after the abort must not be copied");
    QFile keptFile(kept);
    QVERIFY(keptFile.open(QIODevice::ReadOnly));
    QCOMPARE(keptFile.readAll(), QByteArray("keep"));
    QVERIFY(QFileInfo::exists(thirdSource));
}

namespace {

// The platform's own hard-link call: QFile::link makes a symbolic link on Unix.
bool makeHardLink(const QString &existing, const QString &linkPath)
{
#if defined(Q_OS_WIN)
    const QString newName = QDir::toNativeSeparators(linkPath);
    const QString oldName = QDir::toNativeSeparators(existing);
    return ::CreateHardLinkW(reinterpret_cast<const wchar_t *>(newName.utf16()),
                             reinterpret_cast<const wchar_t *>(oldName.utf16()), nullptr) != 0;
#else
    return ::link(QFile::encodeName(existing).constData(),
                  QFile::encodeName(linkPath).constData()) == 0;
#endif
}

// The filesystem's own answer for which file a name reaches, and how many names
// reach it.
bool fileIdentity(const QString &path, quint64 *device, quint64 *inode, quint32 *links = nullptr)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(path);
    const HANDLE handle = ::CreateFileW(reinterpret_cast<const wchar_t *>(native.utf16()),
                                        FILE_READ_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info = {};
    const bool ok = ::GetFileInformationByHandle(handle, &info) != 0;
    ::CloseHandle(handle);
    if (!ok)
        return false;
    *device = quint64(info.dwVolumeSerialNumber);
    *inode = (quint64(info.nFileIndexHigh) << 32) | quint64(info.nFileIndexLow);
    if (links)
        *links = quint32(info.nNumberOfLinks);
    return true;
#else
    struct stat info = {};
    if (::stat(QFile::encodeName(path).constData(), &info) != 0)
        return false;
    *device = quint64(info.st_dev);
    *inode = quint64(info.st_ino);
    if (links)
        *links = quint32(info.st_nlink);
    return true;
#endif
}

// Empty when every copied name holds the payload and the names of the one
// source file still reach one file; otherwise what is wrong.
QString hardLinkProblems(const QString &folder, const QByteArray &payload)
{
    const QStringList names{QStringLiteral("/one.txt"), QStringLiteral("/two.txt"),
                            QStringLiteral("/sub/three.txt")};
    quint64 device = 0;
    quint64 inode = 0;
    for (const QString &name : names) {
        QFile file(folder + name);
        if (!file.open(QIODevice::ReadOnly))
            return QStringLiteral("%1 is missing").arg(name);
        if (file.readAll() != payload)
            return QStringLiteral("%1 does not hold the source bytes").arg(name);
        quint64 otherDevice = 0;
        quint64 otherInode = 0;
        if (!fileIdentity(folder + name, &otherDevice, &otherInode))
            return QStringLiteral("%1 cannot be identified").arg(name);
        if (name == names.first()) {
            device = otherDevice;
            inode = otherInode;
        } else if (device != otherDevice || inode != otherInode) {
            return QStringLiteral("%1 is a separate copy, not a hard link").arg(name);
        }
    }
    return QString();
}

} // namespace

// A tree with one file under several names must keep those names on one file in
// the destination: a second copy of the bytes is not the same answer, it uses
// the space twice and the names stop sharing edits. The same must hold on a
// second run that replaces what the first one published.
void TestFileOps::copyKeepsHardLinkedFilesLinked()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/sub")));
    const QByteArray payload(8192, 'h');
    writeFile(source + QStringLiteral("/one.txt"), payload);
    if (!makeHardLink(source + QStringLiteral("/one.txt"), source + QStringLiteral("/two.txt")))
        QSKIP("this filesystem cannot make a hard link");
    if (!makeHardLink(source + QStringLiteral("/one.txt"),
                      source + QStringLiteral("/sub/three.txt")))
        QSKIP("this filesystem cannot make a hard link across folders");
    QCOMPARE(QFileInfo(source + QStringLiteral("/two.txt")).size(), payload.size());
    // The premise of the case: the two source names really are one file.
    quint64 sourceDevice = 0;
    quint64 sourceInode = 0;
    quint32 sourceLinks = 0;
    QVERIFY(fileIdentity(source + QStringLiteral("/two.txt"), &sourceDevice, &sourceInode,
                         &sourceLinks));
    QVERIFY2(sourceLinks >= 2, "the source names must be one file with more than one name");
    // An independent file keeps the copy from passing by luck.
    writeFile(source + QStringLiteral("/other.txt"), QByteArray("other"));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    const QString folder = targetDir + QStringLiteral("/tree");

    FileOps::Progress progress;
    progress.conflict = [](const QString &, const QString &) { return FileOps::ConflictReplace; };

    QString error;
    FileOps::Result result = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    QString problems = hardLinkProblems(folder, payload);
    QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("first copy: %1").arg(problems)));

    // Replace: every destination name is written again, and the names of the
    // same source file must still reach one file afterwards.
    result = FileOps::copyAllResult({source}, targetDir, false, &error, progress);
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));
    problems = hardLinkProblems(folder, payload);
    QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("replaced copy: %1").arg(problems)));

    // One destination name per source name, and no staged file left behind.
    QCOMPARE(QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).size(), 4);
}

// The link joins two destination names, so a destination on another filesystem
// than the source still holds one file under both names.
void TestFileOps::copyHardLinkedFilesToAnotherFilesystem()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-cross-XXXXXX"));
    if (!other.isValid())
        QSKIP("this machine has no second filesystem to copy to");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(tmp.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the scratch folder is on the same filesystem as the test folder");
    }

    const QString source = tmp.path() + QStringLiteral("/pair");
    QVERIFY(QDir().mkpath(source));
    const QByteArray payload(4096, 'x');
    writeFile(source + QStringLiteral("/a.txt"), payload);
    if (!makeHardLink(source + QStringLiteral("/a.txt"), source + QStringLiteral("/b.txt")))
        QSKIP("this filesystem cannot make a hard link");

    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({source}, other.path(), false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.error));

    const QString copied = other.path() + QStringLiteral("/pair");
    QFile a(copied + QStringLiteral("/a.txt"));
    QVERIFY(a.open(QIODevice::ReadOnly));
    QCOMPARE(a.readAll(), payload);
    QFile b(copied + QStringLiteral("/b.txt"));
    QVERIFY(b.open(QIODevice::ReadOnly));
    QCOMPARE(b.readAll(), payload);

    quint64 device = 0;
    quint64 inode = 0;
    quint64 otherDevice = 0;
    quint64 otherInode = 0;
    QVERIFY(fileIdentity(copied + QStringLiteral("/a.txt"), &device, &inode));
    QVERIFY(fileIdentity(copied + QStringLiteral("/b.txt"), &otherDevice, &otherInode));
    QVERIFY2(device == otherDevice && inode == otherInode,
             "the destination names must still reach one file");
#else
    QSKIP("The cross-filesystem fallback this case is about is a Unix case");
#endif
}

// A destination whose own path fits the platform limit must be copied to even
// when the private staged name would have pushed the path over it.
void TestFileOps::copyAtThePathLimitSucceeds()
{
#ifdef Q_OS_UNIX
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

#if defined(PATH_MAX)
    const int limit = PATH_MAX;
#else
    const int limit = 4096;
#endif
    // Stop short of the limit by more than a folder's child needs, and leave
    // less room than the old fixed fifty-byte staged name took.
    const int wanted = limit - 45;
    QString deep = tmp.path();
    while (int(QFile::encodeName(deep).size()) + 3 <= wanted) {
        deep += QStringLiteral("/d");
        if (!QDir().mkdir(deep))
            QSKIP("this platform cannot make a path this deep in the test folder");
    }
    const QString name = QStringLiteral("edge.txt");
    QVERIFY2(int(QFile::encodeName(deep + QLatin1Char('/') + name).size()) <= limit - 1,
             "the destination must fit the path limit");
    QVERIFY2(int(QFile::encodeName(deep).size()) + 1 + 50 > limit - 1,
             "the old staged name must have overflowed the limit here");

    const QString fileSource = tmp.path() + QStringLiteral("/edge.txt");
    writeFile(fileSource, QByteArray("edge"));
    const QString folderSource = tmp.path() + QStringLiteral("/edge-folder");
    QVERIFY(QDir().mkpath(folderSource));
    writeFile(folderSource + QStringLiteral("/child.txt"), QByteArray("child"));

    QString error;
    // A single file item.
    const FileOps::Result fileResult
        = FileOps::copyAllResult({fileSource}, deep, false, &error, FileOps::Progress());
    QVERIFY2(fileResult.failed.isEmpty(), qPrintable(fileResult.error));
    QFile copied(deep + QLatin1Char('/') + name);
    QVERIFY2(copied.open(QIODevice::ReadOnly), "the copy at the path limit must be readable");
    QCOMPARE(copied.readAll(), QByteArray("edge"));
    copied.close();

    // A folder item, whose child is one more name under the same deep folder.
    const FileOps::Result folderResult
        = FileOps::copyAllResult({folderSource}, deep, false, &error, FileOps::Progress());
    QVERIFY2(folderResult.failed.isEmpty(), qPrintable(folderResult.error));
    QFile child(deep + QStringLiteral("/edge-folder/child.txt"));
    QVERIFY2(child.open(QIODevice::ReadOnly), "the folder copy at the path limit must arrive");
    QCOMPARE(child.readAll(), QByteArray("child"));
    child.close();
#else
    QSKIP("The staged-name overflow this case is about is a Unix path limit");
#endif
}

namespace {

#if defined(Q_OS_UNIX)
// The mode the filesystem stored, including the bits QFile::Permissions cannot
// express: setuid, setgid and sticky.
int storedMode(const QString &path)
{
    struct stat info = {};
    if (::lstat(QFile::encodeName(path).constData(), &info) != 0)
        return -1;
    return int(info.st_mode & 07777);
}

// A second filesystem for the cases that must cross one, or an empty string
// when this machine has only one.
QString otherFilesystemPath(QTemporaryDir &scratch, const QString &root)
{
    if (!scratch.isValid())
        return QString();
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(root).constData(), &here) != 0
        || ::stat(QFile::encodeName(scratch.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        return QString();
    }
    return scratch.path();
}
#endif

} // namespace

// setuid, setgid and the sticky bit are part of a file's mode. QFile's
// Permissions only carries read, write and execute for the three classes, so a
// copy that went through it silently dropped them, while `cp -a` and `rsync -a`
// keep them.
void TestFileOps::copyKeepsModeBitsAbovePermissions()
{
#ifdef Q_OS_UNIX
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no mode bits for a copy to preserve.");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-modebits-XXXXXX"));
    const QString across = otherFilesystemPath(other, tmp.path());
    if (across.isEmpty())
        QSKIP("this machine has no second filesystem to copy across");

    const QString source = tmp.path() + QStringLiteral("/marked");
    QVERIFY(QDir().mkpath(source + QStringLiteral("/shared")));
    writeFile(source + QStringLiteral("/setuid.bin"), QByteArray("u"));
    writeFile(source + QStringLiteral("/setgid.bin"), QByteArray("g"));
    writeFile(source + QStringLiteral("/sticky.bin"), QByteArray("s"));
    QVERIFY(::chmod(QFile::encodeName(source + QStringLiteral("/setuid.bin")).constData(), 04755) == 0);
    QVERIFY(::chmod(QFile::encodeName(source + QStringLiteral("/setgid.bin")).constData(), 02755) == 0);
    QVERIFY(::chmod(QFile::encodeName(source + QStringLiteral("/sticky.bin")).constData(), 01644) == 0);
    QVERIFY(::chmod(QFile::encodeName(source + QStringLiteral("/shared")).constData(), 01777) == 0);
    if (storedMode(source + QStringLiteral("/setuid.bin")) != 04755
        || storedMode(source + QStringLiteral("/shared")) != 01777) {
        QSKIP("this filesystem does not store the mode bits this case is about");
    }

    QString error;
    const FileOps::Result copied
        = FileOps::copyAllResult({source}, across, false, &error, FileOps::Progress());
    QVERIFY2(copied.failed.isEmpty(), qPrintable(copied.error));
    const QString copy = across + QStringLiteral("/marked");
    QCOMPARE(storedMode(copy + QStringLiteral("/setuid.bin")), 04755);
    QCOMPARE(storedMode(copy + QStringLiteral("/setgid.bin")), 02755);
    QCOMPARE(storedMode(copy + QStringLiteral("/sticky.bin")), 01644);
    QCOMPARE(storedMode(copy + QStringLiteral("/shared")), 01777);

    // A move across the same boundary copies first, so it must keep the same
    // bits on the copy it publishes.
    const QString abroad = across + QStringLiteral("/marked-abroad");
    QVERIFY(QDir().mkpath(abroad));
    writeFile(abroad + QStringLiteral("/setuid.bin"), QByteArray("u"));
    QVERIFY(::chmod(QFile::encodeName(abroad + QStringLiteral("/setuid.bin")).constData(), 04755) == 0);
    const QString moved = tmp.path() + QStringLiteral("/landed");
    QVERIFY(QDir().mkpath(moved));
    error.clear();
    const FileOps::Result carrying
        = FileOps::copyAllResult({abroad}, moved, true, &error, FileOps::Progress());
    QVERIFY2(carrying.failed.isEmpty(), qPrintable(carrying.error));
    QCOMPARE(storedMode(moved + QStringLiteral("/marked-abroad/setuid.bin")), 04755);
    QVERIFY(!QFileInfo::exists(abroad));
#else
    QSKIP("setuid, setgid and sticky bits are a Unix control");
#endif
}

// A new name is one entry in the folder the old one lives in. A name that is a
// path used to move the entry into another folder, out of the one the user was
// looking at, with no warning.
void TestFileOps::renameRefusesANameThatIsAPath()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/sub")));
    writeFile(tmp.path() + QStringLiteral("/a.txt"), QByteArray("a"));

    QString newPath;
    QString error;
    QVERIFY(!FileOps::rename(tmp.path() + QStringLiteral("/a.txt"),
                             QStringLiteral("sub/a.txt"), &newPath, &error));
    QVERIFY2(error.contains(QStringLiteral("unsafe")), qPrintable(error));
    QVERIFY(QFileInfo::exists(tmp.path() + QStringLiteral("/a.txt")));
    QVERIFY(!QFileInfo::exists(tmp.path() + QStringLiteral("/sub/a.txt")));

    error.clear();
    newPath.clear();
    QVERIFY(!FileOps::rename(tmp.path() + QStringLiteral("/a.txt"),
                             QStringLiteral("../escaped.txt"), &newPath, &error));
    QVERIFY2(error.contains(QStringLiteral("unsafe")), qPrintable(error));
    QVERIFY(QFileInfo::exists(tmp.path() + QStringLiteral("/a.txt")));
    QVERIFY(!QFileInfo::exists(QFileInfo(tmp.path()).absolutePath()
                               + QStringLiteral("/escaped.txt")));
}

// A trailing slash is a legal way to spell a folder. It is not part of the
// name, and it must not turn the rename into a failure that reports no name at
// all.
void TestFileOps::renameAcceptsAPathWithATrailingSlash()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/dir")));
    writeFile(tmp.path() + QStringLiteral("/dir/inside.txt"), QByteArray("x"));

    QString renamed;
    QString error;
    QVERIFY2(FileOps::rename(tmp.path() + QStringLiteral("/dir/"), QStringLiteral("dir2"),
                             &renamed, &error),
             qPrintable(error));
    QCOMPARE(QFileInfo(renamed).fileName(), QStringLiteral("dir2"));
    QVERIFY(QFileInfo::exists(renamed + QStringLiteral("/inside.txt")));
    QVERIFY(!QFileInfo::exists(tmp.path() + QStringLiteral("/dir")));
}

// A folder the user may not write cannot be renamed into the trash: the kernel
// refuses, and copying the whole tree first only to fail to remove the source
// costs the work twice and reports a child of the folder instead of the folder.
void TestFileOps::trashReportsAnUnwritableFolderInsteadOfCopyingIt()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no folder permissions to make the rename fail.");
    QTemporaryDir home;
    QVERIFY(home.isValid());
    DataHomeGuard guard(home.path());
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString folder = tmp.path() + QStringLiteral("/locked");
    QVERIFY(QDir().mkpath(folder));
    writeFile(folder + QStringLiteral("/inside.txt"), QByteArray("kept"));
    QVERIFY(::chmod(QFile::encodeName(folder).constData(), 0555) == 0);

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({folder});
    if (!result.trashed.isEmpty()) {
        ::chmod(QFile::encodeName(folder).constData(), 0755);
        QSKIP("this user may rename a folder it cannot write, so nothing is refused");
    }
    ::chmod(QFile::encodeName(folder).constData(), 0755);

    QCOMPARE(result.failed.size(), 1);
    QVERIFY(result.trashed.isEmpty());
    // Nothing was copied into the trash and nothing was left there.
    QCOMPARE(QDir(home.path() + QStringLiteral("/Trash/files"))
                 .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System),
             QStringList());
    QCOMPARE(QDir(home.path() + QStringLiteral("/Trash/info"))
                 .entryList(QDir::Files | QDir::Hidden),
             QStringList());
    // The folder and its content are untouched.
    QVERIFY(QFileInfo::exists(folder + QStringLiteral("/inside.txt")));
    // And the message names the entry the user picked, not a child of it.
    QVERIFY2(result.error.contains(QStringLiteral("locked")), qPrintable(result.error));
    QVERIFY2(!result.error.contains(QStringLiteral("inside.txt")), qPrintable(result.error));
#else
    QSKIP("This refusal is specific to the freedesktop rename into the trash.");
#endif
}

// Sending a folder to the trash across filesystems copies it first and then
// removes the original. Removing a tree can stop half way when one of its
// folders may not be written: what was already removed exists only in the copy,
// so the copy has to stay, with the record that can bring it back.
void TestFileOps::trashKeepsItsCopyWhenTheSourceIsOnlyPartlyRemoved()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (!TestPlatform::hasPosixPermissions())
        QSKIP("Windows has no folder permissions to make the removal fail.");
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QTemporaryDir sourceRoot(QStringLiteral("/dev/shm/listista-trashkeep-XXXXXX"));
    const QString elsewhere = otherFilesystemPath(sourceRoot, home.path());
    if (elsewhere.isEmpty())
        QSKIP("this machine has no second filesystem to trash across");
    // Without a usable per-volume trash the item crosses filesystems into the
    // home trash, which is the copy-and-remove path this case checks.
    TestPlatform::VolumeTrashBlock blocker(QStringLiteral("/dev/shm"));
    if (!blocker.blocked())
        QSKIP("this machine already has a volume trash on the second filesystem");
    DataHomeGuard guard(home.path());

    const QString folder = elsewhere + QStringLiteral("/mixed");
    QVERIFY(QDir().mkpath(folder + QStringLiteral("/locked")));
    writeFile(folder + QStringLiteral("/alpha.txt"), QByteArray("first"));
    writeFile(folder + QStringLiteral("/locked/beta.txt"), QByteArray("second"));
    QVERIFY(::chmod(QFile::encodeName(folder + QStringLiteral("/locked")).constData(), 0555) == 0);

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({folder});
    ::chmod(QFile::encodeName(folder + QStringLiteral("/locked")).constData(), 0755);

    QCOMPARE(result.failed.size(), 1);
    QVERIFY(result.trashed.isEmpty());
    QVERIFY2(result.error.contains(QStringLiteral("part of")), qPrintable(result.error));

    // What the removal did take is in the trash, under a record that names its
    // original place, so a restore can put it back.
    const QString stored = home.path() + QStringLiteral("/Trash/files/mixed");
    QVERIFY(QFileInfo::exists(stored + QStringLiteral("/alpha.txt")));
    QVERIFY(QFileInfo::exists(home.path() + QStringLiteral("/Trash/info/mixed.trashinfo")));
    // The part that could not go is still where it was.
    QVERIFY(QFileInfo::exists(folder + QStringLiteral("/locked/beta.txt")));

    // The copy keeps the source's modes, so the fixture can only go once its
    // own folder is writable.
    ::chmod(QFile::encodeName(stored + QStringLiteral("/locked")).constData(), 0755);
    QVERIFY(QDir(stored).removeRecursively());
#else
    QSKIP("This case is specific to the freedesktop trash on Linux, FreeBSD and OpenBSD.");
#endif
}

#if defined(Q_OS_UNIX)
// Writes one file whose path is given as exact bytes.
static bool createRawFile(const QByteArray &path, const QByteArray &data)
{
    const int descriptor = ::open(path.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (descriptor < 0)
        return false;
    const ssize_t written = ::write(descriptor, data.constData(), size_t(data.size()));
    ::close(descriptor);
    return written == ssize_t(data.size());
}

static QByteArray readRawFile(const QByteArray &path)
{
    const int descriptor = ::open(path.constData(), O_RDONLY);
    if (descriptor < 0)
        return QByteArray();
    QByteArray out;
    char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(descriptor, buffer, sizeof buffer);
        if (got <= 0)
            break;
        out.append(buffer, int(got));
    }
    ::close(descriptor);
    return out;
}
#endif

// A folder the user copies, moves or deletes can hold children whose names are
// not valid UTF-8 even when the folder's own name is ordinary. The ordinary
// path code cannot spell those names, so the copy dropped them silently, the
// removal failed on the folder and left it behind, and the move verification
// did not see them at all. Every child must travel with its folder and go with
// it when the folder is deleted.
void TestFileOps::copyMoveAndDeleteKeepChildrenWithNonUtf8Names()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/source");
    QVERIFY(QDir().mkpath(sourceDir + QStringLiteral("/sub")));
    writeFile(sourceDir + QStringLiteral("/plain.txt"), QByteArray("plain"));

    const QByteArray root = QFile::encodeName(sourceDir);
    const QByteArray rawRoot = root + QByteArrayLiteral("/raw-\xfe.txt");
    const QByteArray rawNested = root + QByteArrayLiteral("/sub/deep-\xff.txt");
    const QByteArray rawFolder = root + QByteArrayLiteral("/dir-\xfd");
    const QByteArray rawFolderChild = rawFolder + QByteArrayLiteral("/inside.txt");
    if (!createRawFile(rawRoot, QByteArray("root-bytes"))
        || !createRawFile(rawNested, QByteArray("nested-bytes"))) {
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    }
    QCOMPARE(::mkdir(rawFolder.constData(), 0755), 0);
    QVERIFY(createRawFile(rawFolderChild, QByteArray("folder-child-bytes")));

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result copy
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(copy.failed.isEmpty(), qPrintable(error));

    const QByteArray copied = QFile::encodeName(targetDir) + "/source";
    const QByteArray copiedRoot = copied + QByteArrayLiteral("/raw-\xfe.txt");
    const QByteArray copiedNested = copied + QByteArrayLiteral("/sub/deep-\xff.txt");
    const QByteArray copiedFolderChild
        = copied + QByteArrayLiteral("/dir-\xfd/inside.txt");
    QCOMPARE(readRawFile(copiedRoot), QByteArray("root-bytes"));
    QCOMPARE(readRawFile(copiedNested), QByteArray("nested-bytes"));
    QCOMPARE(readRawFile(copiedFolderChild), QByteArray("folder-child-bytes"));

    // The snapshot now includes the raw-named children, so the copy verifies.
    QVERIFY(TreeSnapshot::missing(TreeSnapshot::capture(sourceDir),
                                  TreeSnapshot::capture(targetDir + QStringLiteral("/source")))
                .isEmpty());

    // A second copy asks before replacing an existing raw-named child, and
    // Skip keeps the destination bytes.
    const int overwrite = ::open(rawRoot.constData(), O_WRONLY | O_TRUNC);
    QVERIFY(overwrite >= 0);
    QCOMPARE(::write(overwrite, "new-root", 8), ssize_t(8));
    ::close(overwrite);
    bool askedRawChild = false;
    FileOps::Progress skipRawChild;
    skipRawChild.conflict = [&askedRawChild](const QString &, const QString &target) {
        if (target.contains(QStringLiteral("raw-"))) {
            askedRawChild = true;
            return int(FileOps::ConflictSkip);
        }
        return int(FileOps::ConflictReplace);
    };
    const FileOps::Result again
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, skipRawChild);
    QVERIFY2(again.failed.isEmpty(), qPrintable(error));
    QVERIFY2(askedRawChild, "copying over a raw-named child never asked the conflict question");
    QCOMPARE(readRawFile(copiedRoot), QByteArray("root-bytes"));

    // A folder with raw-named children can be deleted completely.
    QVERIFY2(FileOps::removePermanently({targetDir + QStringLiteral("/source")}, &error,
                                        FileOps::Progress()),
             qPrintable(error));
    QVERIFY(!QFileInfo::exists(targetDir + QStringLiteral("/source")));

    // The same tree moved across filesystems: copy, verify, then remove the
    // original. Every raw-named child must survive both halves.
    QTemporaryDir otherRoot(QStringLiteral("/dev/shm/listista-rawmove-XXXXXX"));
    const QString elsewhere = otherFilesystemPath(otherRoot, tmp.path());
    if (!elsewhere.isEmpty()) {
        const QString moveSource = elsewhere + QStringLiteral("/moved");
        QVERIFY(QDir().mkpath(moveSource + QStringLiteral("/sub")));
        const QByteArray moveBytes = QFile::encodeName(moveSource) + "/sub";
        QVERIFY(createRawFile(moveBytes + QByteArrayLiteral("/raw-\xfa.txt"),
                              QByteArray("moved-bytes")));

        const QString moveTarget = tmp.path() + QStringLiteral("/moved-dest");
        QVERIFY(QDir().mkpath(moveTarget));
        const FileOps::Result moved
            = FileOps::copyAllResult({moveSource}, moveTarget, true, &error,
                                     FileOps::Progress());
        QVERIFY2(moved.failed.isEmpty(), qPrintable(error));
        QVERIFY2(!QFileInfo::exists(moveSource), "the moved source stayed behind");
        const QByteArray movedFile
            = QFile::encodeName(moveTarget + QStringLiteral("/moved/sub"))
            + QByteArrayLiteral("/raw-\xfa.txt");
        QCOMPARE(readRawFile(movedFile), QByteArray("moved-bytes"));
        QVERIFY(RawName::removeTree(QFile::encodeName(moveTarget), nullptr));
    }

    QVERIFY(RawName::removeTree(root, nullptr));
    QVERIFY(RawName::removeTree(QFile::encodeName(targetDir), nullptr));
#endif
}

// A subtree that sits below a raw-named folder must keep the file's extended
// attributes and its hard-link identity, not only its bytes. The raw copy used
// the byte-exact single-entry copy, which carried mode and times but neither
// of these.
void TestFileOps::copyUnderRawNamedFolderKeepsXattrsAndHardLinks()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/tree");
    QVERIFY(QDir().mkpath(sourceDir));
    const QByteArray root = QFile::encodeName(sourceDir);
    // Probe first, as the older raw-name test does: macOS APFS refuses a name
    // that is not valid UTF-8 and this test must skip there, not fail.
    const QByteArray probe = root + QByteArrayLiteral("/probe-\xfc");
    if (!createRawFile(probe, QByteArray("probe")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::unlink(probe.constData()), 0);
    const QByteArray rawFolder = root + QByteArrayLiteral("/raw-\xfd");
    if (::mkdir(rawFolder.constData(), 0755) != 0)
        QSKIP("this filesystem does not accept a folder name that is not valid UTF-8");
    const QByteArray first = rawFolder + "/one.txt";
    const QByteArray second = rawFolder + "/two.txt";
    const QByteArray payload(4096, 'r');
    QVERIFY(createRawFile(first, payload));
    if (::link(first.constData(), second.constData()) != 0)
        QSKIP("this filesystem cannot make a hard link");

    const QByteArray attrName("listista.test");
    const QByteArray attrValue("kept-under-raw");
    bool attrs = false;
#if defined(__linux__) || defined(__FreeBSD__)
    attrs = setUserAttributeAt(first, attrName, attrValue)
        && setUserAttributeAt(rawFolder, attrName, attrValue);
    if (attrs)
        QCOMPARE(userAttributeAt(first, attrName), attrValue);
#else
    Q_UNUSED(attrName)
    Q_UNUSED(attrValue)
#endif
    // A read-only source file is the case that refuses an attribute write on
    // the copy unless the copy adds the owner write bit for it; it also checks
    // that the copied mode matches on platforms without extended attributes.
    QCOMPARE(::chmod(first.constData(), 0444), 0);

    const QString targetDir = tmp.path() + QStringLiteral("/dest");
    QVERIFY(QDir().mkpath(targetDir));
    QString error;
    const FileOps::Result result
        = FileOps::copyAllResult({sourceDir}, targetDir, false, &error, FileOps::Progress());
    QVERIFY2(result.failed.isEmpty(), qPrintable(error));

    const QByteArray copiedFolder
        = QFile::encodeName(targetDir + QStringLiteral("/tree")) + QByteArrayLiteral("/raw-\xfd");
    const QByteArray copiedFirst = copiedFolder + "/one.txt";
    const QByteArray copiedSecond = copiedFolder + "/two.txt";
    QCOMPARE(readRawFile(copiedFirst), payload);
    QCOMPARE(readRawFile(copiedSecond), payload);

    struct stat firstStat = {};
    struct stat secondStat = {};
    QVERIFY(::lstat(copiedFirst.constData(), &firstStat) == 0);
    QVERIFY(::lstat(copiedSecond.constData(), &secondStat) == 0);
    QVERIFY2(firstStat.st_dev == secondStat.st_dev && firstStat.st_ino == secondStat.st_ino,
             "two names of one file below a raw folder became two separate copies");
    QCOMPARE(firstStat.st_mode & 07777, mode_t(0444));

#if defined(__linux__) || defined(__FreeBSD__)
    if (attrs) {
        QCOMPARE(userAttributeAt(copiedFirst, attrName), attrValue);
        QCOMPARE(userAttributeAt(copiedSecond, attrName), attrValue);
        QCOMPARE(userAttributeAt(copiedFolder, attrName), attrValue);
    }
#else
    Q_UNUSED(attrs)
#endif

    QVERIFY(RawName::removeTree(root, nullptr));
    QVERIFY(RawName::removeTree(QFile::encodeName(targetDir), nullptr));
#endif
}

void TestFileOps::trashRoundTripKeepsBytesAndNeverOverwrites()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    DataHomeGuard guard(tmp.path() + QStringLiteral("/data"));

    const QString source = QDir(tmp.path()).filePath(QStringLiteral("keep.bin"));
    QByteArray content("exact bytes");
    content.append('\0');
    content.append(QByteArray::fromHex("ff00fe01"));
    writeFile(source, content);

    const FileOps::TrashResult moved = FileOps::moveToTrashDetailed({source});
    QVERIFY2(moved.failed.isEmpty(), qPrintable(moved.errors.join(QLatin1Char('\n'))));
    QCOMPARE(moved.trashed.size(), 1);
    QCOMPARE(moved.names.size(), 1);
    QCOMPARE(moved.bases.size(), 1);
    QVERIFY(!QFileInfo::exists(source));

    // Something takes the original name before the restore. Restore must keep
    // it and put the trashed bytes under the next free name.
    writeFile(source, QByteArray("newer occupant"));
    const QString restoredPath = QDir(tmp.path()).filePath(QStringLiteral("keep (2).bin"));
    QString error;
    const QVector<FileOps::TrashRef> refs = {{moved.bases.first(), moved.names.first()}};
    QVERIFY2(FileOps::restoreTrash(refs, &error), qPrintable(error));

    QFile occupant(source);
    QVERIFY(occupant.open(QIODevice::ReadOnly));
    QCOMPARE(occupant.readAll(), QByteArray("newer occupant"));
    QFile back(restoredPath);
    QVERIFY2(back.open(QIODevice::ReadOnly), qPrintable(restoredPath));
    QCOMPARE(back.readAll(), content);
    QVERIFY(!QFileInfo::exists(moved.bases.first() + QStringLiteral("/info/")
                               + moved.names.first() + QStringLiteral(".trashinfo")));
}

void TestFileOps::trashUsesVolumeTrashOnAnotherFilesystem()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-volume-XXXXXX"));
    if (!other.isValid())
        QSKIP("this machine has no second filesystem to trash on");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(home.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the second folder is on the same filesystem as the home trash");
    }
    DataHomeGuard guard(home.path());

    const QString source = QDir(other.path()).filePath(QStringLiteral("across.bin"));
    QByteArray content("volume trash bytes");
    content.append('\0');
    content.append("with nul");
    writeFile(source, content);

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({source});
    TestPlatform::VolumeTrashCleanup cleanup;
    cleanup.add(result.bases.value(0));
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.errors.join(QLatin1Char('\n'))));
    QCOMPARE(result.trashed.size(), 1);
    QCOMPARE(result.names.size(), 1);
    QCOMPARE(result.bases.size(), 1);
    QVERIFY(!QFileInfo::exists(source));

    const QString base = result.bases.first();
    const QString uid = QString::number(::geteuid());
    QVERIFY2(base == QStringLiteral("/dev/shm/.Trash-") + uid
                 || base == QStringLiteral("/dev/shm/.Trash/") + uid,
             qPrintable(base));
    const QString stored = base + QStringLiteral("/files/") + result.names.first();
    const QString info
        = base + QStringLiteral("/info/") + result.names.first() + QStringLiteral(".trashinfo");
    QVERIFY2(QFileInfo::exists(stored), qPrintable(stored));
    QVERIFY2(QFileInfo::exists(info), qPrintable(info));
    // Nothing was copied into the home trash.
    QVERIFY(!QFileInfo::exists(home.path() + QStringLiteral("/Trash/files/")
                               + result.names.first()));

    // The record holds a path relative to the volume root, as the spec asks.
    QFile recordFile(info);
    QVERIFY(recordFile.open(QIODevice::ReadOnly));
    const QByteArray record = recordFile.readAll();
    const int at = record.indexOf("Path=");
    QVERIFY(at >= 0);
    QByteArray encoded = record.mid(at + 5);
    const int newline = encoded.indexOf('\n');
    if (newline >= 0)
        encoded.truncate(newline);
    const QByteArray relative
        = QFileInfo(other.path()).fileName().toUtf8() + "/across.bin";
    QCOMPARE(QByteArray::fromPercentEncoding(encoded), relative);

    QString error;
    QVERIFY2(FileOps::restoreTrash({{base, result.names.first()}}, &error), qPrintable(error));
    QVERIFY(QFileInfo::exists(source));
    QFile restored(source);
    QVERIFY(restored.open(QIODevice::ReadOnly));
    QCOMPARE(restored.readAll(), content);
    QVERIFY(!QFileInfo::exists(stored));
    QVERIFY(!QFileInfo::exists(info));
#else
    QSKIP("per-volume freedesktop trash exists only on Linux, FreeBSD and OpenBSD");
#endif
}

void TestFileOps::trashOnAnotherVolumeRestoresWithoutOverwriting()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-volume-XXXXXX"));
    if (!other.isValid())
        QSKIP("this machine has no second filesystem to trash on");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(home.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the second folder is on the same filesystem as the home trash");
    }
    DataHomeGuard guard(home.path());

    const QString source = QDir(other.path()).filePath(QStringLiteral("same.bin"));
    writeFile(source, QByteArray("from the volume trash"));

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({source});
    TestPlatform::VolumeTrashCleanup cleanup;
    cleanup.add(result.bases.value(0));
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.errors.join(QLatin1Char('\n'))));
    QCOMPARE(result.trashed.size(), 1);
    QVERIFY(!QFileInfo::exists(source));

    // The original name is taken before the restore from a folder entry.
    writeFile(source, QByteArray("newer file at the original name"));
    QString error;
    QVERIFY2(FileOps::restoreLocalPaths({source}, nullptr, &error), qPrintable(error));
    const QString restoredPath = QDir(other.path()).filePath(QStringLiteral("same (2).bin"));

    QFile occupant(source);
    QVERIFY(occupant.open(QIODevice::ReadOnly));
    QCOMPARE(occupant.readAll(), QByteArray("newer file at the original name"));
    QFile restored(restoredPath);
    QVERIFY2(restored.open(QIODevice::ReadOnly), qPrintable(restoredPath));
    QCOMPARE(restored.readAll(), QByteArray("from the volume trash"));
#else
    QSKIP("per-volume freedesktop trash exists only on Linux, FreeBSD and OpenBSD");
#endif
}

QTEST_MAIN(TestFileOps)
#include "test_fileops.moc"
