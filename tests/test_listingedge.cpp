#include <QtTest/QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "dirmodel.h"
#include "dirworker.h"
#include "fileops.h"
#include "folderwatcher.h"
#include "listingfixtures.h"
#include "rawname.h"
#include "sortstate.h"
#include "vfs.h"
#include "vfs_local.h"
#include "winpath.h"

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// The listing path is where a file manager meets the filesystem, so this suite
// feeds it the things that break naive code: a very large folder, names with
// Unicode and shell-special characters, a missing folder, one that cannot be
// read, and links that point at files, at folders and at nothing.
// The folder fixtures live in a header so the listing benchmark builds the same
// shapes this suite feeds the model.
namespace {

using ListingFixtures::localUri;
using ListingFixtures::writeOne;

// A visible row, not an internal entry index: after a filter the two differ,
// and the trap of reading entry(row) is what this helper keeps out of the test.
QString visibleName(const DirModel &model, int row)
{
    return model.index(row, 0).data(Qt::DisplayRole).toString();
}

QStringList names(const DirModel &model)
{
    QStringList result;
    result.reserve(model.rowCount());
    for (int row = 0; row < model.rowCount(); ++row)
        result.append(model.entry(row).name);
    return result;
}

#if defined(Q_OS_UNIX)
// A folder chain whose absolute path is longer than PATH_MAX. It is built one
// relative component at a time, because no single call may carry the long path,
// and it is removed the same way: from inside, one level up.
struct DeepTree
{
    QTemporaryDir root;
    QString absolute;
    QList<QByteArray> levels;

    ~DeepTree()
    {
        for (int i = levels.size() - 1; i >= 0; --i) {
            (void)::chdir("..");
            (void)::rmdir(levels.at(i).constData());
        }
        (void)::chdir("/");
    }
};
#endif

} // namespace

class TestListingEdge : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void unicodeAndSpecialNamesSurviveListing();
    void filterMatchesUnicodeNames();
    void largeDirectoryListsEveryEntry();
    void missingFolderIsReported();
    void folderThatCannotBeReadIsReported();
    void linksStayVisibleAndAreCounted();
    void largeFolderShowsNamesBeforeTheFullListing();
    void trailingDotAndSpaceNamesMatchTheFirstRows();
    void nonBmpNamesMatchTheFirstRows();
    void longPathNamesMatchTheFirstRows();
    void hiddenAndSystemNamesMatchTheFirstRows();
    void deepPathOperationsTakeEffect();
    void smallFolderDoesNotSendProvisionalRows();
    void switchingFolderDuringProvisionalDropsTheOldNames();
    void refreshAfterDeleteDropsTheRemovedRow();
    void symlinkLoopsDoNotHangListing();
    void veryLongNameIsListed();
    void refreshIntoAnUnreadableFolderClearsTheRows();
    void largeFolderWithARawNameMatchesTheFirstRows();
    void namesThatAreNotUtf8StillAppear();
    void namesOnlyListingOfALargeFolderSkipsMetadata();
    void flatViewListsNamesThatAreNotUtf8();
    void undecodableNameCanBecomeAnOrdinaryName();
    void caseOnlyRenameIsNotACollision();
    void pathLongerThanTheSystemLimitIsReported();
    void staleScanTokenStopsBeforeListing();

private:
    QTemporaryDir m_config;
};

void TestListingEdge::initTestCase()
{
    QVERIFY(m_config.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("ListingEdgeTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
}

void TestListingEdge::init()
{
    QSettings settings;
    settings.clear();
    settings.sync();
}

void TestListingEdge::unicodeAndSpecialNamesSurviveListing()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());

    // Names a shell user may create and a listing must show unchanged. The set
    // is portable: Windows forbids tabs, quotes and a trailing space in a name,
    // so the awkward characters here are ones every supported filesystem
    // accepts. The combining mark stays in, because macOS stores filenames in a
    // decomposed form and the comparison below normalises both sides.
    const QStringList expected = {
        QStringLiteral("æøå.txt"),
        QStringLiteral("日本語 ファイル.txt"),
        QStringLiteral("photo 1.png"),
        QStringLiteral("paren (1) & [x].txt"),
        QStringLiteral("quote'apostrophe.txt"),
        QStringLiteral("space inside.txt"),
        QStringLiteral("u\u0308mlaut.txt"),
        QStringLiteral("\U0001F600 emoji.txt"),
        QStringLiteral(".hidden.txt"),
    };
    for (const QString &name : expected)
        QVERIFY2(writeOne(dir.filePath(name)), qPrintable(name));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), expected.size(), 10000);

    // A macOS volume returns the decomposed form of a name that was written
    // decomposed; normalising both sides compares the name, not the encoding.
    const auto normalized = [](const QStringList &list) {
        QSet<QString> set;
        for (const QString &name : list)
            set.insert(name.normalized(QString::NormalizationForm_C));
        return set;
    };

    const QStringList listed = names(model);
    QCOMPARE(normalized(listed), normalized(expected));
    QCOMPARE(normalized(listed).size(), expected.size());

    // Sorting must not lose or rewrite a single name.
    model.setSort(SortState::NameColumn, Qt::DescendingOrder);
    QCOMPARE(normalized(names(model)), normalized(expected));
    QCOMPARE(model.rowCount(), expected.size());
}

