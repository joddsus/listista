#include <QtTest/QtTest>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "testplatform.h"
#include "millercolumnsview.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_archive.h"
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
    void millerSelectionDrivesShelfCopyAndEmptySelection();
    void millerSelectionDrivesMoveAfterClearingIt();
    void millerSelectionDrivesCompressExportAndTransferPreview();
    void millerSelectionFollowsFilterAndRescan();

private:
    void selectMillerSubfolder(MillerColumnsView *miller, const QStringList &names);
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
    // Compress and archive listing go through the archive backend, which the
    // real program registers beside the local one.
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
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

// The Miller browser is what the user sees, so Shelf, copy, move, compress,
// export and the transfer preview must act on the selection in its deepest
// selected column. A stale selection left in the hidden single-column view
// must never be transferred or exported.
namespace {

struct MillerWorkspace
{
    QTemporaryDir source;
    QTemporaryDir dest;
    QString sourceUri;
    QString destUri;
    QString uriTop;
    QString uriB;
    QString uriC;
    QString uriD;

    bool build()
    {
        if (!source.isValid() || !dest.isValid())
            return false;
        if (!QDir(source.path()).mkdir(QStringLiteral("sub")))
            return false;
        if (!writeFile(source.path() + QStringLiteral("/top.txt"), 11))
            return false;
        if (!writeFile(source.path() + QStringLiteral("/sub/b.txt"), 22))
            return false;
        if (!writeFile(source.path() + QStringLiteral("/sub/c.log"), 33))
            return false;
        if (!writeFile(source.path() + QStringLiteral("/sub/d.tmp"), 44))
            return false;
        sourceUri = QUrl::fromLocalFile(source.path()).toString();
        destUri = QUrl::fromLocalFile(dest.path()).toString();
        uriTop = QUrl::fromLocalFile(source.path() + QStringLiteral("/top.txt")).toString();
        uriB = QUrl::fromLocalFile(source.path() + QStringLiteral("/sub/b.txt")).toString();
        uriC = QUrl::fromLocalFile(source.path() + QStringLiteral("/sub/c.log")).toString();
        uriD = QUrl::fromLocalFile(source.path() + QStringLiteral("/sub/d.tmp")).toString();
        return true;
    }
};

} // namespace

void TestSelectionCommands::selectMillerSubfolder(MillerColumnsView *miller, const QStringList &names)
{
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0) ? miller->columnModel(0)->rowCount() : -1,
                              2, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!miller->openUris().isEmpty(), 5000);
    const QString rootUri = miller->openUris().first();
    const QString subUri = VfsUri::childUri(rootUri, QStringLiteral("sub"));
    miller->restorePath({rootUri, subUri});
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1) ? miller->columnModel(1)->rowCount() : -1,
                              3, 10000);
    ListerView *secondColumn = miller->columnView(1);
    DirModel *secondModel = miller->columnModel(1);
    QVERIFY(secondColumn && secondModel);
    secondColumn->selectionModel()->clearSelection();
    for (const QString &name : names) {
        const int row = secondModel->indexOf(name);
        QVERIFY2(row >= 0, qPrintable(name));
        secondColumn->selectionModel()->select(secondModel->index(row, 0),
                                               QItemSelectionModel::Select);
    }
    if (!names.isEmpty()) {
        const int current = secondModel->indexOf(names.last());
        secondColumn->selectionModel()->setCurrentIndex(secondModel->index(current, 0),
                                                        QItemSelectionModel::NoUpdate);
    }
}

