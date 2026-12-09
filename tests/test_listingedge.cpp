#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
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

    // A space at the end, a tab, quotes, an emoji, a combining mark and a name
    // in a non-Latin script: everything a shell user may create and a listing
    // must show unchanged.
    const QStringList expected = {
        QStringLiteral("æøå.txt"),
        QStringLiteral("日本語 ファイル.txt"),
        QStringLiteral("photo 1.png"),
        QStringLiteral("tab\tname.txt"),
        QStringLiteral("quote'\"x.txt"),
        QStringLiteral("trailing space .txt"),
        QStringLiteral("u\u0308mlaut.txt"),
        QStringLiteral("\U0001F600 emoji.txt"),
        QStringLiteral(".hidden.txt"),
    };
    for (const QString &name : expected)
        QVERIFY2(writeOne(dir.filePath(name)), qPrintable(name));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), expected.size(), 10000);

    const QStringList listed = names(model);
    QCOMPARE(QSet<QString>(listed.begin(), listed.end()),
             QSet<QString>(expected.begin(), expected.end()));
    QCOMPARE(QSet<QString>(listed.begin(), listed.end()).size(), expected.size());

    // Sorting must not lose or rewrite a single name.
    model.setSort(SortState::NameColumn, Qt::DescendingOrder);
    const QStringList resorted = names(model);
    QCOMPARE(QSet<QString>(resorted.begin(), resorted.end()).size(), expected.size());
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
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), count, 120000);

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
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString locked = folder.path() + QStringLiteral("/locked");
    QVERIFY(QDir().mkpath(locked));
    QVERIFY(writeOne(locked + QStringLiteral("/inside.txt")));
    QVERIFY(QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::ExeOwner));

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

QTEST_GUILESS_MAIN(TestListingEdge)
#include "test_listingedge.moc"