void TestListingEdge::filterMatchesUnicodeNames()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());
    QVERIFY(writeOne(dir.filePath(QStringLiteral("日本語 ファイル.txt"))));
    QVERIFY(writeOne(dir.filePath(QStringLiteral("plain.txt"))));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2, 10000);

    model.setFilter(QStringLiteral("日本"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(visibleName(model, 0), QStringLiteral("日本語 ファイル.txt"));

    // ASCII case folding still works beside the Unicode match.
    model.setFilter(QStringLiteral("PLAIN"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(visibleName(model, 0), QStringLiteral("plain.txt"));
    model.setFilter(QString());
    QCOMPARE(model.rowCount(), 2);
}

void TestListingEdge::largeDirectoryListsEveryEntry()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());

    const int count = 20000;
    for (int i = 0; i < count; ++i) {
        const QString name = QStringLiteral("file_%1.dat").arg(i, 5, 10, QLatin1Char('0'));
        QVERIFY2(writeOne(dir.filePath(name)), qPrintable(name));
    }

    DirModel model;
    model.setUri(localUri(folder.path()));
    // A large folder paints its names before their metadata; this case is about
    // the settled listing, so wait for it rather than for the first rows.
    QTRY_VERIFY_WITH_TIMEOUT(model.rowCount() == count && !model.isProvisional(), 120000);

    // Every entry is present exactly once, and the numeric-aware name sort puts
    // file_00000 first and file_19999 last.
    QCOMPARE(model.entry(0).name, QStringLiteral("file_00000.dat"));
    QCOMPARE(model.entry(count - 1).name, QStringLiteral("file_19999.dat"));
    QSet<QString> seen;
    for (int row = 0; row < count; ++row)
        seen.insert(model.entry(row).name);
    QCOMPARE(seen.size(), count);

    // A type sort on one big group must not drop rows either.
    model.setSort(SortState::TypeColumn, Qt::AscendingOrder);
    QCOMPARE(model.rowCount(), count);
    QCOMPARE(model.entry(0).name, QStringLiteral("file_00000.dat"));

    // Filtering a big folder narrows the visible rows without a rescan.
    model.setFilter(QStringLiteral("file_1999"));
    QCOMPARE(model.rowCount(), 10);
}

void TestListingEdge::missingFolderIsReported()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString missing = folder.path() + QStringLiteral("/not-there");
    QVERIFY(!QFileInfo::exists(missing));

    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.setUri(localUri(missing));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);

    // An empty listing would look like an empty folder. It must be an error.
    QCOMPARE(model.rowCount(), 0);
    QVERIFY(!model.lastError().isEmpty());
    QVERIFY(model.lastError().contains(QStringLiteral("not-there")));
}

void TestListingEdge::linksStayVisibleAndAreCounted()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());
    QVERIFY(dir.mkdir(QStringLiteral("folder")));
    QVERIFY(writeOne(dir.filePath(QStringLiteral("file.txt"))));

    if (!QFile::link(dir.filePath(QStringLiteral("file.txt")),
                     dir.filePath(QStringLiteral("link.txt")))
        || !QFile::link(dir.filePath(QStringLiteral("gone.txt")),
                        dir.filePath(QStringLiteral("broken.lnk")))) {
        QSKIP("this machine cannot make symbolic links");
    }
    // QFile::link writes a .lnk shortcut on Windows rather than a symbolic
    // link, so the rows this case is about cannot exist there.
    if (!QFileInfo(dir.filePath(QStringLiteral("link.txt"))).isSymLink())
        QSKIP("this platform makes shortcuts instead of symbolic links");

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 4, 10000);

    const DirModel::EntryCounts counts = model.visibleCounts();
    QCOMPARE(counts.total, 4);
    QCOMPARE(counts.folders, 1);
    QCOMPARE(counts.files, 1);
    QCOMPARE(counts.symlinks, 1);
    QCOMPARE(counts.unreadable, 1);

    // An unreadable row is still a row: nothing is dropped or hidden by the
    // scan, and a filter can still find it by name.
    model.setFilter(QStringLiteral("broken"));
    QCOMPARE(model.rowCount(), 1);
    const QModelIndex broken = model.index(0, 0);
    QCOMPARE(broken.data(Qt::DisplayRole).toString(), QStringLiteral("broken.lnk"));
    QVERIFY(model.entriesForRows({0}).at(0).unreadable);
}

namespace {

using ListingFixtures::writeOneRaw;

#if defined(Q_OS_WIN)
// Adds one attribute (hidden or system) to an entry and keeps the others.
bool addWindowsAttribute(const QString &path, DWORD attribute)
{
    const QString wide = WinPath::extended(path);
    const DWORD current = ::GetFileAttributesW(reinterpret_cast<LPCWSTR>(wide.utf16()));
    if (current == INVALID_FILE_ATTRIBUTES)
        return false;
    return ::SetFileAttributesW(reinterpret_cast<LPCWSTR>(wide.utf16()), current | attribute) != 0;
}
#endif

using ListingFixtures::createManyFiles;
using ListingFixtures::createManyFilesRaw;
using ListingFixtures::makeDeepFolder;

// The names of one load: the rows painted before the metadata, and the rows of
// the finished listing. The early names are copied inside the signal, because
// the model replaces them a moment later.
struct LoadedNames
{
    QStringList firstRows;
    QStringList settled;
    bool sawFirstRows = false;
    bool settledInTime = false;
};

LoadedNames loadFolder(const QString &path, bool showHidden, int expected)
{
    DirModel model;
    LoadedNames out;
    QObject::connect(&model, &DirModel::provisionalLoaded, &model,
                     [&model, &out](const QString &, int) {
                         out.sawFirstRows = true;
                         out.firstRows = names(model);
                     });
    model.setShowHidden(showHidden);
    model.setUri(localUri(path));

    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 180000) {
        if (out.sawFirstRows && !model.isProvisional() && model.rowCount() == expected)
            break;
        QTest::qWait(20);
    }
    out.settledInTime = out.sawFirstRows && !model.isProvisional() && model.rowCount() == expected;
    out.settled = names(model);
    return out;
}

// Empty when the first rows hold exactly the names of the finished listing:
// same set, same size, no name twice and no name missing. The order may differ,
// because the early rows are deliberately not sorted.
QString firstRowsMismatch(const LoadedNames &load)
{
    if (!load.sawFirstRows)
        return QStringLiteral("the folder sent no rows before the metadata");
    if (!load.settledInTime)
        return QStringLiteral("the listing did not settle");
    if (load.firstRows.size() != load.settled.size())
        return QStringLiteral("first rows: %1 names, finished listing: %2 names")
            .arg(load.firstRows.size())
            .arg(load.settled.size());

    QStringList first = load.firstRows;
    QStringList settled = load.settled;
    first.sort();
    settled.sort();
    for (int i = 0; i < first.size(); ++i) {
        if (first.at(i) != settled.at(i))
            return QStringLiteral("first rows show \"%1\" where the listing shows \"%2\"")
                .arg(first.at(i), settled.at(i));
    }
    for (int i = 1; i < first.size(); ++i) {
        if (first.at(i) == first.at(i - 1))
            return QStringLiteral("\"%1\" is listed twice").arg(first.at(i));
    }
    return QString();
}

// Takes read access away from a folder for the life of the object. A Windows
// folder cannot lose every permission bit the way a POSIX one can, so there the
// read right is denied with icacls; the deny names every user, which includes
// the one running the test. The backup privileges are switched off first: an
// elevated runner can hold them, and an enabled one lets the file APIs open a
// folder that the access control list denies. The destructor gives the access
// back, so a failed check never leaves an unreadable folder behind.
class ReadDenial
{
public:
    explicit ReadDenial(const QString &path) : m_path(path) {}
    ~ReadDenial() { allow(); }

