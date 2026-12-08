#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "folderviews.h"
#include "mainwindow.h"
#include "millercolumnsview.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_local.h"
#include "testplatform.h"

namespace {

bool writeFile(const QString &path, int bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const bool written = file.write(QByteArray(bytes, 'x')) == bytes;
    file.close();
    return written;
}

// One folder, one regular file, one working symlink, one dangling symlink
// (whose target stat fails) and one hidden regular file. The dangling link is
// the deterministic local entry whose metadata a real stat cannot obtain.
bool seedSource(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/folder"))
        && writeFile(root + QStringLiteral("/file.txt"), 10)
        && QFile::link(root + QStringLiteral("/file.txt"), root + QStringLiteral("/link.txt"))
        && QFile::link(root + QStringLiteral("/missing-target"),
                       root + QStringLiteral("/broken.lnk"))
        && writeFile(root + QStringLiteral("/.hidden.txt"), 5);
}

bool seedDest(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/other"))
        && writeFile(root + QStringLiteral("/dest.txt"), 20)
        && QFile::link(root + QStringLiteral("/dest.txt"),
                       root + QStringLiteral("/dest-link.txt"));
}

// The first five status segments are the summary; selection, sort, read-only
// and free-space that follow are not part of this assertion.
QString summary(const QString &statusText)
{
    return statusText.section(QStringLiteral("  ·  "), 0, 4);
}

} // namespace

// The footer of each real panel, after its actual asynchronous scan. These
// assertions use the text a person reads, not just a count field.
class TestStatusCounts : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void summaryCountsTheVisibleListingKinds();
    void filterHiddenViewModeAndPanelFocusRefreshTheSummary();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestStatusCounts::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));
    if (!TestPlatform::canCreateSymlinks(m_sourceFolder.path()))
        QSKIP("This machine cannot make symbolic links; the counts this suite checks "
              "are about links, so there is nothing honest to count here.");
    QVERIFY(QFileInfo(m_sourceFolder.path() + QStringLiteral("/link.txt")).isSymLink());
    QVERIFY(QFileInfo(m_sourceFolder.path() + QStringLiteral("/broken.lnk")).isSymLink());
    QVERIFY(!QFileInfo(m_sourceFolder.path() + QStringLiteral("/broken.lnk")).exists());

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("StatusCountsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestStatusCounts::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestStatusCounts::summaryCountsTheVisibleListingKinds()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 3, 10000);

    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry"),
        10000);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(dest->statusText()),
        QStringLiteral("3 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  0 unreadable entries"),
        10000);

    // The hidden file is still absent, and the dangling link did not hide or
    // remove the other rows.
    QCOMPARE(source->model()->indexOf(QStringLiteral(".hidden.txt")), -1);
    QVERIFY(source->model()->indexOf(QStringLiteral("broken.lnk")) >= 0);
    const DirModel::EntryCounts counts = source->model()->visibleCounts();
    QCOMPARE(counts.total, 4);
    QCOMPARE(counts.folders, 1);
    QCOMPARE(counts.files, 1);
    QCOMPARE(counts.symlinks, 1);
    QCOMPARE(counts.unreadable, 1);

    // The real refresh path produces the same visible summary.
    source->model()->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry"),
        10000);
    window.close();
}

void TestStatusCounts::filterHiddenViewModeAndPanelFocusRefreshTheSummary()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 3, 10000);

    source->setFilter(QStringLiteral("txt"));
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("2 items  ·  0 folders  ·  1 file  ·  1 symlink  ·  0 unreadable entries"),
        10000);

    source->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry"),
        10000);

    // The same command the View menu runs toggles hidden files for both panels.
    window.setActivePanel(source);
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.toggleHidden"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 5, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"),
        10000);
    QTRY_VERIFY(source->statusText().startsWith(
        QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry")));

    // Each grid is the same listing, so the summary must not change.
    for (FolderViews::Mode mode : {FolderViews::Mode::Icons,
                                   FolderViews::Mode::LargeIcons,
                                   FolderViews::Mode::Thumbnails}) {
        source->setViewMode(mode);
        QCOMPARE(summary(source->statusText()),
                 QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"));
    }

    // A sort reorders the rows and updates the footer's sort indicator; the
    // split summary must stay on the same visible listing.
    source->setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    QTRY_VERIFY(source->statusText().contains(QStringLiteral("↓")));
    QCOMPARE(summary(source->statusText()),
             QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"));

    // Flat View is the recursive listing of the same folder; the split summary
    // follows it too, including the dangling link.
    source->setFlatView(true);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"),
        10000);
    source->setFlatView(false);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 5, 10000);

    // Miller reports its rightmost visible column, and the same filter and
    // hidden setting reach those column models too.
    source->setViewMode(FolderViews::Mode::Miller);
    QTRY_COMPARE_WITH_TIMEOUT(source->millerColumnsView()->visibleRowCount(), 5, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"),
        10000);

    source->setFilter(QStringLiteral("txt"));
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("3 items  ·  0 folders  ·  2 files  ·  1 symlink  ·  0 unreadable entries"),
        10000);

    // An empty rightmost column must still refresh the footer. The loaded
    // signal used to be suppressed for zero rows, leaving the old counts on
    // screen after a filter with no matches.
    source->setFilter(QStringLiteral("no-such-entry"));
    QTRY_COMPARE_WITH_TIMEOUT(source->millerColumnsView()->visibleRowCount(), 0, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("0 items  ·  0 folders  ·  0 files  ·  0 symlinks  ·  0 unreadable entries"),
        10000);

    source->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(source->statusText()),
        QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"),
        10000);

    // Focusing the other panel refreshes both summaries; each panel keeps its
    // own folder and numbers.
    window.setActivePanel(dest);
    QCOMPARE(window.activePanel(), dest);
    QTRY_COMPARE_WITH_TIMEOUT(
        summary(dest->statusText()),
        QStringLiteral("3 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  0 unreadable entries"),
        10000);
    QCOMPARE(summary(source->statusText()),
             QStringLiteral("5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1 unreadable entry"));
    window.close();
}

QTEST_MAIN(TestStatusCounts)
#include "test_statuscounts.moc"
