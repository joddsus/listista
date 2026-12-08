#include <QtTest/QtTest>

#include <QAction>
#include <QDir>
#include <QFile>
#include <QItemSelectionModel>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "testplatform.h"
#include "millercolumnsview.h"
#include "panel.h"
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
        && writeFile(path + QStringLiteral("/c.log"), 20)
        && writeFile(path + QStringLiteral("/.secret.txt"), 5)
        && TestPlatform::markHidden(path + QStringLiteral("/.secret.txt"));
}

bool fillDest(const QString &path)
{
    return writeFile(path + QStringLiteral("/d.txt"), 40)
        && writeFile(path + QStringLiteral("/e.txt"), 7);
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

// The command ids the Selection menu and palette use, inside the real window,
// with a real folder. These assert what is selected, not that an id exists.
class TestSelectionCommands : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void allNoneAndInvertFollowTheVisibleRows();
    void oneSelectedRowIsOneSelectedName();
    void allAndInvertRespectTheNameFilter();
    void commandsWorkInMillerColumns();
    void otherSelectionCommandsUseTheVisibleMillerColumn();
    void ctrlASelectsThroughTheLister();
    void commandsAreInTheSelectionMenu();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestSelectionCommands::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(fillSource(m_sourceFolder.path()));
    QVERIFY(fillDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SelectionCommandsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestSelectionCommands::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    // Hidden entries stay out of the visible list, exactly as in the app.
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestSelectionCommands::allNoneAndInvertFollowTheVisibleRows()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);
    QCOMPARE(source->selection(), QStringList());

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt", "c.log"}));
    QCOMPARE(source->visibleSelectionCount(), 3);
    // The command acts on the active panel, not on both sides at once.
    QCOMPARE(dest->selection(), QStringList());

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.none"), context));
    QCOMPARE(source->selection(), QStringList());
    QCOMPARE(source->visibleSelectionCount(), 0);

    // Invert from one row selects every other visible row.
    QItemSelectionModel *selection = source->view()->selectionModel();
    selection->select(source->model()->index(0, 0), QItemSelectionModel::ClearAndSelect);
    QCOMPARE(source->selection(), QStringList({"a.txt"}));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.invert"), context));
    QCOMPARE(source->selection(), QStringList({"b.txt", "c.log"}));
    QCOMPARE(source->visibleSelectionCount(), 2);

    // Invert of everything is an empty, not a stale, selection.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.invert"), context));
    QCOMPARE(source->selection(), QStringList());
    window.close();
}

void TestSelectionCommands::oneSelectedRowIsOneSelectedName()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    // A selected row is one name and one selected entry.
    source->view()->selectionModel()->select(source->model()->index(1, 0),
                                             QItemSelectionModel::ClearAndSelect);
    QCOMPARE(source->selection(), QStringList({"b.txt"}));
    QCOMPARE(source->selectedUris().size(), 1);
    QCOMPARE(source->visibleSelectionCount(), 1);

    source->view()->selectionModel()->select(source->model()->index(0, 0),
                                             QItemSelectionModel::ClearAndSelect);
    source->view()->selectionModel()->select(source->model()->index(2, 0),
                                             QItemSelectionModel::Select);
    QCOMPARE(source->selection(), QStringList({"a.txt", "c.log"}));
    QCOMPARE(source->visibleSelectionCount(), 2);
    window.close();
}

void TestSelectionCommands::allAndInvertRespectTheNameFilter()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->model()->setFilter(QStringLiteral("txt"));
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt"}));

    source->model()->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    source->view()->selectionModel()->select(source->model()->index(0, 0),
                                             QItemSelectionModel::ClearAndSelect);
    source->model()->setFilter(QStringLiteral("txt"));
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    source->view()->selectionModel()->select(source->model()->index(0, 0),
                                             QItemSelectionModel::ClearAndSelect);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.invert"), context));
    // c.log is filtered out; it must not rejoin the selection behind the filter.
    QCOMPARE(source->selection(), QStringList({"b.txt"}));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.none"), context));
    source->model()->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt", "c.log"}));
    window.close();
}

void TestSelectionCommands::commandsWorkInMillerColumns()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt", "c.log"}));
    QCOMPARE(miller->visibleSelectionCount(), 3);

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.none"), context));
    QCOMPARE(source->selection(), QStringList());

    ListerView *column = miller->visibleListView();
    QVERIFY(column);
    column->selectionModel()->select(column->model()->index(0, 0),
                                     QItemSelectionModel::ClearAndSelect);
    QCOMPARE(source->visibleSelectionCount(), 1);

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.invert"), context));
    QCOMPARE(source->selection(), QStringList({"b.txt", "c.log"}));
    window.close();
}

void TestSelectionCommands::otherSelectionCommandsUseTheVisibleMillerColumn()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);
    ListerView *column = miller->visibleListView();
    QVERIFY(column);
    column->setCurrentIndex(column->model()->index(0, 0));

    CommandContext context;
    // The same-type command used to read the hidden single-column view in
    // Miller mode, so it could only ever see an empty list there.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.sameType"), context));
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt"}));
    QCOMPARE(source->visibleSelectionCount(), 2);

    // Toggle deselects the whole current row and keeps the count at row level.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.toggle"), context));
    QCOMPARE(source->selection(), QStringList({"b.txt"}));
    QCOMPARE(source->visibleSelectionCount(), 1);
    window.close();
}

void TestSelectionCommands::ctrlASelectsThroughTheLister()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    // Ctrl+A belongs to text fields too, so there is no window-wide shortcut;
    // the focused lister routes the key to the same command instead.
    source->focusLister();
    QTest::keyClick(source->view(), Qt::Key_A, Qt::ControlModifier);
    QTRY_COMPARE_WITH_TIMEOUT(source->selection().size(), 3, 3000);
    QCOMPARE(source->selection(), QStringList({"a.txt", "b.txt", "c.log"}));
    window.close();
}

void TestSelectionCommands::commandsAreInTheSelectionMenu()
{
    MainWindow window{QString()};
    QVERIFY(menuHas(window, QStringLiteral("Selection"), QStringLiteral("Select all")));
    QVERIFY(menuHas(window, QStringLiteral("Selection"), QStringLiteral("Select none")));
    QVERIFY(menuHas(window, QStringLiteral("Selection"), QStringLiteral("Invert selection")));

    const Command *all = CommandRegistry::instance().find(QStringLiteral("selection.all"));
    const Command *none = CommandRegistry::instance().find(QStringLiteral("selection.none"));
    const Command *invert = CommandRegistry::instance().find(QStringLiteral("selection.invert"));
    QVERIFY(all && none && invert);
    QCOMPARE(all->category, QStringLiteral("Selection"));
    QCOMPARE(none->category, QStringLiteral("Selection"));
    QCOMPARE(invert->category, QStringLiteral("Selection"));
    QCOMPARE(CommandRegistry::instance().shortcutsFor(QStringLiteral("selection.all")),
             QStringList({QStringLiteral("Ctrl+A")}));
    QCOMPARE(CommandRegistry::instance().shortcutsFor(QStringLiteral("selection.invert")),
             QStringList({QStringLiteral("Ctrl+Shift+I")}));
    window.close();
}

QTEST_MAIN(TestSelectionCommands)
#include "test_selectioncommands.moc"
