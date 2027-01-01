#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "searchscan.h"
#include "rawname.h"
#include "testplatform.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

#include <memory>

class TestSearchScan : public QObject
{
    Q_OBJECT
private slots:
    void findsByNameRecursively();
    void filtersByExtensionSizeAndDate();
    void hiddenAndFoldersAreOptional();
    void sizeFiltersTreatFoldersAsZeroBytes();
    void doesNotFollowSymlinkedFolders();
    void keepsWalkingPastADanglingLink();
    void searchesFileContents();
    void contentSearchIgnoresBinaryAndLargeFiles();
    void contentMatchesReportsUnreadableFiles();
    void extensionFilterDoesNotTreatDotfilesAsTyped();
    void cancellationStopsEarly();
    void stopsAtTheResultLimit();
    void summaryExplainsWhyAListIsIncomplete();
    void vfsFindsMembersByNameAndFilters();
    void vfsIncludesFoldersAndStopsAtTheLimit();
    void vfsReportsAnUnreadableLocationAndCancels();
    void vfsSaysContentSearchWasSkipped();
    void vfsDoesNotFollowSymlinkedFolders();
    void findsNamesThatAreNotUtf8AndKeepsTheirBytes();
    void globAndRegexMatchNames();
    void invalidPatternsAreReportedBeforeAScan();
    void initTestCase();
};

namespace {

void write(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
    f.close();
}

void registerBackends()
{
    if (!Vfs::instance().backendFor(QStringLiteral("file")))
        Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    if (!Vfs::instance().backendFor(QStringLiteral("archive")))
        Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
}

// A location whose folder "link" points back at the same place, the way an
// SFTP or FTP server reports a folder symlink. The listing cap turns an
// endless walk into a clean failed assertion instead of a stack overflow.
class LoopingFolderLinkBackend : public VfsBackend
{
public:
    QString scheme() const override { return QStringLiteral("linktest"); }

    bool list(const VfsUri &uri, bool, QVector<Entry> *entries, QString *error) override
    {
        ++listCalls;
        if (listCalls > 20) {
            if (error)
                *error = QStringLiteral("walked past the link cap");
            return false;
        }

        entries->clear();
        Entry file;
        file.name = uri.path == QStringLiteral("/root") ? QStringLiteral("root.txt")
                                                        : QStringLiteral("hidden-away.txt");
        file.size = 1;
        file.hasSize = true;
        entries->append(file);

        Entry link;
        link.name = QStringLiteral("link");
        link.isDir = true;
        link.isSymLink = true;
        entries->append(link);
        return true;
    }

    bool fetch(const VfsUri &, const QString &, QString *) override { return false; }

    int listCalls = 0;
};

} // namespace

void TestSearchScan::initTestCase()
{
    registerBackends();
}

void TestSearchScan::findsByNameRecursively()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/sub/deeper")));
    write(tmp.path() + QStringLiteral("/alpha.txt"), "a");
    write(tmp.path() + QStringLiteral("/sub/beta.txt"), "b");
    write(tmp.path() + QStringLiteral("/sub/don't-match.log"), "c");

    SearchScan::Query query;
    query.nameContains = QStringLiteral("MATCH");
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/sub/don't-match.log"));
    QVERIFY(!result.cancelled);
    QVERIFY(!result.truncated);
}

void TestSearchScan::filtersByExtensionSizeAndDate()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/small.txt"), QByteArray(10, 'a'));
    write(tmp.path() + QStringLiteral("/large.txt"), QByteArray(4096, 'a'));
    write(tmp.path() + QStringLiteral("/large.log"), QByteArray(4096, 'a'));

    SearchScan::Query query;
    query.extension = QStringLiteral(".txt");
    query.minBytes = 100;
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/large.txt"));

    SearchScan::Query future;
    future.modifiedAfter = QDateTime::currentDateTime().addDays(1);
    QVERIFY(SearchScan::run(tmp.path(), future).matches.isEmpty());
}

void TestSearchScan::hiddenAndFoldersAreOptional()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/visible")));

    // "Hidden" means what the filesystem means by it: a leading dot on Unix,
    // the hidden attribute on Windows.
