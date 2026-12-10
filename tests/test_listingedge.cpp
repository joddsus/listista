#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "dirmodel.h"
#include "sortstate.h"
#include "vfs.h"
#include "vfs_local.h"

// The listing path is where a file manager meets the filesystem, so this suite
// feeds it the things that break naive code: a very large folder, names with
// Unicode and shell-special characters, a missing folder, one that cannot be
// read, and links that point at files, at folders and at nothing.
namespace {

QString localUri(const QString &path)
{
    return QUrl::fromLocalFile(path).toString();
}

bool writeOne(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("x") == 1;
}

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
    void smallFolderDoesNotSendProvisionalRows();
    void switchingFolderDuringProvisionalDropsTheOldNames();
    void refreshAfterDeleteDropsTheRemovedRow();
    void symlinkLoopsDoNotHangListing();
    void veryLongNameIsListed();
    void refreshIntoAnUnreadableFolderClearsTheRows();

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

void TestListingEdge::folderThatCannotBeReadIsReported()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows does not let a test remove every permission bit from a folder");
#endif
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString locked = folder.path() + QStringLiteral("/locked");
    QVERIFY(QDir().mkpath(locked));
    QVERIFY(writeOne(locked + QStringLiteral("/inside.txt")));
    // No bits at all: ReadOwner would still let the owner list it.
    QVERIFY(QFile::setPermissions(locked, QFileDevice::Permissions()));

    // root reads a folder whatever the mode says, so probe before asserting.
    const bool readable = !QDir(locked).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
    if (readable) {
        QVERIFY(QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                 | QFileDevice::ExeOwner));
        QSKIP("this user can read a folder with no read bits (root), so the refusal cannot be seen");
    }

    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.setUri(localUri(locked));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
    const bool reported = model.rowCount() == 0 && !model.lastError().isEmpty();
    QVERIFY(QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                             | QFileDevice::ExeOwner));
    QVERIFY2(reported, "an unreadable folder must report an error, not an empty listing");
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

// A folder of N empty files with zero-padded names, so both the numeric name
// order and the count are unambiguous.
bool createManyFiles(const QString &path, int count)
{
    QDir dir(path);
    for (int i = 0; i < count; ++i) {
        const QString name = QStringLiteral("file_%1.dat").arg(i, 5, 10, QLatin1Char('0'));
        if (!writeOne(dir.filePath(name)))
            return false;
    }
    return true;
}

} // namespace

void TestListingEdge::largeFolderShowsNamesBeforeTheFullListing()
{
#if !defined(Q_OS_UNIX)
    QSKIP("this platform has no cheap readdir pass, so it sends no provisional rows");
#endif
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
#if !defined(Q_OS_UNIX)
    QSKIP("Windows does not let a test remove every permission bit from a folder");
#endif
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createManyFiles(folder.path(), 3000));

    DirModel model;
    QSignalSpy loaded(&model, &DirModel::loaded);
    model.setUri(localUri(folder.path()));
    QTRY_VERIFY_WITH_TIMEOUT(loaded.count() >= 2 && model.rowCount() == 3000, 60000);

    // No bits at all: ReadOwner would still let the owner list it.
    QVERIFY(QFile::setPermissions(folder.path(), QFileDevice::Permissions()));
    const bool readable
        = !QDir(folder.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
    if (readable) {
        QVERIFY(QFile::setPermissions(folder.path(), QFileDevice::ReadOwner
                                                      | QFileDevice::WriteOwner
                                                      | QFileDevice::ExeOwner));
        QSKIP("this filesystem ignores the mode bits, so an unreadable folder cannot be made");
    }

    // The rows are on screen; the reload must report the failure and drop them
    // rather than leave a stale listing of a folder that cannot be read.
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(failed.count() >= 1, 30000);
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 0, 10000);
    QVERIFY(!model.lastError().isEmpty());
    QVERIFY(!model.isProvisional());

    QVERIFY(QFile::setPermissions(folder.path(), QFileDevice::ReadOwner
                                                  | QFileDevice::WriteOwner
                                                  | QFileDevice::ExeOwner));
}

QTEST_GUILESS_MAIN(TestListingEdge)
#include "test_listingedge.moc"