    bool deny()
    {
#if defined(Q_OS_WIN)
        setPrivilegeState(SE_BACKUP_NAME, 0);
        setPrivilegeState(SE_RESTORE_NAME, 0);
        // A command-line tool wants the native separator in its path argument.
        return runIcacls({QDir::toNativeSeparators(m_path), QStringLiteral("/deny"),
                          QStringLiteral("*S-1-1-0:(RD)")});
#else
        // No bits at all: ReadOwner would still let the owner list it.
        return QFile::setPermissions(m_path, QFileDevice::Permissions());
#endif
    }

    bool allow()
    {
#if defined(Q_OS_WIN)
        runIcacls({QDir::toNativeSeparators(m_path), QStringLiteral("/remove:d"),
                   QStringLiteral("*S-1-1-0")});
        return true;
#else
        return QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                  | QFileDevice::ExeOwner);
#endif
    }

    // What the last icacls run said, so a failure names the reason.
    QString lastCommand() const { return m_lastRun; }

    // The raw call the listing makes, also for the failure message: with the
    // deny in place it must fail, and its error says why it did or did not.
    QString probe() const
    {
#if defined(Q_OS_WIN)
        WIN32_FIND_DATAW data;
        const QString pattern = WinPath::folderPattern(m_path);
        const HANDLE handle = ::FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),
                                                 FindExInfoBasic, &data, FindExSearchNameMatch,
                                                 nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (handle == INVALID_HANDLE_VALUE)
            return QStringLiteral("the raw listing failed with error %1").arg(::GetLastError());
        ::FindClose(handle);
        return QStringLiteral("the raw listing still opened the folder");
#else
        return QString();
#endif
    }

private:
#if defined(Q_OS_WIN)
    // An attribute of 0 disables the privilege; SE_PRIVILEGE_ENABLED would
    // enable it. A failure is not fatal: the deny is checked afterwards.
    static bool setPrivilegeState(const wchar_t *name, DWORD attributes)
    {
        HANDLE token = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
                                &token))
            return false;
        LUID luid;
        bool ok = false;
        if (::LookupPrivilegeValueW(nullptr, name, &luid)) {
            TOKEN_PRIVILEGES privileges;
            privileges.PrivilegeCount = 1;
            privileges.Privileges[0].Luid = luid;
            privileges.Privileges[0].Attributes = attributes;
            ok = ::AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(privileges), nullptr,
                                         nullptr)
                 && ::GetLastError() == ERROR_SUCCESS;
        }
        ::CloseHandle(token);
        return ok;
    }

    bool runIcacls(const QStringList &arguments)
    {
        QString program
            = qEnvironmentVariable("SystemRoot") + QStringLiteral("/System32/icacls.exe");
        program = QDir::toNativeSeparators(program);
        if (!QFileInfo::exists(program))
            program = QStringLiteral("icacls");
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(program, arguments);
        if (!process.waitForStarted(30000) || !process.waitForFinished(60000)) {
            m_lastRun = QStringLiteral("icacls did not finish");
            return false;
        }
        m_lastRun = QStringLiteral("icacls exit %1: %2")
                        .arg(process.exitCode())
                        .arg(QString::fromLocal8Bit(process.readAll()).trimmed());
        return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }
#endif

    QString m_path;
    QString m_lastRun;
};

} // namespace

void TestListingEdge::largeFolderShowsNamesBeforeTheFullListing()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 3000));

    DirModel model;
    QSignalSpy provisional(&model, &DirModel::provisionalLoaded);
    QSignalSpy loaded(&model, &DirModel::loaded);
    bool seen = false;
    bool noSizesYet = false;
    bool provisionalFlagSet = false;
    int rowsWhenProvisional = -1;
    connect(&model, &DirModel::provisionalLoaded, this, [&](const QString &, int) {
        seen = true;
        provisionalFlagSet = model.isProvisional();
        rowsWhenProvisional = model.rowCount();
        noSizesYet = model.index(0, 0).data(DirModel::SizeTextRole).toString().isEmpty();
    });

    model.setUri(localUri(folder.path()));
    QTRY_VERIFY_WITH_TIMEOUT(loaded.count() >= 2 && model.rowCount() == 3000, 60000);

    // The names arrived first, without metadata, and the settled listing then
    // replaced them.
    QVERIFY(seen);
    QCOMPARE(provisional.count(), 1);
    QCOMPARE(provisional.at(0).at(1).toInt(), 3000);
    QCOMPARE(rowsWhenProvisional, 3000);
    QVERIFY(provisionalFlagSet);
    QVERIFY2(noSizesYet, "a provisional row must not claim a size");
    QVERIFY(!model.isProvisional());

    // The final rows are exactly the listing every other path produces: numeric
    // name order, real metadata, no duplicates.
    QCOMPARE(model.rowCount(), 3000);
    QCOMPARE(model.entry(0).name, QStringLiteral("file_00000.dat"));
    QCOMPARE(model.entry(2999).name, QStringLiteral("file_02999.dat"));
    QVERIFY(model.entry(0).hasSize);
    QSet<QString> seenNames;
    for (int row = 0; row < model.rowCount(); ++row)
        seenNames.insert(model.index(row, 0).data(Qt::DisplayRole).toString());
    QCOMPARE(seenNames.size(), 3000);

    // Type sort and filtering still act on the settled rows.
    model.setSort(SortState::TypeColumn, Qt::AscendingOrder);
    QCOMPARE(model.rowCount(), 3000);
    QCOMPARE(model.entry(0).name, QStringLiteral("file_00000.dat"));
    model.setFilter(QStringLiteral("file_0299"));
    QCOMPARE(model.rowCount(), 10);
}

void TestListingEdge::trailingDotAndSpaceNamesMatchTheFirstRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 2000));

    // Windows drops a trailing dot and a trailing space from an ordinary name;
    // the extended-length form keeps them, so such an entry can exist, and both
    // the early rows and the finished listing have to show the name as stored.
    const QString dotName = QStringLiteral("ends with a dot.");
    const QString spaceName = QStringLiteral("ends with a space ");
    QVERIFY2(writeOneRaw(QDir(folder.path()).filePath(dotName)), qPrintable(dotName));
    QVERIFY2(writeOneRaw(QDir(folder.path()).filePath(spaceName)), qPrintable(spaceName));

    const LoadedNames load = loadFolder(folder.path(), true, 2002);
    const QString mismatch = firstRowsMismatch(load);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));

    QCOMPARE(load.settled.size(), 2002);
    QVERIFY2(load.settled.contains(dotName), qPrintable(load.settled.join(QStringLiteral(", "))));
    QVERIFY2(load.settled.contains(spaceName), qPrintable(load.settled.join(QStringLiteral(", "))));