#ifdef Q_OS_WIN
    const QString hiddenFolder = tmp.path() + QStringLiteral("/hidden");
    QVERIFY(QDir().mkpath(hiddenFolder));
    QVERIFY(SetFileAttributesW(
        reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(hiddenFolder).utf16()),
        FILE_ATTRIBUTE_HIDDEN));
#else
    const QString hiddenFolder = tmp.path() + QStringLiteral("/.hidden");
    QVERIFY(QDir().mkpath(hiddenFolder));
#endif

    write(hiddenFolder + QStringLiteral("/inside.txt"), "x");
    write(tmp.path() + QStringLiteral("/visible/file.txt"), "x");

    SearchScan::Query filesOnly;
    filesOnly.includeHidden = true;
    const SearchScan::Result one = SearchScan::run(tmp.path(), filesOnly);
    QCOMPARE(one.matches.size(), 2);
    QVERIFY(one.matches.contains(hiddenFolder + QStringLiteral("/inside.txt")));

    SearchScan::Query folders;
    folders.includeFolders = true;
    const SearchScan::Result two = SearchScan::run(tmp.path(), folders);
    QVERIFY(two.matches.contains(tmp.path() + QStringLiteral("/visible")));
    QVERIFY(!two.matches.contains(hiddenFolder));
    QCOMPARE(two.matchSizes.size(), two.matches.size());
    QCOMPARE(two.matchModified.size(), two.matches.size());
    for (int i = 0; i < two.matches.size(); ++i) {
        if (two.matchIsDir.at(i)) {
            QCOMPARE(two.matchSizes.at(i), qint64(-1)); // a folder has no file size
            QVERIFY(two.matchModified.at(i).isValid());
        } else {
            QCOMPARE(two.matchSizes.at(i), qint64(1));
            QVERIFY(two.matchModified.at(i).isValid());
        }
    }
}

void TestSearchScan::sizeFiltersTreatFoldersAsZeroBytes()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path() + QStringLiteral("/folder");
    QVERIFY(QDir().mkpath(folder));
    if (QFileInfo(folder).size() == 0)
        QSKIP("This filesystem reports a folder as zero bytes, so the platform bug cannot be seen.");

    // A folder has no file size for a size filter. Before the fix, Unix used the
    // directory entry's non-zero st_size while Windows used zero, so the same
    // search returned different folders on different platforms.
    SearchScan::Query tooSmall;
    tooSmall.nameContains = QStringLiteral("folder");
    tooSmall.includeFolders = true;
    tooSmall.minBytes = 1;
    SearchScan::Result result = SearchScan::run(tmp.path(), tooSmall);
    QVERIFY2(result.matches.isEmpty(), qPrintable(result.matches.join(QLatin1Char('\n'))));

    SearchScan::Query zeroLimit;
    zeroLimit.nameContains = QStringLiteral("folder");
    zeroLimit.includeFolders = true;
    zeroLimit.maxBytes = 0;
    result = SearchScan::run(tmp.path(), zeroLimit);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), folder);
}

void TestSearchScan::doesNotFollowSymlinkedFolders()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so there is no link to follow.");
    const QString outside = tmp.path() + QStringLiteral("/outside");
    QVERIFY(QDir().mkpath(outside));
    write(outside + QStringLiteral("/hidden-away.txt"), "x");

    const QString root = tmp.path() + QStringLiteral("/root");
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QFile::link(outside, root + QStringLiteral("/link")));

    const SearchScan::Result result = SearchScan::run(root, SearchScan::Query());
    QVERIFY(result.matches.isEmpty());
    QVERIFY(!result.matches.contains(outside + QStringLiteral("/hidden-away.txt")));
}

// A dangling link has no target, so its kind cannot come from the directory
// entry: the scan must not mistake it for a folder, and must keep looking in
// the folder that holds it.
void TestSearchScan::keepsWalkingPastADanglingLink()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    if (!TestPlatform::canCreateSymlinks(tmp.path()))
        QSKIP("This machine cannot make symbolic links, so there is no link to check.");
    QVERIFY(QFile::link(tmp.path() + QStringLiteral("/not-there"),
                        tmp.path() + QStringLiteral("/gone")));
    write(tmp.path() + QStringLiteral("/match.txt"), "x");

    SearchScan::Query query;
    query.nameContains = QStringLiteral("match");
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/match.txt"));
    QVERIFY(result.unreadableFolders.isEmpty());
}