void TestSelectionCommands::millerSelectionDrivesShelfCopyAndEmptySelection()
{
    MillerWorkspace workspace;
    QVERIFY(workspace.build());
    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), workspace.sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), workspace.destUri);
    settings.sync();

    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    window.setActivePanel(source);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);

    // A was marked in the ordinary details view before Miller took over.
    const int topRow = source->model()->indexOf(QStringLiteral("top.txt"));
    QVERIFY(topRow >= 0);
    source->view()->selectionModel()->select(source->model()->index(topRow, 0),
                                             QItemSelectionModel::ClearAndSelect);
    QCOMPARE(source->selectedUris(), QStringList{workspace.uriTop});

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});
    QCOMPARE(miller->selectedUris(), (QStringList{workspace.uriB, workspace.uriC}));
    QCOMPARE(source->selectedUris(), (QStringList{workspace.uriB, workspace.uriC}));

    auto *shelfList = window.findChild<QListWidget *>(QStringLiteral("shelfList"));
    QVERIFY(shelfList);
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.clearShelf"), context));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.collectToShelf"), context));
    QCOMPARE(shelfList->count(), 2);
    QStringList shelved;
    for (int row = 0; row < shelfList->count(); ++row)
        shelved.append(shelfList->item(row)->data(Qt::UserRole).toString());
    shelved.sort();
    QStringList expectedShelf{workspace.uriB, workspace.uriC};
    expectedShelf.sort();
    QCOMPARE(shelved, expectedShelf);
    // Sending the same selection again must not add duplicates.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.collectToShelf"), context));
    QCOMPARE(shelfList->count(), 2);

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.copy"), context));
    bool copied = false;
    for (int attempt = 0; attempt < 150 && !copied; ++attempt) {
        QTest::qWait(100);
        copied = QFile::exists(workspace.dest.path() + QStringLiteral("/b.txt"))
            && QFile::exists(workspace.dest.path() + QStringLiteral("/c.log"));
    }
    QVERIFY2(copied, qPrintable(QStringLiteral("dest=[%1] status=[%2]")
                                    .arg(QDir(workspace.dest.path())
                                             .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                        | QDir::Hidden)
                                             .join(QStringLiteral(",")),
                                         window.statusBar()->currentMessage())));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/top.txt")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/d.tmp")));
    QVERIFY(QFile::exists(workspace.source.path() + QStringLiteral("/sub/b.txt")));
    QCOMPARE(QFileInfo(workspace.dest.path() + QStringLiteral("/b.txt")).size(), 22);
    QCOMPARE(QFileInfo(workspace.dest.path() + QStringLiteral("/c.log")).size(), 33);

    // An empty Miller selection must not fall back to the old details-view
    // selection, and must not repeat the previous transfer.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.none"), context));
    QCOMPARE(miller->selectedUris(), QStringList());
    QFile::remove(workspace.dest.path() + QStringLiteral("/b.txt"));
    QFile::remove(workspace.dest.path() + QStringLiteral("/c.log"));
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.copy"), context));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("Select something first, or drag the files over."));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/b.txt")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/c.log")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/top.txt")));

    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.compress"), context));
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Select something first."));
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.dryRunTransfer"), context));
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Select something first."));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.collectToShelf"), context));
    QCOMPARE(shelfList->count(), 2);
    window.close();
}

void TestSelectionCommands::millerSelectionDrivesMoveAfterClearingIt()
{
    MillerWorkspace workspace;
    QVERIFY(workspace.build());
    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), workspace.sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), workspace.destUri);
    settings.sync();

    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    window.setActivePanel(source);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);

    const int topRow = source->model()->indexOf(QStringLiteral("top.txt"));
    QVERIFY(topRow >= 0);
    source->view()->selectionModel()->select(source->model()->index(topRow, 0),
                                             QItemSelectionModel::ClearAndSelect);
    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});

    CommandContext context;
    // Clear the selection; an old selection must not move anything.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.none"), context));
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.move"), context));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("Select something first, or drag the files over."));
    QVERIFY(QFile::exists(workspace.source.path() + QStringLiteral("/sub/b.txt")));
    QVERIFY(QFile::exists(workspace.source.path() + QStringLiteral("/sub/c.log")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/b.txt")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/top.txt")));

    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.move"), context));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(workspace.dest.path() + QStringLiteral("/b.txt"))
                                 && QFile::exists(workspace.dest.path() + QStringLiteral("/c.log")),
                             15000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(workspace.source.path() + QStringLiteral("/sub/b.txt"))
                                 && !QFile::exists(workspace.source.path() + QStringLiteral("/sub/c.log")),
                             15000);
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/top.txt")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/d.tmp")));
    QVERIFY(QFile::exists(workspace.source.path() + QStringLiteral("/top.txt")));
    QVERIFY(QFile::exists(workspace.source.path() + QStringLiteral("/sub/d.tmp")));
    window.close();
}