#if defined(Q_OS_WIN)
    // Qt's recursive remove leaves these two names behind, so the temporary
    // folder would survive the test; delete them in the form that can name them.
    ::DeleteFileW(reinterpret_cast<LPCWSTR>(
        WinPath::extended(QDir(folder.path()).filePath(dotName)).utf16()));
    ::DeleteFileW(reinterpret_cast<LPCWSTR>(
        WinPath::extended(QDir(folder.path()).filePath(spaceName)).utf16()));
#endif
}

void TestListingEdge::nonBmpNamesMatchTheFirstRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 2000));

    // A character outside the Basic Multilingual Plane is two UTF-16 units on
    // Windows. A name that holds one must come back whole, from both passes.
    const QString name = QStringLiteral("\U0001F600 emoji \U0001F4C1 folder.txt");
    QVERIFY2(writeOne(QDir(folder.path()).filePath(name)), qPrintable(name));
    // The same pair far from the start of a long name, where a size counted in
    // characters rather than units would cut it short.
    const QString longName = QString(120, QChar(0x00E6)) + QStringLiteral(" \U0001F600.txt");
    QVERIFY2(writeOne(QDir(folder.path()).filePath(longName)), qPrintable(longName));

    const LoadedNames load = loadFolder(folder.path(), true, 2002);
    const QString mismatch = firstRowsMismatch(load);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));

    QVERIFY(load.firstRows.contains(name));
    QVERIFY(load.settled.contains(name));
    QVERIFY(load.firstRows.contains(longName));
    QVERIFY(load.settled.contains(longName));
    QCOMPARE(load.firstRows.filter(name).size(), 1);
}

void TestListingEdge::longPathNamesMatchTheFirstRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString deep = makeDeepFolder(folder.path());
    QVERIFY(!deep.isEmpty());
    // Past MAX_PATH, which is where the ordinary Win32 form stops reading.
    QVERIFY2(deep.size() > 259, qPrintable(QString::number(deep.size())));
    QVERIFY(createManyFilesRaw(deep, 2000));

    const LoadedNames load = loadFolder(deep, true, 2000);
    const QString mismatch = firstRowsMismatch(load);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));

    QCOMPARE(load.firstRows.size(), 2000);
    QVERIFY(load.settled.contains(QStringLiteral("file_00000.dat")));
    QVERIFY(load.settled.contains(QStringLiteral("file_01999.dat")));
}

void TestListingEdge::hiddenAndSystemNamesMatchTheFirstRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 2000));
    QDir dir(folder.path());

    QString hiddenName;
    QVERIFY(writeOne(dir.filePath(QStringLiteral("ordinary.txt"))));
#if defined(Q_OS_WIN)
    hiddenName = QStringLiteral("hidden by attribute.txt");
    QVERIFY(writeOne(dir.filePath(hiddenName)));
    QVERIFY2(addWindowsAttribute(dir.filePath(hiddenName), FILE_ATTRIBUTE_HIDDEN),
             qPrintable(hiddenName));
#else
    // A leading dot is what makes an entry hidden on Unix.
    hiddenName = QStringLiteral(".hidden by dot.txt");
    QVERIFY(writeOne(dir.filePath(hiddenName)));
#endif
    // The System attribute is not the Hidden one: Windows lists a system entry
    // whether or not hidden entries are shown, and both passes must agree.
    const QString systemName = QStringLiteral("system by attribute.txt");
#if defined(Q_OS_WIN)
    QVERIFY(writeOne(dir.filePath(systemName)));
    QVERIFY2(addWindowsAttribute(dir.filePath(systemName), FILE_ATTRIBUTE_SYSTEM),
             qPrintable(systemName));
#endif

    // The backend is the reference for how many entries each filter keeps, so
    // the counts do not assume an attribute rule: they come from the listing.
    LocalBackend backend;
    VfsUri uri;
    uri.scheme = QStringLiteral("file");
    uri.path = folder.path();
    QVector<Entry> everything;
    QVector<Entry> visible;
    QString error;
    QVERIFY2(backend.list(uri, true, &everything, &error), qPrintable(error));
    QVERIFY2(backend.list(uri, false, &visible, &error), qPrintable(error));
    QVERIFY(everything.size() >= 2000);

    const LoadedNames all = loadFolder(folder.path(), true, everything.size());
    QString mismatch = firstRowsMismatch(all);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));
    QVERIFY2(all.settled.contains(hiddenName), qPrintable(hiddenName));

    const LoadedNames shown = loadFolder(folder.path(), false, visible.size());
    mismatch = firstRowsMismatch(shown);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));
    QVERIFY2(!shown.settled.contains(hiddenName), qPrintable(hiddenName));
    QVERIFY2(!shown.firstRows.contains(hiddenName), qPrintable(hiddenName));
#if defined(Q_OS_WIN)
    QCOMPARE(shown.settled.contains(systemName), shown.firstRows.contains(systemName));
#endif
}