void TestSearchScan::searchesFileContents()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/notes.txt"),
          "Meeting notes\nWe need the lantern before Tuesday\n");
    write(tmp.path() + QStringLiteral("/other.txt"), "nothing relevant here\n");

    SearchScan::Query query;
    query.nameContains = QStringLiteral("LANTERN");
    query.searchContents = true;
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/notes.txt"));
    QCOMPARE(result.contentFilesRead, 2);
}

void TestSearchScan::contentSearchIgnoresBinaryAndLargeFiles()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QByteArray binary = QByteArray("needle", 6) + QByteArray(1, '\0') + QByteArray(100, 'x');
    write(tmp.path() + QStringLiteral("/image.bin"), binary);
    write(tmp.path() + QStringLiteral("/big.txt"), QByteArray(5000, 'n') + "needle");

    SearchScan::Query query;
    query.nameContains = QStringLiteral("needle");
    query.searchContents = true;
    query.maxContentBytes = 1000;
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QVERIFY(result.matches.isEmpty());
    // Only the binary file is small enough to be opened; the oversized one is
    // rejected before a read and must not be counted as read.
    QCOMPARE(result.contentFilesRead, 1);
}

void TestSearchScan::contentMatchesReportsUnreadableFiles()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    QString error;
    QVERIFY(!SearchScan::contentMatches(tmp.path() + QStringLiteral("/missing.txt"),
                                       QStringLiteral("needle"), 1000, &error));
    QVERIFY(!error.isEmpty());

    const QString binaryPath = tmp.path() + QStringLiteral("/binary.bin");
    write(binaryPath, QByteArray("needle", 6) + QByteArray(1, '\0') + QByteArray(4, 'x'));
    error.clear();
    QVERIFY(!SearchScan::contentMatches(binaryPath, QStringLiteral("needle"), 1000, &error));
    QVERIFY(error.isEmpty());

    const QString textPath = tmp.path() + QStringLiteral("/text.txt");
    write(textPath, "the needle is here");
    error.clear();
    QVERIFY(SearchScan::contentMatches(textPath, QStringLiteral("needle"), 1000, &error));
    QVERIFY(error.isEmpty());
}

void TestSearchScan::extensionFilterDoesNotTreatDotfilesAsTyped()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/.bashrc"), "x");
    write(tmp.path() + QStringLiteral("/note.txt"), "y");

    SearchScan::Query dotfileExtension;
    dotfileExtension.includeHidden = true;
    dotfileExtension.extension = QStringLiteral("bashrc");
    const SearchScan::Result result = SearchScan::run(tmp.path(), dotfileExtension);
    QVERIFY2(result.matches.isEmpty(),
             qPrintable(result.matches.join(QLatin1Char('\n'))));

    SearchScan::Query normalExtension;
    normalExtension.includeHidden = true;
    normalExtension.extension = QStringLiteral("txt");
    const SearchScan::Result typed = SearchScan::run(tmp.path(), normalExtension);
    QCOMPARE(typed.matches.size(), 1);
    QCOMPARE(typed.matches.first(), tmp.path() + QStringLiteral("/note.txt"));
}

void TestSearchScan::cancellationStopsEarly()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (int i = 0; i < 50; ++i)
        write(tmp.path() + QStringLiteral("/file-%1.txt").arg(i), "x");

    int seen = 0;
    SearchScan::Callbacks callbacks;
    callbacks.cancelled = [&seen]() {
        ++seen;
        return seen > 3;
    };
    const SearchScan::Result result = SearchScan::run(tmp.path(), SearchScan::Query(), callbacks);
    QVERIFY(result.cancelled);
    QVERIFY(result.scannedEntries < 50);
    QVERIFY(result.matches.size() < 50);
}

void TestSearchScan::stopsAtTheResultLimit()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (int i = 0; i < 10; ++i)
        write(tmp.path() + QStringLiteral("/file-%1.txt").arg(i), "x");

    SearchScan::Query query;
    query.maximumResults = 3;
    const SearchScan::Result result = SearchScan::run(tmp.path(), query);
    QVERIFY(result.truncated);
    QCOMPARE(result.matches.size(), 3);
}