void TestSelectionCommands::millerSelectionDrivesCompressExportAndTransferPreview()
{
    MillerWorkspace workspace;
    QVERIFY(workspace.build());
    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), workspace.sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), workspace.destUri);
    settings.sync();

    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    window.setActivePanel(source);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);

    const int topRow = source->model()->indexOf(QStringLiteral("top.txt"));
    QVERIFY(topRow >= 0);
    source->view()->selectionModel()->select(source->model()->index(topRow, 0),
                                             QItemSelectionModel::ClearAndSelect);
    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});

    CommandContext context;

    // Compress asks for the archive name and an optional password.
    const QString archivePath = workspace.source.path() + QStringLiteral("/bundle.zip");
    QTimer compressDriver;
    compressDriver.setInterval(50);
    int compressAsked = 0;
    QObject::connect(&compressDriver, &QTimer::timeout, [&]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (!widget->isVisible())
                continue;
            if (auto *dialog = qobject_cast<QInputDialog *>(widget)) {
                if (compressAsked == 0)
                    dialog->setTextValue(QStringLiteral("bundle.zip"));
                dialog->accept();
                ++compressAsked;
                return;
            }
        }
    });
    compressDriver.start();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.compress"), context));
    // Each member is published into the archive as its own verified atomic
    // rewrite, so the archive is non-empty while the second member is still
    // being written. Wait for the job to finish before listing it; reading it
    // as soon as the file appeared once listed only the first member.
    bool archived = false;
    for (int attempt = 0; attempt < 200 && !archived; ++attempt) {
        QTest::qWait(100);
        archived = QFile::exists(archivePath) && QFileInfo(archivePath).size() > 0
            && window.statusBar()->currentMessage().contains(QStringLiteral("Done"));
    }
    compressDriver.stop();
    QVERIFY2(archived, qPrintable(QStringLiteral("asked=%1 status=[%2] source=[%3]")
                                      .arg(compressAsked)
                                      .arg(window.statusBar()->currentMessage(),
                                           QDir(workspace.source.path())
                                               .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                          | QDir::Hidden)
                                               .join(QStringLiteral(",")))));
    QCOMPARE(compressAsked, 2);

    QVector<Entry> archiveEntries;
    QString archiveError;
    QVERIFY2(Vfs::instance().list(VfsUri::archiveUriFor(
                                     QUrl::fromLocalFile(archivePath).toString()),
                                 true, &archiveEntries, &archiveError),
             qPrintable(archiveError));
    QStringList archiveNames;
    for (const Entry &entry : archiveEntries)
        archiveNames.append(entry.name);
    archiveNames.sort();
    QCOMPARE(archiveNames, (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.log")}));

    // Export defaults to the selected entries and writes only theirs, with
    // their full paths inside the subfolder.
    // The save dialog starts in the destination folder with the default name.
    const QString exportPath = workspace.dest.path() + QStringLiteral("/file-list.csv");
    const QString wantedExport
        = QDir::cleanPath(QFileInfo(exportPath).absoluteFilePath());
    QTimer exportDriver;
    exportDriver.setInterval(100);
    bool chooserAnswered = false;
    int chooserStage = 0;
    int chooserTries = 0;
    QStringList seenDialogs;
    QObject::connect(&exportDriver, &QTimer::timeout, [&]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (!widget->isVisible())
                continue;
            const QString seen = QString::fromLatin1(widget->metaObject()->className())
                + QStringLiteral(":") + widget->windowTitle();
            if (!seenDialogs.contains(seen))
                seenDialogs.append(seen);
            if (auto *fileDialog = qobject_cast<QFileDialog *>(widget)) {
                if (!chooserAnswered) {
                    ++chooserStage;
                    // Let the dialog finish its first directory load. Then keep
                    // asking it to select the exact target until its own view
                    // confirms that name; only then accept it. Accepting too
                    // early made the dialog return no file on Windows.
                    if (chooserStage >= 3) {
                        const auto chosenPath = [fileDialog]() {
                            const QStringList chosen = fileDialog->selectedFiles();
                            return chosen.isEmpty()
                                ? QString()
                                : QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath());
                        };
                        QString chosen = chosenPath();
                        if (chosen != wantedExport && chooserTries < 40) {
                            fileDialog->setDirectory(QFileInfo(exportPath).absolutePath());
                            fileDialog->selectFile(exportPath);
                            chosen = chosenPath();
                        }
                        ++chooserTries;
                        if (chosen == wantedExport || chooserTries >= 40) {
                            chooserAnswered = true;
                            static_cast<QDialog *>(fileDialog)->accept();
                        }
                    }
                }
                return;
            }
            if (auto *dialog = qobject_cast<QDialog *>(widget);
                dialog && dialog->windowTitle() == QStringLiteral("Export file list")) {
                dialog->accept();
                return;
            }
        }
    });
    exportDriver.start();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.exportList"), context));
    exportDriver.stop();
    bool exportedFile = false;
    for (int attempt = 0; attempt < 100 && !exportedFile; ++attempt) {
        QTest::qWait(100);
        exportedFile = QFile::exists(exportPath);
    }
    QVERIFY2(exportedFile,
             qPrintable(QStringLiteral("chooser=%1 seen=[%2] status=[%3] dest=[%4]")
                            .arg(chooserAnswered)
                            .arg(seenDialogs.join(QStringLiteral(",")),
                                 window.statusBar()->currentMessage(),
                                 QDir(workspace.dest.path())
                                     .entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                | QDir::Hidden)
                                     .join(QStringLiteral(",")))));
    QFile exported(exportPath);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    const QString csv = QString::fromUtf8(exported.readAll());
    QVERIFY2(csv.contains(QStringLiteral("\"b.txt\"")), qPrintable(csv));
    QVERIFY2(csv.contains(QStringLiteral("\"c.log\"")), qPrintable(csv));
    QVERIFY2(csv.contains(QDir(workspace.source.path()).filePath(QStringLiteral("sub/b.txt"))),
             qPrintable(csv));
    QVERIFY2(!csv.contains(QStringLiteral("top.txt")), qPrintable(csv));
    QVERIFY2(!csv.contains(QStringLiteral("d.tmp")), qPrintable(csv));

    // The transfer preview's plan names only the selected files.
    QString previewText;
    int previewDialogs = 0;
    bool previewBoxHandled = false;
    QTimer previewDriver;
    previewDriver.setInterval(50);
    QObject::connect(&previewDriver, &QTimer::timeout, [&]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (!widget->isVisible())
                continue;
            if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                if (!previewBoxHandled) {
                    previewBoxHandled = true;
                    previewText = box->text();
                    box->accept();
                }
                return;
            }
            if (auto *dialog = qobject_cast<QInputDialog *>(widget)) {
                dialog->accept();
                ++previewDialogs;
                return;
            }
        }
    });
    previewDriver.start();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.dryRunTransfer"), context));
    QTRY_VERIFY_WITH_TIMEOUT(previewBoxHandled, 20000);
    previewDriver.stop();
    QCOMPARE(previewDialogs, 3);
    QVERIFY2(previewText.contains(QStringLiteral("2 to create")), qPrintable(previewText));
    QVERIFY2(previewText.contains(QStringLiteral("b.txt")), qPrintable(previewText));
    QVERIFY2(previewText.contains(QStringLiteral("c.log")), qPrintable(previewText));
    QVERIFY2(!previewText.contains(QStringLiteral("top.txt")), qPrintable(previewText));
    QVERIFY2(!previewText.contains(QStringLiteral("d.tmp")), qPrintable(previewText));
    window.close();
}