void TestListingEdge::deepPathOperationsTakeEffect()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString deep = makeDeepFolder(root.path());
    QVERIFY(!deep.isEmpty());
    // Past MAX_PATH, which is where the ordinary Win32 path form stops.
    QVERIFY2(deep.size() > 259, qPrintable(QString::number(deep.size())));

    LocalBackend backend;
    VfsUri folderUri;
    folderUri.scheme = QStringLiteral("file");
    folderUri.path = deep;

    QString error;

    // Create a folder in the deep folder.
    QVERIFY2(backend.mkdir(folderUri, QStringLiteral("created"), &error), qPrintable(error));
    const QString createdPath = QDir(deep).filePath(QStringLiteral("created"));
    QVERIFY2(QFileInfo(createdPath).isDir(), qPrintable(createdPath));

    // Copy a file in, then rename it.
    const QString source = QDir(root.path()).filePath(QStringLiteral("source.txt"));
    QVERIFY(writeOne(source));
    VfsUri createdUri = folderUri;
    createdUri.path = createdPath;
    QVERIFY2(backend.put(createdUri, QStringLiteral("inside.txt"), source, &error),
             qPrintable(error));
    const QString insidePath = QDir(createdPath).filePath(QStringLiteral("inside.txt"));
    QVERIFY(QFile::exists(insidePath));

    VfsUri insideUri = folderUri;
    insideUri.path = insidePath;
    QVERIFY(writeOne(QDir(createdPath).filePath(QStringLiteral("taken.txt"))));
    QString renamedUri;
    QVERIFY2(backend.rename(insideUri, QStringLiteral("renamed.txt"), &renamedUri, &error),
             qPrintable(error));
    const QString renamedPath = QDir(createdPath).filePath(QStringLiteral("renamed.txt"));
    QVERIFY(!QFile::exists(insidePath));
    QVERIFY(QFile::exists(renamedPath));

    // A rename onto a name that is taken must fail, and say why.
    VfsUri renamedUriObject = folderUri;
    renamedUriObject.path = renamedPath;
    QString refusedUri;
    error.clear();
    QVERIFY(!backend.rename(renamedUriObject, QStringLiteral("taken.txt"), &refusedUri, &error));
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));

    // The application's own copy, then its move, both into the deep tree.
    error.clear();
    QStringList failed = FileOps::copyAll({source}, deep, false, &error);
    QVERIFY2(failed.isEmpty(), qPrintable(error));
    const QString copiedPath = QDir(deep).filePath(QStringLiteral("source.txt"));
    QVERIFY(QFile::exists(copiedPath));

    error.clear();
    failed = FileOps::copyAll({copiedPath}, createdPath, true, &error);
    QVERIFY2(failed.isEmpty(), qPrintable(error));
    QVERIFY(!QFile::exists(copiedPath));
    QVERIFY(QFile::exists(QDir(createdPath).filePath(QStringLiteral("source.txt"))));

    // A delete that cannot work must say why, not fail quietly.
    VfsUri absentUri = folderUri;
    absentUri.path = QDir(deep).filePath(QStringLiteral("not there"));
    error.clear();
    QVERIFY(!backend.remove(absentUri, false, &error));
    QVERIFY2(!error.isEmpty(), "a failing delete on a deep path must say why");

    // Delete the whole folder, its contents included.
    error.clear();
    QVERIFY2(backend.remove(createdUri, true, &error), qPrintable(error));
    QVERIFY(!QFileInfo::exists(createdPath));

    // The watcher must report a change made in the deep folder.
    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::folderChanged);
    watcher.setFolder(deep);
    QCOMPARE(watcher.folder(), deep);

    const QString watchedPath = QDir(deep).filePath(QStringLiteral("watched.txt"));
    QVERIFY(writeOne(watchedPath));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1, 15000);
    QVERIFY(QFile::exists(watchedPath));
    QCOMPARE(changed.first().first().toString(), deep);
}

void TestListingEdge::smallFolderDoesNotSendProvisionalRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 5));

    DirModel model;
    QSignalSpy provisional(&model, &DirModel::provisionalLoaded);
    QSignalSpy loaded(&model, &DirModel::loaded);
    model.setUri(localUri(folder.path()));
    QTRY_VERIFY_WITH_TIMEOUT(loaded.count() >= 2 && model.rowCount() == 5, 10000);
    QTest::qWait(150);

    // A normal folder lists at once; a provisional paint would only flash and
    // reset the view.
    QCOMPARE(provisional.count(), 0);
    QCOMPARE(model.rowCount(), 5);
    QVERIFY(!model.isProvisional());
}

void TestListingEdge::switchingFolderDuringProvisionalDropsTheOldNames()
{
    QTemporaryDir big;
    QTemporaryDir small;
    QVERIFY(big.isValid());
    QVERIFY(small.isValid());
    QVERIFY(createManyFiles(big.path(), 5000));
    QVERIFY(writeOne(QDir(small.path()).filePath(QStringLiteral("only.txt"))));

    DirModel model;
    model.setUri(localUri(big.path()));
    // Leave before the big folder has reported anything.
    model.setUri(localUri(small.path()));

    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 1, 30000);
    QTest::qWait(300);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.index(0, 0).data(Qt::DisplayRole).toString(), QStringLiteral("only.txt"));
    QVERIFY(!model.isProvisional());
    QVERIFY(model.lastError().isEmpty());
}

void TestListingEdge::refreshAfterDeleteDropsTheRemovedRow()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 3000));

    DirModel model;
    QSignalSpy loaded(&model, &DirModel::loaded);
    model.setUri(localUri(folder.path()));
    QTRY_VERIFY_WITH_TIMEOUT(loaded.count() >= 2 && model.rowCount() == 3000, 60000);

    const QString removed = QStringLiteral("file_02000.dat");
    QVERIFY(QFile::remove(QDir(folder.path()).filePath(removed)));
    model.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 2999, 60000);

    // No row from the scan that ran before the delete may survive the reload.
    for (int row = 0; row < model.rowCount(); ++row)
        QVERIFY(model.index(row, 0).data(Qt::DisplayRole).toString() != removed);
}

void TestListingEdge::symlinkLoopsDoNotHangListing()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());
    QVERIFY(writeOne(dir.filePath(QStringLiteral("real.txt"))));
    if (!QFile::link(dir.filePath(QStringLiteral(".")), dir.filePath(QStringLiteral("self")))
        || !QFile::link(dir.filePath(QStringLiteral("..")), dir.filePath(QStringLiteral("up")))) {
        QSKIP("this machine cannot make symbolic links");
    }
    if (!QFileInfo(dir.filePath(QStringLiteral("self"))).isSymLink())
        QSKIP("this platform makes shortcuts instead of symbolic links");

    DirModel model;
    model.setUri(localUri(folder.path()));
    // A listing is not recursive, so a link back to its own folder is one row,
    // never a walk: this must settle, not hang.
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);
    const DirModel::EntryCounts counts = model.visibleCounts();
    QCOMPARE(counts.symlinks, 2);
    QCOMPARE(counts.files, 1);
}

void TestListingEdge::veryLongNameIsListed()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    // 180 characters plus the suffix: well inside the 255-byte limit of every
    // supported filesystem and inside a Windows path with the temporary folder.
    const QString name = QString(180, QLatin1Char('n')) + QStringLiteral(".txt");
    QVERIFY(writeOne(QDir(folder.path()).filePath(name)));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 1, 10000);
    QCOMPARE(model.index(0, 0).data(Qt::DisplayRole).toString(), name);

    model.setFilter(name.left(50));
    QCOMPARE(model.rowCount(), 1);
    model.setSort(SortState::TypeColumn, Qt::AscendingOrder);
    QCOMPARE(model.rowCount(), 1);
}