void TestSearchScan::summaryExplainsWhyAListIsIncomplete()
{
    SearchScan::Result truncated;
    truncated.truncated = true;
    truncated.matches = {QStringLiteral("/a"), QStringLiteral("/b")};
    QVERIFY(SearchScan::summary(truncated).contains(QStringLiteral("more")));

    SearchScan::Result cancelled;
    cancelled.cancelled = true;
    cancelled.matches = {QStringLiteral("/a")};
    QVERIFY(SearchScan::summary(cancelled).contains(QStringLiteral("cancelled")));

    SearchScan::Result complete;
    complete.matches = {QStringLiteral("/a")};
    QCOMPARE(SearchScan::summary(complete), QStringLiteral("1 matches"));

    SearchScan::Result unreadable;
    unreadable.unreadableFolders = {QStringLiteral("/secret")};
    QVERIFY(SearchScan::summary(unreadable).contains(QStringLiteral("/secret")));
}

void TestSearchScan::vfsFindsMembersByNameAndFilters()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString archivePath = tmp.path() + QStringLiteral("/search.zip");
    const QString root = VfsUri::archiveUriFor(QStringLiteral("file://") + archivePath);

    const QString one = tmp.path() + QStringLiteral("/one.txt");
    write(one, QByteArray("short"));
    const QString two = tmp.path() + QStringLiteral("/two.txt");
    write(two, QByteArray(2048, 'x'));
    const QString three = tmp.path() + QStringLiteral("/three.log");
    write(three, QByteArray(2048, 'y'));

    QString error;
    QVERIFY2(Vfs::instance().put(root, QStringLiteral("one.txt"), one, &error), qPrintable(error));
    QVERIFY2(Vfs::instance().put(root, QStringLiteral("two.txt"), two, &error), qPrintable(error));
    QVERIFY2(Vfs::instance().put(root, QStringLiteral("three.log"), three, &error),
             qPrintable(error));
    QVERIFY2(Vfs::instance().mkdir(root, QStringLiteral("sub"), &error), qPrintable(error));
    const QString subUri = VfsUri::childUri(root, QStringLiteral("sub"));
    QVERIFY2(Vfs::instance().put(subUri, QStringLiteral("nested.txt"), two, &error),
             qPrintable(error));

    SearchScan::Query byName;
    byName.nameContains = QStringLiteral("NESTED");
    SearchScan::Result result = SearchScan::runVfs(root, byName);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), VfsUri::childUri(subUri, QStringLiteral("nested.txt")));
    QCOMPARE(result.matchSizes.size(), 1);
    QCOMPARE(result.matchSizes.first(), qint64(2048));
    QCOMPARE(result.matchModified.size(), 1);
    QVERIFY(result.unreadableFolders.isEmpty());

    SearchScan::Query byGlob;
    byGlob.nameMatch = SearchScan::Query::NameMatch::Glob;
    byGlob.nameContains = QStringLiteral("*.txt");
    result = SearchScan::runVfs(root, byGlob);
    QCOMPARE(result.matches.size(), 3);
    QCOMPARE(result.matchIsDir.size(), 3);
    QVERIFY(!result.matchIsDir.contains(true));

    SearchScan::Query byFilter;
    byFilter.extension = QStringLiteral(".txt");
    byFilter.minBytes = 1000;
    result = SearchScan::runVfs(root, byFilter);
    QCOMPARE(result.matches.size(), 2);
    QVERIFY(result.matches.contains(VfsUri::childUri(root, QStringLiteral("two.txt"))));
    QVERIFY(result.matches.contains(VfsUri::childUri(subUri, QStringLiteral("nested.txt"))));
    QVERIFY(!result.matches.contains(VfsUri::childUri(root, QStringLiteral("one.txt"))));
}

