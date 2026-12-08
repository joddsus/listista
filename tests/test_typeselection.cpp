#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QItemSelectionModel>
#include <QSettings>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "testplatform.h"
#include "entry.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "typeselection.h"
#include "vfs.h"
#include "vfs_local.h"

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

// Two plain text files (one upper case), two compressed TARs, one plain
// compressed stream, one extensionless file, a folder that looks like a text
// file and a link that looks like one.
bool seedSource(const QString &root)
{
    return writeFile(root + QStringLiteral("/a.txt"), 10)
        && writeFile(root + QStringLiteral("/B.TXT"), 10)
        && writeFile(root + QStringLiteral("/c.tar.gz"), 5)
        && writeFile(root + QStringLiteral("/d.tar.gz"), 5)
        && writeFile(root + QStringLiteral("/e.gz"), 5)
        && writeFile(root + QStringLiteral("/notes"), 5)
        && QDir().mkpath(root + QStringLiteral("/folder.txt"))
        && QFile::link(root + QStringLiteral("/a.txt"), root + QStringLiteral("/link.txt"));
}

bool seedDest(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/other"))
        && writeFile(root + QStringLiteral("/other/one.txt"), 10);
}

QStringList folderNames(const QString &path)
{
    return QDir(path).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot,
                                QDir::Name);
}

void selectOnly(Panel *panel, const QString &name)
{
    DirModel *model = panel->model();
    const int row = model->indexOf(name);
    Q_ASSERT(row >= 0);
    panel->view()->selectionModel()->setCurrentIndex(model->index(row, 0),
                                                     QItemSelectionModel::ClearAndSelect);
}

} // namespace

// "Select files of same type" is extension matching, not MIME detection: a
// compressed TAR is one type, a plain compressed stream is another, folders
// and links never join, and the matched rows are the visible ones.
class TestTypeSelection : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void compoundSuffixesAreOneType();
    void ordinaryFilesOnly();
    void compoundSuffixSelectsOnlyTheTarGzFiles();
    void textMatchesCaseInsensitivelyAndSkipsLinksAndFolders();
    void filteredListUsesTheVisibleAnchor();
    void refusalsChangeNothing();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestTypeSelection::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TypeSelectionTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestTypeSelection::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestTypeSelection::compoundSuffixesAreOneType()
{
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("archive.tar.gz")),
             QStringLiteral(".tar.gz"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("ARCHIVE.TAR.GZ")),
             QStringLiteral(".tar.gz"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("backup.tar.bz2")),
             QStringLiteral(".tar.bz2"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("source.tar.xz")),
             QStringLiteral(".tar.xz"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("image.gz")), QStringLiteral(".gz"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("bundle.tgz")), QStringLiteral(".tgz"));
    QCOMPARE(TypeSelection::suffixOf(QStringLiteral("photo.JPG")), QStringLiteral(".jpg"));
    // A leading dot is a hidden name, not an extension; a trailing dot is none.
    QVERIFY(TypeSelection::suffixOf(QStringLiteral(".bashrc")).isEmpty());
    QVERIFY(TypeSelection::suffixOf(QStringLiteral("trailing.")).isEmpty());
    QVERIFY(TypeSelection::suffixOf(QStringLiteral("notes")).isEmpty());
}

void TestTypeSelection::ordinaryFilesOnly()
{
    Entry folder;
    folder.name = QStringLiteral("folder.txt");
    folder.isDir = true;
    Entry link;
    link.name = QStringLiteral("link.txt");
    link.isSymLink = true;
    Entry unreadable;
    unreadable.name = QStringLiteral("gone.txt");
    unreadable.unreadable = true;
    Entry file;
    file.name = QStringLiteral("a.txt");

    QVERIFY(!TypeSelection::matches(folder, QStringLiteral(".txt")));
    QVERIFY(!TypeSelection::matches(link, QStringLiteral(".txt")));
    QVERIFY(!TypeSelection::matches(unreadable, QStringLiteral(".txt")));
    QVERIFY(TypeSelection::matches(file, QStringLiteral(".txt")));
}

