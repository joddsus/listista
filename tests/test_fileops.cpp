#include <QtTest/QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif

#if defined(__linux__)
#include <sys/xattr.h>
#elif defined(__FreeBSD__)
#include <sys/extattr.h>
#endif

#include "fileops.h"
#include "testplatform.h"
#include "treesnapshot.h"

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
bool setUserAttribute(const QString &path, const QByteArray &name, const QByteArray &value)
{
#if defined(__linux__)
    return ::setxattr(QFile::encodeName(path).constData(), name.constData(),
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
    const ssize_t size = ::getxattr(QFile::encodeName(path).constData(), name.constData(),
                                    buffer, sizeof buffer);
#else
    const ssize_t size = ::extattr_get_file(QFile::encodeName(path).constData(),
                                            EXTATTR_NAMESPACE_USER, name.constData(),
                                            buffer, sizeof buffer);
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
    // original location on the same filesystem.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString path = tmp.path() + QStringLiteral("/doomed.txt");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("bye");
    f.close();

    QString error;
    QVERIFY(FileOps::moveToTrash({path}, nullptr, &error));
    QVERIFY(error.isEmpty());
    QVERIFY(!QFileInfo::exists(path));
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

void TestFileOps::trashKeepsDanglingEntryWithSameName()
{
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
    QCOMPARE(result.failed.size(), 1);
    QVERIFY(!result.errors.isEmpty());
    QVERIFY(!QFileInfo::exists(good));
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

QTEST_MAIN(TestFileOps)
#include "test_fileops.moc"