void TestSearchScan::vfsIncludesFoldersAndStopsAtTheLimit()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString archivePath = tmp.path() + QStringLiteral("/folders.zip");
    const QString root = VfsUri::archiveUriFor(QStringLiteral("file://") + archivePath);

    const QString payload = tmp.path() + QStringLiteral("/payload.txt");
    write(payload, "payload");
    QString error;
    QVERIFY(Vfs::instance().mkdir(root, QStringLiteral("keep-folder"), &error));
    for (int i = 0; i < 6; ++i) {
        QVERIFY2(Vfs::instance().put(root, QStringLiteral("match-%1.txt").arg(i), payload, &error),
                 qPrintable(error));
    }

    SearchScan::Query folders;
    folders.nameContains = QStringLiteral("keep");
    folders.includeFolders = true;
    SearchScan::Result result = SearchScan::runVfs(root, folders);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), VfsUri::childUri(root, QStringLiteral("keep-folder")));
    QCOMPARE(result.matchIsDir.size(), 1);
    QVERIFY(result.matchIsDir.first());
    QCOMPARE(result.matchSizes.size(), 1);
    QCOMPARE(result.matchSizes.first(), qint64(-1)); // a folder has no file size
    QCOMPARE(result.matchModified.size(), 1);

    SearchScan::Query many;
    many.nameContains = QStringLiteral("match");
    many.maximumResults = 2;
    result = SearchScan::runVfs(root, many);
    QVERIFY(result.truncated);
    QCOMPARE(result.matches.size(), 2);
}

void TestSearchScan::vfsReportsAnUnreadableLocationAndCancels()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString broken = tmp.path() + QStringLiteral("/broken.zip");
    write(broken, "this is not an archive at all");
    const QString brokenUri = VfsUri::archiveUriFor(QStringLiteral("file://") + broken);

    SearchScan::Result result = SearchScan::runVfs(brokenUri, SearchScan::Query());
    QVERIFY(result.matches.isEmpty());
    QCOMPARE(result.unreadableFolders.size(), 1);
    QCOMPARE(result.unreadableFolders.first(), brokenUri);
    QVERIFY(SearchScan::summary(result).contains(QStringLiteral("could not be read")));

    const QString archivePath = tmp.path() + QStringLiteral("/cancel.zip");
    const QString root = VfsUri::archiveUriFor(QStringLiteral("file://") + archivePath);
    const QString payload = tmp.path() + QStringLiteral("/thing.txt");
    write(payload, "thing");
    QString error;
    for (int i = 0; i < 30; ++i) {
        QVERIFY2(Vfs::instance().put(root, QStringLiteral("item-%1.txt").arg(i), payload, &error),
                 qPrintable(error));
    }

    int checks = 0;
    SearchScan::Callbacks callbacks;
    callbacks.cancelled = [&checks]() {
        ++checks;
        return checks > 3;
    };
    result = SearchScan::runVfs(root, SearchScan::Query(), callbacks);
    QVERIFY(result.cancelled);
    QVERIFY(result.scannedEntries < 30);
}

void TestSearchScan::vfsSaysContentSearchWasSkipped()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString archivePath = tmp.path() + QStringLiteral("/content.zip");
    const QString root = VfsUri::archiveUriFor(QStringLiteral("file://") + archivePath);
    const QString payload = tmp.path() + QStringLiteral("/note.txt");
    write(payload, "the lantern is here");
    QString error;
    QVERIFY(Vfs::instance().put(root, QStringLiteral("note.txt"), payload, &error));

    SearchScan::Query query;
    query.nameContains = QStringLiteral("lantern");
    query.searchContents = true;
    const SearchScan::Result result = SearchScan::runVfs(root, query);
    QVERIFY(result.matches.isEmpty());
    QVERIFY(result.contentSearchSkipped);
    QVERIFY(SearchScan::summary(result).contains(QStringLiteral("local files only")));
}

void TestSearchScan::vfsDoesNotFollowSymlinkedFolders()
{
    auto backend = std::make_shared<LoopingFolderLinkBackend>();
    LoopingFolderLinkBackend *links = backend.get();
    Vfs::instance().addBackend(backend);
    const QString root = QStringLiteral("linktest:///root");

    // A file behind the link must not be found, and the scan must not enter
    // the linked folder even once.
    SearchScan::Query findFile;
    findFile.nameContains = QStringLiteral("hidden-away");
    SearchScan::Result result = SearchScan::runVfs(root, findFile);
    QVERIFY(result.matches.isEmpty());
    QVERIFY(result.unreadableFolders.isEmpty());
    QCOMPARE(links->listCalls, 1);
    QCOMPARE(result.scannedEntries, 2);

    // The link itself is not a folder match either, the same as in a local
    // scan.
    links->listCalls = 0;
    SearchScan::Query findFolder;
    findFolder.nameContains = QStringLiteral("link");
    findFolder.includeFolders = true;
    result = SearchScan::runVfs(root, findFolder);
    QVERIFY(result.matches.isEmpty());
    QCOMPARE(links->listCalls, 1);
}

