#include <QtTest/QtTest>

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "mainwindow.h"
#include "millercolumnsview.h"
#include "panel.h"
#include "sortstate.h"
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

bool fillSource(const QString &path)
{
    return writeFile(path + QStringLiteral("/a.txt"), 10)
        && writeFile(path + QStringLiteral("/b.txt"), 30)
        && writeFile(path + QStringLiteral("/c.txt"), 20);
}

bool fillDest(const QString &path)
{
    return writeFile(path + QStringLiteral("/d.txt"), 40)
        && writeFile(path + QStringLiteral("/e.txt"), 5);
}

QStringList names(const DirModel *model)
{
    QStringList result;
    for (int row = 0; row < model->rowCount(); ++row)
        result.append(model->entry(row).name);
    return result;
}

bool menuHas(const QMainWindow &window, const QString &menuTitle, const QString &actionTitle)
{
    for (QAction *menuAction : window.menuBar()->actions()) {
        if (menuAction->text() != menuTitle || !menuAction->menu())
            continue;
        for (QAction *action : menuAction->menu()->actions()) {
            // The item text carries the key after a tab; the title is what
            // the menu shows on the left.
            if (action->text().section(QLatin1Char('\t'), 0, 0) == actionTitle)
                return true;
        }
    }
    return false;
}

} // namespace

// test_sorting proves what the model and panel do. This drives the actual
// command ids the View menu and palette trigger, inside the real window, and
// checks that the choice is still there after the window closes.
class TestSortCommands : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void startupAppliesTheSavedSort();
    void commandsSortBothPanelsInEveryView();
    void commandsAreInTheViewMenu();
    void sortByTypeIsACommand();
    void savedSortSurvivesARestart();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestSortCommands::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(fillSource(m_sourceFolder.path()));
    QVERIFY(fillDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SortCommandsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestSortCommands::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), true);
    // Keep the introduction from opening a dialog under the test.
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestSortCommands::startupAppliesTheSavedSort()
{
    QSettings settings;
    settings.setValue(QStringLiteral("view/sortColumn"), int(SortState::SizeColumn));
    settings.setValue(QStringLiteral("view/sortOrder"), SortState::orderName(Qt::DescendingOrder));
    settings.sync();

    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(window.destPanel()->model()->rowCount(), 2, 10000);

    QCOMPARE(names(window.sourcePanel()->model()), QStringList({"b.txt", "c.txt", "a.txt"}));
    QCOMPARE(names(window.destPanel()->model()), QStringList({"d.txt", "e.txt"}));
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::SizeColumn));
    QCOMPARE(window.sourcePanel()->sortOrder(), Qt::DescendingOrder);
    window.close();
}

void TestSortCommands::commandsSortBothPanelsInEveryView()
{
    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(window.destPanel()->model()->rowCount(), 2, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortName"), context));
    QCOMPARE(names(window.sourcePanel()->model()), QStringList({"a.txt", "b.txt", "c.txt"}));
    QCOMPARE(names(window.destPanel()->model()), QStringList({"d.txt", "e.txt"}));
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::NameColumn));
    QCOMPARE(window.sourcePanel()->sortOrder(), Qt::AscendingOrder);

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortDescending"), context));
    QCOMPARE(names(window.sourcePanel()->model()), QStringList({"c.txt", "b.txt", "a.txt"}));
    QCOMPARE(names(window.destPanel()->model()), QStringList({"e.txt", "d.txt"}));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortSize"), context));
    QCOMPARE(names(window.sourcePanel()->model()), QStringList({"a.txt", "c.txt", "b.txt"}));
    QCOMPARE(names(window.destPanel()->model()), QStringList({"e.txt", "d.txt"}));
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::SizeColumn));
    QCOMPARE(window.sourcePanel()->sortOrder(), Qt::AscendingOrder);

    // The commands must work when no column header is on screen: the grids are
    // the reason a menu path is needed at all.
    window.sourcePanel()->setViewMode(FolderViews::Mode::Thumbnails);
    window.destPanel()->setViewMode(FolderViews::Mode::Icons);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortDescending"), context));
    QCOMPARE(names(window.sourcePanel()->model()), QStringList({"b.txt", "c.txt", "a.txt"}));
    QCOMPARE(names(window.destPanel()->model()), QStringList({"d.txt", "e.txt"}));

    // Miller columns build one model per column; the sort must reach those too.
    window.sourcePanel()->setViewMode(FolderViews::Mode::Miller);
    auto *miller = window.sourcePanel()->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    QTRY_VERIFY_WITH_TIMEOUT(!miller->findChildren<DirModel *>().isEmpty(), 10000);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortSize"), context));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortDescending"), context));
    // The column stack builds its models when it is shown, so the root column
    // arrives asynchronously: wait for the one holding this folder's rows
    // instead of assuming it was scanned while the stack was hidden.
    DirModel *rootColumn = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(([&]() {
        for (DirModel *model : miller->findChildren<DirModel *>()) {
            if (model->rowCount() == 3) {
                rootColumn = model;
                return true;
            }
        }
        return false;
    })(), 10000);
    QTRY_COMPARE(names(rootColumn), QStringList({"b.txt", "c.txt", "a.txt"}));
    window.close();
}

void TestSortCommands::commandsAreInTheViewMenu()
{
    MainWindow window{QString()};
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort by name")));
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort by size")));
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort by modified")));
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort by type")));
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort ascending")));
    QVERIFY(menuHas(window, QStringLiteral("View"), QStringLiteral("Sort descending")));

    const Command *command = CommandRegistry::instance().find(QStringLiteral("view.sortSize"));
    QVERIFY(command);
    QCOMPARE(command->category, QStringLiteral("View"));
    window.close();
}

void TestSortCommands::savedSortSurvivesARestart()
{
    {
        MainWindow window{QString()};
        QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 3, 10000);
        CommandContext context;
        QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortSize"), context));
        QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortDescending"), context));
        window.close();
    }

    QSettings settings;
    QCOMPARE(settings.value(QStringLiteral("view/sortColumn")).toInt(),
             int(SortState::SizeColumn));
    QCOMPARE(settings.value(QStringLiteral("view/sortOrder")).toString(),
             SortState::orderName(Qt::DescendingOrder));

    MainWindow reopened{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(reopened.sourcePanel()->model()->rowCount(), 3, 10000);
    QCOMPARE(names(reopened.sourcePanel()->model()), QStringList({"b.txt", "c.txt", "a.txt"}));
    QCOMPARE(reopened.sourcePanel()->sortOrder(), Qt::DescendingOrder);
    reopened.close();
}

void TestSortCommands::sortByTypeIsACommand()
{
    MainWindow window{QString()};
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::NameColumn));

    // The key is not on the Details header, so the menu and palette command is
    // the only way to reach it. It must reach both panels, like the others.
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortType"), context));
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::TypeColumn));
    QCOMPARE(window.destPanel()->sortColumn(), int(SortState::TypeColumn));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.sortDescending"), context));
    QCOMPARE(window.sourcePanel()->sortColumn(), int(SortState::TypeColumn));
    QCOMPARE(window.sourcePanel()->sortOrder(), Qt::DescendingOrder);
    QVERIFY(window.sourcePanel()->statusText().contains(QStringLiteral("type")));
    window.close();
}

QTEST_MAIN(TestSortCommands)
#include "test_sortcommands.moc"