void TestTypeSelection::compoundSuffixSelectsOnlyTheTarGzFiles()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 8, 10000);

    selectOnly(source, QStringLiteral("c.tar.gz"));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));

    QCOMPARE(source->selection(), QStringList({QStringLiteral("c.tar.gz"),
                                               QStringLiteral("d.tar.gz")}));
    QCOMPARE(source->visibleSelectionCount(), 2);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral(".tar.gz")));

    // The plain compressed stream is a different type, exactly as Listi says.
    QVERIFY(!source->selection().contains(QStringLiteral("e.gz")));
    window.close();
}

void TestTypeSelection::textMatchesCaseInsensitivelyAndSkipsLinksAndFolders()
{
    if (!TestPlatform::canCreateSymlinks(m_sourceFolder.path()))
        QSKIP("This machine cannot make symbolic links, so link.txt is an ordinary file here.");
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 8, 10000);

    selectOnly(source, QStringLiteral("a.txt"));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));

    QCOMPARE(source->selection(), QStringList({QStringLiteral("a.txt"),
                                               QStringLiteral("B.TXT")}));
    QVERIFY(!source->selection().contains(QStringLiteral("link.txt")));
    QVERIFY(!source->selection().contains(QStringLiteral("folder.txt")));
    window.close();
}

void TestTypeSelection::filteredListUsesTheVisibleAnchor()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 8, 10000);

    // The filter leaves one row, so visible row 0 is d.tar.gz. The command used
    // to read the model's internal entry 0 (a.txt) and select the wrong type.
    source->setFilter(QStringLiteral("d."));
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);
    QCOMPARE(source->model()->index(0, 0).data(Qt::DisplayRole).toString(),
             QStringLiteral("d.tar.gz"));
    source->view()->selectionModel()->setCurrentIndex(source->model()->index(0, 0),
                                                      QItemSelectionModel::ClearAndSelect);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));

    QCOMPARE(source->selection(), QStringList({QStringLiteral("d.tar.gz")}));
    QCOMPARE(source->visibleSelectionCount(), 1);
    source->setFilter(QString());
    window.close();
}

void TestTypeSelection::refusalsChangeNothing()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 8, 10000);

    selectOnly(source, QStringLiteral("a.txt"));
    source->focusLister();
    QWidget *const focusBefore = QApplication::focusWidget();
    QVERIFY(focusBefore);
    const QStringList namesBefore = folderNames(m_sourceFolder.path());
    const QStringList settingsBefore = QSettings().allKeys();
    const int historyBefore = source->recentFolders().size();
    QSignalSpy loaded(source->model(), &DirModel::loaded);

    CommandContext context;
    const auto expectRefusal = [&]() {
        const QStringList selectionBefore = source->selection();
        QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));
        QCOMPARE(source->selection(), selectionBefore);
        QCOMPARE(loaded.count(), 0);
        QCOMPARE(source->recentFolders().size(), historyBefore);
        QCOMPARE(QSettings().allKeys(), settingsBefore);
        QCOMPARE(folderNames(m_sourceFolder.path()), namesBefore);
        QCOMPARE(QApplication::focusWidget(), focusBefore);
        QVERIFY(window.statusBar()->currentMessage().contains(
            QStringLiteral("regular file")));
    };

    // A folder that looks like a text file.
    selectOnly(source, QStringLiteral("folder.txt"));
    expectRefusal();

    // A link that looks like a text file. A machine that cannot make links has
    // an ordinary file called link.txt instead, and a refusal is then wrong.
    if (TestPlatform::canCreateSymlinks(m_sourceFolder.path())) {
        selectOnly(source, QStringLiteral("link.txt"));
        expectRefusal();
    }

    // No current row and nothing selected.
    source->view()->selectionModel()->clearSelection();
    source->view()->selectionModel()->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));
    QCOMPARE(source->visibleSelectionCount(), 0);
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(source->recentFolders().size(), historyBefore);
    QCOMPARE(QSettings().allKeys(), settingsBefore);
    QCOMPARE(folderNames(m_sourceFolder.path()), namesBefore);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Select a file first")));
    window.close();
}

QTEST_MAIN(TestTypeSelection)
#include "test_typeselection.moc"