// Local search reads folders with the shared raw walker, so a name that is not
// valid UTF-8 is matched by its escaped display name and the result keeps the
// exact bytes that open the real file.
void TestSearchScan::findsNamesThatAreNotUtf8AndKeepsTheirBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/plain.txt"), "plain");
    const QByteArray raw = QFile::encodeName(tmp.path()) + QByteArrayLiteral("/raw-\xff.txt");
    const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(fd, "needle", 6), 6);
    ::close(fd);

    SearchScan::Query byName;
    byName.nameContains = QStringLiteral("raw-");
    const SearchScan::Result named = SearchScan::run(tmp.path(), byName);
    QCOMPARE(named.matches.size(), 1);
    QCOMPARE(named.rawMatches.size(), 1);
    QCOMPARE(named.matchSizes.size(), 1);
    QCOMPARE(named.matchModified.size(), 1);
    QCOMPARE(named.matchSizes.first(), qint64(6));
    QVERIFY(named.matchModified.first().isValid());
    QVERIFY2(named.matches.first().contains(QStringLiteral("raw-\\xFF.txt")),
             qPrintable(named.matches.first()));
    QCOMPARE(named.rawMatches.first(), raw);
    QVERIFY2(::access(named.rawMatches.first().constData(), F_OK) == 0,
             "the search result does not open the real file");

    // Content search must read the raw file too, and a size filter must stat it.
    SearchScan::Query byContent;
    byContent.nameContains = QStringLiteral("needle");
    byContent.searchContents = true;
    const SearchScan::Result content = SearchScan::run(tmp.path(), byContent);
    QCOMPARE(content.matches.size(), 1);
    QCOMPARE(content.rawMatches.size(), 1);
    QCOMPARE(content.rawMatches.first(), raw);

    SearchScan::Query bySize;
    bySize.minBytes = 5;
    const SearchScan::Result sized = SearchScan::run(tmp.path(), bySize);
    QVERIFY2(sized.matches.contains(tmp.path() + QStringLiteral("/raw-\\xFF.txt")),
             qPrintable(sized.matches.join(QStringLiteral(", "))));
    QCOMPARE(sized.rawMatches.size(), sized.matches.size());
    bool sawRaw = false;
    for (const QByteArray &path : sized.rawMatches) {
        if (path == raw)
            sawRaw = true;
    }
    QVERIFY(sawRaw);

    ::unlink(raw.constData());
#endif
}