void TestListingEdge::refreshIntoAnUnreadableFolderClearsTheRows()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 3000));

    DirModel model;
    QSignalSpy loaded(&model, &DirModel::loaded);
    model.setUri(localUri(folder.path()));
    QTRY_VERIFY_WITH_TIMEOUT(loaded.count() >= 2 && model.rowCount() == 3000, 60000);

    ReadDenial denial(folder.path());
    QVERIFY2(denial.deny(), "the test could not take read access away from the folder");
    const bool readable
        = !QDir(folder.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
#if defined(Q_OS_WIN)
    QVERIFY2(!readable,
             qPrintable(QStringLiteral("the folder is still readable, so the refusal cannot be "
                                       "seen; %1; %2")
                            .arg(denial.lastCommand(), denial.probe())));
#else
    if (readable) {
        QVERIFY(denial.allow());
        QSKIP("this filesystem ignores the mode bits, so an unreadable folder cannot be made");
    }
#endif

    // The rows are on screen; the reload must report the failure and drop them
    // rather than leave a stale listing of a folder that cannot be read.
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(failed.count() >= 1, 30000);
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 0, 10000);
    QVERIFY(!model.lastError().isEmpty());
    QVERIFY(!model.isProvisional());

    QVERIFY(denial.allow());
}

void TestListingEdge::folderThatCannotBeReadIsReported()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString locked = folder.path() + QStringLiteral("/locked");
    QVERIFY(QDir().mkpath(locked));
    QVERIFY(writeOne(locked + QStringLiteral("/inside.txt")));

    ReadDenial denial(locked);
    QVERIFY2(denial.deny(), "the test could not take read access away from the folder");

    // A user who can read the folder anyway (root on Unix) cannot show the
    // refusal; on Windows the deny is for every user, so it must take effect.
    const bool readable = !QDir(locked).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
#if defined(Q_OS_WIN)
    QVERIFY2(!readable,
             qPrintable(QStringLiteral("the folder is still readable, so the refusal cannot be "
                                       "seen; %1; %2")
                            .arg(denial.lastCommand(), denial.probe())));
#else
    if (readable) {
        QVERIFY(denial.allow());
        QSKIP("this user can read a folder with no read bits (root), so the refusal cannot be seen");
    }
#endif

    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    QSignalSpy firstRows(&model, &DirModel::provisionalLoaded);
    model.setUri(localUri(locked));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);

    // An empty listing would look like an empty folder. The error has to be the
    // one the full listing gives, and the early rows must not appear at all.
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(firstRows.count(), 0);
    QVERIFY(!model.isProvisional());
    const QString error = model.lastError();
    QVERIFY2(error.contains(QDir::fromNativeSeparators(locked)), qPrintable(error));
    QVERIFY2(error.contains(QStringLiteral("cannot be read")), qPrintable(error));

    QVERIFY(denial.allow());
}

// The names painted before the metadata and the settled rows come from the same
// place. When the early pass was a second directory read with its own decoding,
// a large folder holding a name that is not valid UTF-8 painted the replacement
// character and then changed the row to its escaped form, so the first rows did
// not match the finished listing.
void TestListingEdge::largeFolderWithARawNameMatchesTheFirstRows()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 2000));

    const QByteArray raw = QFile::encodeName(folder.path()) + "/raw-\xff.txt";
    const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd >= 0)
        ::close(fd);
    const int created = (fd >= 0) ? 1 : 0;

    const LoadedNames load = loadFolder(folder.path(), true, 2000 + created);
    if (created)
        ::unlink(raw.constData());
    const QString mismatch = firstRowsMismatch(load);
    QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));
    if (created)
        QVERIFY(load.firstRows.contains(QStringLiteral("raw-\\xFF.txt")));
#endif
}

// A filename is a byte string on Unix, and not every byte string is UTF-8. Qt's
// own directory listing drops such a name, so `ls` shows a file the window
// never did. The rows are compared with a raw readdir count, because that is
// the ground truth and Qt is the code under test.
void TestListingEdge::namesThatAreNotUtf8StillAppear()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(writeOne(folder.path() + QStringLiteral("/plain.txt")));

    QByteArray first;
    QByteArray second;
#if defined(Q_OS_UNIX)
    // Two names that are legal files and not legal UTF-8, differing only in the
    // byte no UTF-8 decoder accepts.
    first = QFile::encodeName(folder.path()) + "/not-utf8-\xff.txt";
    second = QFile::encodeName(folder.path()) + "/not-utf8-\xfe.txt";
    for (const QByteArray &raw : {first, second}) {
        const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd >= 0)
            ::close(fd);
    }
#endif

    // Ground truth: the directory counts itself.
    int expected = 0;
#if defined(Q_OS_UNIX)
    if (DIR *handle = ::opendir(QFile::encodeName(folder.path()).constData())) {
        while (const dirent *item = ::readdir(handle)) {
            if (qstrcmp(item->d_name, ".") != 0 && qstrcmp(item->d_name, "..") != 0)
                ++expected;
        }
        ::closedir(handle);
    }
#else
    expected = int(QDir(folder.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size());
#endif
    QVERIFY(expected >= 1);

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), expected, 10000);
    QCOMPARE(names(model).size(), expected);

#if defined(Q_OS_UNIX)
    // The filesystem may refuse such a name (some do); whatever it accepted has
    // to be listed, under the replacement character a QString can hold.
    int created = 0;
    for (const QByteArray &raw : {first, second}) {
        if (::access(raw.constData(), F_OK) == 0)
            ++created;
    }
    if (created > 0) {
        // The two names differ only in bytes no UTF-8 decoder accepts. A lossy
        // display would show one row twice; each row now has its own escaped
        // name, and the exact bytes behind it.
        const QStringList listed = names(model);
        QCOMPARE(listed.count(QStringLiteral("not-utf8-\\xFF.txt")),
                 ::access(first.constData(), F_OK) == 0 ? 1 : 0);
        QCOMPARE(listed.count(QStringLiteral("not-utf8-\\xFE.txt")),
                 ::access(second.constData(), F_OK) == 0 ? 1 : 0);
        QVERIFY(!listed.contains(QFile::decodeName("not-utf8-\xff.txt")));

        for (const QByteArray &raw : {first, second}) {
            if (::access(raw.constData(), F_OK) != 0)
                continue;
            const QByteArray leaf = raw.mid(raw.lastIndexOf('/') + 1);
            bool found = false;
            for (int row = 0; row < model.rowCount(); ++row) {
                const Entry entry = model.entriesForRows({row}).value(0);
                if (entry.rawName != leaf)
                    continue;
                found = true;
                QCOMPARE(entry.name, RawName::display(leaf));
                const QByteArray reachable
                    = RawName::path(QFile::encodeName(folder.path()), entry.rawName);
                QVERIFY(::access(reachable.constData(), F_OK) == 0);
            }
            QVERIFY(found);
        }
    }

    // Qt cannot name these files, so it cannot remove them either; take them
    // out by their raw bytes or the temporary folder is left behind.
    for (const QByteArray &raw : {first, second})
        ::unlink(raw.constData());