void TestSelectionCommands::millerSelectionFollowsFilterAndRescan()
{
    MillerWorkspace workspace;
    QTemporaryDir secondDest;
    QVERIFY(workspace.build());
    QVERIFY(secondDest.isValid());
    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), workspace.sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), workspace.destUri);
    settings.sync();

    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    window.setActivePanel(source);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});

    // Filtering hides c.log from the open column; copy must take only the
    // filtered selection, not the name that just disappeared.
    source->setFilter(QStringLiteral("b"));
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0) ? miller->columnModel(0)->rowCount() : -1,
                              1, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1) ? miller->columnModel(1)->rowCount() : -1,
                              1, 10000);
    QCOMPARE(miller->selectedUris(), QStringList{workspace.uriB});
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("selection.all"), context));
    QCOMPARE(miller->selectedUris(), QStringList{workspace.uriB});
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.copy"), context));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(workspace.dest.path() + QStringLiteral("/b.txt")),
                             15000);
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/c.log")));
    QVERIFY(!QFile::exists(workspace.dest.path() + QStringLiteral("/top.txt")));

    // Clear the filter, scan the folder again and repeat with the whole pair.
    source->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1) ? miller->columnModel(1)->rowCount() : -1,
                              3, 10000);
    dest->setUri(QUrl::fromLocalFile(secondDest.path()).toString());
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);
    source->setUri(QUrl::fromLocalFile(workspace.dest.path()).toString());
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0) ? miller->columnModel(0)->rowCount() : -1,
                              1, 10000);
    source->setUri(workspace.sourceUri);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0) ? miller->columnModel(0)->rowCount() : -1,
                              2, 10000);
    selectMillerSubfolder(miller, {QStringLiteral("b.txt"), QStringLiteral("c.log")});
    QCOMPARE(miller->selectedUris(), (QStringList{workspace.uriB, workspace.uriC}));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.copy"), context));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(secondDest.path() + QStringLiteral("/b.txt"))
                                 && QFile::exists(secondDest.path() + QStringLiteral("/c.log")),
                             15000);
    QVERIFY(!QFile::exists(secondDest.path() + QStringLiteral("/top.txt")));
    QVERIFY(!QFile::exists(secondDest.path() + QStringLiteral("/d.tmp")));
    window.close();
}

int main(int argc, char **argv)
{
    // The export check answers the save dialog from selectedFiles() and
    // selectFile(), which the Windows native save dialog ignores. Use Qt's own
    // widget dialog in every test run so a direct run (without the offscreen
    // platform the CI Test step sets) behaves like the CTest run.
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    QApplication app(argc, argv);
    TestSelectionCommands tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "test_selectioncommands.moc"