// Glob and regular expressions filter names with the same case-insensitive
// rule as the plain substring search. A glob covers the whole name; a regular
// expression may match any part.
void TestSearchScan::globAndRegexMatchNames()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/alpha.txt"), "a");
    write(tmp.path() + QStringLiteral("/beta.log"), "b");
    write(tmp.path() + QStringLiteral("/Gamma.TXT"), "c");
    write(tmp.path() + QStringLiteral("/report-2025.pdf"), "d");
    QVERIFY(QDir().mkpath(tmp.path() + QStringLiteral("/sub")));
    write(tmp.path() + QStringLiteral("/sub/alpha.txt"), "e");

    SearchScan::Query glob;
    glob.nameMatch = SearchScan::Query::NameMatch::Glob;
    glob.nameContains = QStringLiteral("*.txt");
    SearchScan::Result result = SearchScan::run(tmp.path(), glob);
    QCOMPARE(result.matches.size(), 3);
    QVERIFY(result.matches.contains(tmp.path() + QStringLiteral("/alpha.txt")));
    QVERIFY(result.matches.contains(tmp.path() + QStringLiteral("/Gamma.TXT")));
    QVERIFY(result.matches.contains(tmp.path() + QStringLiteral("/sub/alpha.txt")));
    QCOMPARE(result.matchIsDir.size(), result.matches.size());
    QVERIFY(!result.matchIsDir.contains(true));

    glob.nameContains = QStringLiteral("report-????.pdf");
    result = SearchScan::run(tmp.path(), glob);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/report-2025.pdf"));

    glob.nameContains = QStringLiteral("alpha");
    result = SearchScan::run(tmp.path(), glob);
    QVERIFY2(result.matches.isEmpty(), "a glob must cover the whole name, not a part of it");

    SearchScan::Query expression;
    expression.nameMatch = SearchScan::Query::NameMatch::Regex;
    expression.nameContains = QStringLiteral("^gamma\\.(txt|log)$");
    result = SearchScan::run(tmp.path(), expression);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/Gamma.TXT"));

    expression.nameContains = QStringLiteral("202[0-9]");
    result = SearchScan::run(tmp.path(), expression);
    QCOMPARE(result.matches.size(), 1);
    QCOMPARE(result.matches.first(), tmp.path() + QStringLiteral("/report-2025.pdf"));

    // Case folding is the same in all three modes, including letters outside
    // ASCII. Write a lower-case accented name and search for it in upper case.
    write(tmp.path() + QStringLiteral("/\u00e4rger.TXT"), "u");
    SearchScan::Query contains;
    contains.nameContains = QStringLiteral("\u00c4RGER");
    SearchScan::Query globUpper;
    globUpper.nameMatch = SearchScan::Query::NameMatch::Glob;
    globUpper.nameContains = QStringLiteral("\u00c4RGER.txt");
    SearchScan::Query regexUpper;
    regexUpper.nameMatch = SearchScan::Query::NameMatch::Regex;
    regexUpper.nameContains = QStringLiteral("^\u00e4rger");
    QCOMPARE(SearchScan::run(tmp.path(), contains).matches.size(), 1);
    QCOMPARE(SearchScan::run(tmp.path(), globUpper).matches.size(), 1);
    QCOMPARE(SearchScan::run(tmp.path(), regexUpper).matches.size(), 1);

    // A glob is a name filter only. Content search stays tied to plain text.
    SearchScan::Query mixed;
    mixed.nameMatch = SearchScan::Query::NameMatch::Glob;
    mixed.nameContains = QStringLiteral("*.nomatch");
    mixed.searchContents = true;
    result = SearchScan::run(tmp.path(), mixed);
    QVERIFY(result.matches.isEmpty());
    QCOMPARE(result.contentFilesRead, 0);
}

void TestSearchScan::invalidPatternsAreReportedBeforeAScan()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    write(tmp.path() + QStringLiteral("/[weird].txt"), "x");

    SearchScan::Query plain;
    plain.nameContains = QStringLiteral("[");
    QString error;
    QVERIFY(SearchScan::validateNamePattern(plain, &error));
    QVERIFY(error.isEmpty());

    SearchScan::Query expression;
    expression.nameMatch = SearchScan::Query::NameMatch::Regex;
    expression.nameContains = QStringLiteral("[");
    QVERIFY(!SearchScan::validateNamePattern(expression, &error));
    QVERIFY(!error.isEmpty());
    // A caller that skips validation must still get an empty result, not a
    // crash or a hang on the invalid expression.
    QVERIFY(SearchScan::run(tmp.path(), expression).matches.isEmpty());
    expression.nameContains = QStringLiteral("[weird]");
    QVERIFY(SearchScan::validateNamePattern(expression, &error));
    const SearchScan::Result result = SearchScan::run(tmp.path(), expression);
    QCOMPARE(result.matches.size(), 1);

    // An unclosed character class makes wildcardToRegularExpression return an
    // invalid expression. It used to slip through validation and match nothing
    // without a word, so a glob typo looked like "no files".
    SearchScan::Query badGlob;
    badGlob.nameMatch = SearchScan::Query::NameMatch::Glob;
    badGlob.nameContains = QStringLiteral("[");
    QVERIFY(!SearchScan::validateNamePattern(badGlob, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(SearchScan::run(tmp.path(), badGlob).matches.isEmpty());

    SearchScan::Query goodGlob;
    goodGlob.nameMatch = SearchScan::Query::NameMatch::Glob;
    goodGlob.nameContains = QStringLiteral("?weird?.txt");
    QVERIFY(SearchScan::validateNamePattern(goodGlob, &error));
    QCOMPARE(SearchScan::run(tmp.path(), goodGlob).matches.size(), 1);
}

QTEST_MAIN(TestSearchScan)
#include "test_searchscan.moc"