#endif
}

// A caller that only needs names and kinds (a parent-folder name check, a
// folder upload, a recursive batch property change) must not pay one stat per
// entry. The local name-only listing takes the kind from d_type on Unix and
// leaves hasSize false, which is the observable proof that no size or date was
// read. The large folder also holds a name that is not valid UTF-8, so the fast
// path has to keep its exact bytes, its kind and a path that opens it.
void TestListingEdge::namesOnlyListingOfALargeFolderSkipsMetadata()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QDir dir(folder.path());

    const QByteArray rawLeaf = QByteArrayLiteral("raw-\xff.txt");
    QByteArray rawPath;
    bool rawCreated = false;
#if defined(Q_OS_UNIX)
    rawPath = QFile::encodeName(folder.path()) + '/' + rawLeaf;
    const int fd = ::open(rawPath.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(fd, "x", 1), 1);
    ::close(fd);
    rawCreated = true;
#endif

    const int count = 20000;
    QVERIFY(createManyFiles(folder.path(), count));
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(writeOne(dir.filePath(QStringLiteral(".hidden"))));

    bool dirLink = false;
    bool danglingLink = false;
#if defined(Q_OS_UNIX)
    dirLink = QFile::link(dir.filePath(QStringLiteral("sub")),
                          dir.filePath(QStringLiteral("dirlink")));
    danglingLink = QFile::link(dir.filePath(QStringLiteral("missing")),
                               dir.filePath(QStringLiteral("dangling")));
#endif

    // On Unix a leading dot is the hidden rule; on Windows a dot name is an
    // ordinary entry unless the hidden attribute is set, and writeOne() does
    // not set it.
#if defined(Q_OS_UNIX)
    const bool dotFileIsHidden = true;
#else
    const bool dotFileIsHidden = false;
#endif
    const int expected = count + 1 + (rawCreated ? 1 : 0) + (dirLink ? 1 : 0)
        + (danglingLink ? 1 : 0) + (dotFileIsHidden ? 0 : 1);

    QVector<Entry> entries;
    QString error;
    QVERIFY2(Vfs::instance().listNames(localUri(folder.path()), false, &entries, &error),
             qPrintable(error));
    QCOMPARE(entries.size(), expected);

    bool sawNormal = false;
    bool sawDir = false;
    bool sawRaw = false;
    bool sawDirLink = false;
    bool sawDangling = false;
    QSet<QString> names;
    for (const Entry &entry : entries) {
        names.insert(entry.name);
        // No size or date was read: that is what the name-only listing promises.
        QVERIFY2(!entry.hasSize, qPrintable(entry.name));
        QCOMPARE(entry.size, qint64(0));
        QVERIFY(!entry.modified.isValid());
        if (entry.name == QLatin1String("file_00000.dat")) {
            sawNormal = true;
            QVERIFY(!entry.isDir && !entry.isSymLink && !entry.unreadable);
        } else if (entry.name == QLatin1String("sub")) {
            sawDir = true;
            QVERIFY(entry.isDir && !entry.isSymLink && !entry.unreadable);
        } else if (entry.name == QLatin1String("dirlink")) {
            sawDirLink = true;
            QVERIFY(entry.isSymLink && entry.isDir && !entry.unreadable);
        } else if (entry.name == QLatin1String("dangling")) {
            sawDangling = true;
            QVERIFY(entry.isSymLink && !entry.isDir && entry.unreadable);
        }
#if defined(Q_OS_UNIX)
        if (entry.rawName == rawLeaf) {
            sawRaw = true;
            QCOMPARE(entry.name, RawName::display(rawLeaf));
            QVERIFY(!entry.isDir && !entry.isSymLink && !entry.unreadable);
            const QByteArray reachable = RawName::path(QFile::encodeName(folder.path()), rawLeaf);
            QVERIFY2(::access(reachable.constData(), F_OK) == 0,
                     "the name-only listing does not lead to the real file");
        }
#endif
    }
    QCOMPARE(names.size(), expected);
#if defined(Q_OS_UNIX)
    QVERIFY(!names.contains(QStringLiteral(".hidden")));
#else
    QVERIFY(names.contains(QStringLiteral(".hidden")));
#endif
    QVERIFY(sawNormal);
    QVERIFY(sawDir);
    if (rawCreated)
        QVERIFY2(sawRaw, "the name-only listing dropped the name that is not valid UTF-8");
    if (dirLink)
        QVERIFY(sawDirLink);
    if (danglingLink)
        QVERIFY(sawDangling);

    // Hidden entries follow the same rule, and still carry no metadata.
    QVector<Entry> withHidden;
    QVERIFY2(Vfs::instance().listNames(localUri(folder.path()), true, &withHidden, &error),
             qPrintable(error));
#if defined(Q_OS_UNIX)
    QCOMPARE(withHidden.size(), expected + 1);
#else
    // A dot name is not hidden on Windows, so the toggle adds no row.
    QCOMPARE(withHidden.size(), expected);
#endif
    bool sawHidden = false;
    for (const Entry &entry : withHidden) {
        QVERIFY(!entry.hasSize);
        if (entry.name == QLatin1String(".hidden")) {
            sawHidden = true;
            QVERIFY(!entry.isDir);
        }
    }
    QVERIFY(sawHidden);

    // The full listing still reads sizes and dates for the same folder.
    QVector<Entry> full;
    QVERIFY2(Vfs::instance().list(localUri(folder.path()), false, &full, &error),
             qPrintable(error));
    QCOMPARE(full.size(), expected);
    for (const Entry &entry : full) {
        if (entry.name == QLatin1String("file_00000.dat")) {
            QVERIFY(entry.hasSize);
            QCOMPARE(entry.size, qint64(1));
            QVERIFY(entry.modified.isValid());
        }
    }

#if defined(Q_OS_UNIX)
    ::unlink(rawPath.constData());
#endif
}

// Flat View is a recursion over the same folders, so it must keep the names
// that are not valid UTF-8 too. The row shows the escaped name and carries the
// relative bytes that open the real file.
void TestListingEdge::flatViewListsNamesThatAreNotUtf8()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray root = QFile::encodeName(folder.path());
    QCOMPARE(::mkdir((root + "/sub").constData(), 0755), 0);
    QVERIFY(writeOne(folder.path() + QStringLiteral("/plain.txt")));
    const QByteArray rawPath = root + QByteArrayLiteral("/sub/raw-\xff.txt");
    const int fd = ::open(rawPath.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    ::close(fd);

    DirModel model;
    model.setUri(localUri(folder.path()));
    model.setFlat(true);
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);

    bool found = false;
    for (int row = 0; row < model.rowCount(); ++row) {
        const Entry entry = model.entriesForRows({row}).value(0);
        QCOMPARE(model.index(row, 0).data(Qt::DisplayRole).toString(), entry.name);
        if (entry.name != QStringLiteral("sub/raw-\\xFF.txt"))
            continue;
        found = true;
        QCOMPARE(entry.rawName, QByteArrayLiteral("sub/raw-\xff.txt"));
        const QByteArray openable = RawName::path(root, entry.rawName);
        QVERIFY2(::access(openable.constData(), F_OK) == 0,
                 "the Flat View row does not lead to the real file");
    }
    QVERIFY2(found, "Flat View dropped the name that is not valid UTF-8");

    ::unlink(rawPath.constData());
#endif
}

// A name with no QString form can still be given one. After the byte-exact
// rename the listing holds an ordinary entry, so copy, preview and the trash
// can reach the file again; before it, they could not.
void TestListingEdge::undecodableNameCanBecomeAnOrdinaryName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray target = QFile::encodeName(folder.path()) + "/old-\xff.txt";
    const int fd = ::open(target.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QCOMPARE(::write(fd, "x", 1), 1);
    ::close(fd);

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 1, 10000);

    const Entry before = model.entriesForRows({0}).value(0);
    QVERIFY(!before.rawName.isEmpty());
    QCOMPARE(before.name, QStringLiteral("old-\\xFF.txt"));

    QByteArray renamed;
    QString error;
    QVERIFY2(RawName::rename(RawName::path(QFile::encodeName(folder.path()), before.rawName),
                             QStringLiteral("usable.txt"), &renamed, &error),
             qPrintable(error));

    QSignalSpy loaded(&model, &DirModel::loaded);
    model.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(loaded.count(), 1, 10000);

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.index(0, 0).data(Qt::DisplayRole).toString(), QStringLiteral("usable.txt"));
    QVERIFY(model.entriesForRows({0}).value(0).rawName.isEmpty());
    QVERIFY(QFileInfo(folder.path() + QStringLiteral("/usable.txt")).isFile());
    QVERIFY(!QFileInfo::exists(QString::fromLocal8Bit(target)));
#endif
}

// A rename that only changes case is a rename, not a collision. On a
// case-insensitive volume (macOS, Windows) the target name already resolves to
// the source file, and refusing it left the user unable to change the case.
void TestListingEdge::caseOnlyRenameIsNotACollision()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString oldPath = folder.path() + QStringLiteral("/MixedCase.txt");
    QVERIFY(writeOne(oldPath));

    QString newUri;
    QString error;
    QVERIFY2(Vfs::instance().rename(QUrl::fromLocalFile(oldPath).toString(),
                                    QStringLiteral("mixedcase.txt"), &newUri, &error),
             qPrintable(error));
    const QString newPath = Vfs::localPathOf(newUri);
    QCOMPARE(QFileInfo(newPath).fileName(), QStringLiteral("mixedcase.txt"));
    QCOMPARE(QDir(folder.path()).entryList(QDir::Files | QDir::NoDotAndDotDot),
             QStringList{QStringLiteral("mixedcase.txt")});

    // A different file that is already there is still a collision.
    QVERIFY(writeOne(folder.path() + QStringLiteral("/other.txt")));
    QVERIFY(!Vfs::instance().rename(QUrl::fromLocalFile(newPath).toString(),
                                    QStringLiteral("other.txt"), &newUri, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(QFileInfo(newPath).exists());
    QVERIFY(QFileInfo(folder.path() + QStringLiteral("/other.txt")).exists());
}

// A folder that exists but whose absolute path is longer than PATH_MAX cannot
// be opened by the kernel. The app used to report it as missing, which is the
// one thing it is not.
void TestListingEdge::pathLongerThanTheSystemLimitIsReported()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows opens a path past MAX_PATH through the extended-length form");
#else
    DeepTree tree;
    QVERIFY(tree.root.isValid());
    const QByteArray root = QFile::encodeName(tree.root.path());
    QCOMPARE(::chdir(root.constData()), 0);
    QByteArray absolute = root;
    for (int i = 0; i < 25; ++i) {
        const QByteArray name(200, char('a' + i));
        QCOMPARE(::mkdir(name.constData(), 0755), 0);
        QCOMPARE(::chdir(name.constData()), 0);
        tree.levels.append(name);
        absolute += '/' + name;
    }
    tree.absolute = QString::fromLocal8Bit(absolute);
    QVERIFY2(tree.absolute.size() > 4096, qPrintable(QString::number(tree.absolute.size())));

    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.setUri(localUri(tree.absolute));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
    QCOMPARE(model.rowCount(), 0);
    QVERIFY2(model.lastError().contains(QStringLiteral("too long")),
             qPrintable(model.lastError()));
#endif
}

// A scan for a folder the window has left must stop before it lists anything
// and must not deliver rows or an error for the old folder. The token set by
// the model before a newer scan is queued is what the worker checks.
void TestListingEdge::staleScanTokenStopsBeforeListing()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(writeOne(folder.path() + QStringLiteral("/a.txt")));

    DirWorker worker;
    QSignalSpy scanned(&worker, &DirWorker::scanned);
    QSignalSpy failed(&worker, &DirWorker::failed);
    QSignalSpy provisional(&worker, &DirWorker::provisional);

    worker.setCurrentToken(2);
    worker.scan(localUri(folder.path()), 1, true, false, true);
    QCOMPARE(scanned.count(), 0);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(provisional.count(), 0);

    worker.setCurrentToken(3);
    worker.scan(localUri(folder.path()), 3, true, false, true);
    QCOMPARE(scanned.count(), 1);
    QCOMPARE(scanned.first().at(1).toULongLong(), quint64(3));
    QCOMPARE(failed.count(), 0);
}

QTEST_GUILESS_MAIN(TestListingEdge)
#include "test_listingedge.moc"
