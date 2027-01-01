#include "mainwindow.h"
#include "command.h"
#include "commandpalette.h"
#include "dirmodel.h"
#include "fileops.h"
#include "filelistexport.h"
#include "temporarycopy.h"
#include "filetask.h"
#include "searchtask.h"
#include "foldercompare.h"
#include "operationdialog.h"
#include "shortcutsheet.h"
#include "listerview.h"
#include "panel.h"
#include "folderviews.h"
#include "recoverybin.h"
#include "confirmeddelete.h"
#include "redo.h"
#include "sessionstore.h"
#include "settingsafety.h"
#include "sortstate.h"
#include "shellwidget.h"
#include "terminallauncher.h"
#include "clipboardtofile.h"
#include "checksummanifest.h"
#include "textdiff.h"
#include "rawtext.h"
#include "pathsafety.h"
#include "archivepaths.h"
#include "propertiesbatch.h"
#include "rawname.h"
#include "remoteuri.h"
#include "sshauth.h"
#include "vfs_curl.h"
#include "duplicatefinder.h"
#include "diskusage.h"
#include "externaltools.h"
#include "filehash.h"
#include "fileshred.h"
#include "imagedrop.h"
#include "recentfiles.h"
#include "renamebatch.h"
#include "selectionstate.h"
#include "transferplan.h"
#include "typeselection.h"
#include "treesnapshot.h"
#include "vfs.h"
#include "vfs_archive.h"

#include <QUuid>

#include "format.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QThread>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QRegularExpression>
#include <QMimeData>
#include <QMap>
#include <QVariant>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QCheckBox>
#include <QProgressDialog>
#include <QDirIterator>
#include <QKeySequenceEdit>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QHeaderView>
#include <QScrollBar>
#include <QPalette>

#include <algorithm>
#include <limits>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTextEdit>
#include <QMimeDatabase>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QFileDialog>
#include <QFrame>
#include <QFormLayout>
#include <QComboBox>
#include <QGroupBox>
#include <QGridLayout>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeView>
#include <QFileSystemModel>
#include <QFileIconProvider>
#include <QDockWidget>
#include <QFutureWatcher>
#include <QSet>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStorageInfo>
#include <QStyle>
#include <QVBoxLayout>
#include <functional>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QPushButton>
#include <QUrl>
#include <QtConcurrent>

#include <atomic>
#include <memory>

namespace {

// The button bank is data: ids only. Everything a button can do is a command,
// which is why the same list can be edited in a config file.
const char *const kButtonBank[] = {
    "lister.historyBack", "lister.historyForward", "lister.parent", "lister.home",
    "lister.refresh",     "-",                     "file.mkdir",    "file.copy",
    "file.move",          "file.trash",            "-",             "lister.toggleHidden",
};

QString workspaceId(Workspace workspace)
{
    switch (workspace) {
    case Workspace::Einn:
        return QStringLiteral("einn");
    case Workspace::Askr:
        return QStringLiteral("askr");
    case Workspace::Smidja:
        return QStringLiteral("smidja");
    case Workspace::Tviskipt:
        break;
    }
    return QStringLiteral("tviskipt");
}

QString workspaceName(Workspace workspace)
{
    switch (workspace) {
    case Workspace::Einn:
        return QStringLiteral("Einn");
    case Workspace::Askr:
        return QStringLiteral("Askr");
    case Workspace::Smidja:
        return QStringLiteral("Smiðja");
    case Workspace::Tviskipt:
        break;
    }
    return QStringLiteral("Tvískipt");
}

QString workspaceMenuLabel(Workspace workspace)
{
    switch (workspace) {
    case Workspace::Einn:
        return QStringLiteral("Einn: simple single-panel browsing");
    case Workspace::Askr:
        return QStringLiteral("Askr: folder tree and file list");
    case Workspace::Smidja:
        return QStringLiteral("Smiðja: workbench with more tools");
    case Workspace::Tviskipt:
        break;
    }
    return QStringLiteral("Tvískipt: side-by-side file panels");
}

// Right-click menus, also data. There are two of them because they answer two
// different questions: "what can I do with this file" and "what can I do with
// this folder". Both are one click apart, and the switch is the first row, so
// landing on a file never hides the folder commands.
const QStringList &fileContextMenu()
{
    static const QStringList ids = {
        QStringLiteral("lister.open"),    QStringLiteral("tab.openFolder"),
        QStringLiteral("file.view"),      QStringLiteral("file.edit"),
        QStringLiteral("file.rename"),    QStringLiteral("file.renameBatch"),
        QStringLiteral("file.duplicate"), QStringLiteral("file.symlink"),
        QStringLiteral("file.hardlink"),
        QStringLiteral("selection.sameType"), QStringLiteral("file.collectToShelf"),
        QStringLiteral("-"),             QStringLiteral("file.copy"),
                QStringLiteral("file.move"),     QStringLiteral("file.clipboardCopy"),
        QStringLiteral("file.clipboardPaste"), QStringLiteral("file.clipboardToFile"),
        QStringLiteral("file.copyPath"), QStringLiteral("file.exportList"),
        QStringLiteral("file.compress"),
        QStringLiteral("file.extractHere"), QStringLiteral("file.extract"),
        QStringLiteral("file.trash"),     QStringLiteral("file.properties"),
        QStringLiteral("tools.diskUsage"),
    };
    return ids;
}

const QStringList &folderContextMenu()
{
    static const QStringList ids = {
        QStringLiteral("file.newFile"),        QStringLiteral("file.mkdir"),
        QStringLiteral("tab.openFolder"),
        QStringLiteral("lister.refresh"),      QStringLiteral("-"),
        QStringLiteral("lister.toggleHidden"), QStringLiteral("lister.focusPath"),
        QStringLiteral("view.togglePlaces"),   QStringLiteral("-"),
        QStringLiteral("panel.next"),
    };
    return ids;
}

QIcon iconForCommand(const QString &id)
{
    static const QHash<QString, QString> themeNames = {
        {QStringLiteral("lister.historyBack"), QStringLiteral("go-previous")},
        {QStringLiteral("lister.historyForward"), QStringLiteral("go-next")},
        {QStringLiteral("lister.parent"), QStringLiteral("go-up")},
        {QStringLiteral("lister.home"), QStringLiteral("go-home")},
        {QStringLiteral("lister.refresh"), QStringLiteral("view-refresh")},
        {QStringLiteral("file.mkdir"), QStringLiteral("folder-new")},
        {QStringLiteral("file.copy"), QStringLiteral("edit-copy")},
        {QStringLiteral("file.move"), QStringLiteral("edit-cut")},
        {QStringLiteral("file.trash"), QStringLiteral("user-trash")},
        {QStringLiteral("lister.toggleHidden"), QStringLiteral("view-hidden")},
    };

    static const QHash<QString, QStyle::StandardPixmap> fallbacks = {
        {QStringLiteral("lister.historyBack"), QStyle::SP_ArrowBack},
        {QStringLiteral("lister.historyForward"), QStyle::SP_ArrowForward},
        {QStringLiteral("lister.parent"), QStyle::SP_ArrowUp},
        {QStringLiteral("lister.home"), QStyle::SP_DirHomeIcon},
        {QStringLiteral("lister.refresh"), QStyle::SP_BrowserReload},
        {QStringLiteral("file.mkdir"), QStyle::SP_FileDialogNewFolder},
        {QStringLiteral("file.copy"), QStyle::SP_FileIcon},
        {QStringLiteral("file.move"), QStyle::SP_ArrowRight},
        {QStringLiteral("file.trash"), QStyle::SP_TrashIcon},
        {QStringLiteral("lister.toggleHidden"), QStyle::SP_FileDialogContentsView},
    };

    QIcon icon = QIcon::fromTheme(themeNames.value(id));
    if (!icon.isNull())
        return icon;

    const auto fallback = fallbacks.constFind(id);
    if (fallback != fallbacks.constEnd())
        return QApplication::style()->standardIcon(*fallback);

    return {};
}

// Extraction never merges silently: the folder name is chosen so an existing
// "... extracted" folder is left alone.
QString uniqueChildFolder(const QString &directory, const QString &name)
{
    const QDir dir(directory);
    if (!dir.exists(name))
        return name;
    for (int i = 2; i < 1000; ++i) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(name).arg(i);
        if (!dir.exists(candidate))
            return candidate;
    }
    return name;
}

QString archivePasswordPrompt(const QString &path)
{
    auto ask = [&]() {
        bool ok = false;
        return QInputDialog::getText(nullptr, QObject::tr("Password"),
                                     QObject::tr("Enter password for %1").arg(QFileInfo(path).fileName()),
                                     QLineEdit::Password, QString(), &ok);
    };

    // The prompt can be triggered by a worker thread while listing an archive.
    // Qt widgets must only be touched on the GUI thread, so marshal the dialog
    // there and block until the user answers (or cancels).
    if (QThread::currentThread() == QCoreApplication::instance()->thread())
        return ask();

    QString result;
    QMetaObject::invokeMethod(QCoreApplication::instance(), [&]() { result = ask(); },
                              Qt::BlockingQueuedConnection);
    return result;
}

} // namespace

// A QFileIconProvider that never asks QMimeType for a file's comment. The
// default provider does, which on Windows calls QLocale/QLocale::uiLanguages
// and can crash inside Qt's qt_localeFromLCID on certain system locales.
class SafeIconProvider : public QFileIconProvider {
public:
    QIcon icon(const QFileInfo &info) const override {
        if (info.isDir())
            return QFileIconProvider::icon(QFileIconProvider::Folder);
        return QFileIconProvider::icon(QFileIconProvider::File);
    }
    QString type(const QFileInfo &) const override { return QString(); }
};

MainWindow::MainWindow(const QString &startPath, QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(tr("Listista"));

    // SFTP key settings are process-wide so they also apply to saved session
    // URIs that are opened without going through the Connect dialog. The
    // passphrase is deliberately not stored on disk.
    {
        const QSettings sshSettings;
        SshAuth::Options ssh;
        ssh.identityFile = sshSettings.value(QStringLiteral("remote/sshIdentityFile")).toString();
        ssh.knownHostsFile = sshSettings.value(QStringLiteral("remote/sshKnownHosts")).toString();
        ssh.publicKeyFile = SshAuth::publicKeyFor(ssh.identityFile);
        setSshOptions(ssh);
    }

    // An unknown SFTP host key shows its fingerprint and asks before any
    // connection is made. Cancel is the default answer. A changed key is
    // refused by the callback in the backend and never reaches this prompt.
    setSshHostKeyPrompt([](const SshHostKeyInfo &key) {
        const auto ask = [&key]() -> bool {
            QMessageBox box;
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(QObject::tr("Unknown SSH server"));
            box.setText(QObject::tr("The server %1 is not known.").arg(key.host));
            box.setInformativeText(
                QObject::tr("Key type: %1\nFingerprint: %2\n\n"
                            "Accept this key and save it in known_hosts?")
                    .arg(key.keyType, key.fingerprint));
            QPushButton *accept
                = box.addButton(QObject::tr("Accept key"), QMessageBox::AcceptRole);
            QPushButton *cancel = box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(cancel);
            box.setEscapeButton(cancel);
            box.exec();
            return box.clickedButton() == accept;
        };
        if (QThread::currentThread() == QCoreApplication::instance()->thread())
            return ask();
        bool result = false;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [&]() { result = ask(); },
                                  Qt::BlockingQueuedConnection);
        return result;
    });

    // Tabs let several folder pairs stay open at once. Each tab owns its own
    // source/destination pair; m_source/m_dest always point at the active one.
    m_tabWidget = new QTabWidget(this);
    m_tabWidget->setDocumentMode(true);
    m_tabWidget->setTabsClosable(true);
    connect(m_tabWidget, &QTabWidget::currentChanged, this, &MainWindow::switchTab);
    connect(m_tabWidget, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);

    // A column of places on the left, because "where can I go" is the first
    // question a new user has.
    auto *placesBox = new QWidget(this);
    m_placesBox = placesBox;
    auto *placesLayout = new QVBoxLayout(placesBox);
    placesLayout->setContentsMargins(0, 0, 0, 0);
    placesLayout->setSpacing(0);

    auto *placesTitle = new QLabel(tr("Places"), placesBox);
    placesTitle->setContentsMargins(12, 8, 8, 4);
    QFont placesFont = placesTitle->font();
    placesFont.setBold(true);
    placesFont.setPointSizeF(placesFont.pointSizeF() * 0.9);
    placesTitle->setFont(placesFont);
    placesLayout->addWidget(placesTitle);

    m_places = new QListWidget(placesBox);
    m_places->setObjectName(QStringLiteral("places"));
    m_places->setFrameShape(QFrame::NoFrame);
    m_places->setMinimumWidth(150);
    m_places->setMaximumWidth(215);
    m_places->setIconSize(QSize(16, 16));
    m_places->setAlternatingRowColors(false);
    m_places->setUniformItemSizes(true);
    placesLayout->addWidget(m_places, 1);

    auto *outer = new QSplitter(Qt::Horizontal, this);
    outer->setChildrenCollapsible(false);
    outer->setHandleWidth(1);
    outer->addWidget(placesBox);
    outer->addWidget(m_tabWidget);
    outer->setStretchFactor(0, 0);
    outer->setStretchFactor(1, 1);
    outer->setSizes({180, 1000});
    setCentralWidget(outer);

    // Optional folder tree: a second way to navigate, kept as a dock so it
    // never steals space from the two panels by default.
    m_folderTreeDock = new QDockWidget(tr("Folder tree"), this);
    m_folderTreeDock->setObjectName(QStringLiteral("folderTree"));
    m_folderTreeModel = new QFileSystemModel(m_folderTreeDock);
    m_folderTreeModel->setIconProvider(new SafeIconProvider());
    m_folderTreeModel->setRootPath(QDir::homePath());
    m_folderTree = new QTreeView(m_folderTreeDock);
    m_folderTree->setModel(m_folderTreeModel);
    m_folderTree->setRootIndex(m_folderTreeModel->index(QDir::homePath()));
    m_folderTree->setHeaderHidden(true);
    m_folderTreeDock->setWidget(m_folderTree);
    addDockWidget(Qt::LeftDockWidgetArea, m_folderTreeDock);
    m_folderTreeDock->hide();
    connect(m_folderTree, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        const QString path = m_folderTreeModel->filePath(index);
        if (QFileInfo(path).isDir())
            activePanel()->setUri(VfsUri::parse(path).toString());
    });

    // The session Shelf collects entries from any panel. It is a dock so it
    // can stay open beside the panels without taking a column from them.
    m_shelfDock = new QDockWidget(tr("Shelf"), this);
    m_shelfDock->setObjectName(QStringLiteral("shelf"));
    m_shelfList = new QListWidget(m_shelfDock);
    m_shelfList->setObjectName(QStringLiteral("shelfList"));
    m_shelfList->setFrameShape(QFrame::NoFrame);
    m_shelfDock->setWidget(m_shelfList);
    m_shelfList->setAcceptDrops(true);
    m_shelfList->viewport()->setAcceptDrops(true);
    m_shelfList->installEventFilter(this);
    m_shelfList->viewport()->installEventFilter(this);
    addDockWidget(Qt::RightDockWidgetArea, m_shelfDock);
    m_shelfDock->hide();
    connect(m_shelfList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) {
                if (!item)
                    return;
                const QString uri = item->data(Qt::UserRole).toString();
                if (uri.isEmpty())
                    return;
                Panel *panel = activePanel();
                if (item->data(Qt::UserRole + 1).toBool()) {
                    panel->setUri(uri);
                } else {
                    panel->setUri(VfsUri::parentUri(uri));
                    panel->selectName(vfsLeafName(uri));
                }
                panel->focusLister();
            });
    auto *removeFromShelf = new QShortcut(QKeySequence::Delete, m_shelfList);
    removeFromShelf->setContext(Qt::WidgetWithChildrenShortcut);
    connect(removeFromShelf, &QShortcut::activated, this, [this]() {
        const int row = m_shelfList->currentRow();
        if (row < 0)
            return;
        m_shelf.removeAt(row);
        refreshShelfView();
    });

    // Operations dock: a live list of job reports, so waiting/running/
    // completed/failed/cancelled transfers can be watched without opening
    // the report dialog.
    m_operationsDock = new QDockWidget(tr("Operations"), this);
    m_operationsDock->setObjectName(QStringLiteral("operations"));
    auto *operationsContainer = new QWidget(m_operationsDock);
    auto *operationsLayout = new QVBoxLayout(operationsContainer);
    operationsLayout->setContentsMargins(4, 4, 4, 4);
    operationsLayout->setSpacing(4);
    m_operationsList = new QListWidget(operationsContainer);
    m_operationsList->setObjectName(QStringLiteral("operationsList"));
    m_operationsList->setFrameShape(QFrame::NoFrame);
    m_operationsList->setContextMenuPolicy(Qt::CustomContextMenu);
    operationsLayout->addWidget(m_operationsList, 1);

    auto *operationsButtons = new QHBoxLayout();
    auto *cancelButton = new QPushButton(tr("Cancel selected"), operationsContainer);
    auto *clearButton = new QPushButton(tr("Clear finished"), operationsContainer);
    operationsButtons->addWidget(cancelButton);
    operationsButtons->addWidget(clearButton);
    operationsButtons->addStretch();
    operationsLayout->addLayout(operationsButtons);
    m_operationsDock->setWidget(operationsContainer);
    addDockWidget(Qt::BottomDockWidgetArea, m_operationsDock);
    m_operationsDock->hide();

    // Per-panel shells: each panel keeps its own command line and scrollback in
    // this dock, so switching panels switches shells without losing either.
    // One shell is created lazily, the first time it is shown.
    m_shellDock = new QDockWidget(tr("Shell"), this);
    m_shellDock->setObjectName(QStringLiteral("shell"));
    m_shellStack = new QStackedWidget(m_shellDock);
    m_shellStack->setMinimumHeight(120);
    m_shellDock->setWidget(m_shellStack);
    addDockWidget(Qt::BottomDockWidgetArea, m_shellDock);
    m_shellDock->hide();

    connect(m_operationsList, &QListWidget::itemDoubleClicked, this, [this]() {
        CommandContext context;
        if (m_active) {
            context.sourcePath = m_active->uri();
            context.destPath = m_active->uri();
            context.selection = m_active->selection();
        }
        CommandRegistry::instance().run(QStringLiteral("view.jobReports"), context);
    });
    connect(m_operationsList, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                auto *item = m_operationsList->itemAt(pos);
                if (!item)
                    return;
                QMenu menu(this);
                auto *cancelAction = menu.addAction(tr("Cancel"));
                auto *clearAction = menu.addAction(tr("Clear finished"));
                const QString id = item->data(Qt::UserRole).toString();
                const bool cancellable = !id.isEmpty();
                cancelAction->setEnabled(cancellable);
                const QAction *chosen = menu.exec(m_operationsList->viewport()->mapToGlobal(pos));
                if (chosen == cancelAction)
                    cancelJob(id);
                else if (chosen == clearAction)
                    m_jobReports.clearCompleted();
                refreshOperationsView();
            });
    connect(cancelButton, &QPushButton::clicked, this, [this]() {
        if (auto *item = m_operationsList->currentItem())
            cancelJob(item->data(Qt::UserRole).toString());
    });
    connect(clearButton, &QPushButton::clicked, this, [this]() {
        m_jobReports.clearCompleted();
        refreshOperationsView();
        statusBar()->showMessage(tr("Finished job reports cleared."), 2500);
    });

    // Coalesce progress-driven rebuilds of the operations list so a fast
    // transfer does not rebuild it on every poll. Start and finish still rebuild
    // immediately, so the queue and the final state are never delayed.
    m_operationsRefreshTimer = new QTimer(this);
    m_operationsRefreshTimer->setSingleShot(true);
    connect(m_operationsRefreshTimer, &QTimer::timeout, this, [this]() {
        refreshOperationsView();
    });

    // Keep the coalesced timer from firing after the dock is hidden, and make
    // sure the list is rebuilt the moment it is shown again.
    connect(m_operationsDock, &QDockWidget::visibilityChanged, this,
            [this](bool visible) {
                if (!visible && m_operationsRefreshTimer)
                    m_operationsRefreshTimer->stop();
                refreshOperationsView();
            });

    newTab();

    m_active = m_source;
    setActivePanel(m_source);
    // Panels start in the default view; restoreSession() then lets a folder
    // with a remembered view open the way it was left.
    m_source->setViewMode(FolderViews::defaultMode());
    m_dest->setViewMode(FolderViews::defaultMode());
    restoreSession(startPath);

    setArchivePasswordProvider(&archivePasswordPrompt);

    registerCommands();
    registerExternalTools();
    loadBindings();
    buildButtonBank();
    buildMenus();
    buildPlaces();

    // A first run opens at the documented size; a restored session keeps the
    // geometry read from its own settings. The panels' width hint is wider,
    // so size the window only after the whole workspace exists.
    if (QSettings().value(QStringLiteral("window/geometry")).toByteArray().isEmpty())
        resize(1180, 640);

    if (!QSettings().value(QStringLiteral("ui/welcomeShown"), false).toBool())
        QTimer::singleShot(400, this, &MainWindow::showWelcome);

    // Clicks inside Miller columns and the path bars change focus without a
    // mouse press reaching Panel's own filter; follow focus as well so every
    // click establishes which side toolbar commands act on.
    connect(qApp, &QApplication::focusChanged, this,
            [this](QWidget *, QWidget *now) {
                if (!now)
                    return;
                for (const Tab &tab : m_tabs) {
                    if (tab.source && tab.source->isAncestorOf(now)) {
                        setActivePanel(tab.source);
                        return;
                    }
                    if (tab.dest && tab.dest->isAncestorOf(now)) {
                        setActivePanel(tab.dest);
                        return;
                    }
                }
            });

    // Sessions must survive every exit path, not only the window close button.
    connect(qApp, &QCoreApplication::aboutToQuit, this, &MainWindow::saveSession);

    statusBar()->showMessage(
        tr("Ctrl+K command palette  ·  Alt+C copy  ·  Alt+M move  ·  Tab switch panel"));
}

void MainWindow::wirePanel(Panel *panel)
{
    // A plain click used to update the lister's selection without telling the
    // window which side was active, so a toolbar command could act on the
    // previously active panel. Mouse and focus now both establish the side.
    connect(panel, &Panel::activationRequested, this,
            [this, panel]() { setActivePanel(panel); });

    connect(panel, &Panel::commandRequested, this, [this, panel](const QString &id) {
        // Make sure m_source/m_dest point at this panel's tab before running.
        for (const Tab &tab : m_tabs) {
            if (tab.source == panel || tab.dest == panel) {
                m_source = tab.source;
                m_dest = tab.dest;
                break;
            }
        }
        setActivePanel(panel);
        CommandContext context;
        context.sourcePath = m_source->uri();
        context.destPath = m_dest->uri();
        context.selection = panel->selection();
        CommandRegistry::instance().run(id, context);
    });

    connect(panel, &Panel::uriChanged, this, [this, panel](const QString &uri) {
        if (panel == m_active)
            setActivePanel(panel);

        if (auto *shell = m_shellPages.value(panel))
            shell->followUri(uri);

        // A tab is named after the folder in its source panel, which is how a
        // row of tabs stays readable once there are more than two.
        for (int i = 0; i < m_tabs.size(); ++i) {
            if (m_tabs.at(i).source == panel) {
                updateTabTitle(i);
                break;
            }
        }
    });

    connect(panel, &Panel::contextMenuRequested, this, [this, panel](const QPoint &globalPos) {
        for (const Tab &tab : m_tabs) {
            if (tab.source == panel || tab.dest == panel) {
                m_source = tab.source;
                m_dest = tab.dest;
                break;
            }
        }
        setActivePanel(panel);

        // Right-clicking an item selects it, so the menu talks about the row
        // under the cursor. Empty space keeps the selection, which is what the
        // "File menu" entry then operates on.
        ListerView *view = panel->view();
        const QModelIndex index = view->indexAt(view->viewport()->mapFromGlobal(globalPos));
        if (index.isValid()) {
            view->setCurrentIndex(index);
            if (!view->selectionModel()->isSelected(index))
                view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
        }

        showContextMenu(panel, globalPos, index.isValid());
    });

    // Dropping into a lister is the same operation as F5, so it goes through the
    // same cancellable task instead of blocking the model.
    connect(panel->model(), &DirModel::transferRequested, this,
            [this](const QVector<FileOps::CopyItem> &items, const QString &targetUri,
                   bool moveFiles) { runTransfer(items, targetUri, moveFiles); });

    // A drop that cannot even start (an unwritable or vanished destination)
    // says so in the status line instead of doing nothing at all.
    connect(panel->model(), &DirModel::dropRefused, this,
            [this](const QString &reason) { statusBar()->showMessage(reason, 6000); });

    // The same for a drag this panel refuses to start.
    connect(panel, &Panel::messageRequested, this,
            [this](const QString &text) { statusBar()->showMessage(text, 6000); });

    // A preview of an archive member or a remote file is read off the window
    // thread, as a task with progress and a stop.
    connect(panel, &Panel::previewFetchRequested, this,
            [this](Panel *which, const QString &uri, const QString &name, int generation,
                   const QSize &paneSize) {
                startPreviewFetch(which, uri, name, generation, paneSize);
            });
    connect(panel, &Panel::previewFetchCancelled, this,
            [this](Panel *which) { cancelPreviewFetch(which); });
}

Panel *MainWindow::inactivePanel() const
{
    return m_active == m_source ? m_dest : m_source;
}

void MainWindow::setActivePanel(Panel *panel)
{
    if (!panel)
        return;

    for (Tab &tab : m_tabs) {
        if (tab.source == panel || tab.dest == panel) {
            m_source = tab.source;
            m_dest = tab.dest;
            tab.active = panel;
            break;
        }
    }

    m_active = panel;
    m_source->setActive(panel == m_source);
    m_dest->setActive(panel == m_dest);
    updatePanelVisibility();
    syncShellToActivePanel();
}

ShellWidget *MainWindow::shellPage(Panel *panel)
{
    if (!panel)
        return nullptr;
    if (auto *existing = m_shellPages.value(panel))
        return existing;

    const QString start = Vfs::isLocal(panel->uri()) ? Vfs::localPathOf(panel->uri())
                                                     : QDir::homePath();
    auto *page = new ShellWidget(start, m_shellStack);
    page->followUri(panel->uri());
    m_shellStack->addWidget(page);
    m_shellPages.insert(panel, page);
    connect(panel, &QObject::destroyed, this, [this, panel]() { removeShellPage(panel); });
    return page;
}

void MainWindow::removeShellPage(Panel *panel)
{
    ShellWidget *page = m_shellPages.take(panel);
    if (!page)
        return;
    if (m_shellStack)
        m_shellStack->removeWidget(page);
    page->deleteLater();
}

void MainWindow::syncShellToActivePanel()
{
    if (!m_shellDock || !m_shellDock->isVisible() || !m_active)
        return;
    if (ShellWidget *page = shellPage(m_active))
        m_shellStack->setCurrentWidget(page);
}

void MainWindow::newTab(const QString &sourceUri)
{
    auto *page = new QWidget(m_tabWidget);
    auto *splitter = new QSplitter(Qt::Horizontal, page);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(1);
    auto *source = new Panel(splitter);
    auto *dest = new Panel(splitter);
    splitter->addWidget(source);
    splitter->addWidget(dest);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);

    Tab tab;
    tab.source = source;
    tab.dest = dest;
    tab.page = page;
    // A new tab opens on the side the user was working in. In Einn and Askr
    // only the active panel is visible, so always choosing the source would
    // switch the view to the other panel.
    tab.active = (m_active && m_active == m_dest) ? dest : source;
    m_tabs.append(tab);

    wirePanel(source);
    wirePanel(dest);

    // A new tab starts where the current one is, so it is a second view of the
    // same place rather than a detour through the home folder.
    if (m_source && m_dest) {
        source->model()->setShowHidden(m_source->model()->showHidden());
        dest->model()->setShowHidden(m_dest->model()->showHidden());
        source->setFolderSizesEnabled(m_source->model()->folderSizesEnabled());
        dest->setFolderSizesEnabled(m_dest->model()->folderSizesEnabled());
        source->setSort(m_source->sortColumn(), m_source->sortOrder());
        dest->setSort(m_dest->sortColumn(), m_dest->sortOrder());
        // A new tab opens with the current view modes; a folder with its own
        // remembered view still wins, because setUri() runs after this.
        source->setViewMode(m_source->viewMode());
        dest->setViewMode(m_dest->viewMode());
        source->setUri(sourceUri.isEmpty() ? m_source->uri() : sourceUri);
        dest->setUri(m_dest->uri());
    }

    source->setPreviewVisible(m_previewVisible);
    dest->setPreviewVisible(m_previewVisible);

    const int index = m_tabWidget->addTab(page, tr("Tab %1").arg(m_tabs.size()));
    m_tabWidget->setCurrentIndex(index);
    switchTab(index);
    updateTabTitle(index);
}

void MainWindow::updateTabTitle(int index)
{
    if (index < 0 || index >= m_tabs.size() || index >= m_tabWidget->count())
        return;

    Panel *panel = m_tabs.at(index).source;
    if (!panel)
        return;

    QString title = vfsLeafName(panel->uri());
    if (title.isEmpty())
        title = tr("Tab %1").arg(index + 1);

    m_tabWidget->setTabText(
        index, m_tabWidget->fontMetrics().elidedText(title, Qt::ElideMiddle, 180));
    // A tooltip is display text like the address bar, so a server password
    // must never show up in it.
    m_tabWidget->setTabToolTip(index, VfsUri::redactCredentials(panel->uri()));
}

void MainWindow::closeTab(int index)
{
    if (m_tabs.size() <= 1)
        return; // keep at least one tab
    if (index < 0 || index >= m_tabs.size())
        return;

    Tab tab = m_tabs.takeAt(index);
    if (tab.source)
        tab.source->deleteLater();
    if (tab.dest)
        tab.dest->deleteLater();
    if (tab.page)
        tab.page->deleteLater();
    m_tabWidget->removeTab(index);

    if (m_tabWidget->count() > 0)
        switchTab(m_tabWidget->currentIndex());
}

void MainWindow::switchTab(int index)
{
    if (index < 0 || index >= m_tabs.size())
        return;
    m_source = m_tabs[index].source;
    m_dest = m_tabs[index].dest;
    if (m_source) {
        // Go back to the side the user last worked in for this tab.
        Panel *target = m_tabs[index].active;
        if (target != m_source && target != m_dest)
            target = m_source;
        setActivePanel(target);
    }
}

void MainWindow::navigateInto(Panel *panel)
{
    if (!panel)
        return;

    const QModelIndex index = panel->view()->currentIndex();
    if (!index.isValid())
        return;

    const QString uri = index.data(DirModel::UriRole).toString();
    bool isDir = index.data(DirModel::IsDirRole).toBool();

    // A name with no QString form is opened by its bytes: the URL carries them
    // percent-encoded, and the desktop decodes the same bytes before it runs
    // the program. A lossy QString path here would open nothing.
    const Entry rawEntry = index.data(DirModel::EntryRole).value<Entry>();
    if (Vfs::isLocal(uri) && !rawEntry.rawName.isEmpty()) {
        QDesktopServices::openUrl(
            RawName::fileUrl(RawName::path(QFile::encodeName(Vfs::localPathOf(panel->uri())),
                                           rawEntry.rawName)));
        return;
    }

    // The kind of a row can be unknown for a moment: a very large folder paints
    // its names before their metadata arrives. A local entry's kind is one stat
    // away, so open the folder here instead of handing it to another program.
    if (Vfs::isLocal(uri))
        isDir = QFileInfo(Vfs::localPathOf(uri)).isDir();

    if (isDir) {
        panel->setUri(uri);
        panel->focusLister();
        return;
    }

    // A zip, tar or 7z is a folder as far as this program is concerned.
    if (VfsUri::looksLikeArchive(uri)) {
        panel->setUri(VfsUri::archiveUriFor(uri));
        panel->focusLister();
        return;
    }

    if (Vfs::isLocal(uri)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Vfs::localPathOf(uri)));
        return;
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    const QString local = TemporaryCopy::ofUri(uri, &error);
    QApplication::restoreOverrideCursor();

    if (local.isEmpty()) {
        QMessageBox::warning(this, tr("Open"), error);
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(local));
}

void MainWindow::clipboardCopy(bool cut)
{
    Panel *panel = activePanel();
    const QStringList uris = panel->selectedUris();
    if (uris.isEmpty()) {
        statusBar()->showMessage(tr("Select something first."), 4000);
        return;
    }

    QVector<Entry> rawEntries;
    for (const Entry &entry : panel->selectedEntries()) {
        if (!entry.rawName.isEmpty())
            rawEntries.append(entry);
    }

    QMimeData *mime = new QMimeData();
    QList<QUrl> urls;
    for (const QString &uri : uris) {
        // A name with no URL form travels in the byte payload below, never as
        // a URL with replacement characters in it.
        bool raw = false;
        for (const Entry &entry : rawEntries) {
            if (entry.name == vfsLeafName(uri)) {
                raw = true;
                break;
            }
        }
        if (raw)
            continue;

        if (Vfs::isLocal(uri))
            urls.append(QUrl::fromLocalFile(Vfs::localPathOf(uri)));
        else
            urls.append(QUrl(uri));
    }
    if (!urls.isEmpty())
        mime->setUrls(urls);

    // The bytes a URL cannot carry: the source folder, then one name per line,
    // each percent-encoded. A paste decodes them and calls the same RawName
    // copy the copy command uses, so there is one path, not two.
    if (!rawEntries.isEmpty() && Vfs::isLocal(panel->uri())) {
        QByteArray payload
            = RawName::encodePath(QFile::encodeName(Vfs::localPathOf(panel->uri())));
        payload += '\n';
        for (const Entry &entry : rawEntries) {
            payload += RawName::encodePath(entry.rawName);
            payload += '\n';
        }
        mime->setData(QStringLiteral("application/x-listista-raw-names"), payload);
    }

    // Mark a cut inside the clipboard data itself instead of in a window flag:
    // pasting something copied in another application must never become a
    // move of whatever this window cut earlier.
    m_cutToken.clear();
    if (cut) {
        m_cutToken = QUuid::createUuid().toString(QUuid::WithoutBraces);
        mime->setData(QStringLiteral("application/x-listista-cut"), m_cutToken.toUtf8());
    }

    QApplication::clipboard()->setMimeData(mime);
    statusBar()->showMessage(cut ? tr("Cut to clipboard.") : tr("Copied to clipboard."), 4000);
}

void MainWindow::clipboardPaste()
{
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    const bool hasRawPayload
        = mime && mime->hasFormat(QStringLiteral("application/x-listista-raw-names"));
    if (!mime || (!mime->hasUrls() && !hasRawPayload)) {
        statusBar()->showMessage(tr("The clipboard has no files."), 4000);
        return;
    }

    const bool cut = !m_cutToken.isEmpty()
        && mime->hasFormat(QStringLiteral("application/x-listista-cut"))
        && mime->data(QStringLiteral("application/x-listista-cut")) == m_cutToken.toUtf8();

    Panel *panel = activePanel();

    // The byte payload: the source folder first, then one name per line.
    QVector<Entry> rawEntries;
    QByteArray rawSourceDir;
    if (hasRawPayload) {
        const QList<QByteArray> lines
            = mime->data(QStringLiteral("application/x-listista-raw-names")).split('\n');
        for (const QByteArray &line : lines) {
            if (line.isEmpty())
                continue;
            if (rawSourceDir.isEmpty()) {
                rawSourceDir = RawName::decodePath(line);
                continue;
            }
            Entry entry;
            entry.rawName = RawName::decodePath(line);
            entry.name = RawName::display(entry.rawName);
            rawEntries.append(entry);
        }
        // A payload that cannot be ours, or that carries anything but plain
        // leaf names, is refused here: no task starts, so a damaged payload
        // cannot create, probe or overwrite a name before it is rejected.
        bool damaged = rawSourceDir.isEmpty() || rawSourceDir.contains('\0')
            || !rawSourceDir.startsWith('/');
        for (const Entry &entry : rawEntries) {
            if (!RawName::isPlainName(entry.rawName))
                damaged = true;
        }
        if (rawEntries.isEmpty() || damaged) {
            statusBar()->showMessage(tr("The clipboard data is damaged; nothing was pasted."), 6000);
            return;
        }
    }

    if (!rawEntries.isEmpty()) {
        if (!Vfs::isLocal(panel->uri())) {
            statusBar()->showMessage(
                RawName::unsupported(
                    rawEntries.first().name,
                    tr("pasting into a location that is not a local folder")),
                6000);
            return;
        }
        if (!Vfs::writableLocation(panel->uri())) {
            statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
            return;
        }

        const QByteArray targetDir = QFile::encodeName(Vfs::localPathOf(panel->uri()));
        if (targetDir == rawSourceDir) {
            statusBar()->showMessage(tr("The items are already in this folder."), 6000);
            return;
        }
        const QString title = cut ? tr("Moving %1 into %2") : tr("Pasting %1 into %2");
        startRawTransfer(rawEntries, rawSourceDir, targetDir, cut,
                         title.arg(itemCount(int(rawEntries.size())),
                                   Panel::displayFor(panel->uri())),
                         cut ? tr("Moved %1 item(s).") : tr("Pasted %1 item(s)."));
    }

    QVector<FileOps::CopyItem> items;
    for (const QUrl &url : mime->urls()) {
        FileOps::CopyItem item;
        if (url.isLocalFile()) {
            // Build the URI from the path directly. QUrl::toString() would
            // percent-encode spaces and % signs, and the file name would no
            // longer be the one the user selected.
            const QString path = url.toLocalFile();
            item.uri = QStringLiteral("file://") + path;
            item.isDir = QFileInfo(path).isDir() && !QFileInfo(path).isSymLink();
        } else {
            item.uri = url.toString();
            item.isDir = false;
        }
        items.append(item);
    }

    if (!items.isEmpty())
        runTransfer(items, panel->uri(), cut);
}

void MainWindow::viewFiles(bool edit)
{
    Panel *panel = activePanel();
    const QStringList uris = panel->selectedUris();
    if (uris.isEmpty()) {
        statusBar()->showMessage(tr("Select something first."), 4000);
        return;
    }

    // A raw-named entry has no lossless QString path, so the viewer keeps its
    // name as bytes and reads/writes through the byte path instead.
    const QVector<Entry> selectedEntries = panel->selectedEntries();
    QHash<QString, QByteArray> rawNameByUri;
    for (int i = 0; i < uris.size() && i < selectedEntries.size(); ++i)
        if (!selectedEntries[i].rawName.isEmpty())
            rawNameByUri.insert(uris[i], selectedEntries[i].rawName);

    for (const QString &uri : uris) {
        const QString name = vfsLeafName(uri);

        const QByteArray rawName = rawNameByUri.value(uri);
        const bool rawLocal = Vfs::isLocal(uri) && !rawName.isEmpty();
        const QByteArray rawPath = rawLocal
            ? RawName::path(QFile::encodeName(Vfs::localPathOf(panel->uri())), rawName)
            : QByteArray();
        const QString local = Vfs::isLocal(uri) && !rawLocal ? Vfs::localPathOf(uri) : QString();

        // Binary or non-text: hand off to the system viewer/editor.
        QMimeDatabase db;
        bool isText = false;
        if (local.isEmpty() || rawLocal) {
            // The lossy QString path cannot be handed to a MIME lookup, so a
            // raw local name and a remote/archive entry share the suffix rule.
            isText = name.endsWith(QLatin1String(".txt")) || name.endsWith(QLatin1String(".md"))
                     || name.endsWith(QLatin1String(".cpp")) || name.endsWith(QLatin1String(".h"))
                     || name.endsWith(QLatin1String(".py")) || name.endsWith(QLatin1String(".js"));
        } else {
            const QMimeType mime = db.mimeTypeForFile(local);
            isText = mime.name().startsWith(QStringLiteral("text/"))
                     || mime.name() == QLatin1String("application/json")
                     || mime.name() == QLatin1String("application/xml");
        }

        if (!isText) {
            if (rawLocal) {
                // A raw-named binary is opened by its bytes: the URL carries
                // them percent-encoded, and the desktop decodes them.
                QDesktopServices::openUrl(RawName::fileUrl(rawPath));
                continue;
            }
            // Fetch remote/archive entries to a temp file first.
            QString target = local;
            if (target.isEmpty()) {
                QString error;
                target = TemporaryCopy::ofUri(uri, &error);
                if (target.isEmpty()) {
                    QMessageBox::warning(this, tr("Open"), error);
                    continue;
                }
            }
            QDesktopServices::openUrl(QUrl::fromLocalFile(target));
            continue;
        }

        // Read the content. A failed read must not open an empty editor that
        // would then save over the original.
        QString content;
        QString tempPath;
        bool needUpload = false;
        bool readable = false;
        QDateTime diskModified;
        qint64 diskSize = -1;
        // The text is written back in the encoding it was read in: saving a
        // Latin-1 file as UTF-8 silently rewrites every accented character.
        TextDiff::Encoding encoding = TextDiff::Encoding::Utf8;
        // A file written on Windows uses CRLF; the editor itself only holds
        // '\n', so the line endings are put back on save.
        bool crlf = false;
        if (rawLocal) {
            // Read the raw-named file through its bytes: a QString path would
            // carry replacement characters and open the wrong file or none.
            readable = RawText::readRawFileText(rawPath, &content, &encoding, &crlf,
                                                &diskModified, &diskSize);
        } else if (Vfs::isLocal(uri)) {
            const QString path = Vfs::localPathOf(uri);
            QFile f(path);
            // Opening a pipe or a device would wait for data that is not there
            // and freeze the window. It is left unread and the warning below
            // says it was not opened.
            const QFileInfo localInfo(path);
            const bool special = localInfo.exists() && !localInfo.isFile()
                && !localInfo.isDir() && !localInfo.isSymLink();
            if (!special && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QByteArray raw = f.readAll();
                f.close();
                bool latin1 = false;
                content = TextDiff::decodeText(raw, true, &latin1);
                encoding = latin1 ? TextDiff::Encoding::Latin1 : TextDiff::Encoding::Utf8;
                crlf = TextDiff::usesCrLf(raw);
                readable = true;
                diskModified = QFileInfo(path).lastModified();
                diskSize = QFileInfo(path).size();
            }
        } else {
            QString error;
            tempPath = TemporaryCopy::ofUri(uri, &error);
            if (tempPath.isEmpty()) {
                QMessageBox::warning(this, tr("Open"), error);
                continue;
            }
            QFile f(tempPath);
            if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QByteArray raw = f.readAll();
                f.close();
                bool latin1 = false;
                content = TextDiff::decodeText(raw, true, &latin1);
                encoding = latin1 ? TextDiff::Encoding::Latin1 : TextDiff::Encoding::Utf8;
                crlf = TextDiff::usesCrLf(raw);
                readable = true;
            }
            needUpload = Vfs::instance().writable(VfsUri::parentUri(uri));
        }

        if (!readable) {
            QMessageBox::warning(this, tr("Open"),
                                 tr("Could not read %1. It was not opened, so nothing "
                                    "can overwrite it.")
                                     .arg(name));
            continue;
        }

        // Saving stays open on failure: the text the user typed is never
        // thrown away because a write, an upload or a replaced-on-disk check
        // went wrong.
        // A local file the user cannot write is viewed, not saved: replacing
        // it through a rename would quietly bypass its mode.
        // A raw name has no lossless QString path, so its writability is
        // asked of the byte path itself; the lossy path does not exist.
        const bool writable = rawLocal
            ? RawText::isWritable(rawPath)
            : Vfs::isLocal(uri) ? QFileInfo(Vfs::localPathOf(uri)).isWritable() : needUpload;
        const bool canSave = edit && writable;
        bool saved = false;
        while (!saved) {
            QDialog dialog(this);
            dialog.setWindowTitle(edit ? tr("Edit — %1").arg(name) : tr("View — %1").arg(name));
            dialog.resize(720, 480);
            auto *layout = new QVBoxLayout(&dialog);
            auto *editor = new QPlainTextEdit(&dialog);
            editor->setPlainText(content);
            editor->setReadOnly(!canSave);
            layout->addWidget(editor);
            if (edit && !canSave) {
                auto *note = new QLabel(tr("This file or location is read-only, so the text "
                                          "can be viewed only."),
                                        &dialog);
                note->setWordWrap(true);
                layout->addWidget(note);
            }
            auto *buttons = new QDialogButtonBox(&dialog);
            if (canSave) {
                buttons->addButton(QDialogButtonBox::Save);
                buttons->addButton(QDialogButtonBox::Cancel);
            } else {
                buttons->addButton(QDialogButtonBox::Close);
            }
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

            if (dialog.exec() != QDialog::Accepted || !canSave)
                break;

            // Write the text back in the file's own encoding. Text that the
            // encoding cannot hold (an emoji in a Latin-1 file) is refused
            // instead of being replaced with question marks.
            bool lossless = false;
            QByteArray newData = TextDiff::encodeText(editor->toPlainText(), encoding,
                                                     &lossless);
            if (!lossless) {
                QMessageBox::warning(this, tr("Save"),
                                     tr("%1 is not UTF-8, and the text now has characters "
                                        "it cannot hold. Nothing was saved.")
                                         .arg(name));
                content = editor->toPlainText();
                continue;
            }
            // The editor only holds '\n'; a CRLF file keeps its own line
            // endings instead of every line changing under the save.
            newData = TextDiff::withLineEndings(newData, crlf);

            if (rawLocal) {
                QDateTime nowModified;
                qint64 nowSize = -1;
                if (RawText::statRawFile(rawPath, &nowModified, &nowSize)) {
                    if (nowModified != diskModified || nowSize != diskSize) {
                        const auto answer = QMessageBox::question(
                            this, tr("Edit — %1").arg(name),
                            tr("%1 changed on disk while it was open. Replace those changes?")
                                .arg(name),
                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                        if (answer != QMessageBox::Yes) {
                            // Reload what is on disk now and reopen the editor,
                            // so the user sees the external text instead of
                            // retrying a save against a stale snapshot.
                            RawText::readRawFileText(rawPath, &content, &encoding, &crlf,
                                                     &diskModified, &diskSize);
                            continue;
                        }
                    }
                }
                const QString tempDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                    + QStringLiteral("/lister-edit");
                QDir().mkpath(tempDir);
                const QString tempPath = QDir(tempDir).filePath(name);
                QString saveError;
                if (!FileOps::writeFileAtomically(tempPath, newData, &saveError)) {
                    QMessageBox::warning(this, tr("Save"),
                                         saveError.isEmpty() ? tr("Could not save %1.").arg(name)
                                                             : saveError);
                    content = editor->toPlainText();
                    continue;
                }
                QString copyError;
                if (!RawName::copyEntry(QFile::encodeName(tempPath), rawPath,
                                        FileOps::Progress(), &copyError, nullptr, true)) {
                    QFile::remove(tempPath);
                    QMessageBox::warning(this, tr("Save"),
                                         copyError.isEmpty() ? tr("Could not save %1.").arg(name)
                                                             : copyError);
                    content = editor->toPlainText();
                    continue;
                }
                QFile::remove(tempPath);
                saved = true;
                continue;
            }

            if (Vfs::isLocal(uri)) {
                const QString path = Vfs::localPathOf(uri);
                const QFileInfo now(path);
                if (now.exists()
                    && (now.lastModified() != diskModified || now.size() != diskSize)) {
                    const auto answer = QMessageBox::question(
                        this, tr("Edit — %1").arg(name),
                        tr("%1 changed on disk while it was open. Replace those changes?")
                            .arg(name),
                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                    if (answer != QMessageBox::Yes) {
                        content = editor->toPlainText();
                        continue;
                    }
                }

                QString saveError;
                if (!FileOps::writeFileAtomically(path, newData, &saveError)) {
                    QMessageBox::warning(this, tr("Save"),
                                         saveError.isEmpty() ? tr("Could not save %1.").arg(name)
                                                             : saveError);
                    content = editor->toPlainText();
                    continue;
                }
                saved = true;
                continue;
            }

            const QString tempDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                + QStringLiteral("/lister-edit");
            QDir().mkpath(tempDir);
            const QString savePath = QDir(tempDir).filePath(name);
            QFile f(savePath);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)
                || f.write(newData) != newData.size()) {
                f.close();
                QFile::remove(savePath);
                QMessageBox::warning(this, tr("Save"),
                                     tr("Could not prepare the edited copy of %1.").arg(name));
                content = editor->toPlainText();
                continue;
            }
            f.close();

            QString saveError;
            const bool uploaded
                = Vfs::instance().put(VfsUri::parentUri(uri), name, savePath, &saveError, true);
            QFile::remove(savePath);
            if (!uploaded) {
                QMessageBox::warning(this, tr("Save"),
                                     saveError.isEmpty() ? tr("Could not save %1.").arg(name)
                                                         : saveError);
                content = editor->toPlainText();
                continue;
            }
            saved = true;
        }
    }
}

namespace {
// A table cell in the Find results list that sorts by the value stored under
// UserRole + 3: a number for Size, a date for Modified, text for Name/Folder.
// Unknown sizes are stored as the largest number and unknown dates as an
// invalid date, so both sort after known values in ascending order. Equal
// keys compare the tie text in UserRole + 4, which makes the order a total
// order and keeps repeated sorts stable.
class FindResultItem : public QTableWidgetItem
{
public:
    using QTableWidgetItem::QTableWidgetItem;

    bool operator<(const QTableWidgetItem &other) const override
    {
        const QVariant left = data(Qt::UserRole + 3);
        const QVariant right = other.data(Qt::UserRole + 3);
        if (left.typeId() == QMetaType::QDateTime
            && right.typeId() == QMetaType::QDateTime) {
            const QDateTime a = left.toDateTime();
            const QDateTime b = right.toDateTime();
            if (a.isValid() != b.isValid())
                return a.isValid();
            if (a != b)
                return a < b;
        } else if (left.typeId() == QMetaType::LongLong
                   && right.typeId() == QMetaType::LongLong) {
            const qint64 a = left.toLongLong();
            const qint64 b = right.toLongLong();
            if (a != b)
                return a < b;
        } else {
            const QString a = left.toString();
            const QString b = right.toString();
            const int folded = QString::compare(a, b, Qt::CaseInsensitive);
            if (folded != 0)
                return folded < 0;
            const int exact = QString::compare(a, b, Qt::CaseSensitive);
            if (exact != 0)
                return exact < 0;
        }
        const QString leftTie = data(Qt::UserRole + 4).toString();
        const QString rightTie = other.data(Qt::UserRole + 4).toString();
        const int foldedTie = QString::compare(leftTie, rightTie, Qt::CaseInsensitive);
        if (foldedTie != 0)
            return foldedTie < 0;
        return QString::compare(leftTie, rightTie, Qt::CaseSensitive) < 0;
    }
};
} // namespace

void MainWindow::findFiles()
{
    Panel *panel = activePanel();
    const bool localRoot = Vfs::isLocal(panel->uri());

    QDialog criteria(this);
    criteria.setWindowTitle(tr("Find files"));
    auto *form = new QFormLayout(&criteria);
    auto *nameEdit = new QLineEdit(&criteria);
    nameEdit->setObjectName(QStringLiteral("findName"));
    auto *modeCombo = new QComboBox(&criteria);
    modeCombo->setObjectName(QStringLiteral("findMode"));
    modeCombo->addItem(tr("Contains text"), int(SearchScan::Query::NameMatch::Contains));
    modeCombo->addItem(tr("Glob (* and ?)"), int(SearchScan::Query::NameMatch::Glob));
    modeCombo->addItem(tr("Regular expression"), int(SearchScan::Query::NameMatch::Regex));
    auto *extEdit = new QLineEdit(&criteria);
    auto *minSize = new QLineEdit(&criteria);
    auto *maxSize = new QLineEdit(&criteria);
    auto *daysEdit = new QLineEdit(&criteria);
    auto *dirsCheck = new QCheckBox(tr("Include folders"), &criteria);
    dirsCheck->setObjectName(QStringLiteral("findDirs"));
    dirsCheck->setChecked(false);
    auto *contentCheck = new QCheckBox(tr("Search inside text files"), &criteria);
    contentCheck->setObjectName(QStringLiteral("findContent"));
    contentCheck->setChecked(false);
    contentCheck->setEnabled(localRoot);
    // Content search reads the plain text in the name field. A glob or a
    // regular expression only filters names, so the option is off and locked
    // in those modes instead of quietly doing something else.
    const auto updateContentOption = [&]() {
        const bool plain
            = modeCombo->currentData().toInt() == int(SearchScan::Query::NameMatch::Contains);
        if (!plain)
            contentCheck->setChecked(false);
        contentCheck->setEnabled(localRoot && plain);
        contentCheck->setToolTip(!localRoot
            ? tr("Content search reads local files only. This search matches names, sizes "
                 "and dates in the archive or remote folder.")
            : plain
                ? tr("Also match text files whose contents contain the text above. Binary "
                     "files are not read.")
                : tr("Content search uses plain text only. Choose Contains text to search "
                     "inside files."));
    };

    // Saved search criteria: store the current set of filters under a name and
    // recall it later, so a search that is run often does not have to be
    // retyped.
    auto *savedRow = new QWidget(&criteria);
    auto *savedLayout = new QHBoxLayout(savedRow);
    savedLayout->setContentsMargins(0, 0, 0, 0);
    auto *savedCombo = new QComboBox(savedRow);
    savedCombo->setEditable(false);
    savedCombo->setMinimumWidth(160);
    auto *saveButton = new QPushButton(tr("Save…"), savedRow);
    auto *deleteButton = new QPushButton(tr("Delete"), savedRow);
    savedLayout->addWidget(savedCombo, 1);
    savedLayout->addWidget(saveButton);
    savedLayout->addWidget(deleteButton);

    const auto loadSavedList = [&]() {
        QSettings settings;
        const QVariantList list = settings.value(QStringLiteral("search/saved")).toList();
        savedCombo->clear();
        savedCombo->addItem(tr("(none)"));
        for (const QVariant &entry : list) {
            const QVariantMap map = entry.toMap();
            savedCombo->addItem(map.value(QStringLiteral("name")).toString(), map);
        }
    };
    const auto applySaved = [&](const QVariantMap &map) {
        if (map.isEmpty())
            return;
        nameEdit->setText(map.value(QStringLiteral("nameContains")).toString());
        const int mode = map.value(QStringLiteral("nameMatch"),
                                   int(SearchScan::Query::NameMatch::Contains)).toInt();
        const int modeIndex = modeCombo->findData(mode);
        if (modeIndex >= 0)
            modeCombo->setCurrentIndex(modeIndex);
        extEdit->setText(map.value(QStringLiteral("extension")).toString());
        minSize->setText(map.value(QStringLiteral("minSize")).toString());
        maxSize->setText(map.value(QStringLiteral("maxSize")).toString());
        daysEdit->setText(map.value(QStringLiteral("days")).toString());
        dirsCheck->setChecked(map.value(QStringLiteral("includeDirs")).toBool());
        const bool plain
            = modeCombo->currentData().toInt() == int(SearchScan::Query::NameMatch::Contains);
        contentCheck->setChecked(plain && map.value(QStringLiteral("searchContents")).toBool());
        updateContentOption();
    };
    loadSavedList();
    connect(modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &criteria,
            [&](int) { updateContentOption(); });
    connect(savedCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &criteria,
            [&, applySaved](int index) {
                if (index <= 0)
                    return;
                const QVariantMap map = savedCombo->itemData(index).toMap();
                applySaved(map);
            });
    connect(saveButton, &QPushButton::clicked, &criteria, [&]() {
        bool accepted = false;
        const QString name = QInputDialog::getText(&criteria, tr("Save search"),
                                                   tr("Name:"), QLineEdit::Normal,
                                                   QString(), &accepted);
        if (!accepted || name.trimmed().isEmpty())
            return;
        QVariantMap map;
        map.insert(QStringLiteral("name"), name.trimmed());
        map.insert(QStringLiteral("nameContains"), nameEdit->text().trimmed());
        map.insert(QStringLiteral("nameMatch"), modeCombo->currentData().toInt());
        map.insert(QStringLiteral("extension"), extEdit->text().trimmed());
        map.insert(QStringLiteral("minSize"), minSize->text().trimmed());
        map.insert(QStringLiteral("maxSize"), maxSize->text().trimmed());
        map.insert(QStringLiteral("days"), daysEdit->text().trimmed());
        map.insert(QStringLiteral("includeDirs"), dirsCheck->isChecked());
        map.insert(QStringLiteral("searchContents"), contentCheck->isChecked());

        QSettings settings;
        QVariantList list = settings.value(QStringLiteral("search/saved")).toList();
        // Replace an existing entry with the same name instead of duplicating.
        for (int i = 0; i < list.size();) {
            if (list.at(i).toMap().value(QStringLiteral("name")).toString() == name.trimmed())
                list.removeAt(i);
            else
                ++i;
        }
        list.append(map);
        // Through the validated writer, like every other write the window
        // makes: an unreadable settings file must not be replaced.
        QMap<QString, QVariant> updates;
        updates.insert(QStringLiteral("search/saved"), list);
        QString saveError;
        if (!SettingsSafety::updateSettings(settings.fileName(), updates, &saveError)) {
            QMessageBox::warning(&criteria, tr("Save search"), saveError);
            return;
        }
        loadSavedList();
        const int idx = savedCombo->findText(name.trimmed());
        if (idx >= 0)
            savedCombo->setCurrentIndex(idx);
    });
    connect(deleteButton, &QPushButton::clicked, &criteria, [&]() {
        const int index = savedCombo->currentIndex();
        if (index <= 0)
            return;
        const QString name = savedCombo->currentText();
        QSettings settings;
        QVariantList list = settings.value(QStringLiteral("search/saved")).toList();
        for (int i = 0; i < list.size();) {
            if (list.at(i).toMap().value(QStringLiteral("name")).toString() == name)
                list.removeAt(i);
            else
                ++i;
        }
        settings.setValue(QStringLiteral("search/saved"), list);
        loadSavedList();
    });

    form->addRow(tr("Saved"), savedRow);
    form->addRow(tr("Name"), nameEdit);
    form->addRow(tr("Match"), modeCombo);
    form->addRow(tr("Extension"), extEdit);
    form->addRow(tr("Min size (KB)"), minSize);
    form->addRow(tr("Max size (KB)"), maxSize);
    form->addRow(tr("Modified within (days)"), daysEdit);
    form->addRow(dirsCheck);
    form->addRow(contentCheck);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &criteria);
    form->addRow(buttons);
    // Check the pattern before the dialog closes, so a mistyped regular
    // expression keeps the criteria on screen for a fix.
    connect(buttons, &QDialogButtonBox::accepted, &criteria, [&]() {
        SearchScan::Query probe;
        probe.nameContains = nameEdit->text().trimmed();
        probe.nameMatch
            = static_cast<SearchScan::Query::NameMatch>(modeCombo->currentData().toInt());
        QString error;
        if (!SearchScan::validateNamePattern(probe, &error)) {
            QMessageBox::warning(&criteria, tr("Find files"), error);
            return;
        }
        criteria.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &criteria, &QDialog::reject);
    updateContentOption();
    if (criteria.exec() != QDialog::Accepted)
        return;

    const QString needle = nameEdit->text().trimmed();
    const auto nameMode
        = static_cast<SearchScan::Query::NameMatch>(modeCombo->currentData().toInt());
    const QString ext = extEdit->text().trimmed();

    // A size that is not a number used to become a bound of zero, so "max size
    // abc" quietly searched for empty files only. Every bound is validated
    // before the search starts instead.
    const QString minText = minSize->text().trimmed();
    const QString maxText = maxSize->text().trimmed();
    const QString daysText = daysEdit->text().trimmed();
    bool minOk = true;
    bool maxOk = true;
    bool daysOk = true;
    const qint64 minKb = minText.isEmpty() ? 0 : minText.toLongLong(&minOk);
    const qint64 maxKb = maxText.isEmpty() ? -1 : maxText.toLongLong(&maxOk);
    const int dayCount = daysText.isEmpty() ? -1 : daysText.toInt(&daysOk);
    if (!minOk || !maxOk || !daysOk || minKb < 0 || maxKb < -1 || dayCount < -1) {
        QMessageBox::information(&criteria, tr("Find files"),
                                 tr("The size fields take a number of kB and the age field a "
                                    "number of days."));
        return;
    }
    const qint64 minBytes = minKb * 1024;
    const qint64 maxBytes = maxKb < 0 ? -1 : maxKb * 1024;
    const int days = dayCount;
    const QDateTime cutoff = days > 0 ? QDateTime::currentDateTime().addDays(-days) : QDateTime();

    const QString root = localRoot ? Vfs::localPathOf(panel->uri()) : panel->uri();

    SearchScan::Query query;
    query.nameMatch = nameMode;
    query.nameContains = needle;
    query.extension = ext;
    query.minBytes = minBytes;
    query.maxBytes = maxBytes;
    query.modifiedAfter = cutoff;
    query.includeFolders = dirsCheck->isChecked();
    query.searchContents = localRoot && contentCheck->isChecked()
        && nameMode == SearchScan::Query::NameMatch::Contains;
    query.maximumResults = 5000;

    QProgressDialog progress(tr("Searching…"), tr("Cancel"), 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);

    // The scan runs on a worker thread: painting, scrolling and the Cancel
    // button keep answering however large the folder is.
    // A local match is an absolute path; a VFS match is a full entry URI.
    const auto describe = [localRoot, root](const QString &uri) {
        if (localRoot)
            return QDir(root).relativeFilePath(uri);
        QString relative = uri;
        if (relative.startsWith(root))
            relative.remove(0, root.size());
        while (relative.startsWith(QLatin1Char('!')) || relative.startsWith(QLatin1Char('/')))
            relative.remove(0, 1);
        return relative.isEmpty() ? vfsLeafName(uri) : relative;
    };

    SearchScan::Result result;
    QEventLoop loop;
    SearchTask *search = localRoot ? SearchTask::start(root, query, this)
                                   : SearchTask::startVfs(root, query, this);
    connect(search, &SearchTask::progress, &progress,
            [&progress, describe](int scanned, int found, const QString &current) {
                progress.setLabelText(tr("%1 entries scanned, %2 matches\n%3")
                                          .arg(scanned)
                                          .arg(found)
                                          .arg(describe(current)));
            });
    connect(&progress, &QProgressDialog::canceled, search, &SearchTask::cancel);
    connect(search, &SearchTask::finished, &loop,
            [&result, &loop](const SearchScan::Result &finished) {
                result = finished;
                loop.quit();
            });
    progress.show();
    loop.exec();
    progress.close();
    // The scan is finished. Release the task and its watcher now instead of
    // keeping one object per search until the window closes.
    search->deleteLater();

    const QStringList matches = result.matches;
    const QString resultText = SearchScan::summary(result);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Find results"));
    dialog.resize(820, 500);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(resultText, &dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto *table = new QTableWidget(0, 4, &dialog);
    table->setObjectName(QStringLiteral("findResults"));
    table->setHorizontalHeaderLabels({tr("Name"), tr("Folder"), tr("Size"), tr("Modified")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setSortingEnabled(false);

    // The exact bytes travel with each row so a name that is not valid UTF-8
    // can still be opened and revealed. Size and date come from the scan, read
    // on the worker thread, so filling the table does no file I/O here.
    // Updates are off while rows go in and the two auto-width columns are
    // sized once at the end, so a large result list builds in one pass.
    table->setUpdatesEnabled(false);
    for (int i = 0; i < matches.size(); ++i) {
        const QString uri = matches.at(i);
        const QByteArray raw = i < result.rawMatches.size() ? result.rawMatches.at(i)
                                                          : QByteArray();
        const bool isDir = i < result.matchIsDir.size() && result.matchIsDir.at(i);
        const QString name = vfsLeafName(uri);

        QString folder;
        if (localRoot) {
            const QString parent = VfsUri::parentUri(uri);
            const QString relative = QDir(root).relativeFilePath(parent);
            folder = relative == QLatin1String(".") ? QString() : QDir::toNativeSeparators(relative);
        } else {
            // The address must not show a server password, just as the address
            // bar and the Shelf tooltip hide it.
            folder = VfsUri::redactCredentials(VfsUri::parentUri(uri));
        }

        const qint64 size = i < result.matchSizes.size() ? result.matchSizes.at(i) : -1;
        const QDateTime modified = i < result.matchModified.size()
            ? result.matchModified.at(i)
            : QDateTime();
        // Ties in any column compare this text, so equal keys keep one stable
        // order that does not depend on the sort algorithm.
        const QString tie = name + QLatin1Char('\n') + folder + QLatin1Char('\n') + uri;

        const int row = table->rowCount();
        table->insertRow(row);
        auto *nameItem = new FindResultItem(name);
        nameItem->setData(Qt::UserRole, uri);
        nameItem->setData(Qt::UserRole + 1, raw);
        nameItem->setData(Qt::UserRole + 2, isDir);
        nameItem->setData(Qt::UserRole + 3, name);
        nameItem->setData(Qt::UserRole + 4, tie);
        nameItem->setToolTip(localRoot ? QDir::toNativeSeparators(Vfs::localPathOf(uri))
                                       : VfsUri::redactCredentials(uri));
        auto *folderItem = new FindResultItem(folder);
        folderItem->setData(Qt::UserRole + 3, folder);
        folderItem->setData(Qt::UserRole + 4, tie);
        folderItem->setToolTip(folder);
        auto *sizeItem = new FindResultItem(size < 0 ? QString() : humanSize(size));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sizeItem->setData(Qt::UserRole + 3,
                          size < 0 ? std::numeric_limits<qint64>::max() : size);
        sizeItem->setData(Qt::UserRole + 4, tie);
        auto *modifiedItem = new FindResultItem(modified.isValid()
            ? QLocale().toString(modified, QLocale::ShortFormat) : QString());
        modifiedItem->setData(Qt::UserRole + 3, modified);
        modifiedItem->setData(Qt::UserRole + 4, tie);
        table->setItem(row, 0, nameItem);
        table->setItem(row, 1, folderItem);
        table->setItem(row, 2, sizeItem);
        table->setItem(row, 3, modifiedItem);
    }
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table->setSortingEnabled(true);
    table->sortByColumn(0, Qt::AscendingOrder);
    table->setUpdatesEnabled(true);
    layout->addWidget(table, 1);

    auto *note = new QLabel(&dialog);
    note->setObjectName(QStringLiteral("findNote"));
    note->setWordWrap(true);
    note->setVisible(false);
    layout->addWidget(note);

    auto *btns = new QDialogButtonBox(&dialog);
    auto *openButton = btns->addButton(tr("Open"), QDialogButtonBox::ActionRole);
    auto *revealButton = btns->addButton(tr("Show in folder"), QDialogButtonBox::ActionRole);
    auto *copyButton = btns->addButton(tr("Copy path"), QDialogButtonBox::ActionRole);
    auto *shelfButton = btns->addButton(tr("Send to Shelf"), QDialogButtonBox::ActionRole);
    btns->addButton(QDialogButtonBox::Close);
    layout->addWidget(btns);
    connect(btns, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const auto selectedRows = [&]() {
        QList<int> rows;
        if (!table->selectionModel())
            return rows;
        for (const QModelIndex &index : table->selectionModel()->selectedRows())
            rows.append(index.row());
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        return rows;
    };
    const auto rowData = [&](int row, QString *uri, QByteArray *raw, bool *isDir) {
        const QTableWidgetItem *item = table->item(row, 0);
        if (!item)
            return false;
        *uri = item->data(Qt::UserRole).toString();
        *raw = item->data(Qt::UserRole + 1).toByteArray();
        *isDir = item->data(Qt::UserRole + 2).toBool();
        return !uri->isEmpty();
    };
    const auto updateButtons = [&]() {
        const bool any = !selectedRows().isEmpty();
        openButton->setEnabled(any);
        revealButton->setEnabled(any);
        copyButton->setEnabled(any);
        shelfButton->setEnabled(any);
    };
    connect(table, &QTableWidget::itemSelectionChanged, &dialog,
            [&]() { updateButtons(); });

    // Open uses the same rules as the lister: folders and archives open in the
    // active panel, local files go to the desktop, and a remote or archive
    // file is copied out first. Several selected files open together; the
    // first folder or archive opens in the panel.
    const auto openSelected = [&]() {
        bool navigated = false;
        for (int row : selectedRows()) {
            QString uri;
            QByteArray raw;
            bool isDir = false;
            if (!rowData(row, &uri, &raw, &isDir))
                continue;
            if (Vfs::isLocal(uri)) {
                const QString path = Vfs::localPathOf(uri);
                if (!raw.isEmpty()) {
                    QDesktopServices::openUrl(RawName::fileUrl(raw));
                    continue;
                }
                if (QFileInfo(path).isDir()) {
                    panel->setUri(uri);
                    panel->focusLister();
                    navigated = true;
                    break;
                }
                if (VfsUri::looksLikeArchive(uri)) {
                    panel->setUri(VfsUri::archiveUriFor(uri));
                    panel->focusLister();
                    navigated = true;
                    break;
                }
                QDesktopServices::openUrl(QUrl::fromLocalFile(path));
                continue;
            }
            if (isDir) {
                panel->setUri(uri);
                panel->focusLister();
                navigated = true;
                break;
            }
            if (VfsUri::looksLikeArchive(uri)) {
                panel->setUri(VfsUri::archiveUriFor(uri));
                panel->focusLister();
                navigated = true;
                break;
            }
            QApplication::setOverrideCursor(Qt::WaitCursor);
            QString error;
            const QString local = TemporaryCopy::ofUri(uri, &error);
            QApplication::restoreOverrideCursor();
            if (local.isEmpty()) {
                QMessageBox::warning(&dialog, tr("Open"), error);
                continue;
            }
            QDesktopServices::openUrl(QUrl::fromLocalFile(local));
        }
        if (navigated)
            dialog.accept();
    };

    // Show in folder moves the active panel to the first selected result and
    // selects it, the same way a Recently modified row does.
    const auto revealSelected = [&]() {
        const QList<int> rows = selectedRows();
        if (rows.isEmpty())
            return;
        QString uri;
        QByteArray raw;
        bool isDir = false;
        if (!rowData(rows.first(), &uri, &raw, &isDir))
            return;
        if (Vfs::isLocal(uri) && !raw.isEmpty()) {
            QByteArray ancestor = RawName::detail::parentPath(raw);
            QByteArray child = raw;
            while (RawName::isLossy(ancestor) && ancestor != QByteArrayLiteral("/")) {
                child = ancestor;
                ancestor = RawName::detail::parentPath(ancestor);
            }
            panel->setUri(VfsUri::parse(QFile::decodeName(ancestor)).toString());
            panel->selectName(RawName::detail::leafDisplay(child));
            panel->focusLister();
            dialog.accept();
            return;
        }
        if (Vfs::isLocal(uri)) {
            const QFileInfo info(Vfs::localPathOf(uri));
            panel->setUri(VfsUri::parse(info.absolutePath()).toString());
            panel->selectName(info.fileName());
            panel->focusLister();
            dialog.accept();
            return;
        }
        panel->setUri(VfsUri::parentUri(uri));
        panel->selectName(vfsLeafName(uri));
        panel->focusLister();
        dialog.accept();
    };

    const auto copyPaths = [&]() {
        const QList<int> rows = selectedRows();
        if (rows.isEmpty())
            return;
        QStringList paths;
        for (int row : rows) {
            QString uri;
            QByteArray raw;
            bool isDir = false;
            if (!rowData(row, &uri, &raw, &isDir))
                continue;
            // Use the same rule as the panel's Copy path: a local path for a
            // local result, and a remote address without a password for a
            // server result.
            paths.append(Vfs::isLocal(uri)
                ? QDir::toNativeSeparators(Vfs::localPathOf(uri))
                : VfsUri::redactCredentials(uri));
        }
        if (paths.isEmpty())
            return;
        QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
        note->setText(tr("Copied %1 path(s).").arg(paths.size()));
        note->setVisible(true);
        statusBar()->showMessage(tr("Copied %1 path(s).").arg(paths.size()), 3000);
    };

    const auto sendToShelf = [&]() {
        const QList<int> rows = selectedRows();
        if (rows.isEmpty())
            return;
        int added = 0;
        for (int row : rows) {
            QString uri;
            QByteArray raw;
            bool isDir = false;
            if (!rowData(row, &uri, &raw, &isDir))
                continue;
            if (!m_shelf.contains(uri))
                ++added;
            Shelf::Entry entry;
            entry.uri = uri;
            entry.name = vfsLeafName(uri);
            entry.isDir = isDir;
            m_shelf.addUnique(entry);
        }
        refreshShelfView();
        if (m_shelfDock && !m_shelfDock->isVisible())
            m_shelfDock->show();
        if (added == 0) {
            note->setText(tr("All %1 selected entries are already in the Shelf. The Shelf "
                             "holds %2 entries.")
                              .arg(rows.size())
                              .arg(m_shelf.count()));
        } else {
            note->setText(tr("Added %1 entries to the Shelf. The Shelf holds %2 entries.")
                              .arg(added)
                              .arg(m_shelf.count()));
        }
        note->setVisible(true);
        statusBar()->showMessage(tr("Shelf holds %1 entries.").arg(m_shelf.count()), 3000);
    };

    connect(openButton, &QPushButton::clicked, &dialog, [&]() { openSelected(); });
    connect(revealButton, &QPushButton::clicked, &dialog, [&]() { revealSelected(); });
    connect(copyButton, &QPushButton::clicked, &dialog, [&]() { copyPaths(); });
    connect(shelfButton, &QPushButton::clicked, &dialog, [&]() { sendToShelf(); });
    connect(table, &QTableWidget::itemActivated, &dialog,
            [&](QTableWidgetItem *) { openSelected(); });

    if (table->rowCount() > 0)
        table->selectRow(0);
    updateButtons();
    dialog.exec();
}

void MainWindow::recentlyModified()
{
    // The list is generated when it is opened, from modification times alone:
    // nothing here records which files were opened, and nothing is written to
    // the folder. The walk is bounded (time, rows, cancellation) and says so,
    // because an incomplete scan must not look like the whole truth.
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Recently modified"));
    dialog.resize(820, 500);
    auto *layout = new QVBoxLayout(&dialog);

    auto *controls = new QHBoxLayout;
    controls->addWidget(new QLabel(tr("Modified in the last"), &dialog));
    auto *daysSpin = new QSpinBox(&dialog);
    daysSpin->setRange(1, 365);
    daysSpin->setValue(7);
    daysSpin->setSuffix(tr(" days"));
    controls->addWidget(daysSpin);
    auto *hiddenCheck = new QCheckBox(tr("Include hidden"), &dialog);
    hiddenCheck->setToolTip(tr("Enter hidden folders such as caches and configuration "
                               "trees. They are skipped otherwise."));
    controls->addWidget(hiddenCheck);
    controls->addStretch(1);
    auto *refreshButton = new QPushButton(tr("Refresh"), &dialog);
    controls->addWidget(refreshButton);
    layout->addLayout(controls);

    auto *intro = new QLabel(
        tr("Regular files under %1, newest first. Folders, links and devices are not "
           "listed.")
            .arg(QDir::toNativeSeparators(QDir::homePath())),
        &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *table = new QTableWidget(0, 4, &dialog);
    table->setHorizontalHeaderLabels({tr("Name"), tr("Folder"), tr("Size"), tr("Modified")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    layout->addWidget(table, 1);

    auto *summary = new QLabel(&dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto *buttons = new QDialogButtonBox(&dialog);
    auto *openButton = buttons->addButton(tr("Open"), QDialogButtonBox::AcceptRole);
    auto *revealButton = buttons->addButton(tr("Show in folder"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Close);
    openButton->setEnabled(false);
    revealButton->setEnabled(false);
    layout->addWidget(buttons);

    // The application's own configuration, data and cache trees are never
    // recent documents, and walking them can be the slowest part of the home
    // folder.
    QStringList excludedPaths;
    const auto exclude = [&excludedPaths](QStandardPaths::StandardLocation location) {
        const QString path = QStandardPaths::writableLocation(location);
        if (!path.isEmpty())
            excludedPaths.append(path);
    };
    exclude(QStandardPaths::AppConfigLocation);
    exclude(QStandardPaths::AppDataLocation);
    exclude(QStandardPaths::CacheLocation);
    exclude(QStandardPaths::GenericConfigLocation);
    exclude(QStandardPaths::GenericCacheLocation);
    exclude(QStandardPaths::GenericDataLocation);
    excludedPaths.append(QDir::homePath() + QStringLiteral("/.cache"));

    const auto describeAge = [](const QDateTime &modified) {
        const qint64 seconds = RecentFiles::ageSeconds(modified, QDateTime::currentDateTime());
        if (seconds < 60)
            return tr("just now");
        if (seconds < 3600)
            return tr("%1 min ago").arg(seconds / 60);
        if (seconds < 86400)
            return tr("%1 h ago").arg(seconds / 3600);
        return tr("%1 d ago").arg(seconds / 86400);
    };

    int scanSerial = 0;
    QVector<std::shared_ptr<std::atomic_bool>> scanFlags;
    const auto cancelScans = [&scanFlags]() {
        for (const auto &flag : scanFlags)
            flag->store(true);
        scanFlags.clear();
    };

    const auto fill = [&](const RecentFiles::Result &result) {
        table->setRowCount(0);
        for (const RecentFiles::Entry &entry : result.entries) {
            const int row = table->rowCount();
            table->insertRow(row);

            auto *name = new QTableWidgetItem(entry.name);
            name->setData(Qt::UserRole, entry.path);
            // The exact bytes travel with the row so Open and Show in folder
            // can reach a file whose name is not valid UTF-8.
            name->setData(Qt::UserRole + 1, entry.rawPath);
            name->setToolTip(QDir::toNativeSeparators(entry.path));

            auto *folder = new QTableWidgetItem(QDir::toNativeSeparators(entry.folder));
            folder->setToolTip(folder->text());

            auto *size = new QTableWidgetItem(humanSize(entry.bytes));
            size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

            auto *when = new QTableWidgetItem(describeAge(entry.modified));
            when->setToolTip(QLocale().toString(entry.modified, QLocale::ShortFormat));

            table->setItem(row, 0, name);
            table->setItem(row, 1, folder);
            table->setItem(row, 2, size);
            table->setItem(row, 3, when);
        }
        summary->setText(RecentFiles::summary(result));
        openButton->setEnabled(!result.entries.isEmpty());
        revealButton->setEnabled(!result.entries.isEmpty());
        if (table->rowCount() > 0)
            table->selectRow(0);
    };

    const auto startScan = [&]() {
        // A slow answer to an old question must never replace a newer one, so
        // every earlier walk is cancelled and its result is dropped.
        cancelScans();
        const int scanNumber = ++scanSerial;
        auto flag = std::make_shared<std::atomic_bool>(false);
        scanFlags.append(flag);

        RecentFiles::Query query;
        query.root = QDir::homePath();
        query.modifiedAfter = RecentFiles::cutoff(daysSpin->value(), QDateTime::currentDateTime());
        query.includeHidden = hiddenCheck->isChecked();
        query.excludedPaths = excludedPaths;
        query.maximumEntries = 500;
        query.timeBudgetMs = 5000;

        table->setRowCount(0);
        openButton->setEnabled(false);
        revealButton->setEnabled(false);
        summary->setText(tr("Reading %1…").arg(QDir::toNativeSeparators(query.root)));

        auto *watcher = new QFutureWatcher<RecentFiles::Result>(&dialog);
        connect(watcher, &QFutureWatcher<RecentFiles::Result>::finished, &dialog,
                [&, watcher, scanNumber]() {
                    const RecentFiles::Result scanned = watcher->result();
                    watcher->deleteLater();
                    if (scanNumber != scanSerial)
                        return;
                    fill(scanned);
                });
        watcher->setFuture(QtConcurrent::run([query, flag]() {
            RecentFiles::Callbacks callbacks;
            callbacks.cancelled = [flag]() { return flag->load(); };
            return RecentFiles::scan(query, callbacks);
        }));
    };

    const auto currentPath = [table]() {
        const int row = table->currentRow();
        if (row < 0)
            return QString();
        const QTableWidgetItem *item = table->item(row, 0);
        return item ? item->data(Qt::UserRole).toString() : QString();
    };

    const auto currentRawPath = [table]() {
        const int row = table->currentRow();
        if (row < 0)
            return QByteArray();
        const QTableWidgetItem *item = table->item(row, 0);
        return item ? item->data(Qt::UserRole + 1).toByteArray() : QByteArray();
    };

    const auto openSelected = [&]() {
        const QByteArray rawPath = currentRawPath();
        if (!rawPath.isEmpty()) {
            QDesktopServices::openUrl(RawName::fileUrl(rawPath));
            return;
        }
        const QString path = currentPath();
        if (path.isEmpty())
            return;
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    };

    // Show in folder moves the active panel, the same way a search result does,
    // so the list does not have to remember a folder per result.
    const auto revealSelected = [&]() {
        Panel *panel = activePanel();
        const QByteArray rawPath = currentRawPath();
        if (!rawPath.isEmpty()) {
            // Walk up to the nearest folder whose name has a QString form. The
            // first child below it is selected by the display name the listing
            // gives that entry, so a raw-named file in an ordinary folder lands
            // on the file and one below a raw-named folder lands on that folder.
            QByteArray ancestor = RawName::detail::parentPath(rawPath);
            QByteArray child = rawPath;
            while (RawName::isLossy(ancestor) && ancestor != QByteArrayLiteral("/")) {
                child = ancestor;
                ancestor = RawName::detail::parentPath(ancestor);
            }
            const QString folder = QFile::decodeName(ancestor);
            panel->setUri(VfsUri::parse(folder).toString());
            panel->selectName(RawName::detail::leafDisplay(child));
            panel->focusLister();
            dialog.accept();
            return;
        }
        const QString path = currentPath();
        if (path.isEmpty())
            return;
        const QFileInfo info(path);
        panel->setUri(VfsUri::parse(info.absolutePath()).toString());
        panel->selectName(info.fileName());
        panel->focusLister();
        dialog.accept();
    };

    connect(daysSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dialog,
            [&](int) { startScan(); });
    connect(hiddenCheck, &QCheckBox::toggled, &dialog, [&](bool) { startScan(); });
    connect(refreshButton, &QPushButton::clicked, &dialog, [&]() { startScan(); });
    connect(openButton, &QPushButton::clicked, &dialog, [&]() { openSelected(); });
    connect(revealButton, &QPushButton::clicked, &dialog, [&]() { revealSelected(); });
    connect(table, &QTableWidget::itemActivated, &dialog,
            [&](QTableWidgetItem *) { openSelected(); });

    startScan();
    dialog.exec();
    // Nothing may keep reading the home folder after the dialog is gone.
    cancelScans();
}

void MainWindow::compareFolders()
{
    Panel *left = m_source;
    Panel *right = m_dest;
    if (!Vfs::isLocal(left->uri()) || !Vfs::isLocal(right->uri())) {
        QMessageBox::information(this, tr("Compare"),
                                 tr("Compare works in local folders."));
        return;
    }

    const QString leftRoot = Vfs::localPathOf(left->uri());
    const QString rightRoot = Vfs::localPathOf(right->uri());

    QDialog options(this);
    options.setWindowTitle(tr("Compare folders"));
    auto *layout = new QVBoxLayout(&options);
    auto *intro = new QLabel(tr("Compare the two local folders recursively."), &options);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *leftLabel = new QLabel(tr("<b>Left:</b> %1").arg(QDir::toNativeSeparators(leftRoot)),
                                 &options);
    leftLabel->setWordWrap(true);
    layout->addWidget(leftLabel);
    auto *rightLabel = new QLabel(tr("<b>Right:</b> %1").arg(QDir::toNativeSeparators(rightRoot)),
                                  &options);
    rightLabel->setWordWrap(true);
    layout->addWidget(rightLabel);

    auto *contents = new QCheckBox(tr("Compare file contents (SHA-256)"), &options);
    contents->setToolTip(tr("Read both files when their sizes match. This can take time in large folders."));
    layout->addWidget(contents);
    auto *hidden = new QCheckBox(tr("Include hidden files"), &options);
    hidden->setChecked(true);
    layout->addWidget(hidden);

    auto *extLabel = new QLabel(tr("Extensions (comma-separated, blank = all):"), &options);
    layout->addWidget(extLabel);
    auto *extEdit = new QLineEdit(&options);
    extEdit->setPlaceholderText(tr("e.g. cpp,h,txt"));
    layout->addWidget(extEdit);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &options);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Compare"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &options, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &options, &QDialog::reject);
    if (options.exec() != QDialog::Accepted)
        return;

    FolderCompare::Options compareOptions;
    compareOptions.includeHidden = hidden->isChecked();
    compareOptions.compareContents = contents->isChecked();
    const QStringList extParts = extEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &part : extParts)
        compareOptions.extensions.append(part.trimmed());

    auto cancel = std::make_shared<std::atomic_bool>(false);
    QProgressDialog progress(tr("Comparing folders…"), tr("Cancel"), 0, 0, this);
    progress.setWindowTitle(tr("Compare folders"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.setWindowFlags(progress.windowFlags() & ~Qt::WindowCloseButtonHint);

    QFutureWatcher<FolderCompare::Result> watcher;
    QEventLoop loop;
    connect(&progress, &QProgressDialog::canceled, &loop, [cancel, &loop]() {
        cancel->store(true);
        loop.quit();
    });
    connect(&watcher, &QFutureWatcher<FolderCompare::Result>::finished, &loop,
            &QEventLoop::quit);

    watcher.setFuture(QtConcurrent::run([leftRoot, rightRoot, compareOptions, cancel]() {
        return FolderCompare::run(leftRoot, rightRoot, compareOptions, cancel.get());
    }));
    progress.show();

    // A fast or empty tree can finish before exec() starts. quit() on a loop
    // that is not running has no effect, so check the completion state from a
    // queued callback inside the loop as well as from the finished signal.
    QTimer::singleShot(0, &loop, [&watcher, cancel, &loop]() {
        if (watcher.isFinished() || cancel->load())
            loop.quit();
    });
    loop.exec();
    progress.close();
    watcher.waitForFinished();

    const FolderCompare::Result result = watcher.result();
    if (result.cancelled) {
        statusBar()->showMessage(tr("Folder comparison cancelled."), 4000);
        return;
    }
    if (!result.error.isEmpty()) {
        QMessageBox::warning(this, tr("Compare"), result.error);
        return;
    }

    QStringList onlyLeft;
    QStringList onlyRight;
    QStringList typeChanged;
    QStringList sizeChanged;
    QStringList contentChanged;
    QStringList linkChanged;
    QStringList readErrors;
    for (const FolderCompare::Item &item : result.items) {
        switch (item.kind) {
        case FolderCompare::Difference::OnlyLeft:
            onlyLeft.append(item.relativePath);
            break;
        case FolderCompare::Difference::OnlyRight:
            onlyRight.append(item.relativePath);
            break;
        case FolderCompare::Difference::TypeChanged:
            typeChanged.append(item.relativePath);
            break;
        case FolderCompare::Difference::SizeChanged:
            sizeChanged.append(tr("%1 (%2 → %3)")
                                   .arg(item.relativePath, humanSize(item.leftSize),
                                        humanSize(item.rightSize)));
            break;
        case FolderCompare::Difference::ContentChanged:
            contentChanged.append(item.relativePath);
            break;
        case FolderCompare::Difference::LinkChanged:
            linkChanged.append(tr("%1 (%2)").arg(item.relativePath, item.detail));
            break;
        case FolderCompare::Difference::ReadError:
            readErrors.append(tr("%1 (%2)").arg(item.relativePath, item.detail));
            break;
        }
    }

    QString out;
    out += tr("Left:  %1\nRight: %2\n\n").arg(QDir::toNativeSeparators(leftRoot),
                                               QDir::toNativeSeparators(rightRoot));
    out += tr("Compared %1 files and %2 directories.\n")
               .arg(result.filesCompared)
               .arg(result.directoriesCompared);
    if (compareOptions.compareContents)
        out += tr("Hashed %1.\n").arg(humanSize(result.bytesHashed));
    else
        out += tr("Content comparison was off; same-size files were treated as equal.\n");
    out += QLatin1Char('\n');

    const auto appendSection = [&out](const QString &title, const QStringList &lines) {
        if (lines.isEmpty())
            return;
        out += title + QStringLiteral(" (%1):\n").arg(lines.size());
        for (const QString &line : lines)
            out += QStringLiteral("  %1\n").arg(line);
        out += QLatin1Char('\n');
    };

    if (result.incomplete) {
        out += tr("The comparison is incomplete: part of the tree could not be read, "
                   "so this is not a clean match.\n");
    }
    if (result.items.isEmpty()) {
        out += result.incomplete ? tr("No differences were found in the parts that could "
                                      "be read.\n")
                                 : tr("The folders match.\n");
    } else {
        appendSection(tr("Only in left"), onlyLeft);
        appendSection(tr("Only in right"), onlyRight);
        appendSection(tr("Type differs"), typeChanged);
        appendSection(tr("Size differs"), sizeChanged);
        appendSection(tr("Content differs"), contentChanged);
        appendSection(tr("Link target differs"), linkChanged);
        appendSection(tr("Could not read"), readErrors);
    }
    appendSection(tr("Not readable"), result.unreadable);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Folder compare"));
    dialog.resize(820, 560);
    auto *resultLayout = new QVBoxLayout(&dialog);
    auto *text = new QPlainTextEdit(&dialog);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setPlainText(out);
    resultLayout->addWidget(text, 1);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    resultLayout->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void MainWindow::goToTarget(const GoLocations::Target &target, const QString &title)
{
    Panel *panel = activePanel();
    if (!target.isAvailable()) {
        statusBar()->showMessage(target.reason, 4000);
        return;
    }

    const QString uri = VfsUri::parse(target.path).toString();
    if (panel->uri() == uri) {
        // A second Go to the same folder would only reload the listing and add
        // a history entry that Back would undo again.
        statusBar()->showMessage(tr("This panel is already at %1.").arg(title), 4000);
        return;
    }

    panel->setUri(uri);
    panel->focusLister();
    statusBar()->showMessage(tr("Opened %1.").arg(Panel::displayFor(uri)), 3000);
}

void MainWindow::refreshBoth()
{
    m_source->model()->refresh();
    m_dest->model()->refresh();
}

void MainWindow::setWatchersPaused(bool paused)
{
    if (m_source)
        m_source->setWatchPaused(paused);
    if (m_dest)
        m_dest->setWatchPaused(paused);
    for (const Tab &tab : m_tabs) {
        if (tab.source)
            tab.source->setWatchPaused(paused);
        if (tab.dest)
            tab.dest->setWatchPaused(paused);
    }
}

void MainWindow::registerCommands()
{
    CommandRegistry &registry = CommandRegistry::instance();

    registry.add({QStringLiteral("lister.open"), tr("Open"), tr("Navigation"),
                  [this](CommandContext &) { navigateInto(activePanel()); }});

    registry.add({QStringLiteral("lister.parent"), tr("Go up one level"), tr("Navigation"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      panel->goUp();
                      panel->focusLister();
                  }});

    registry.add({QStringLiteral("lister.home"), tr("Home"), tr("Navigation"),
                  [this](CommandContext &) {
                      activePanel()->setUri(VfsUri::parse(QDir::homePath()).toString());
                  }});

    // The rest of Listi's Go menu. "Disks" has no separate target on Unix:
    // the mounted volumes are listed in the Places panel and at the root.
    registry.add({QStringLiteral("lister.root"), tr("Go to root"), tr("Navigation"),
                  [this](CommandContext &) {
                      goToTarget(GoLocations::root(), tr("the filesystem root"));
                  }});

    registry.add({QStringLiteral("lister.desktop"), tr("Go to desktop"), tr("Navigation"),
                  [this](CommandContext &) {
                      goToTarget(GoLocations::desktop(), tr("the desktop folder"));
                  }});

    registry.add({QStringLiteral("lister.trash"), tr("Go to trash"), tr("Navigation"),
                  [this](CommandContext &) {
                      goToTarget(GoLocations::trash(), tr("the trash"));
                  }});

    registry.add({QStringLiteral("lister.refresh"), tr("Refresh"), tr("View"),
                  [this](CommandContext &) { refreshBoth(); }});

    registry.add({QStringLiteral("lister.focusPath"), tr("Go to address"), tr("Navigation"),
                  [this](CommandContext &) { activePanel()->focusPathBar(); }});

    registry.add({QStringLiteral("lister.historyBack"), tr("Back"), tr("Navigation"),
                  [this](CommandContext &) {
                      activePanel()->goBack();
                      activePanel()->focusLister();
                  }});

    registry.add({QStringLiteral("lister.historyForward"), tr("Forward"), tr("Navigation"),
                  [this](CommandContext &) {
                      activePanel()->goForward();
                      activePanel()->focusLister();
                  }});

    registry.add({QStringLiteral("go.recentFiles"), tr("Recently modified…"),
                  tr("Navigation"), [this](CommandContext &) { recentlyModified(); }});

    registry.add({QStringLiteral("go.recent"), tr("Recent folders…"), tr("Navigation"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->recentFolders();
                      if (uris.isEmpty()) {
                          QMessageBox::information(this, tr("Recent folders"),
                                                  tr("No previous folders in this panel yet."));
                          return;
                      }
                      QStringList labels;
                      for (const QString &uri : uris)
                          labels.append(Panel::displayFor(uri));
                      bool ok = false;
                      const QString label = QInputDialog::getItem(
                          this, tr("Recent folders"), tr("Folder:"), labels, 0, false, &ok);
                      if (!ok || label.isEmpty())
                          return;
                      const int index = labels.indexOf(label);
                      if (index < 0)
                          return;
                      panel->setUri(uris.at(index));
                      panel->focusLister();
                  }});

    registry.add({QStringLiteral("view.filter"), tr("Filter this folder"), tr("View"),
                  [this](CommandContext &) { activePanel()->focusFilterBar(); }});

    // The view commands are choices, not toggles: a folder opens the way
    // it was last told to, and the chosen view also becomes the default for
    // folders nobody has remembered. "Remember this folder's view" is what
    // pins one folder, so choosing a view here no longer silently pins the two
    // visible folders.
    registry.add({QStringLiteral("view.details"), tr("Details view"), tr("View"),
                  [this](CommandContext &) {
                      m_source->setViewMode(FolderViews::Mode::Details);
                      m_dest->setViewMode(FolderViews::Mode::Details);
                      FolderViews::setDefaultMode(FolderViews::Mode::Details);
                      statusBar()->showMessage(tr("Details view."), 2500);
                  }});

    // Listi's five display modes. The three grids differ in picture size and in
    // whether real previews are decoded: Icons and Large icons use file-type
    // icons, Thumbnails reads pictures. Each also becomes the default for
    // folders nobody has remembered.
    registry.add({QStringLiteral("view.icons"), tr("Icon view"), tr("View"),
                  [this](CommandContext &) {
                      m_source->setViewMode(FolderViews::Mode::Icons);
                      m_dest->setViewMode(FolderViews::Mode::Icons);
                      FolderViews::setDefaultMode(FolderViews::Mode::Icons);
                      statusBar()->showMessage(tr("Icon view."), 2500);
                  }});

    registry.add({QStringLiteral("view.largeIcons"), tr("Large icons view"), tr("View"),
                  [this](CommandContext &) {
                      m_source->setViewMode(FolderViews::Mode::LargeIcons);
                      m_dest->setViewMode(FolderViews::Mode::LargeIcons);
                      FolderViews::setDefaultMode(FolderViews::Mode::LargeIcons);
                      statusBar()->showMessage(tr("Large icons view."), 2500);
                  }});

    registry.add({QStringLiteral("view.thumbnails"), tr("Thumbnails view"), tr("View"),
                  [this](CommandContext &) {
                      m_source->setViewMode(FolderViews::Mode::Thumbnails);
                      m_dest->setViewMode(FolderViews::Mode::Thumbnails);
                      FolderViews::setDefaultMode(FolderViews::Mode::Thumbnails);
                      statusBar()->showMessage(tr("Thumbnails view."), 2500);
                  }});

    registry.add({QStringLiteral("view.rememberView"), tr("Remember this folder's view"),
                  tr("View"),
                  [this](CommandContext &) {
                      QStringList keys;
                      for (Panel *panel : {m_source, m_dest}) {
                          const QString uri = panel->uri();
                          if (uri.isEmpty() || keys.contains(FolderViews::settingsKey(uri)))
                              continue;
                          FolderViews::remember(uri, panel->viewMode());
                          keys.append(FolderViews::settingsKey(uri));
                      }
                      if (keys.isEmpty()) {
                          statusBar()->showMessage(
                              tr("Open a folder first; there is no view to remember."), 4000);
                          return;
                      }
                      statusBar()->showMessage(
                          tr("This view is now remembered for %1 folder(s).").arg(keys.size()),
                          4000);
                  }});

    registry.add({QStringLiteral("view.forgetView"), tr("Forget this folder's view"), tr("View"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!panel)
                          return;
                      if (!FolderViews::forget(panel->uri())) {
                          statusBar()->showMessage(
                              tr("This folder has no remembered view; it already follows the "
                                 "default (%1).")
                                  .arg(FolderViews::name(FolderViews::defaultMode())),
                              4000);
                          return;
                      }
                      // Show the default at once instead of leaving the old mode
                      // on screen as if the folder still owned it.
                      panel->setViewMode(FolderViews::defaultMode());
                      statusBar()->showMessage(
                          tr("This folder follows the default view again (%1).")
                              .arg(FolderViews::name(FolderViews::defaultMode())),
                          3000);
                  }});

    // Listi sorts by name, size or modified, ascending or descending. The
    // Details header is not the only way in: these commands work in every view
    // and keep working on a grid, where no header is on screen at all.
    registry.add({QStringLiteral("view.sortName"), tr("Sort by name"), tr("View"),
                  [this](CommandContext &) {
                      applySort(SortState::NameColumn, Qt::AscendingOrder);
                  }});

    registry.add({QStringLiteral("view.sortSize"), tr("Sort by size"), tr("View"),
                  [this](CommandContext &) {
                      applySort(SortState::SizeColumn, Qt::AscendingOrder);
                  }});

    registry.add({QStringLiteral("view.sortModified"), tr("Sort by modified"), tr("View"),
                  [this](CommandContext &) {
                      applySort(SortState::DateColumn, Qt::AscendingOrder);
                  }});

    // Sort by extension group, as Thunar, Dolphin and Nautilus do. It is the
    // one sort key every competitor had and this one did not.
    registry.add({QStringLiteral("view.sortType"), tr("Sort by type"), tr("View"),
                  [this](CommandContext &) {
                      applySort(SortState::TypeColumn, Qt::AscendingOrder);
                  }});

    registry.add({QStringLiteral("view.sortAscending"), tr("Sort ascending"), tr("View"),
                  [this](CommandContext &) { applySortOrder(Qt::AscendingOrder); }});

    registry.add({QStringLiteral("view.sortDescending"), tr("Sort descending"), tr("View"),
                  [this](CommandContext &) { applySortOrder(Qt::DescendingOrder); }});

    registry.add({QStringLiteral("lister.toggleHidden"), tr("Show or hide hidden entries"),
                  tr("View"),
                  [this](CommandContext &) {
                      const bool show = !activePanel()->model()->showHidden();
                      m_source->setShowHidden(show);
                      m_dest->setShowHidden(show);
                  }});

    registry.add({QStringLiteral("selection.all"), tr("Select all"), tr("Selection"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      panel->selectAllVisible();
                      statusBar()->showMessage(tr("Selected %1 of %2 visible entries.")
                                                   .arg(panel->visibleSelectionCount())
                                                   .arg(panel->visibleRowCount()),
                                               3000);
                  }});

    registry.add({QStringLiteral("selection.none"), tr("Select none"), tr("Selection"),
                  [this](CommandContext &) {
                      activePanel()->clearVisibleSelection();
                      statusBar()->showMessage(tr("Selection cleared."), 3000);
                  }});

    registry.add({QStringLiteral("selection.invert"), tr("Invert selection"), tr("Selection"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      panel->invertVisibleSelection();
                      if (panel->visibleSelectionCount() == 0)
                          statusBar()->showMessage(tr("Selection cleared."), 3000);
                      else
                          statusBar()->showMessage(tr("Selected %1 of %2 visible entries.")
                                                       .arg(panel->visibleSelectionCount())
                                                       .arg(panel->visibleRowCount()),
                                                   3000);
                  }});

    registry.add({QStringLiteral("selection.toggle"), tr("Select and move down"), tr("Selection"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      ListerView *view = panel->visibleListView();
                      DirModel *model = panel->visibleListModel();
                      if (!view || !model)
                          return;
                      QItemSelectionModel *selection = view->selectionModel();
                      const QModelIndex current = view->currentIndex();
                      if (!current.isValid())
                          return;

                      // Use the row in Miller's visible column as in the
                      // lister; DirModel is a one-column list model.
                      const QModelIndex row = model->index(current.row(), 0);
                      selection->select(row, selection->isSelected(row)
                                                 ? QItemSelectionModel::Deselect
                                                 : QItemSelectionModel::Select);

                      const QModelIndex next = model->index(current.row() + 1, 0);
                      if (next.isValid()) {
                          // Move the cursor without clearing the rows already
                          // selected; setCurrentIndex() would select only next.
                          selection->setCurrentIndex(next, QItemSelectionModel::NoUpdate);
                          view->scrollTo(next);
                      }
                  }});

    registry.add({QStringLiteral("selection.sameType"), tr("Select files of same type"), tr("Selection"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      ListerView *view = panel->visibleListView();
                      DirModel *model = panel->visibleListModel();
                      if (!view || !model)
                          return;

                      const QModelIndex current = view->currentIndex();
                      int anchorRow = current.isValid() ? current.row() : -1;
                      if (anchorRow < 0) {
                          const QVector<int> sel =
                              SelectionState::selectedRows(view->selectionModel());
                          if (!sel.isEmpty())
                              anchorRow = sel.first();
                      }
                      if (anchorRow < 0 || anchorRow >= model->rowCount()) {
                          statusBar()->showMessage(tr("Select a file first."), 4000);
                          return;
                      }

                      // Read the entries through the visible rows, not through
                      // the model's internal order: with a name filter the two
                      // differ, and this command must describe what is shown.
                      QVector<int> allRows;
                      allRows.reserve(model->rowCount());
                      for (int row = 0; row < model->rowCount(); ++row)
                          allRows.append(row);
                      const QVector<Entry> entries = model->entriesForRows(allRows);
                      if (anchorRow >= entries.size())
                          return;

                      const Entry &anchor = entries.at(anchorRow);
                      if (!TypeSelection::isOrdinaryFile(anchor)) {
                          statusBar()->showMessage(
                              tr("Select files of same type needs a regular file, not a "
                                 "folder, link or unreadable entry."),
                              4000);
                          return;
                      }

                      // Replace the selection with every visible ordinary file
                      // whose extension matches, including compound suffixes
                      // such as .tar.gz.
                      const QString suffix = TypeSelection::suffixOf(anchor.name);
                      QVector<int> rows;
                      for (int row = 0; row < entries.size(); ++row) {
                          if (TypeSelection::matches(entries.at(row), suffix))
                              rows.append(row);
                      }
                      SelectionState::apply(view->selectionModel(), rows);
                      statusBar()->showMessage(
                          suffix.isEmpty()
                              ? tr("Selected %1 files without an extension.").arg(rows.size())
                              : tr("Selected %1 files of type %2.")
                                    .arg(rows.size())
                                    .arg(suffix),
                          3000);
                  }});

    registry.add({QStringLiteral("selection.byPattern"), tr("Select by pattern…"), tr("Selection"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      ListerView *view = panel->visibleListView();
                      DirModel *model = panel->visibleListModel();
                      if (!view || !model || model->rowCount() == 0)
                          return;

                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("Select by pattern"));
                      auto *layout = new QVBoxLayout(&dialog);
                      auto *patternEdit = new QLineEdit(&dialog);
                      patternEdit->setPlaceholderText(tr("*.png, report*, ??.txt"));
                      auto *countLabel = new QLabel(&dialog);
                      layout->addWidget(new QLabel(tr("Pattern (wildcards * and ?):"), &dialog));
                      layout->addWidget(patternEdit);
                      layout->addWidget(countLabel);
                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

                      // Listi matches visible names case-sensitively; NoPatternOption
                      // makes that explicit rather than relying on the default.
                      const auto compilePattern = [](const QString &pattern) {
                          return QRegularExpression(
                              QRegularExpression::wildcardToRegularExpression(pattern),
                              QRegularExpression::NoPatternOption);
                      };
                      const auto updateCount = [&]() {
                          const QString pattern = patternEdit->text();
                          if (pattern.isEmpty()) {
                              countLabel->setText(tr("0 matching names"));
                              return;
                          }
                          const QRegularExpression regex = compilePattern(pattern);
                          int matches = 0;
                          for (int row = 0; row < model->rowCount(); ++row) {
                              const QString name = model->data(model->index(row, 0), Qt::DisplayRole).toString();
                              if (regex.match(name).hasMatch())
                                  ++matches;
                          }
                          countLabel->setText(tr("%1 matching names").arg(matches));
                      };
                      connect(patternEdit, &QLineEdit::textChanged, &dialog, updateCount);
                      updateCount();

                      if (dialog.exec() != QDialog::Accepted)
                          return;
                      const QString pattern = patternEdit->text().trimmed();
                      if (pattern.isEmpty())
                          return;
                      const QRegularExpression regex = compilePattern(pattern);

                      QVector<int> rows;
                      for (int row = 0; row < model->rowCount(); ++row) {
                          const QString name = model->data(model->index(row, 0), Qt::DisplayRole).toString();
                          if (regex.match(name).hasMatch())
                              rows.append(row);
                      }
                      SelectionState::apply(view->selectionModel(), rows);
                  }});

    registry.add({QStringLiteral("file.copy"), tr("Copy here"), tr("Files"),
                  [this](CommandContext &) { copyToOtherPanel(false); }});

    registry.add({QStringLiteral("file.move"), tr("Move here"), tr("Files"),
                  [this](CommandContext &) { copyToOtherPanel(true); }});

        registry.add({QStringLiteral("file.mkdir"), tr("New folder"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::writableLocation(panel->uri())) {
                          // A modal box blocks the whole window and cannot be
                          // covered by a headless run, so the refusal is the
                          // status-line message a drop gets instead.
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("New folder"), tr("Name:"), QLineEdit::Normal, tr("New folder"),
                          &accepted);
                      if (!accepted || name.trimmed().isEmpty())
                          return;
                      if (!PathSafety::isSafePathComponent(name.trimmed())) {
                          QMessageBox::warning(this, tr("New folder"),
                                              tr("That name contains unsafe characters."));
                          return;
                      }

                      QString error;
                      if (Vfs::isLocal(panel->uri())) {
                          QString created;
                          if (!FileOps::makeDirectory(Vfs::localPathOf(panel->uri()), name.trimmed(),
                                                      &created, &error)) {
                              QMessageBox::warning(this, tr("New folder"), error);
                              return;
                          }
                          UndoStack::Entry ue;
                          ue.type = UndoStack::OpType::Mkdir;
                          ue.destinations = {created};
                          m_undoStack.push(ue);
                          panel->model()->refresh();
                          panel->selectName(QFileInfo(created).fileName());
                          return;
                      }

                      if (!Vfs::instance().mkdir(panel->uri(), name.trimmed(), &error)) {
                          QMessageBox::warning(this, tr("New folder"), error);
                          return;
                      }
                      UndoStack::Entry ue;
                      ue.type = UndoStack::OpType::Mkdir;
                      ue.destinations = {VfsUri::childUri(panel->uri(), name.trimmed())};
                      m_undoStack.push(ue);
                      panel->model()->refresh();
                      panel->selectName(name.trimmed());
                  }});

    registry.add({QStringLiteral("file.newFile"), tr("New file"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("New file"),
                                                  tr("New files can be created in local folders."));
                          return;
                      }
                      if (!Vfs::writableLocation(panel->uri())) {
                          // A modal box blocks the whole window and cannot be
                          // covered by a headless run, so the refusal is the
                          // status-line message a drop gets instead.
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("New file"), tr("Name:"), QLineEdit::Normal,
                          tr("New file"), &accepted);
                      if (!accepted || name.trimmed().isEmpty())
                          return;

                      QString created;
                      QString error;
                      if (!FileOps::createFile(Vfs::localPathOf(panel->uri()), name.trimmed(),
                                               &created, &error)) {
                          QMessageBox::warning(this, tr("New file"), error);
                          return;
                      }
                      UndoStack::Entry ue;
                      ue.type = UndoStack::OpType::Copy; // undo removes the new file
                      ue.destinations = {created};
                      m_undoStack.push(ue);
                      panel->model()->refresh();
                      panel->selectName(QFileInfo(created).fileName());
                  }});

    registry.add({QStringLiteral("file.rename"), tr("Rename"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::writableLocation(panel->uri())) {
                          // A modal box blocks the whole window and cannot be
                          // covered by a headless run, so the refusal is the
                          // status-line message a drop gets instead.
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      const QString current = panel->currentName();
                      if (current.isEmpty())
                          return;

                      bool accepted = false;
                      const QString name = QInputDialog::getText(this, tr("Rename"),
                                                                 tr("New name:"), QLineEdit::Normal,
                                                                 current, &accepted);
                      if (!accepted || name.trimmed().isEmpty() || name == current)
                          return;
                      if (!PathSafety::isSafePathComponent(name.trimmed())) {
                          QMessageBox::warning(this, tr("Rename"),
                                              tr("That name contains unsafe characters."));
                          return;
                      }

                      // A name that is not valid UTF-8 has no QString path, so
                      // the ordinary rename below cannot reach it. The bytes
                      // the listing read are enough to rename it exactly, and
                      // the new name is ordinary from then on.
                      const Entry currentEntry = panel->currentEntry();
                      if (Vfs::isLocal(panel->uri()) && !currentEntry.rawName.isEmpty()) {
                          QByteArray renamed;
                          QString rawError;
                          const QByteArray source = RawName::path(
                              QFile::encodeName(Vfs::localPathOf(panel->uri())),
                              currentEntry.rawName);
                          if (!RawName::rename(source, name.trimmed(), &renamed, &rawError)) {
                              QMessageBox::warning(this, tr("Rename"), rawError);
                              return;
                          }
                          // The journal keeps both ends as bytes, so Undo can put
                          // the original name back even though it has no QString
                          // form. The new name is ordinary, so its bytes are its
                          // text.
                          UndoStack::Entry ue;
                          ue.type = UndoStack::OpType::Rename;
                          ue.rawSources = {source};
                          ue.rawDestinations = {QFile::encodeName(renamed)};
                          m_undoStack.push(ue);
                          panel->model()->refresh();
                          panel->selectName(name.trimmed());
                          statusBar()->showMessage(tr("Renamed %1.").arg(currentEntry.name), 6000);
                          return;
                      }

                      QString error;
                      if (Vfs::isLocal(panel->uri())) {
                          QString renamed;
                          if (!FileOps::rename(Vfs::localPathOf(panel->currentUri()), name.trimmed(),
                                               &renamed, &error)) {
                              QMessageBox::warning(this, tr("Rename"), error);
                              return;
                          }
                          UndoStack::Entry ue;
                          ue.type = UndoStack::OpType::Rename;
                          ue.sources = {Vfs::localPathOf(panel->currentUri())};
                          ue.destinations = {renamed};
                          m_undoStack.push(ue);
                          panel->model()->refresh();
                          panel->selectName(QFileInfo(renamed).fileName());
                          return;
                      }

                      QString newUri;
                      if (!Vfs::instance().rename(panel->currentUri(), name.trimmed(), &newUri, &error)) {
                          QMessageBox::warning(this, tr("Rename"), error);
                          return;
                      }
                      UndoStack::Entry ue;
                      ue.type = UndoStack::OpType::Rename;
                      ue.sources = {panel->currentUri()};
                      ue.destinations = {newUri};
                      m_undoStack.push(ue);
                      panel->model()->refresh();
                      panel->selectName(name.trimmed());
                  }});

    registry.add({QStringLiteral("file.renameBatch"), tr("Rename selected…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::writableLocation(panel->uri())) {
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select something first."), 4000);
                          return;
                      }
                      if (refuseRawSelection(tr("batch rename")))
                          return;

                      QStringList names;
                      for (const QString &uri : uris)
                          names.append(vfsLeafName(uri));

                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("Rename selected"));
                      dialog.resize(720, 480);
                      auto *layout = new QVBoxLayout(&dialog);

                      auto *form = new QFormLayout();
                      auto *findEdit = new QLineEdit(&dialog);
                      auto *replaceEdit = new QLineEdit(&dialog);
                      auto *prefixEdit = new QLineEdit(&dialog);
                      auto *suffixEdit = new QLineEdit(&dialog);
                      auto *keepExt = new QCheckBox(tr("Keep extension"), &dialog);
                      keepExt->setChecked(true);
                      auto *numbering = new QCheckBox(tr("Add numbering"), &dialog);
                      auto *startSpin = new QSpinBox(&dialog);
                      startSpin->setRange(1, 999999);
                      startSpin->setValue(1);
                      auto *startRow = new QWidget(&dialog);
                      auto *startLayout = new QHBoxLayout(startRow);
                      startLayout->setContentsMargins(0, 0, 0, 0);
                      startLayout->addWidget(numbering);
                      startLayout->addWidget(new QLabel(tr("start:"), &dialog));
                      startLayout->addWidget(startSpin);
                      startLayout->addStretch();

                      form->addRow(tr("Find"), findEdit);
                      form->addRow(tr("Replace with"), replaceEdit);
                      form->addRow(tr("Prefix"), prefixEdit);
                      form->addRow(tr("Suffix"), suffixEdit);
                      form->addRow(QString(), keepExt);
                      form->addRow(QString(), startRow);
                      layout->addLayout(form);

                      auto *preview = new QTableWidget(uris.size(), 2, &dialog);
                      preview->setHorizontalHeaderLabels({tr("Current name"), tr("New name")});
                      preview->horizontalHeader()->setStretchLastSection(true);
                      preview->setEditTriggers(QAbstractItemView::NoEditTriggers);
                      for (int i = 0; i < names.size(); ++i)
                          preview->setItem(i, 0, new QTableWidgetItem(names.at(i)));
                      layout->addWidget(preview, 1);

                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      buttons->button(QDialogButtonBox::Ok)->setText(tr("Rename"));
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

                      auto currentOptions = [&]() {
                          RenameBatch::Options options;
                          options.find = findEdit->text();
                          options.replace = replaceEdit->text();
                          options.prefix = prefixEdit->text();
                          options.suffix = suffixEdit->text();
                          options.keepExtension = keepExt->isChecked();
                          options.numbering = numbering->isChecked();
                          options.startNumber = startSpin->value();
                          return options;
                      };

                      auto updatePreview = [&]() {
                          const RenameBatch::Plan plan
                              = RenameBatch::plan(names, currentOptions());
                          for (int i = 0; i < plan.newNames.size(); ++i) {
                              // Mark duplicates for the preview only; the real
                              // rename still reports the filesystem's error.
                              QString display = plan.newNames.at(i);
                              if (plan.duplicate.at(i))
                                  display += tr("  (duplicate)");
                              if (plan.invalid.at(i))
                                  display += tr("  (invalid name)");
                              auto *item = preview->item(i, 1);
                              if (!item) {
                                  item = new QTableWidgetItem(display);
                                  preview->setItem(i, 1, item);
                              } else {
                                  item->setText(display);
                              }
                          }
                      };

                      connect(findEdit, &QLineEdit::textChanged, &dialog, updatePreview);
                      connect(replaceEdit, &QLineEdit::textChanged, &dialog, updatePreview);
                      connect(prefixEdit, &QLineEdit::textChanged, &dialog, updatePreview);
                      connect(suffixEdit, &QLineEdit::textChanged, &dialog, updatePreview);
                      connect(keepExt, &QCheckBox::toggled, &dialog, updatePreview);
                      connect(numbering, &QCheckBox::toggled, &dialog, updatePreview);
                      connect(startSpin, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, updatePreview);
                      updatePreview();

                      if (dialog.exec() != QDialog::Accepted)
                          return;

                      // Rebuild the plan from the current fields instead of
                      // parsing the preview text, so a file whose name contains
                      // the duplicate marker is still renamed literally.
                      const RenameBatch::Plan plan
                          = RenameBatch::plan(names, currentOptions());

                      // Check the whole batch against the folder before
                      // anything is renamed: an unsafe or duplicate name, or a
                      // target that already exists, refuses the batch instead
                      // of leaving half of it renamed.
                      QStringList existing;
                      existing.reserve(panel->model()->rowCount());
                      for (int row = 0; row < panel->model()->rowCount(); ++row)
                          existing.append(panel->model()
                                              ->index(row, 0)
                                              .data(Qt::DisplayRole)
                                              .toString());
                      const RenameBatch::Check check
                          = RenameBatch::check(plan, existing);
                      if (!check.ok) {
                          QMessageBox::warning(this, tr("Rename"), check.reason);
                          return;
                      }

                      const RenameBatch::Outcome outcome = RenameBatch::run(
                          uris, plan, check,
                          [](const QString &uri, const QString &newName, QString *newUri,
                             QString *error) {
                              return Vfs::instance().rename(uri, newName, newUri, error);
                          });
                      panel->model()->refresh();
                      if (!outcome.ok) {
                          QMessageBox::warning(this, tr("Rename"), outcome.error);
                          return;
                      }
                      statusBar()->showMessage(tr("Renamed %1 items.").arg(outcome.renamed),
                                               4000);
                  }});

    registry.add({QStringLiteral("file.trash"), tr("Move to trash"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::writableLocation(panel->uri())) {
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;

                      if (!Vfs::isLocal(panel->uri())) {
                          // Capture the list the user is about to approve. The
                          // queued job works only from this snapshot: every
                          // path is checked again and removed one by one with
                          // recursive=false, so an entry added after the
                          // confirmation stays.
                          const ConfirmedDelete::Snapshot snapshot
                              = ConfirmedDelete::capture(uris);
                          if (!snapshot.unclear.isEmpty()) {
                              const ConfirmedDelete::Result blocked
                                  = ConfirmedDelete::unverified(snapshot);
                              QMessageBox::warning(
                                  this, tr("Delete"),
                                  tr("Nothing was deleted because the selection could not be "
                                     "verified:\n\n%1")
                                      .arg(ConfirmedDelete::receiptText(blocked)));
                              return;
                          }

                          const auto answer = QMessageBox::question(
                              this, tr("Delete"),
                              tr("Delete %1 permanently from this location?\n\nThis deletes the "
                                 "%2 entries you approved. Entries added after this "
                                 "confirmation stay.")
                                  .arg(itemCount(int(uris.size())))
                                  .arg(snapshot.items.size()),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                          if (answer != QMessageBox::Yes) {
                              const ConfirmedDelete::Result receipt
                                  = ConfirmedDelete::notConfirmed(snapshot);
                              QMessageBox::information(this, tr("Delete receipt"),
                                                       ConfirmedDelete::receiptText(receipt));
                              return;
                          }

                          auto receipt = std::make_shared<ConfirmedDelete::Result>();
                          startTask(
                              tr("Deleting %1").arg(itemCount(int(uris.size()))),
                              [snapshot, receipt](FileOps::Progress &progress,
                                                  QString *deleteError) {
                                  if (progress.current)
                                      progress.current(tr("Deleting"));
                                  *receipt = ConfirmedDelete::execute(
                                      snapshot, [&progress]() {
                                          return progress.cancelled && progress.cancelled();
                                      });
                                  QStringList failed;
                                  for (const ConfirmedDelete::Row &row : receipt->rows) {
                                      if (row.outcome == ConfirmedDelete::Outcome::Deleted) {
                                          if (progress.itemDone)
                                              progress.itemDone();
                                      } else {
                                          failed.append(row.uri);
                                      }
                                  }
                                  if (!receipt->cancelled && receipt->stopped && deleteError)
                                      *deleteError = ConfirmedDelete::receiptText(*receipt);
                                  return failed;
                              },
                              QString(),
                              [this, receipt](const TaskOutcome &outcome) {
                                  // A stop or failure already shows this text in
                                  // the warning box; success and abort show the
                                  // same one-line-per-path receipt here.
                                  if (outcome.error.isEmpty()
                                      && (outcome.cancelled || outcome.failed.isEmpty())) {
                                      QMessageBox::information(
                                          this, tr("Delete receipt"),
                                          ConfirmedDelete::receiptText(*receipt));
                                  }
                              });
                          return;
                      }

                      // A name that is not valid UTF-8 has no QString path, so
                      // the ordinary trash call below cannot take it. Its bytes
                      // go into the same trash folder instead, with the record
                      // that says where it came from.
                      const QVector<Entry> entries = panel->selectedEntries();
                      QVector<Entry> rawEntries;
                      for (const Entry &entry : entries) {
                          if (!entry.rawName.isEmpty())
                              rawEntries.append(entry);
                      }

                      int rawTrashed = 0;
                      if (!rawEntries.isEmpty()) {
                          const QByteArray parent
                              = QFile::encodeName(Vfs::localPathOf(panel->uri()));
                          const QByteArray trashBase = QFile::encodeName(
                              QFileInfo(FileOps::trashFolderPath()).absolutePath());
                          QStringList failures;
                          QStringList trashNames;
                          QVector<RecoveryBin::RawEntry> rawFailed;
                          for (const Entry &entry : rawEntries) {
                              QString rawError;
                              QByteArray storedName;
                              if (RawName::trash(RawName::path(parent, entry.rawName),
                                                 trashBase, &rawError, &storedName)) {
                                  ++rawTrashed;
                                  // The stored name is plain ASCII, so this text
                                  // is exact; the record still holds the bytes.
                                  trashNames.append(QString::fromLatin1(storedName));
                              } else {
                                  failures.append(rawError);
                                  rawFailed.append({Vfs::localPathOf(panel->uri()), entry.rawName, {}});
                              }
                          }
                          // Undo of a trash is a restore from those records, and
                          // the restore reads the recorded bytes.
                          if (!trashNames.isEmpty()) {
                              UndoStack::Entry ue;
                              ue.type = UndoStack::OpType::Trash;
                              ue.trashNames = trashNames;
                              m_undoStack.push(ue);
                          }
                          panel->model()->refresh();
                          if (!failures.isEmpty()) {
                              // The same fallback the ordinary path offers: with
                              // no usable trash, the entry can go to the recovery
                              // bin, which keeps the bytes of its name.
                              const auto answer = QMessageBox::question(
                                  this, tr("Trash"),
                                  tr("The trash is not available here.\n\n%1\n\nDelete %2? The "
                                     "items go to Listista's recovery bin, where Undo can bring "
                                     "them back until it is emptied with \"Empty deleted files\".")
                                      .arg(failures.mid(0, 8).join(QLatin1Char('\n')),
                                           itemCount(int(rawFailed.size()))),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                              if (answer != QMessageBox::Yes)
                                  return;

                              auto stored = std::make_shared<QVector<RecoveryBin::Item>>();
                              startTask(tr("Deleting %1").arg(itemCount(int(rawFailed.size()))),
                                        [rawFailed, stored](FileOps::Progress &progress,
                                                            QString *deleteError) {
                                            const RecoveryBin::TakeResult taken = RecoveryBin::takeRaw(
                                                rawFailed, RecoveryBin::sessionRoot(), progress);
                                            *stored = taken.stored;
                                            if (!taken.error.isEmpty() && deleteError)
                                                *deleteError = taken.error;
                                            return taken.failed;
                                        }, QString(), [this, stored](const TaskOutcome &outcome) {
                                            if (outcome.cancelled || !outcome.failed.isEmpty()
                                                || !outcome.error.isEmpty() || stored->isEmpty()) {
                                                return;
                                            }
                                            UndoStack::Entry deleted;
                                            deleted.type = UndoStack::OpType::Delete;
                                            deleted.removed = *stored;
                                            m_undoStack.push(deleted);
                                            statusBar()->showMessage(
                                                tr("%1 deleted; Undo can bring them back until "
                                                   "the recovery bin is emptied.")
                                                    .arg(itemCount(int(stored->size()))),
                                                8000);
                                        });
                              return;
                          }
                      }

                      QStringList paths;
                      for (const Entry &entry : entries) {
                          if (entry.rawName.isEmpty())
                              paths.append(Vfs::localPathOf(
                                  VfsUri::childUri(panel->uri(), entry.name)));
                      }
                      if (paths.isEmpty() && rawEntries.isEmpty()) {
                          for (const QString &uri : uris)
                              paths.append(Vfs::localPathOf(uri));
                      }
                      if (paths.isEmpty()) {
                          statusBar()->showMessage(
                              tr("Moved %1 to the trash.").arg(itemCount(rawTrashed)), 4000);
                          return;
                      }

                      // Each file is reported and undone on its own: a failure
                      // on the second file must not hide that the first one
                      // reached the trash, nor offer to delete it for good.
                      // The job runs on a worker thread: a folder on another
                      // filesystem is copied into the trash first, and the
                      // window has to keep painting and stay stoppable while
                      // that happens.
                      auto trash = std::make_shared<FileOps::TrashResult>();
                      startTask(tr("Moving %1 to the trash").arg(itemCount(int(paths.size()))),
                                [paths, trash](FileOps::Progress &progress, QString *) {
                                    *trash = FileOps::moveToTrashDetailed(paths, progress);
                                    // The messages below say what happened in the
                                    // words this command always used, so the job
                                    // itself reports no failure.
                                    return QStringList();
                                }, QString(),
                                [this, trash, rawTrashed](const TaskOutcome &outcome) {
                      refreshBoth();
                      if (outcome.cancelled)
                          return;
                      const FileOps::TrashResult &moved = *trash;

                      if (!moved.trashed.isEmpty()) {
                          UndoStack::Entry ue;
                          ue.type = UndoStack::OpType::Trash;
                          ue.sources = moved.trashed;
                          ue.trashNames = moved.names;
                          m_undoStack.push(ue);
                      }

                      if (moved.failed.isEmpty()) {
                          statusBar()->showMessage(
                              tr("Moved %1 to the trash.")
                                  .arg(itemCount(int(moved.trashed.size()) + rawTrashed)),
                              4000);
                          return;
                      }

                      if (moved.trashed.isEmpty()) {
                          // Nothing reached the trash at all (some containers and
                          // network homes have none), so offer the honest choice,
                          // for the files that failed only.
                          const auto answer = QMessageBox::question(
                              this, tr("Trash"),
                              tr("The trash is not available here.\n\n%1\n\nDelete %2? The "
                                 "items go to Listista's recovery bin, where Undo can bring "
                                 "them back until it is emptied with \"Empty deleted files\".")
                                  .arg(moved.errors.join(QLatin1Char('\n')),
                                       itemCount(int(moved.failed.size()))),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                          if (answer != QMessageBox::Yes)
                              return;

                          const QStringList doomed = moved.failed;
                          auto stored = std::make_shared<QVector<RecoveryBin::Item>>();
                          startTask(tr("Deleting %1").arg(itemCount(int(doomed.size()))),
                                    [doomed, stored](FileOps::Progress &progress,
                                                     QString *deleteError) {
                                        const RecoveryBin::TakeResult taken = RecoveryBin::take(
                                            doomed, RecoveryBin::sessionRoot(), progress);
                                        *stored = taken.stored;
                                        if (!taken.error.isEmpty() && deleteError)
                                            *deleteError = taken.error;
                                        return taken.failed;
                                    }, QString(), [this, stored](const TaskOutcome &outcome) {
                                        if (outcome.cancelled || !outcome.failed.isEmpty()
                                            || !outcome.error.isEmpty() || stored->isEmpty()) {
                                            return;
                                        }
                                        UndoStack::Entry deleted;
                                        deleted.type = UndoStack::OpType::Delete;
                                        deleted.removed = *stored;
                                        m_undoStack.push(deleted);
                                        statusBar()->showMessage(
                                            tr("%1 deleted; Undo can bring them back until the "
                                               "recovery bin is emptied.")
                                                .arg(itemCount(int(stored->size()))),
                                            8000);
                                    });
                          return;
                      }

                      QMessageBox::warning(
                          this, tr("Trash"),
                          tr("%1 item(s) were moved to the trash, but %2 could not be:\n\n%3")
                              .arg(moved.trashed.size())
                              .arg(moved.failed.size())
                              .arg(moved.errors.join(QLatin1Char('\n'))));
                                });
                  }});

    registry.add({QStringLiteral("file.compress"), tr("Compress to archive…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *from = activePanel();
                      Panel *to = inactivePanel();
                      Panel *target = Vfs::writableLocation(from->uri()) ? from : to;
                      if (!Vfs::writableLocation(target->uri())) {
                          // A modal box blocks the whole window and cannot be
                          // covered by a headless run, so the refusal is the
                          // status-line message a drop gets instead.
                          statusBar()->showMessage(DirModel::refusalMessage(target->uri()), 6000);
                          return;
                      }

                      const QStringList selectedUris = from->selectedUris();
                      const QVector<Entry> selectedEntries = from->selectedEntries();
                      const int selectedCount = int(qMin(selectedUris.size(), selectedEntries.size()));
                      if (selectedCount == 0) {
                          statusBar()->showMessage(tr("Select something first."), 4000);
                          return;
                      }

                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("Compress to archive"), tr("Archive name:"), QLineEdit::Normal,
                          QStringLiteral("archive.zip"), &accepted);
                      if (!accepted || name.trimmed().isEmpty())
                          return;

                      bool pwdAccepted = false;
                      const QString password = QInputDialog::getText(
                          this, tr("Compress to archive"),
                          tr("Password (leave empty for no encryption):"), QLineEdit::Password,
                          QString(), &pwdAccepted);
                      if (!pwdAccepted)
                          return;

                      QVector<FileOps::CopyItem> items;
                      items.reserve(selectedCount);
                      for (int i = 0; i < selectedCount; ++i) {
                          FileOps::CopyItem item;
                          item.uri = selectedUris.at(i);
                          item.isDir = selectedEntries.at(i).isDir;
                          items.append(item);
                      }

                      QString archivePath = name.trimmed();
                      if (!archivePath.contains(QLatin1Char('.')))
                          archivePath += QStringLiteral(".zip");
                      if (!ArchivePaths::isWritablePath(archivePath)) {
                          QMessageBox::warning(this, tr("Compress"),
                                              tr("Listista cannot create archives in this format. "
                                                 "ARJ, CAB, LHA and RAR5 archives can be browsed "
                                                 "and extracted, but not created."));
                          return;
                      }
                      const QString fileUri = VfsUri::childUri(
                          target->uri(), archivePath);
                      if (!password.isEmpty()) {
                          const QString archiveUri = VfsUri::archiveUriFor(fileUri);
                          setArchivePassword(VfsUri::parse(archiveUri).path, password);
                      }
                      runTransfer(items, VfsUri::archiveUriFor(fileUri), false);
                  }});

    // Both extract commands list the same members and run the same transfer.
    // They differ in one thing only: where the members land. Listi puts them in
    // a new "... extracted" folder, compared with merging them into the folder
    // that holds the archive. The folder name is made unique, so a second
    // extraction never replaces the first result.
    const auto extractSelected = [this](bool intoNewFolder) {
        Panel *from = activePanel();
        Panel *target = Vfs::writableLocation(from->uri()) ? from : inactivePanel();
        if (!Vfs::isLocal(target->uri())) {
            statusBar()->showMessage(tr("Choose a local folder to extract into."), 4000);
            return;
        }

        const QString targetDir = Vfs::localPathOf(target->uri());
        QStringList archives;
        for (const QString &uri : from->selectedUris()) {
            if (VfsUri::looksLikeArchive(uri))
                archives.append(uri);
        }
        if (archives.isEmpty()) {
            statusBar()->showMessage(tr("Select an archive first."), 4000);
            return;
        }

        // Listing the members of a compressed archive reads and decompresses
        // the whole file, so it is a long job like a copy: it runs on a worker
        // thread with the progress window, naming the archive it reads, and
        // Cancel stops it before any folder is created or member written.
        for (const QString &uri : archives) {
            const QString root = VfsUri::archiveUriFor(uri);
            const QString archiveName = vfsLeafName(uri);
            auto entries = std::make_shared<QVector<Entry>>();
            auto listed = std::make_shared<bool>(false);
            auto listError = std::make_shared<QString>();
            startTask(tr("Reading %1").arg(archiveName),
                      [root, archiveName, entries, listed,
                       listError](FileOps::Progress &progress, QString *) {
                          if (progress.current)
                              progress.current(archiveName);
                          *listed = Vfs::instance().list(
                              root, true, entries.get(), listError.get(),
                              [&progress] { return FileOps::cancelled(progress); });
                          // A failed or cancelled listing is handled below, in
                          // the words this command always used.
                          return QStringList();
                      },
                      QString(),
                      [this, root, archiveName, target, targetDir, intoNewFolder, entries,
                       listed, listError](const TaskOutcome &outcome) {
                          if (outcome.cancelled)
                              return;
                          if (!*listed) {
                              QMessageBox::warning(this, tr("Extract"), *listError);
                              return;
                          }

                          QString folderUri = target->uri();
                          if (intoNewFolder) {
                              // Strip the archive suffix (compound ones such as
                              // .tar.gz included) for the folder name.
                              QString base = archiveName;
                              const QString suffix = TypeSelection::suffixOf(base);
                              if (!suffix.isEmpty())
                                  base.chop(suffix.size());
                              const QString folderName =
                                  uniqueChildFolder(targetDir, tr("%1 extracted").arg(base));
                              if (!QDir(targetDir).mkdir(folderName)) {
                                  statusBar()->showMessage(
                                      tr("Could not create a folder for %1.").arg(base), 4000);
                                  return;
                              }
                              folderUri = VfsUri::childUri(target->uri(), folderName);
                          }

                          QVector<FileOps::CopyItem> items;
                          for (const Entry &entry : *entries) {
                              FileOps::CopyItem item;
                              item.uri = VfsUri::childUri(root, entry.name);
                              item.isDir = entry.isDir;
                              items.append(item);
                          }
                          // An empty archive still gets its own (empty) folder
                          // when one was asked for; extracting here has nothing
                          // to place.
                          if (items.isEmpty())
                              refreshBoth();
                          else
                              runTransfer(items, folderUri, false);
                      });
        }
    };

    registry.add({QStringLiteral("file.extract"), tr("Extract to new folder"), tr("Files"),
                  [extractSelected](CommandContext &) { extractSelected(true); }});

    // "Extract here" is the plain action the mainstream file managers offer:
    // the members appear next to the archive, with no folder in between. A
    // member whose name is already taken goes through the same conflict
    // question as any other transfer, so nothing is replaced silently.
    registry.add({QStringLiteral("file.extractHere"), tr("Extract here"), tr("Files"),
                  [extractSelected](CommandContext &) { extractSelected(false); }});

    registry.add({QStringLiteral("file.copyPath"), tr("Copy path"), tr("Files"),
                  [this](CommandContext &) {
                      QStringList uris = activePanel()->selectedUris();
                      if (uris.isEmpty())
                          uris.append(activePanel()->uri());
                      QStringList paths;
                      for (const QString &uri : uris)
                          paths.append(Panel::displayFor(uri));
                      QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
                      statusBar()->showMessage(tr("Path copied."), 3000);
                  }});

    registry.add({QStringLiteral("file.exportList"), tr("Export file list…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      DirModel *model = panel->visibleListModel();
                      if (!model || model->rowCount() == 0)
                          return;

                      const QStringList selectedUris = panel->selectedUris();
                      const QVector<Entry> selectedEntries = panel->selectedEntries();
                      const int selectedCount
                          = int(qMin(selectedUris.size(), selectedEntries.size()));
                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("Export file list"));
                      auto *layout = new QVBoxLayout(&dialog);
                      auto *selectedRadio = new QRadioButton(
                          tr("Selected entries (%1)").arg(selectedCount), &dialog);
                      selectedRadio->setEnabled(selectedCount > 0);
                      auto *allRadio = new QRadioButton(
                          tr("All visible entries (%1)").arg(model->rowCount()), &dialog);
                      // A partial selection must start on "Selected entries"; an
                      // unchecked "Selected" radio used to mean "everything".
                      selectedRadio->setChecked(selectedCount > 0);
                      allRadio->setChecked(selectedCount == 0);
                      auto *countLabel = new QLabel(&dialog);
                      auto *preview = new QPlainTextEdit(&dialog);
                      preview->setReadOnly(true);
                      preview->setMaximumHeight(90);
                      layout->addWidget(selectedRadio);
                      layout->addWidget(allRadio);
                      layout->addWidget(countLabel);
                      layout->addWidget(new QLabel(tr("First three rows:"), &dialog));
                      layout->addWidget(preview);
                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

                      const auto buildRows = [&](bool onlySelected) {
                          QVector<FileListExport::Row> rows;
                          if (onlySelected) {
                              for (int i = 0; i < selectedCount; ++i) {
                                  const Entry &entry = selectedEntries.at(i);
                                  const QString uri = selectedUris.at(i);
                                  const QString localPath = Vfs::isLocal(uri)
                                      ? Vfs::localPathOf(uri) : QString();
                                  const bool isLink
                                      = !localPath.isEmpty() && QFileInfo(localPath).isSymLink();

                                  FileListExport::Row exportRow;
                                  exportRow.name = entry.name;
                                  exportRow.fullPath = Panel::displayFor(uri);
                                  exportRow.type = isLink ? QStringLiteral("link")
                                                         : (entry.isDir ? QStringLiteral("folder")
                                                                        : QStringLiteral("file"));
                                  if (!entry.isDir)
                                      exportRow.size = QString::number(entry.size);
                                  exportRow.modified = FileListExport::modifiedUtc(entry.modified);
                                  rows.append(exportRow);
                              }
                              return rows;
                          }
                          for (int row = 0; row < model->rowCount(); ++row) {
                              const QModelIndex index = model->index(row, 0);
                              const QString uri = index.data(DirModel::UriRole).toString();
                              const bool isDir = index.data(DirModel::IsDirRole).toBool();
                              const QString localPath = Vfs::isLocal(uri) ? Vfs::localPathOf(uri) : QString();
                              const bool isLink = !localPath.isEmpty() && QFileInfo(localPath).isSymLink();

                              FileListExport::Row exportRow;
                              exportRow.name = index.data(Qt::DisplayRole).toString();
                              exportRow.fullPath = Panel::displayFor(uri);
                              exportRow.type = isLink ? QStringLiteral("link")
                                                     : (isDir ? QStringLiteral("folder")
                                                              : QStringLiteral("file"));
                              if (!isDir)
                                  exportRow.size = QString::number(
                                      index.data(DirModel::SizeBytesRole).toLongLong());
                              exportRow.modified = FileListExport::modifiedUtc(
                                  index.data(DirModel::ModifiedRole).toDateTime());
                              rows.append(exportRow);
                          }
                          return rows;
                      };
                      const auto updatePreview = [&]() {
                          const QVector<FileListExport::Row> rows
                              = buildRows(selectedRadio->isChecked());
                          countLabel->setText(tr("%1 entries will be exported.").arg(rows.size()));
                          QStringList sample;
                          for (int i = 0; i < rows.size() && i < 3; ++i)
                              sample << rows.at(i).name + QStringLiteral("  ·  ")
                                      + rows.at(i).fullPath;
                          preview->setPlainText(sample.join(QLatin1Char('\n')));
                      };
                      connect(selectedRadio, &QRadioButton::toggled, &dialog,
                              [&](bool) { if (selectedRadio->isChecked()) updatePreview(); });
                      connect(allRadio, &QRadioButton::toggled, &dialog,
                              [&](bool) { if (allRadio->isChecked()) updatePreview(); });
                      updatePreview();
                      if (dialog.exec() != QDialog::Accepted)
                          return;

                      const bool onlySelected = selectedRadio->isChecked();
                      const QVector<FileListExport::Row> rows = buildRows(onlySelected);
                      if (rows.isEmpty())
                          return;
                      const QString base = Vfs::isLocal(panel->uri())
                          ? Vfs::localPathOf(panel->uri()) : QDir::homePath();
                      QString path = QFileDialog::getSaveFileName(
                          this, tr("Export file list"),
                          QDir(base).filePath(QStringLiteral("file-list.csv")),
                          tr("CSV files (*.csv);;All files (*)"));
                      if (path.isEmpty())
                          return;
                      if (QFileInfo::exists(path)) {
                          QMessageBox::warning(this, tr("Export file list"),
                                              tr("The file already exists. Choose a new filename."));
                          return;
                      }
                      QString error;
                      if (!FileListExport::writeNew(path, rows, &error)) {
                          QMessageBox::warning(this, tr("Export file list"), error);
                          return;
                      }
                      statusBar()->showMessage(tr("Exported %1 entries to %2").arg(rows.size()).arg(path),
                                               5000);
                  }});

    registry.add({QStringLiteral("file.openWith"), tr("Open with…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;
                      if (refuseRawSelection(tr("opening with another application")))
                          return;
                      const QString app = QFileDialog::getOpenFileName(
                          this, tr("Choose application"), QStringLiteral("/usr/bin"));
                      if (app.isEmpty())
                          return;
                      QStringList args;
                      for (const QString &uri : uris) {
                          if (Vfs::isLocal(uri))
                              args.append(Vfs::localPathOf(uri));
                          else {
                              QString error;
                              const QString local = TemporaryCopy::ofUri(uri, &error);
                              if (!local.isEmpty())
                                  args.append(local);
                          }
                      }
                      QProcess::startDetached(app, args);
                  }});

    registry.add({QStringLiteral("file.view"), tr("View"), tr("Files"),
                  [this](CommandContext &) { viewFiles(false); }});

    registry.add({QStringLiteral("file.edit"), tr("Edit"), tr("Files"),
                  [this](CommandContext &) { viewFiles(true); }});

    registry.add({QStringLiteral("file.clipboardCopy"), tr("Copy to clipboard"), tr("Files"),
                  [this](CommandContext &) { clipboardCopy(false); }});

    registry.add({QStringLiteral("file.clipboardCut"), tr("Cut to clipboard"), tr("Files"),
                  [this](CommandContext &) { clipboardCopy(true); }});

    registry.add({QStringLiteral("file.clipboardPaste"), tr("Paste from clipboard"), tr("Files"),
                  [this](CommandContext &) { clipboardPaste(); }});

    registry.add({QStringLiteral("file.clipboardToFile"), tr("Save clipboard to file"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QString targetDir = Vfs::isLocal(panel->uri())
                          ? Vfs::localPathOf(panel->uri())
                          : QString();
                      if (targetDir.isEmpty()) {
                          QMessageBox::information(this, tr("Save clipboard"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      if (!Vfs::writableLocation(panel->uri())) {
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      const QClipboard *clipboard = QApplication::clipboard();
                      const QMimeData *mime = clipboard->mimeData();
                      QString written;
                      QString error;
                      bool ok = false;
                      if (mime && mime->hasImage()) {
                          ok = ClipboardToFile::saveImage(targetDir, clipboard->image(),
                                                          &written, &error);
                      } else if (mime && mime->hasText()) {
                          ok = ClipboardToFile::saveText(targetDir, mime->text(), &written, &error);
                      } else {
                          QMessageBox::information(this, tr("Save clipboard"),
                                                  tr("The clipboard has no text or image."));
                          return;
                      }
                      if (!ok) {
                          QMessageBox::warning(this, tr("Save clipboard"), error);
                          return;
                      }
                      panel->model()->refresh();
                      panel->selectName(QFileInfo(written).fileName());
                      statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(written).fileName()),
                                               4000);
                  }});

    registry.add({QStringLiteral("file.convertImage"), tr("Convert image…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select an image first."), 2500);
                          return;
                      }
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Convert image"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      if (!Vfs::writableLocation(panel->uri())) {
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      bool accepted = false;
                      const QString format = QInputDialog::getItem(
                          this, tr("Convert image"), tr("Format:"),
                          QStringList{QStringLiteral("png"), QStringLiteral("jpg"),
                                      QStringLiteral("webp"), QStringLiteral("bmp"),
                                      QStringLiteral("gif"), QStringLiteral("tiff")},
                          0, false, &accepted);
                      if (!accepted || format.isEmpty())
                          return;

                      const QString dir = Vfs::localPathOf(panel->uri());
                      int converted = 0;
                      for (const QString &uri : uris) {
                          if (!Vfs::isLocal(uri))
                              continue;
                          const QString source = Vfs::localPathOf(uri);
                          if (!ImageDrop::isImageFile(source))
                              continue;
                          const QString baseName = ImageDrop::suggestedName(source, format);
                          const QString target = ClipboardToFile::uniquePath(dir, baseName);
                          QString error;
                          if (!ImageDrop::convertImage(source, target, format, &error)) {
                              QMessageBox::warning(this, tr("Convert image"), error);
                              continue;
                          }
                          ++converted;
                      }
                      panel->model()->refresh();
                      statusBar()->showMessage(
                          tr("Converted %1 image(s).").arg(converted), 3000);
                  }});

    registry.add({QStringLiteral("file.checksums"), tr("Copy checksums…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select a file first."), 2500);
                          return;
                      }
                      if (refuseRawSelection(tr("checksums")))
                          return;
                      auto lines = std::make_shared<QStringList>();
                      startTask(tr("Computing checksums"),
                                [uris, lines](FileOps::Progress &progress, QString *) {
                          for (const QString &uri : uris) {
                              if (progress.cancelled && progress.cancelled())
                                  break;
                              if (!Vfs::isLocal(uri)) {
                                  lines->append(tr("%1 (remote, skipped)")
                                                    .arg(QFileInfo(uri).fileName()));
                                  continue;
                              }
                              const QString path = Vfs::localPathOf(uri);
                              if (progress.current)
                                  progress.current(QFileInfo(path).fileName());
                              QString error;
                              const QString sha = FileHash::hexDigest(
                                  path, FileHash::Algorithm::Sha256, &error);
                              if (sha.isEmpty()) {
                                  lines->append(tr("%1: %2")
                                                    .arg(QFileInfo(path).fileName(), error));
                                  continue;
                              }
                              lines->append(tr("%1  %2").arg(sha, QFileInfo(path).fileName()));
                          }
                          return QStringList();
                      }, QString(), [this, lines](const TaskOutcome &outcome) {
                          if (outcome.cancelled || lines->isEmpty())
                              return;
                          const QString text = lines->join(QLatin1Char('\n'));
                          QApplication::clipboard()->setText(text);
                          QMessageBox::information(this, tr("Checksums"), text);
                          statusBar()->showMessage(tr("Checksums copied to clipboard."), 3000);
                      });
                  }});

    registry.add({QStringLiteral("file.checkDestination"),
                  tr("Check destination…"), tr("Files"),
                  [this](CommandContext &) { previewTransfer(false); }});

    registry.add({QStringLiteral("file.dryRunTransfer"),
                  tr("Dry run transfer…"), tr("Files"),
                  [this](CommandContext &) { previewTransfer(true); }});

    registry.add({QStringLiteral("file.createChecksumFile"),
                  tr("Create checksum file…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select files first."), 2500);
                          return;
                      }
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Create checksum file"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      if (!Vfs::writableLocation(panel->uri())) {
                          statusBar()->showMessage(DirModel::refusalMessage(panel->uri()), 6000);
                          return;
                      }

                      bool accepted = false;
                      const QString choice = QInputDialog::getItem(
                          this, tr("Create checksum file"), tr("Format:"),
                          QStringList{QStringLiteral("SFV (CRC-32)"),
                                      QStringLiteral("SHA-256 (GNU)")},
                          0, false, &accepted);
                      if (!accepted || choice.isEmpty())
                          return;

                      QStringList files;
                      for (const QString &uri : uris) {
                          if (!Vfs::isLocal(uri))
                              continue;
                          const QString path = Vfs::localPathOf(uri);
                          if (QFileInfo(path).isFile())
                              files.append(path);
                      }
                      if (files.isEmpty()) {
                          statusBar()->showMessage(tr("Select local files first."), 3000);
                          return;
                      }

                      const ChecksumManifest::Format format
                          = choice.startsWith(QStringLiteral("SFV"))
                          ? ChecksumManifest::Format::Sfv
                          : ChecksumManifest::Format::Sha256;
                      const QString directory = Vfs::localPathOf(panel->uri());
                      auto text = std::make_shared<QString>();
                      auto unreadable = std::make_shared<QStringList>();
                      startTask(tr("Creating checksum file"),
                                [files, format, text, unreadable](
                                    FileOps::Progress &progress, QString *) {
                          const ChecksumManifest::BuildResult built
                              = ChecksumManifest::build(files, format, progress.cancelled);
                          *text = built.text;
                          *unreadable = built.unreadable;
                          return QStringList();
                      }, QString(),
                      [this, directory, format, text, unreadable](const TaskOutcome &outcome) {
                          if (outcome.cancelled || text->isEmpty()) {
                              statusBar()->showMessage(tr("Checksum file cancelled."), 3000);
                              return;
                          }
                          const QString base = QFileInfo(directory).fileName();
                          const QString name = (base.isEmpty() ? QStringLiteral("checksums") : base)
                              + ChecksumManifest::suffix(format);
                          const QString path = ClipboardToFile::uniquePath(directory, name);
                          QFile file(path);
                          if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                              || file.write(text->toUtf8()) < 0) {
                              QMessageBox::warning(this, tr("Create checksum file"),
                                                   tr("Could not write %1: %2")
                                                       .arg(QFileInfo(path).fileName(),
                                                            file.errorString()));
                              return;
                          }
                          file.close();
                          Panel *panel = activePanel();
                          panel->model()->refresh();
                          panel->selectName(QFileInfo(path).fileName());
                          if (!unreadable->isEmpty()) {
                              QMessageBox::information(
                                  this, tr("Create checksum file"),
                                  tr("Skipped %1 item(s) that could not be read:\n%2")
                                      .arg(unreadable->size())
                                      .arg(unreadable->join(QLatin1Char('\n'))));
                          }
                          statusBar()->showMessage(
                              tr("Wrote %1.").arg(QFileInfo(path).fileName()), 4000);
                      });
                  }});

    registry.add({QStringLiteral("file.verifyChecksumFile"),
                  tr("Verify checksum file…"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select a checksum file first."), 2500);
                          return;
                      }
                      const QString manifest = Vfs::isLocal(uris.first())
                          ? Vfs::localPathOf(uris.first()) : QString();
                      if (manifest.isEmpty() || !QFileInfo(manifest).isFile()) {
                          statusBar()->showMessage(
                              tr("Select one local checksum file first."), 3000);
                          return;
                      }
                      QFile file(manifest);
                      if (!file.open(QIODevice::ReadOnly)) {
                          QMessageBox::warning(this, tr("Verify checksum file"),
                                               file.errorString());
                          return;
                      }
                      const QString text = QString::fromUtf8(file.readAll());
                      file.close();

                      const QString directory = QFileInfo(manifest).absolutePath();
                      auto result = std::make_shared<ChecksumManifest::VerifyResult>();
                      startTask(tr("Verifying checksums"),
                                [directory, text, result](
                                    FileOps::Progress &progress, QString *) {
                          *result = ChecksumManifest::verify(directory, text,
                                                             progress.cancelled);
                          return QStringList();
                      }, QString(),
                      [this, result](const TaskOutcome &outcome) {
                          if (outcome.cancelled)
                              return;
                          if (!result->error.isEmpty()) {
                              QMessageBox::warning(this, tr("Verify checksum file"),
                                                   result->error);
                              return;
                          }

                          QStringList rows;
                          for (const ChecksumManifest::VerifyItem &item : result->items) {
                              switch (item.state) {
                              case ChecksumManifest::State::Match:
                                  break;
                              case ChecksumManifest::State::Mismatch:
                                  rows.append(tr("%1: expected %2, found %3")
                                                  .arg(item.name, item.expected, item.actual));
                                  break;
                              case ChecksumManifest::State::Missing:
                                  rows.append(tr("%1: missing").arg(item.name));
                                  break;
                              case ChecksumManifest::State::Unreadable:
                                  rows.append(tr("%1: %2").arg(item.name, item.actual));
                                  break;
                              case ChecksumManifest::State::Unsupported:
                                  rows.append(tr("%1: not a checksum line this build checks")
                                                  .arg(item.name));
                                  break;
                              }
                          }

                          QString report = tr("%1 matched, %2 failed, %3 skipped.")
                                                .arg(result->matched)
                                                .arg(result->failed)
                                                .arg(result->skipped);
                          if (!rows.isEmpty()) {
                              const int shown = qMin(rows.size(), 20);
                              report += QStringLiteral("\n\n")
                                  + rows.mid(0, shown).join(QLatin1Char('\n'));
                              if (rows.size() > shown)
                                  report += tr("\n… and %1 more")
                                                .arg(rows.size() - shown);
                          }
                          QMessageBox::information(this, tr("Verify checksum file"), report);
                      });
                  }});

    registry.add({QStringLiteral("file.secureDelete"), tr("Securely delete"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty()) {
                          statusBar()->showMessage(tr("Select files first."), 2500);
                          return;
                      }
                      const auto answer = QMessageBox::question(
                          this, tr("Securely delete"),
                          tr("Securely delete %1 selected item(s)? This cannot be undone.")
                              .arg(uris.size()),
                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                      if (answer != QMessageBox::Yes)
                          return;

                      int deleted = 0;
                      QStringList errors;
                      for (const QString &uri : uris) {
                          if (!Vfs::isLocal(uri)) {
                              errors.append(tr("%1: not local").arg(QFileInfo(uri).fileName()));
                              continue;
                          }
                          QString error;
                          const QString path = Vfs::localPathOf(uri);
                          const QFileInfo target(path);
                          // A folder is shredded file by file; a symlink is
                          // removed as a link, never through its target.
                          const bool shredded = target.isDir() && !target.isSymLink()
                              ? FileShred::shredTree(path, 3, &error)
                              : FileShred::shredFile(path, 3, &error);
                          if (shredded)
                              ++deleted;
                          else
                              errors.append(tr("%1: %2").arg(QFileInfo(uri).fileName(), error));
                      }
                      panel->model()->refresh();
                      QString message = tr("Securely deleted %1 item(s).").arg(deleted);
                      if (!errors.isEmpty())
                          message += QLatin1Char('\n') + errors.join(QLatin1Char('\n'));
                      statusBar()->showMessage(message, 5000);
                      if (!errors.isEmpty())
                          QMessageBox::warning(this, tr("Secure delete"), errors.join(QLatin1Char('\n')));
                  }});

    registry.add({QStringLiteral("bookmark.add"), tr("Add bookmark"), tr("Navigation"),
                  [this](CommandContext &) {
                      QSettings settings;
                      QStringList bookmarks = settings.value(QStringLiteral("ui/bookmarks")).toStringList();
                      const QString uri = VfsUri::redactCredentials(activePanel()->uri());
                      if (!bookmarks.contains(uri)) {
                          bookmarks.append(uri);
                          settings.setValue(QStringLiteral("ui/bookmarks"), bookmarks);
                          buildPlaces();
                      }
                  }});

    registry.add({QStringLiteral("bookmark.rename"), tr("Rename bookmark"), tr("Navigation"),
                  [this](CommandContext &) {
                      QSettings settings;
                      QStringList bookmarks = settings.value(QStringLiteral("ui/bookmarks")).toStringList();
                      if (bookmarks.isEmpty())
                          return;
                      bool accepted = false;
                      const QString chosen = QInputDialog::getItem(
                          this, tr("Rename bookmark"), tr("Bookmark:"), bookmarks, 0, false, &accepted);
                      if (!accepted || chosen.isEmpty())
                          return;
                      bool ok = false;
                      const QString newName = QInputDialog::getText(
                          this, tr("Rename bookmark"), tr("New address:"), QLineEdit::Normal, chosen, &ok);
                      if (!ok || newName.trimmed().isEmpty())
                          return;
                      const int idx = bookmarks.indexOf(chosen);
                      if (idx >= 0) {
                          bookmarks[idx] = newName.trimmed();
                          settings.setValue(QStringLiteral("ui/bookmarks"), bookmarks);
                          buildPlaces();
                      }
                  }});

    registry.add({QStringLiteral("bookmark.remove"), tr("Remove bookmark"), tr("Navigation"),
                  [this](CommandContext &) {
                      QSettings settings;
                      QStringList bookmarks = settings.value(QStringLiteral("ui/bookmarks")).toStringList();
                      if (bookmarks.isEmpty())
                          return;
                      bool accepted = false;
                      const QString chosen = QInputDialog::getItem(
                          this, tr("Remove bookmark"), tr("Bookmark:"), bookmarks, 0, false,
                          &accepted);
                      if (!accepted || chosen.isEmpty())
                          return;
                      bookmarks.removeAll(chosen);
                      settings.setValue(QStringLiteral("ui/bookmarks"), bookmarks);
                      buildPlaces();
                  }});

    registry.add({QStringLiteral("tools.find"), tr("Find files…"), tr("Tools"),
                  [this](CommandContext &) { findFiles(); }});

    registry.add({QStringLiteral("tools.connect"), tr("Connect to server…"), tr("Tools"),
                  [this](CommandContext &) {
                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("Connect to server"));
                      auto *layout = new QFormLayout(&dialog);
                      auto *scheme = new QComboBox(&dialog);
                      scheme->addItems({QStringLiteral("ftp"), QStringLiteral("ftpes"),
                                       QStringLiteral("ftps"), QStringLiteral("sftp"),
                                       QStringLiteral("smb")});
                      scheme->setToolTip(tr("ftpes upgrades a plain FTP connection with TLS "
                                            "(explicit FTPS), ftps uses TLS from the first byte "
                                            "(implicit FTPS)."));
                      auto *host = new QLineEdit(&dialog);
                      auto *port = new QLineEdit(&dialog);
                      auto *user = new QLineEdit(&dialog);
                      auto *pass = new QLineEdit(&dialog);
                      pass->setEchoMode(QLineEdit::Password);
                      auto *path = new QLineEdit(QStringLiteral("/"), &dialog);
                      layout->addRow(tr("Protocol"), scheme);
                      layout->addRow(tr("Host"), host);
                      layout->addRow(tr("Port"), port);
                      layout->addRow(tr("User"), user);
                      layout->addRow(tr("Password"), pass);
                      layout->addRow(tr("Path"), path);

                      // SFTP can authenticate with a key instead of (or as well
                      // as) a password. These rows stay out of the way for the
                      // other protocols.
                      auto *sshBox = new QWidget(&dialog);
                      auto *sshForm = new QFormLayout(sshBox);
                      sshForm->setContentsMargins(0, 0, 0, 0);
                      auto *identity = new QLineEdit(sshBox);
                      identity->setPlaceholderText(SshAuth::defaultIdentityFile());
                      auto *identityBrowse = new QPushButton(tr("Browse…"), sshBox);
                      auto *identityRow = new QWidget(sshBox);
                      auto *identityLayout = new QHBoxLayout(identityRow);
                      identityLayout->setContentsMargins(0, 0, 0, 0);
                      identityLayout->addWidget(identity, 1);
                      identityLayout->addWidget(identityBrowse);
                      auto *knownHosts = new QLineEdit(sshBox);
                      knownHosts->setPlaceholderText(
                          QDir::homePath() + QStringLiteral("/.ssh/known_hosts"));
                      auto *knownHostsBrowse = new QPushButton(tr("Browse…"), sshBox);
                      auto *knownHostsRow = new QWidget(sshBox);
                      auto *knownHostsLayout = new QHBoxLayout(knownHostsRow);
                      knownHostsLayout->setContentsMargins(0, 0, 0, 0);
                      knownHostsLayout->addWidget(knownHosts, 1);
                      knownHostsLayout->addWidget(knownHostsBrowse);
                      auto *passphrase = new QLineEdit(sshBox);
                      passphrase->setEchoMode(QLineEdit::Password);
                      sshForm->addRow(tr("Private key"), identityRow);
                      sshForm->addRow(tr("Known hosts"), knownHostsRow);
                      sshForm->addRow(tr("Key passphrase"), passphrase);
                      layout->addRow(sshBox);

                      const QSettings saved;
                      identity->setText(saved.value(QStringLiteral("remote/sshIdentityFile")).toString());
                      knownHosts->setText(saved.value(QStringLiteral("remote/sshKnownHosts")).toString());

                      const auto updateSshRows = [sshBox, scheme]() {
                          sshBox->setVisible(scheme->currentText() == QLatin1String("sftp"));
                      };
                      connect(scheme, &QComboBox::currentTextChanged, sshBox,
                              [updateSshRows](const QString &) { updateSshRows(); });
                      connect(identityBrowse, &QPushButton::clicked, &dialog, [&]() {
                          const QString file = QFileDialog::getOpenFileName(
                              &dialog, tr("SSH private key"),
                              QDir::homePath() + QStringLiteral("/.ssh"));
                          if (!file.isEmpty())
                              identity->setText(file);
                      });
                      connect(knownHostsBrowse, &QPushButton::clicked, &dialog, [&]() {
                          const QString file = QFileDialog::getOpenFileName(
                              &dialog, tr("Known hosts file"),
                              QDir::homePath() + QStringLiteral("/.ssh"));
                          if (!file.isEmpty())
                              knownHosts->setText(file);
                      });
                      updateSshRows();

                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      layout->addRow(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                      if (dialog.exec() != QDialog::Accepted)
                          return;

                      if (scheme->currentText() == QLatin1String("sftp")) {
                          SshAuth::Options options;
                          options.identityFile = identity->text().trimmed();
                          options.knownHostsFile = knownHosts->text().trimmed();
                          options.publicKeyFile = SshAuth::publicKeyFor(options.identityFile);
                          options.passphrase = passphrase->text();
                          QString sshError;
                          if (!SshAuth::validate(options, &sshError)) {
                              QMessageBox::warning(this, tr("SSH settings"), sshError);
                              return;
                          }
                          QSettings connectionSettings;
                          connectionSettings.setValue(QStringLiteral("remote/sshIdentityFile"),
                                                      options.identityFile);
                          connectionSettings.setValue(QStringLiteral("remote/sshKnownHosts"),
                                                      options.knownHostsFile);
                          setSshOptions(options);
                      }

                      QString error;
                      const QString uri = RemoteUri::build(scheme->currentText(), host->text(),
                                                           port->text(), user->text(),
                                                           pass->text(), path->text(), &error);
                      if (uri.isEmpty()) {
                          QMessageBox::warning(this, tr("Connect to server"), error);
                          return;
                      }
                      activePanel()->setUri(uri);
                      activePanel()->focusLister();
                  }});

    registry.add({QStringLiteral("tools.compare"), tr("Compare folders"), tr("Tools"),
                  [this](CommandContext &) { compareFolders(); }});

    registry.add({QStringLiteral("tools.findDuplicates"), tr("Find duplicate files…"), tr("Tools"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Find duplicates"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      const QString root = Vfs::localPathOf(panel->uri());
                      auto groups = std::make_shared<QList<DuplicateFinder::Group>>();
                      startTask(tr("Finding duplicate files"),
                                [root, groups](FileOps::Progress &progress, QString *) {
                          *groups = DuplicateFinder::findDuplicates(
                              root, 1, [&progress]() {
                                  return progress.cancelled && progress.cancelled();
                              });
                          return QStringList();
                      }, QString(), [this, root, groups](const TaskOutcome &outcome) {
                          if (outcome.cancelled)
                              return;
                          if (groups->isEmpty()) {
                              QMessageBox::information(this, tr("Find duplicates"),
                                                      tr("No duplicate files found."));
                              return;
                          }
                          QDialog dialog(this);
                          dialog.setWindowTitle(tr("Duplicate files"));
                          dialog.resize(720, 420);
                          auto *layout = new QVBoxLayout(&dialog);
                          auto *list = new QListWidget(&dialog);
                          for (const auto &group : *groups) {
                              auto *header = new QListWidgetItem(
                                  tr("%1 bytes — %2 files — %3")
                                      .arg(group.size)
                                      .arg(group.paths.size())
                                      .arg(group.digest.left(12)),
                                  list);
                              QFont bold = header->font();
                              bold.setBold(true);
                              header->setFont(bold);
                              for (const QString &path : group.paths) {
                                  auto *item = new QListWidgetItem(
                                      QStringLiteral("    ") + QDir(root).relativeFilePath(path),
                                      list);
                                  item->setData(Qt::UserRole, path);
                              }
                          }
                          layout->addWidget(list, 1);
                          auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
                          layout->addWidget(buttons);
                          connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                          connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                          dialog.exec();
                      });
                  }});

    registry.add({QStringLiteral("tools.diskUsage"), tr("Disk usage…"), tr("Tools"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Disk usage"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      QString root = Vfs::localPathOf(panel->uri());
                      const QStringList selected = panel->selectedUris();
                      if (selected.size() == 1 && Vfs::isLocal(selected.first())) {
                          const QString candidate = Vfs::localPathOf(selected.first());
                          if (QFileInfo(candidate).isDir())
                              root = candidate;
                      }

                      auto result = std::make_shared<DiskUsage::Result>();
                      startTask(tr("Measuring disk usage"),
                                [root, result](FileOps::Progress &progress, QString *error) {
                          DiskUsage::Callbacks callbacks;
                          callbacks.cancelled = [&progress]() {
                              return progress.cancelled && progress.cancelled();
                          };
                          callbacks.current = [&progress](const QString &path) {
                              if (progress.current)
                                  progress.current(path);
                              if (progress.itemDone)
                                  progress.itemDone();
                          };
                          *result = DiskUsage::scan(root, true, 50, callbacks);
                          if (result->cancelled)
                              return QStringList();
                          if (!result->error.isEmpty())
                              *error = result->error;
                          return QStringList();
                      }, QString(), [this, root, result](const TaskOutcome &outcome) {
                          if (outcome.cancelled || !outcome.error.isEmpty())
                              return;

                          const QString name = QDir(root).dirName().isEmpty()
                              ? root
                              : QDir(root).dirName();
                          QDialog dialog(this);
                          dialog.setWindowTitle(tr("Disk usage — %1").arg(name));
                          dialog.resize(760, 560);
                          auto *layout = new QVBoxLayout(&dialog);
                          auto *summaryLabel = new QLabel(DiskUsage::summary(*result), &dialog);
                          summaryLabel->setTextFormat(Qt::PlainText);
                          layout->addWidget(summaryLabel);
                          if (!result->unreadableFolders.isEmpty()) {
                              QStringList shown = result->unreadableFolders.mid(0, 8);
                              if (result->unreadableFolders.size() > shown.size())
                                  shown.append(tr("… and %1 more")
                                                   .arg(result->unreadableFolders.size()
                                                        - shown.size()));
                              auto *warning = new QLabel(
                                  tr("Could not read: %1").arg(shown.join(QStringLiteral(", "))),
                                  &dialog);
                              warning->setTextFormat(Qt::PlainText);
                              warning->setWordWrap(true);
                              layout->addWidget(warning);
                          }

                          layout->addWidget(new QLabel(tr("Folders"), &dialog));
                          auto *folders = new QTreeWidget(&dialog);
                          folders->setColumnCount(3);
                          folders->setHeaderLabels(
                              {tr("Folder"), tr("Recursive size"), tr("Files")});
                          folders->setRootIsDecorated(false);
                          folders->setUniformRowHeights(true);
                          folders->header()->setSectionResizeMode(0, QHeaderView::Stretch);
                          folders->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
                          folders->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
                          for (const DiskUsage::FolderSize &folder : result->children) {
                              auto *row = new QTreeWidgetItem(folders);
                              row->setText(0, folder.relativePath);
                              row->setText(1, folder.unreadable ? tr("Unreadable")
                                                                : humanSize(folder.bytes));
                              row->setText(2, folder.unreadable ? QString()
                                                                : QString::number(folder.files));
                          }
                          if (result->children.isEmpty())
                              folders->setVisible(false);
                          layout->addWidget(folders, 1);

                          layout->addWidget(new QLabel(tr("Largest items"), &dialog));
                          auto *largest = new QListWidget(&dialog);
                          for (const DiskUsage::Item &item : result->largest) {
                              const QString path = item.isDir
                                  ? item.relativePath + QLatin1Char('/')
                                  : item.relativePath;
                              largest->addItem(QStringLiteral("%1  —  %2")
                                                   .arg(humanSize(item.bytes), path));
                          }
                          layout->addWidget(largest, 2);

                          auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close,
                                                               &dialog);
                          layout->addWidget(buttons);
                          connect(buttons, &QDialogButtonBox::rejected, &dialog,
                                  &QDialog::reject);
                          dialog.exec();
                      });
                  }});

    registry.add({QStringLiteral("tools.compareFiles"), tr("Compare two files…"), tr("Tools"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.size() != 2) {
                          QMessageBox::information(this, tr("Compare files"),
                                                  tr("Select exactly two files."));
                          return;
                      }
                      if (!Vfs::isLocal(uris.at(0)) || !Vfs::isLocal(uris.at(1))) {
                          QMessageBox::information(this, tr("Compare files"),
                                                  tr("This works in local folders."));
                          return;
                      }
                      const QString path1 = Vfs::localPathOf(uris.at(0));
                      const QString path2 = Vfs::localPathOf(uris.at(1));
                      // Opening a pipe or a device would wait for data that is
                      // not there, so only regular files are compared.
                      if (!QFileInfo(path1).isFile() || !QFileInfo(path2).isFile()) {
                          QMessageBox::information(this, tr("Compare files"),
                                                  tr("Only regular files can be compared."));
                          return;
                      }
                      // Refuse before reading: the size check used to run after
                      // both files had already been read and decoded.
                      constexpr qint64 kMaxCompareBytes = 4 * 1024 * 1024;
                      if (QFileInfo(path1).size() > kMaxCompareBytes
                          || QFileInfo(path2).size() > kMaxCompareBytes) {
                          QMessageBox::information(this, tr("Compare files"),
                                                  tr("Files are too large to compare."));
                          return;
                      }
                      QFile f1(path1);
                      QFile f2(path2);
                      if (!f1.open(QIODevice::ReadOnly) || !f2.open(QIODevice::ReadOnly)) {
                          QMessageBox::warning(this, tr("Compare files"), tr("Could not read the files."));
                          return;
                      }
                      const QByteArray b1 = f1.readAll();
                      const QByteArray b2 = f2.readAll();
                      f1.close();
                      f2.close();

                      // Invalid UTF-8 used to become U+FFFD on both sides, so
                      // two different Latin-1 letters compared equal. Detect
                      // it and offer an explicit byte-preserving decoding.
                      bool latin1 = false;
                      if (!TextDiff::isValidUtf8(b1) || !TextDiff::isValidUtf8(b2)) {
                          const auto answer = QMessageBox::question(
                              this, tr("Compare files"),
                              tr("These files are not valid UTF-8. Compare them as Latin-1 "
                                 "instead? Lines that differ in other encodings cannot be told "
                                 "apart byte for byte."),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
                          if (answer != QMessageBox::Yes)
                              return;
                          latin1 = true;
                      }
                      const QString t1 = TextDiff::decodeText(b1, latin1);
                      const QString t2 = TextDiff::decodeText(b2, latin1);
                      const TextDiff::Diff diff = TextDiff::compare(t1, t2);
                      if (!diff.ok) {
                          QMessageBox::warning(this, tr("Compare files"), diff.error);
                          return;
                      }
                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("File comparison"));
                      dialog.resize(760, 520);
                      auto *layout = new QVBoxLayout(&dialog);
                      auto *edit = new QPlainTextEdit(&dialog);
                      edit->setReadOnly(true);
                      edit->setPlainText(diff.text);
                      layout->addWidget(edit, 1);
                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      dialog.exec();
                  }});

    registry.add({QStringLiteral("tools.editExternal"), tr("Edit external tools…"), tr("Tools"),
                  [this](CommandContext &) {
                      QSettings settings;
                      QStringList entries = settings.value(QStringLiteral("tools/external")).toStringList();
                      QDialog dialog(this);
                      dialog.setWindowTitle(tr("External tools"));
                      dialog.resize(520, 360);
                      auto *layout = new QVBoxLayout(&dialog);
                      auto *list = new QListWidget(&dialog);
                      for (const QString &entry : entries)
                          list->addItem(entry);
                      layout->addWidget(list, 1);

                      auto *row = new QHBoxLayout();
                      auto *addButton = new QPushButton(tr("Add"), &dialog);
                      auto *editButton = new QPushButton(tr("Edit"), &dialog);
                      auto *removeButton = new QPushButton(tr("Remove"), &dialog);
                      row->addWidget(addButton);
                      row->addWidget(editButton);
                      row->addWidget(removeButton);
                      row->addStretch();
                      layout->addLayout(row);

                      auto refreshEntries = [&]() {
                          entries.clear();
                          for (int i = 0; i < list->count(); ++i)
                              entries.append(list->item(i)->text());
                      };
                      connect(addButton, &QPushButton::clicked, &dialog, [&]() {
                          bool ok = false;
                          const QString text = QInputDialog::getText(
                              &dialog, tr("Add tool"),
                              tr("name|program|args"), QLineEdit::Normal,
                              QStringLiteral("My tool|/usr/bin/xdg-open|%d"), &ok);
                          if (ok && !text.trimmed().isEmpty())
                              list->addItem(text.trimmed());
                      });
                      connect(editButton, &QPushButton::clicked, &dialog, [&]() {
                          const int row = list->currentRow();
                          if (row < 0)
                              return;
                          bool ok = false;
                          const QString text = QInputDialog::getText(
                              &dialog, tr("Edit tool"), tr("name|program|args"),
                              QLineEdit::Normal, list->item(row)->text(), &ok);
                          if (ok && !text.trimmed().isEmpty())
                              list->item(row)->setText(text.trimmed());
                      });
                      connect(removeButton, &QPushButton::clicked, &dialog, [&]() {
                          const int row = list->currentRow();
                          if (row >= 0)
                              delete list->takeItem(row);
                      });

                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

                      if (dialog.exec() != QDialog::Accepted)
                          return;

                      refreshEntries();
                      settings.setValue(QStringLiteral("tools/external"), entries);
                      registerExternalTools();
                      buildMenus();
                      statusBar()->showMessage(tr("External tools updated."), 3000);
                  }});

    registry.add({QStringLiteral("tools.terminal"), tr("Open terminal here"), tr("Tools"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      QString dir = Vfs::isLocal(panel->uri()) ? Vfs::localPathOf(panel->uri())
                                                              : QDir::homePath();
                      QString error;
                      if (!TerminalLauncher::launch(dir, &error))
                          QMessageBox::warning(this, tr("Open terminal here"), error);
                  }});


    registry.add({QStringLiteral("file.properties"), tr("Properties"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;
                      if (refuseRawSelection(tr("properties")))
                          return;

                      // Only local files can have their permissions edited; for
                      // remote/archive entries we keep the read-only summary.
                      bool anyLocal = false;
                      for (const QString &uri : uris)
                          if (Vfs::isLocal(uri)) anyLocal = true;

                      if (!anyLocal) {
                          for (const QString &uri : uris) {
                              QString local = Vfs::isLocal(uri) ? Vfs::localPathOf(uri) : QString();
                              if (local.isEmpty()) {
                                  QString error;
                                  local = TemporaryCopy::ofUri(uri, &error);
                                  if (local.isEmpty()) {
                                      QMessageBox::warning(this, tr("Properties"), error);
                                      continue;
                                  }
                              }
                              const QFileInfo info(local);
                              QMessageBox::information(
                                  this, tr("Properties — %1").arg(info.fileName()),
                                  tr("Location: %1\nSize: %2\nModified: %3\nPermissions: %4")
                                      .arg(Vfs::isLocal(uri) ? info.absolutePath() : uri,
                                           humanSize(info.size()),
                                           info.lastModified().toString(),
                                           QString::number(static_cast<int>(info.permissions()), 16)));
                          }
                          return;
                      }

                      QStringList paths;
                      paths.reserve(uris.size());
                      for (const QString &uri : uris)
                          paths.append(Vfs::localPathOf(uri));

                      const PropertiesBatch::Summary summary = PropertiesBatch::summarize(paths);
                      const QFileInfo firstInfo(paths.first());

                      QDialog dialog(this);
                      dialog.setWindowTitle(
                          paths.size() == 1
                              ? tr("Properties — %1").arg(firstInfo.fileName())
                              : tr("Properties — %1 items").arg(paths.size()));
                      auto *layout = new QVBoxLayout(&dialog);
                      layout->addWidget(new QLabel(
                          tr("Location: %1")
                              .arg(summary.location.isEmpty() ? tr("Multiple folders")
                                                              : summary.location),
                          &dialog));
                      if (paths.size() == 1) {
                          layout->addWidget(
                              new QLabel(tr("Size: %1").arg(humanSize(firstInfo.size())), &dialog));
                          layout->addWidget(new QLabel(
                              tr("Modified: %1").arg(firstInfo.lastModified().toString()), &dialog));
                      } else {
                          layout->addWidget(new QLabel(
                              tr("%1 in %2 files and %3 folders")
                                  .arg(humanSize(summary.totalSize))
                                  .arg(summary.files)
                                  .arg(summary.folders),
                              &dialog));
                      }

                      auto *group = new QGroupBox(tr("Permissions"), &dialog);
                      auto *grid = new QGridLayout(group);
                      const QStringList columns = {tr("Read"), tr("Write"), tr("Execute")};
                      const QStringList rows = {tr("Owner"), tr("Group"), tr("Other")};
                      const QFile::Permissions table[3][3] = {
                          {QFile::ReadOwner, QFile::WriteOwner, QFile::ExeOwner},
                          {QFile::ReadGroup, QFile::WriteGroup, QFile::ExeGroup},
                          {QFile::ReadOther, QFile::WriteOther, QFile::ExeOther},
                      };
                      for (int c = 0; c < 3; ++c)
                          grid->addWidget(new QLabel(columns[c], group), 0, c + 1);
                      QCheckBox *boxes[3][3] = {};
                      QVector<PropertiesBatch::BoxState> initialStates;
                      QVector<QFile::Permissions> permissionBits;
                      for (int r = 0; r < 3; ++r) {
                          grid->addWidget(new QLabel(rows[r], group), r + 1, 0);
                          for (int c = 0; c < 3; ++c) {
                              // Mixed selections show a partially checked box; a
                              // partial box leaves that bit unchanged on accept.
                              bool anySet = false;
                              bool anyClear = false;
                              for (const QString &path : paths) {
                                  if (QFileInfo(path).permissions() & table[r][c])
                                      anySet = true;
                                  else
                                      anyClear = true;
                              }
                              auto *box = new QCheckBox(group);
                              box->setTristate(true);
                              const Qt::CheckState state = anySet && anyClear ? Qt::PartiallyChecked
                                                          : anySet              ? Qt::Checked
                                                                                : Qt::Unchecked;
                              box->setCheckState(state);
                              boxes[r][c] = box;
                              initialStates.append(state == Qt::Checked
                                                       ? PropertiesBatch::BoxState::On
                                                   : state == Qt::Unchecked
                                                       ? PropertiesBatch::BoxState::Off
                                                       : PropertiesBatch::BoxState::Mixed);
                              permissionBits.append(table[r][c]);
                              grid->addWidget(box, r + 1, c + 1);
                          }
                      }
                      layout->addWidget(group);

                      auto *recursive =
                          new QCheckBox(tr("Apply to folder contents (recursive)"), &dialog);
                      recursive->setEnabled(summary.folders > 0);
                      layout->addWidget(recursive);

                      auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
                      layout->addWidget(buttons);
                      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

                      if (dialog.exec() != QDialog::Accepted)
                          return;

                      QVector<PropertiesBatch::BoxState> finalStates;
                      for (int r = 0; r < 3; ++r) {
                          for (int c = 0; c < 3; ++c) {
                              const Qt::CheckState state = boxes[r][c]->checkState();
                              finalStates.append(state == Qt::Checked
                                                     ? PropertiesBatch::BoxState::On
                                                 : state == Qt::Unchecked
                                                     ? PropertiesBatch::BoxState::Off
                                                     : PropertiesBatch::BoxState::Mixed);
                          }
                      }
                      // Only boxes the user changed become explicit set/clear
                      // operations; untouched boxes keep each child's own bit.
                      const PropertiesBatch::Change change = PropertiesBatch::changesFromStates(
                          initialStates, finalStates, permissionBits);
                      const QStringList failures =
                          PropertiesBatch::apply(paths, change, recursive->isChecked());
                      panel->model()->refresh();
                      if (!failures.isEmpty()) {
                          QMessageBox::warning(
                              this, tr("Properties"),
                              tr("%1 permission changes failed:\n%2")
                                  .arg(failures.size())
                                  .arg(failures.mid(0, 8).join(QLatin1Char('\n'))));
                      }
                  }});

    registry.add({QStringLiteral("file.restore"), tr("Restore from trash"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;

                      // Restore is tied to the actual trash entry. In an
                      // ordinary folder the recorded original path decides
                      // which item is meant, not a matching file name.
                      const QString current = Vfs::isLocal(panel->uri())
                          ? Vfs::localPathOf(panel->uri())
                          : QString();
                      const bool inTrash
                          = TransferPlan::isInside(current, FileOps::trashFolderPath());

                      QString error;
                      bool restored = false;
                      if (inTrash) {
                          QStringList names;
                          for (const QString &uri : uris)
                              names.append(vfsLeafName(uri));
                          restored = FileOps::restoreFromTrash(names, &error);
                      } else {
                          QStringList paths;
                          for (const QString &uri : uris) {
                              if (!Vfs::isLocal(uri)) {
                                  error = tr("Only local items can be restored from the trash.");
                                  break;
                              }
                              paths.append(Vfs::localPathOf(uri));
                          }
                          if (error.isEmpty())
                              restored = FileOps::restoreLocalPaths(paths, nullptr, &error);
                      }

                      if (!restored) {
                          QMessageBox::warning(this, tr("Restore"),
                                              error.isEmpty() ? tr("Could not restore.") : error);
                          return;
                      }
                      panel->model()->refresh();
                      statusBar()->showMessage(tr("Restored."), 4000);
                  }});

    registry.add({QStringLiteral("file.emptyTrash"), tr("Empty trash"), tr("Files"),
                  [this](CommandContext &) {
                      const QString filesDir = FileOps::trashFolderPath();
                      const QStringList names = QDir(filesDir).entryList(
                          QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
                      if (names.isEmpty()) {
                          statusBar()->showMessage(tr("The trash is already empty."), 3000);
                          return;
                      }

                      const auto answer = QMessageBox::question(
                          this, tr("Empty trash"),
                          tr("Remove %1 item(s) from the trash? They go to Listista's recovery "
                             "bin, where Undo can bring them back until it is emptied with "
                             "\"Empty deleted files\".")
                              .arg(itemCount(int(names.size()))),
                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                      if (answer != QMessageBox::Yes)
                          return;

                      // The trash holds an entry under a plain stored name and
                      // keeps the path it came from in its record. A name that
                      // is not valid UTF-8 is in that record as bytes, so those
                      // entries are handed to the bin by their recorded folder
                      // and leaf, not by the trash's stored name. Ordinary ones
                      // keep the path the trash shows, as before.
                      struct RawTrashItem
                      {
                          QString storedPath;
                          QString storedName;
                          QString folder;
                          QByteArray leaf;
                      };
                      QStringList paths;
                      QVector<RawTrashItem> rawItems;
                      const QString infoDir
                          = QFileInfo(filesDir).absolutePath() + QStringLiteral("/info");
                      for (const QString &name : names) {
                          const QString storedPath = QDir(filesDir).filePath(name);
                          const QByteArray recorded = FileOps::trashRecordedPath(
                              QDir(infoDir).filePath(name + QStringLiteral(".trashinfo")));
                          const int slash = recorded.lastIndexOf('/');
                          const QByteArray leaf = slash >= 0 ? recorded.mid(slash + 1) : recorded;
                          if (slash > 0 && RawName::isLossy(leaf)
                              && RawName::isPlainName(leaf)) {
                              RawTrashItem item;
                              item.storedPath = storedPath;
                              item.storedName = name;
                              item.folder = QFile::decodeName(recorded.left(slash));
                              item.leaf = leaf;
                              rawItems.append(item);
                          } else {
                              paths.append(storedPath);
                          }
                      }

                      auto stored = std::make_shared<QVector<RecoveryBin::Item>>();
                      startTask(tr("Emptying the trash"),
                                [paths, rawItems, stored](FileOps::Progress &progress,
                                                          QString *error) {
                            RecoveryBin::TakeResult taken;
                            if (!paths.isEmpty()) {
                                taken = RecoveryBin::take(paths, RecoveryBin::sessionRoot(),
                                                          progress);
                            }
                            QVector<RecoveryBin::RawEntry> rawEntries;
                            for (const RawTrashItem &item : rawItems)
                                rawEntries.append({item.folder, item.leaf, item.storedPath});
                            if (!rawEntries.isEmpty()) {
                                const RecoveryBin::TakeResult rawTaken = RecoveryBin::takeRaw(
                                    rawEntries, RecoveryBin::sessionRoot(), progress);
                                taken.stored += rawTaken.stored;
                                taken.failed += rawTaken.failed;
                                taken.errors += rawTaken.errors;
                                taken.cancelled = taken.cancelled || rawTaken.cancelled;
                                if (!rawTaken.error.isEmpty()) {
                                    taken.error = taken.error.isEmpty()
                                        ? rawTaken.error
                                        : taken.error + QLatin1Char('\n') + rawTaken.error;
                                }
                            }
                            *stored = taken.stored;

                            // The items that left the trash must stop being listed
                            // there, so their .trashinfo records go too. The bin
                            // names a raw entry by its original folder, so those
                            // are matched through the trash's own stored name.
                            QStringList removed;
                            for (const RecoveryBin::Item &item : taken.stored) {
                                if (item.rawName.isEmpty())
                                    removed.append(QFileInfo(item.originalPath).fileName());
                            }
                            for (const RawTrashItem &item : rawItems) {
                                if (!QFile::exists(item.storedPath))
                                    removed.append(item.storedName);
                            }
                            QString infoError;
                            if (!removed.isEmpty()
                                && !FileOps::removeTrashInfo(removed, &infoError)) {
                                if (error)
                                    *error = infoError;
                            } else if (!taken.error.isEmpty() && error) {
                                *error = taken.error;
                            }
                            return taken.failed;
                        }, QString(), [this, stored](const TaskOutcome &outcome) {
                            refreshBoth();
                            if (outcome.cancelled || !outcome.failed.isEmpty()
                                || !outcome.error.isEmpty() || stored->isEmpty()) {
                                return;
                            }
                            UndoStack::Entry deleted;
                            deleted.type = UndoStack::OpType::Delete;
                            deleted.removed = *stored;
                            m_undoStack.push(deleted);
                            statusBar()->showMessage(
                                tr("Trash emptied; Undo can bring the items back until the "
                                   "recovery bin is emptied."),
                                8000);
                        });
                  }});

    registry.add({QStringLiteral("file.recoveryBin"), tr("Deleted files…"), tr("Files"),
                  [this](CommandContext &) { showRecoveryBin(); }});

    registry.add({QStringLiteral("file.emptyRecovery"), tr("Empty deleted files"), tr("Files"),
                  [this](CommandContext &) {
                      const int count = RecoveryBin::storedCount();
                      if (count == 0) {
                          statusBar()->showMessage(tr("The recovery bin is already empty."), 3000);
                          return;
                      }
                      // The byte total walks every stored file, which is the
                      // first half of the freeze this command was: the count is
                      // a few folder reads, and the size is not worth a stall on
                      // the window thread before the job has started.
                      const auto answer = QMessageBox::question(
                          this, tr("Empty deleted files"),
                          tr("Permanently delete %1 item(s) from the recovery bin?\n\n"
                             "This cannot be undone.")
                              .arg(itemCount(count)),
                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                      if (answer != QMessageBox::Yes)
                          return;

                      // Deleting every stored entry is a walk of the whole bin,
                      // so it runs on a worker thread with the same progress and
                      // stop the other long jobs have.
                      auto removed = std::make_shared<int>(0);
                      startTask(tr("Emptying deleted files"),
                                [removed](FileOps::Progress &progress, QString *error) {
                                    QString purgeError;
                                    if (!RecoveryBin::purge(&purgeError, removed.get(), progress)) {
                                        if (error)
                                            *error = purgeError;
                                        return QStringList{QString()};
                                    }
                                    return QStringList();
                                }, QString(),
                                [this, removed](const TaskOutcome &outcome) {
                                    if (outcome.cancelled || !outcome.failed.isEmpty()
                                        || !outcome.error.isEmpty())
                                        return;
                                    statusBar()->showMessage(
                                        tr("Removed %1 item(s) from the recovery bin for good.")
                                            .arg(itemCount(*removed)),
                                        6000);
                                });
                  }});

    registry.add({QStringLiteral("file.duplicate"), tr("Duplicate"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Duplicate"),
                                                  tr("Duplicate works in local folders."));
                          return;
                      }
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;

                      // "name copy", then "name copy 2", and so on, beside
                      // each item. The names are chosen here, before the copy
                      // starts, so the job only has to copy; a name this same
                      // command just picked is skipped too.
                      struct CopyPair
                      {
                          QString source;
                          QString target;
                      };
                      QVector<CopyPair> copies;
                      QSet<QString> chosen;
                      for (const QString &uri : uris) {
                          const QString src = Vfs::localPathOf(uri);
                          const QFileInfo info(src);
                          const QString dir = info.absolutePath();
                          QString base = info.completeBaseName().isEmpty() ? info.fileName()
                                                                          : info.completeBaseName();
                          const QString suffix = info.suffix().isEmpty()
                              ? QString() : QStringLiteral(".") + info.suffix();
                          QString dest = QDir(dir).filePath(base + QStringLiteral(" copy") + suffix);
                          int n = 2;
                          while (QFileInfo::exists(dest) || chosen.contains(dest)) {
                              dest = QDir(dir).filePath(base + QStringLiteral(" copy ") + QString::number(n++) + suffix);
                          }
                          chosen.insert(dest);
                          copies.append(CopyPair{src, dest});
                      }

                      // A duplicate is a full recursive copy of what was
                      // selected, so it runs on a worker thread like every
                      // other long transfer: the window keeps answering, the
                      // progress window names what is being copied, and Cancel
                      // stops it and removes the half-made copy, leaving the
                      // folder as it was.
                      auto failures = std::make_shared<QStringList>();
                      startTask(tr("Duplicating %1").arg(itemCount(int(copies.size()))),
                                [copies, failures](FileOps::Progress &progress, QString *) {
                                    for (const CopyPair &copy : copies) {
                                        FileOps::waitIfPaused(progress);
                                        if (FileOps::cancelled(progress))
                                            break;
                                        const bool targetExisted = QFileInfo::exists(copy.target);
                                        QString copyError;
                                        const FileOps::CopyStatus status = FileOps::copyRecursively(
                                            copy.source, copy.target, &copyError, progress);
                                        if (status == FileOps::CopyOk)
                                            continue;
                                        if (status == FileOps::CopyAborted
                                            || FileOps::cancelled(progress)) {
                                            // Nothing was at the target before
                                            // this job started, so whatever is
                                            // there now is this job's half-made
                                            // copy. Remove it uncancellable.
                                            if (!targetExisted && QFileInfo::exists(copy.target)) {
                                                QString ignored;
                                                FileOps::removePermanently({copy.target}, &ignored);
                                            }
                                            break;
                                        }
                                        failures->append(
                                            copyError.isEmpty()
                                                ? MainWindow::tr("%1 could not be duplicated")
                                                      .arg(QFileInfo(copy.source).fileName())
                                                : copyError);
                                    }
                                    // The warning below says what failed, in the
                                    // words this command always used.
                                    return QStringList();
                                },
                                QString(),
                                [this, panel, failures](const TaskOutcome &outcome) {
                                    panel->model()->refresh();
                                    if (outcome.cancelled || failures->isEmpty())
                                        return;
                                    QMessageBox::warning(this, tr("Duplicate"),
                                                          failures->join(QLatin1Char('\n')));
                                });
                  }});

    registry.add({QStringLiteral("file.symlink"), tr("Create link"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Link"), tr("Links are local only."));
                          return;
                      }
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;
                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("Create link"), tr("Link name:"), QLineEdit::Normal,
                          vfsLeafName(uris.first()) + QStringLiteral(".lnk"), &accepted);
                      if (!accepted || name.trimmed().isEmpty())
                          return;
                      const QString linkName = name.trimmed();
                      if (!PathSafety::isSafePathComponent(linkName)) {
                          QMessageBox::warning(this, tr("Create link"),
                                               tr("Enter a single file name without path separators."));
                          return;
                      }
                      const QString source = Vfs::localPathOf(uris.first());
                      const QString linkPath = PathSafety::safeJoin(
                          Vfs::localPathOf(panel->uri()), linkName);
                      if (linkPath.isEmpty()) {
                          QMessageBox::warning(this, tr("Create link"),
                                               tr("Enter a single file name without path separators."));
                          return;
                      }
                      QString error;
                      if (!FileOps::createSymbolicLink(source, linkPath, &error)) {
                          QMessageBox::warning(this, tr("Create link"), error);
                          return;
                      }
                      panel->model()->refresh();
                      panel->selectName(linkName);
                      statusBar()->showMessage(tr("Link created."), 3000);
                  }});

    registry.add({QStringLiteral("file.hardlink"), tr("Create hard link"), tr("Files"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!Vfs::isLocal(panel->uri())) {
                          QMessageBox::information(this, tr("Hard link"),
                                                  tr("Hard links are local only."));
                          return;
                      }
                      const QStringList uris = panel->selectedUris();
                      if (uris.isEmpty())
                          return;
                      const QString source = Vfs::localPathOf(uris.first());
                      const QFileInfo sourceInfo(source);
                      if (!sourceInfo.isFile() || sourceInfo.isSymLink()) {
                          QMessageBox::warning(this, tr("Create hard link"),
                                               tr("Hard links can only be made to regular files."));
                          return;
                      }
                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("Create hard link"), tr("Link name:"), QLineEdit::Normal,
                          sourceInfo.fileName() + QStringLiteral(".hardlink"), &accepted);
                      if (!accepted || name.trimmed().isEmpty())
                          return;
                      const QString linkName = name.trimmed();
                      if (!PathSafety::isSafePathComponent(linkName)) {
                          QMessageBox::warning(this, tr("Create hard link"),
                                               tr("Enter a single file name without path separators."));
                          return;
                      }
                      const QString folder = Vfs::localPathOf(panel->uri());
                      const QString linkPath = PathSafety::safeJoin(folder, linkName);
                      if (linkPath.isEmpty()) {
                          QMessageBox::warning(this, tr("Create hard link"),
                                               tr("Enter a single file name without path separators."));
                          return;
                      }
                      QString error;
                      if (!FileOps::createHardLink(source, linkPath, &error)) {
                          QMessageBox::warning(this, tr("Create hard link"), error);
                          return;
                      }
                      panel->model()->refresh();
                      panel->selectName(linkName);
                      statusBar()->showMessage(tr("Hard link created."), 3000);
                  }});

    registry.add({QStringLiteral("edit.undo"), tr("Undo"), tr("Edit"),
                  [this](CommandContext &) {
                      // Undoing an upload reads the copies back from an archive
                      // or server, so it runs on the same worker as a transfer.
                      UndoStack::Entry top;
                      if (m_undoStack.peek(&top)
                          && (top.type == UndoStack::OpType::Upload
                              || top.type == UndoStack::OpType::MoveOut
                              || top.type == UndoStack::OpType::RemoteMove
                              || top.type == UndoStack::OpType::Delete)) {
                          const UndoStack::Entry entry = top;
                          startTask(tr("Undoing the transfer"),
                                    [entry](FileOps::Progress &progress, QString *error) {
                              FileOps::Result result;
                              switch (entry.type) {
                              case UndoStack::OpType::Upload:
                                  result = FileOps::undoUploadsResult(entry.uploads, error, progress);
                                  break;
                              case UndoStack::OpType::MoveOut:
                                  result = FileOps::undoMovesOutResult(entry.movesOut, error, progress);
                                  break;
                              case UndoStack::OpType::Delete: {
                                  const RecoveryBin::BatchResult restored
                                      = RecoveryBin::restoreEach(
                                          entry.removed, progress,
                                          tr("The deleted entries were not all put back."));
                                  result.failed = restored.failed;
                                  if (!restored.error.isEmpty() && error)
                                      *error = restored.error;
                                  break;
                              }
                              default:
                                  result = FileOps::undoRemoteMovesResult(entry.movesRemote, error,
                                                                         progress);
                                  break;
                              }
                              return result.failed;
                          }, QString(), [this, entry](const TaskOutcome &outcome) {
                              if (outcome.cancelled || !outcome.failed.isEmpty()
                                  || !outcome.error.isEmpty()) {
                                  return; // the entry stays so it can be retried
                              }
                              m_undoStack.pop();
                              m_undoStack.pushRedo(entry);
                              m_source->model()->refresh();
                              m_dest->model()->refresh();
                              statusBar()->showMessage(tr("Undone."), 3000);
                          });
                          return;
                      }
                      QString error;
                      if (!undoLast(&error)) {
                          statusBar()->showMessage(error, 4000);
                          return;
                      }
                      m_source->model()->refresh();
                      m_dest->model()->refresh();
                      statusBar()->showMessage(tr("Undone."), 3000);
                  }});

    registry.add({QStringLiteral("edit.redo"), tr("Redo"), tr("Edit"),
                  [this](CommandContext &) {
                      // Redoing an upload or a move between archives/servers
                      // reads and writes through the VFS, so it runs on the
                      // same worker as the original transfer.
                      UndoStack::Entry top;
                      if (m_undoStack.peekRedo(&top)
                          && (top.type == UndoStack::OpType::Upload
                              || top.type == UndoStack::OpType::MoveOut
                              || top.type == UndoStack::OpType::RemoteMove
                              || top.type == UndoStack::OpType::Delete)) {
                          const UndoStack::Entry entry = top;
                          auto applied = std::make_shared<UndoStack::Entry>(entry);
                          auto status = std::make_shared<Redo::Status>(Redo::Status::Refused);
                          startTask(tr("Redoing the transfer"),
                                    [applied, status](FileOps::Progress &progress, QString *error) {
                              *status = Redo::run(applied.get(), error, progress);
                              // A failure is reported through `error`; the entry
                              // stays on the redo branch until it succeeds.
                              return QStringList();
                          }, QString(), [this, applied, status](const TaskOutcome &outcome) {
                              if (outcome.cancelled || !outcome.failed.isEmpty()
                                  || !outcome.error.isEmpty()
                                  || *status != Redo::Status::Done) {
                                  // A partial redo drops the entry (it cannot be
                                  // replayed safely); a flat refusal keeps it.
                                  if (*status == Redo::Status::Partial)
                                      m_undoStack.popRedo();
                                  return;
                              }
                              UndoStack::Entry current;
                              if (m_undoStack.peekRedo(&current))
                                  m_undoStack.popRedo();
                              m_undoStack.pushBack(*applied);
                              refreshBoth();
                              statusBar()->showMessage(tr("Redone."), 3000);
                          });
                          return;
                      }
                      QString error;
                      if (!redoLast(&error)) {
                          statusBar()->showMessage(error, 4000);
                          return;
                      }
                      refreshBoth();
                      statusBar()->showMessage(tr("Redone."), 3000);
                  }});

    registry.add({QStringLiteral("view.singlePanel"), tr("Single panel"), tr("View"),
                  [this](CommandContext &) {
                      applyWorkspace(m_folderTreeDock && m_folderTreeDock->isVisible()
                                         ? Workspace::Askr
                                         : Workspace::Einn);
                  }});

    registry.add({QStringLiteral("view.twoPanels"), tr("Two panels"), tr("View"),
                  [this](CommandContext &) {
                      applyWorkspace(m_folderTreeDock && m_folderTreeDock->isVisible()
                                         ? Workspace::Smidja
                                         : Workspace::Tviskipt);
                  }});

    registry.add({QStringLiteral("app.palette"), tr("Command Palette"), tr("Application"),
                  [this](CommandContext &) {
                      const QString id = CommandPalette::pick(this);
                      if (id.isEmpty())
                          return;
                      CommandContext context;
                      context.sourcePath = m_source->uri();
                      context.destPath = m_dest->uri();
                      context.selection = activePanel()->selection();
                      CommandRegistry::instance().run(id, context);
                  }});

    registry.add({QStringLiteral("app.preferences"), tr("Preferences…"), tr("Application"),
                  [this](CommandContext &) { openPreferences(); }});

    registry.add({QStringLiteral("help.shortcuts"), tr("Keyboard Shortcuts"), tr("Help"),
                  [this](CommandContext &) { ShortcutSheet::showSheet(this); }});

    registry.add({QStringLiteral("help.welcome"), tr("Show the introduction again"), tr("Help"),
                  [this](CommandContext &) { showWelcome(); }});

    registry.add({QStringLiteral("help.about"), tr("About Listista"), tr("Help"),
                  [this](CommandContext &) { showAbout(); }});

    registry.add({QStringLiteral("view.toggleFolderTree"), tr("Show or hide folder tree"), tr("View"),
                  [this](CommandContext &) {
                      if (!m_folderTreeDock)
                          return;
                      const bool show = m_folderTreeDock->isHidden();
                      m_folderTreeDock->setVisible(show);
                      persistViewToggle(QStringLiteral("view/folderTree"), show);
                  }});

    registry.add({QStringLiteral("view.togglePlaces"), tr("Show or hide places"), tr("View"),
                  [this](CommandContext &) { togglePlaces(); }});

    registry.add({QStringLiteral("view.preview"), tr("Show or hide the preview"), tr("View"),
                  [this](CommandContext &) { togglePreview(); }});

    registry.add({QStringLiteral("file.collectToShelf"), tr("Send to Shelf"), tr("Files"),
                  [this](CommandContext &context) {
                      Panel *panel = activePanel();
                      const QStringList uris = panel->selectedUris();
                      const QVector<Entry> entries = panel->selectedEntries();
                      const int count = int(qMin(uris.size(), entries.size()));
                      Q_UNUSED(context)
                      for (int i = 0; i < count; ++i) {
                          Shelf::Entry entry;
                          entry.uri = uris.at(i);
                          entry.name = entries.at(i).name;
                          entry.isDir = entries.at(i).isDir;
                          m_shelf.addUnique(entry);
                      }
                      refreshShelfView();
                      if (m_shelfDock && !m_shelfDock->isVisible())
                          m_shelfDock->show();
                      statusBar()->showMessage(
                          tr("Shelf holds %1 entries.").arg(m_shelf.count()), 3000);
                  }});

    registry.add({QStringLiteral("view.showShelf"), tr("Show or hide Shelf"), tr("View"),
                  [this](CommandContext &) {
                      if (!m_shelfDock)
                          return;
                      const bool show = m_shelfDock->isHidden();
                      m_shelfDock->setVisible(show);
                      persistViewToggle(QStringLiteral("view/shelf"), show);
                      if (show)
                          refreshShelfView();
                  }});

    registry.add({QStringLiteral("view.clearShelf"), tr("Clear Shelf"), tr("View"),
                  [this](CommandContext &) {
                      m_shelf.clear();
                      refreshShelfView();
                      statusBar()->showMessage(tr("Shelf cleared."), 2500);
                  }});

    registry.add({QStringLiteral("shelf.saveCollection"), tr("Save Shelf as collection…"), tr("Shelf"),
                  [this](CommandContext &) {
                      if (m_shelf.count() == 0) {
                          statusBar()->showMessage(tr("Shelf is empty."), 2500);
                          return;
                      }
                      bool ok = false;
                      const QString name = QInputDialog::getText(
                          this, tr("Save Shelf collection"), tr("Collection name:"),
                          QLineEdit::Normal, QString(), &ok);
                      if (!ok || name.trimmed().isEmpty())
                          return;
                      QSettings settings;
                      QMap<QString, QVariant> updates;
                      updates.insert(QStringLiteral("shelf/collections/") + name.trimmed(),
                                     Shelf::encodeEntries(m_shelf.entries()));
                      QString error;
                      if (!SettingsSafety::updateSettings(settings.fileName(), updates,
                                                         &error)) {
                          QMessageBox::warning(this, tr("Save Shelf collection"),
                                              error);
                          return;
                      }
                      statusBar()->showMessage(
                          tr("Saved Shelf collection “%1”." ).arg(name.trimmed()), 3000);
                  }});

    registry.add({QStringLiteral("shelf.loadCollection"), tr("Load Shelf collection…"), tr("Shelf"),
                  [this](CommandContext &) {
                      QSettings settings;
                      settings.beginGroup(QStringLiteral("shelf/collections"));
                      const QStringList names = settings.childKeys();
                      settings.endGroup();
                      if (names.isEmpty()) {
                          QMessageBox::information(this, tr("Load Shelf collection"),
                                                  tr("No saved Shelf collections."));
                          return;
                      }
                      bool ok = false;
                      const QString name = QInputDialog::getItem(
                          this, tr("Load Shelf collection"), tr("Collection:"), names, 0, false, &ok);
                      if (!ok || name.isEmpty())
                          return;
                      settings.beginGroup(QStringLiteral("shelf/collections"));
                      const QStringList encoded = settings.value(name).toStringList();
                      settings.endGroup();
                      m_shelf.clear();
                      for (const Shelf::Entry &entry : Shelf::decodeEntries(encoded))
                          m_shelf.add(entry);
                      refreshShelfView();
                      statusBar()->showMessage(
                          tr("Loaded %1 entries from “%2”." ).arg(m_shelf.count()).arg(name), 3000);
                  }});

    registry.add({QStringLiteral("view.toggleOperations"), tr("Show or hide Operations"), tr("View"),
                  [this](CommandContext &) {
                      if (!m_operationsDock)
                          return;
                      const bool show = m_operationsDock->isHidden();
                      m_operationsDock->setVisible(show);
                      persistViewToggle(QStringLiteral("view/operations"), show);
                  }});

    registry.add({QStringLiteral("view.toggleShell"), tr("Show or hide shell"), tr("View"),
                  [this](CommandContext &) {
                      if (!m_shellDock)
                          return;
                      const bool show = m_shellDock->isHidden();
                      m_shellDock->setVisible(show);
                      persistViewToggle(QStringLiteral("view/shell"), show);
                      if (!show)
                          return;
                      syncShellToActivePanel();
                      auto *page = qobject_cast<ShellWidget *>(m_shellStack->currentWidget());
                      if (page)
                          page->focusInput();
                      statusBar()->showMessage(
                          tr("Shell runs in the active panel's folder; drag the dock out to detach it."),
                          4000);
                  }});

    registry.add({QStringLiteral("view.flat"), tr("Flat View"), tr("View"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!panel)
                          return;
                      const bool flat = !panel->flatView();
                      panel->setFlatView(flat);
                      statusBar()->showMessage(flat
                                                   ? tr("Flat View: showing the whole local "
                                                        "tree.")
                                                   : tr("Flat View off."),
                                               3000);
                  }});

    registry.add({QStringLiteral("view.millerColumns"), tr("Miller columns view"), tr("View"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      if (!panel)
                          return;
                      panel->setViewMode(FolderViews::Mode::Miller);
                      FolderViews::setDefaultMode(FolderViews::Mode::Miller);
                      statusBar()->showMessage(tr("Miller columns view."), 2500);
                  }});

    registry.add({QStringLiteral("shelf.copyToFolder"), tr("Copy Shelf to this folder"), tr("View"),
                  [this](CommandContext &) {
                      if (m_shelf.count() == 0) {
                          statusBar()->showMessage(tr("Shelf is empty."), 2500);
                          return;
                      }
                      QVector<FileOps::CopyItem> items;
                      items.reserve(m_shelf.count());
                      for (const Shelf::Entry &entry : m_shelf.entries()) {
                          FileOps::CopyItem item;
                          item.uri = entry.uri;
                          item.isDir = entry.isDir;
                          items.append(item);
                      }
                      runTransfer(items, activePanel()->uri(), false);
                  }});

    registry.add({QStringLiteral("shelf.moveToFolder"), tr("Move Shelf to this folder"), tr("View"),
                  [this](CommandContext &) {
                      if (m_shelf.count() == 0) {
                          statusBar()->showMessage(tr("Shelf is empty."), 2500);
                          return;
                      }
                      QVector<FileOps::CopyItem> items;
                      items.reserve(m_shelf.count());
                      for (const Shelf::Entry &entry : m_shelf.entries()) {
                          FileOps::CopyItem item;
                          item.uri = entry.uri;
                          item.isDir = entry.isDir;
                          items.append(item);
                      }
                      runTransfer(items, activePanel()->uri(), true);
                  }});

    registry.add({QStringLiteral("view.jobReports"), tr("Job reports…"), tr("View"),
                  [this](CommandContext &) {
                      if (m_jobReports.count() == 0) {
                          QMessageBox::information(this, tr("Job reports"),
                                                   tr("No jobs have run yet."));
                          return;
                      }
                      QStringList lines;
                      for (const JobReport::Report &report : m_jobReports.all()) {
                          QString state;
                          switch (report.state) {
                          case JobReport::State::Waiting:
                              state = tr("waiting");
                              break;
                          case JobReport::State::Running:
                              state = tr("running");
                              break;
                          case JobReport::State::Completed:
                              state = tr("completed");
                              break;
                          case JobReport::State::Failed:
                              state = tr("failed");
                              break;
                          case JobReport::State::Cancelled:
                              state = tr("cancelled");
                              break;
                          }
                          if (report.itemsTotal > 0)
                              state += tr(" — %1/%2 items")
                                           .arg(report.itemsDone)
                                           .arg(report.itemsTotal);
                          if (!report.error.isEmpty())
                              state += QStringLiteral(" — ") + report.error;
                          lines << tr("%1: %2 (%3)").arg(report.title, state, report.id);
                      }
                      QMessageBox::information(this, tr("Job reports"),
                                               lines.join(QLatin1Char('\n')));
                  }});

    registry.add({QStringLiteral("view.clearJobReports"), tr("Clear finished job reports"),
                  tr("View"), [this](CommandContext &) {
                      m_jobReports.clearCompleted();
                      refreshOperationsView();
                      statusBar()->showMessage(tr("Finished job reports cleared."), 2500);
                  }});

    registry.add({QStringLiteral("view.saveLayout"), tr("Save workspace layout…"), tr("View"),
                  [this](CommandContext &) {
                      bool accepted = false;
                      const QString name = QInputDialog::getText(
                          this, tr("Save layout"), tr("Layout name:"), QLineEdit::Normal,
                          tr("My layout"), &accepted);
                      if (!accepted || !LayoutStore::validName(name))
                          return;
                      LayoutStore::Layout layout;
                      layout.name = name.trimmed();
                      layout.panelCount = singlePaneWorkspace() ? 1 : 2;
                      layout.folderTree = m_folderTreeDock && m_folderTreeDock->isVisible();
                      layout.places = m_placesBox && m_placesBox->isVisible();
                      layout.sourceUri = m_source->uri();
                      layout.destUri = m_dest->uri();
                      QSettings settings;
                      const QString key = LayoutStore::keyFor(layout.name);
                      // Re-saving a name migrates an older space->underscore
                      // entry instead of leaving a second, stale copy behind.
                      settings.beginGroup(QStringLiteral("layouts"));
                      const QStringList existing = settings.childKeys();
                      for (const QString &oldKey : existing) {
                          if (oldKey == key)
                              continue;
                          LayoutStore::Layout old;
                          if (LayoutStore::deserialize(settings.value(oldKey).toString(), &old)
                              && old.name == layout.name) {
                              settings.remove(oldKey);
                          }
                      }
                      settings.endGroup();
                      settings.setValue(QStringLiteral("layouts/") + key,
                                        LayoutStore::serialize(layout));
                      statusBar()->showMessage(tr("Layout “%1” saved.").arg(layout.name), 3000);
                  }});

    registry.add({QStringLiteral("view.applyLayout"), tr("Apply workspace layout…"), tr("View"),
                  [this](CommandContext &) {
                      QSettings settings;
                      settings.beginGroup(QStringLiteral("layouts"));
                      const QStringList keys = settings.childKeys();
                      settings.endGroup();
                      if (keys.isEmpty()) {
                          QMessageBox::information(this, tr("Apply layout"),
                                                   tr("No saved layouts yet."));
                          return;
                      }
                      // Show the stored display name, not the settings key, so
                      // "Min layout" stays readable and both similar names can
                      // coexist.
                      QMap<QString, QString> keyByName;
                      for (const QString &storedKey : keys) {
                          LayoutStore::Layout known;
                          if (!LayoutStore::deserialize(
                                  settings.value(QStringLiteral("layouts/") + storedKey).toString(),
                                  &known)) {
                              continue;
                          }
                          const auto found = keyByName.constFind(known.name);
                          if (found == keyByName.constEnd() || storedKey.startsWith(QStringLiteral("id-")))
                              keyByName.insert(known.name, storedKey);
                      }
                      if (keyByName.isEmpty()) {
                          QMessageBox::information(this, tr("Apply layout"),
                                                   tr("No saved layouts yet."));
                          return;
                      }
                      const QStringList names = keyByName.keys();
                      bool accepted = false;
                      const QString chosen = QInputDialog::getItem(
                          this, tr("Apply layout"), tr("Layout:"), names, 0, false, &accepted);
                      if (!accepted || chosen.isEmpty())
                          return;
                      const QString key = keyByName.value(chosen);
                      LayoutStore::Layout layout;
                      if (!LayoutStore::deserialize(
                              settings.value(QStringLiteral("layouts/") + key).toString(), &layout)) {
                          QMessageBox::warning(this, tr("Apply layout"),
                                               tr("That layout could not be read."));
                          return;
                      }
                      const bool twoPanels = layout.panelCount == 2;
                      applyWorkspace(twoPanels
                                         ? (layout.folderTree ? Workspace::Smidja
                                                              : Workspace::Tviskipt)
                                         : (layout.folderTree ? Workspace::Askr
                                                              : Workspace::Einn));
                      if (m_folderTreeDock) {
                          m_folderTreeDock->setVisible(layout.folderTree);
                          persistViewToggle(QStringLiteral("view/folderTree"),
                                            layout.folderTree);
                      }
                      if (m_placesBox) {
                          m_placesBox->setVisible(layout.places);
                          persistViewToggle(QStringLiteral("view/places"), layout.places);
                      }
                      if (!layout.sourceUri.isEmpty())
                          m_source->setUri(layout.sourceUri);
                      if (twoPanels && !layout.destUri.isEmpty())
                          m_dest->setUri(layout.destUri);
                  }});

    // The four named layouts inherited from Listi. Each is a preset over the
    // same pieces: how many panels, whether the folder tree is open, whether
    // Places is shown. Einn and Askr keep the active panel and hide the other.
    for (Workspace workspace : {Workspace::Einn, Workspace::Askr, Workspace::Tviskipt,
                                Workspace::Smidja}) {
        registry.add({QStringLiteral("view.") + workspaceId(workspace),
                      workspaceMenuLabel(workspace), tr("View"),
                      [this, workspace](CommandContext &) { applyWorkspace(workspace); }});
    }

    registry.add({QStringLiteral("tab.new"), tr("New tab"), tr("Windows"),
                  [this](CommandContext &) { newTab(); }});

    // A folder can be opened beside the current one instead of replacing it.
    // With a file selected the folder that holds it opens, which is what
    // "open the containing folder" means in practice.
    registry.add({QStringLiteral("tab.openFolder"), tr("Open in new tab"), tr("Windows"),
                  [this](CommandContext &) {
                      Panel *panel = activePanel();
                      const QModelIndex index = panel->view()->currentIndex();
                      QString target = panel->uri();
                      if (index.isValid()) {
                          const QString uri = index.data(DirModel::UriRole).toString();
                          target = index.data(DirModel::IsDirRole).toBool()
                              ? uri
                              : VfsUri::parentUri(uri);
                      }

                      newTab(target);
                      m_source->focusLister();
                  }});

    registry.add({QStringLiteral("tab.close"), tr("Close tab"), tr("Windows"),
                  [this](CommandContext &) { closeTab(m_tabWidget->currentIndex()); }});

    registry.add({QStringLiteral("tab.next"), tr("Next tab"), tr("Windows"),
                  [this](CommandContext &) {
                      if (!m_tabWidget || m_tabWidget->count() <= 1)
                          return;
                      int next = m_tabWidget->currentIndex() + 1;
                      if (next >= m_tabWidget->count())
                          next = 0;
                      m_tabWidget->setCurrentIndex(next);
                  }});

    registry.add({QStringLiteral("tab.prev"), tr("Previous tab"), tr("Windows"),
                  [this](CommandContext &) {
                      if (!m_tabWidget || m_tabWidget->count() <= 1)
                          return;
                      int prev = m_tabWidget->currentIndex() - 1;
                      if (prev < 0)
                          prev = m_tabWidget->count() - 1;
                      m_tabWidget->setCurrentIndex(prev);
                  }});

    registry.add({QStringLiteral("panel.next"), tr("Switch panel"), tr("Windows"),
                  [this](CommandContext &) {
                      Panel *next = inactivePanel();
                      setActivePanel(next);
                      next->focusLister();
                  }});

    // Listi's Go > Same folder in other panel: put the other side where the
    // active side already is without giving up the active side, so the next
    // Copy or Move still has the folder the user was reading as its source.
    registry.add({QStringLiteral("panel.sameFolder"), tr("Same folder in other panel"),
                  tr("Windows"),
                  [this](CommandContext &) {
                      Panel *active = activePanel();
                      Panel *other = inactivePanel();
                      if (!active || !other)
                          return;

                      if (singlePaneWorkspace()) {
                          statusBar()->showMessage(
                              tr("The other panel is hidden in this workspace."), 4000);
                          return;
                      }

                      const QString folder = active->uri();
                      if (folder.isEmpty()) {
                          statusBar()->showMessage(tr("This panel is not showing a folder."),
                                                   4000);
                          return;
                      }

                      if (other->uri() == folder) {
                          statusBar()->showMessage(
                              tr("The other panel is already showing %1.")
                                  .arg(Panel::displayFor(folder)),
                              4000);
                          return;
                      }

                      other->setUri(folder);
                      statusBar()->showMessage(tr("Opened %1 in the other panel.")
                                                   .arg(Panel::displayFor(folder)),
                                               4000);
                  }});

    registry.add({QStringLiteral("app.quit"), tr("Quit"), tr("Application"),
                  [](CommandContext &) { QApplication::quit(); }});
}

void MainWindow::registerExternalTools()
{
    CommandRegistry &registry = CommandRegistry::instance();
    registry.removePrefix(QStringLiteral("tools.external."));

    QSettings settings;
    const QStringList entries = settings.value(QStringLiteral("tools/external")).toStringList();
    const QList<ExternalTools::Tool> tools = ExternalTools::parseAll(entries);
    for (int i = 0; i < tools.size(); ++i) {
        const ExternalTools::Tool tool = tools.at(i);
        registry.add({QStringLiteral("tools.external.%1").arg(i), tool.name, tr("Tools"),
                      [this, tool](CommandContext &) {
                          Panel *panel = activePanel();
                          const QString dir = Vfs::isLocal(panel->uri())
                              ? Vfs::localPathOf(panel->uri())
                              : QDir::homePath();
                          QStringList args = tool.arguments;
                          for (QString &arg : args)
                              arg.replace(QStringLiteral("%d"), dir);
                          QProcess::startDetached(tool.program, args, dir);
                      }});
    }
}

void MainWindow::applySort(int column, Qt::SortOrder order)
{
    m_source->setSort(column, order);
    m_dest->setSort(column, order);
    statusBar()->showMessage(
        tr("Sorted by %1.").arg(SortState::describe({column, order})), 3000);
}

void MainWindow::applySortOrder(Qt::SortOrder order)
{
    // Each panel keeps its own key here: the command changes the direction of
    // what is already sorted, it does not force one panel's key onto the other.
    m_source->setSort(m_source->sortColumn(), order);
    m_dest->setSort(m_dest->sortColumn(), order);
    statusBar()->showMessage(
        tr("Sorted by %1.")
            .arg(SortState::describe({activePanel()->sortColumn(), order})),
        3000);
}

void MainWindow::copyToOtherPanel(bool moveFiles)
{
    if (singlePaneWorkspace()) {
        statusBar()->showMessage(tr("Direct copy and move need a two-panel workspace."), 4000);
        return;
    }

    Panel *from = activePanel();
    Panel *to = inactivePanel();

    const QStringList selectedUris = from->selectedUris();
    const QVector<Entry> selectedEntries = from->selectedEntries();
    const int selectedCount = int(qMin(selectedUris.size(), selectedEntries.size()));
    QVector<FileOps::CopyItem> items;
    items.reserve(selectedCount);
    QVector<Entry> rawEntries;
    for (int i = 0; i < selectedCount; ++i) {
        const Entry &entry = selectedEntries.at(i);
        if (!entry.rawName.isEmpty()) {
            rawEntries.append(entry);
            continue;
        }
        FileOps::CopyItem item;
        item.uri = selectedUris.at(i);
        item.isDir = entry.isDir;
        items.append(item);
    }

    // A name that is not valid UTF-8 is copied by its bytes: the same bytes as
    // the destination name, the staged copy and the read-back check below it.
    // Ordinary items go through the transfer they always did, so a mixed
    // selection becomes two jobs rather than one half-aware job.
    if (!rawEntries.isEmpty()) {
        if (!Vfs::isLocal(to->uri())) {
            // An archive or a server has no byte path, so the destination name
            // cannot be represented. Say why instead of failing to find it.
            statusBar()->showMessage(
                RawName::unsupported(rawEntries.first().name,
                                     tr("copying to a location that is not a local folder")),
                6000);
            return;
        }
        const QByteArray sourceDir = QFile::encodeName(Vfs::localPathOf(from->uri()));
        const QByteArray targetDir = QFile::encodeName(Vfs::localPathOf(to->uri()));
        const QString title = moveFiles
            ? tr("Moving %1 to %2").arg(itemCount(int(rawEntries.size())),
                                        Panel::displayFor(to->uri()))
            : tr("Copying %1 to %2").arg(itemCount(int(rawEntries.size())),
                                        Panel::displayFor(to->uri()));
        startRawTransfer(rawEntries, sourceDir, targetDir, moveFiles, title,
                         moveFiles ? tr("Moved %1 item(s).") : tr("Copied %1 item(s)."));

        if (!items.isEmpty())
            runTransfer(items, to->uri(), moveFiles);
        return;
    }

    runTransfer(items, to->uri(), moveFiles);
}

void MainWindow::startRawTransfer(const QVector<Entry> &entries, const QByteArray &sourceDir,
                                  const QByteArray &targetDir, bool moveFiles,
                                  const QString &title, const QString &doneText)
{
    // The journal keeps the byte paths and the verified digest of each file,
    // so Undo can remove the copy or move it back by the same bytes.
    auto record = std::make_shared<UndoStack::Entry>();
    record->type = moveFiles ? UndoStack::OpType::Move : UndoStack::OpType::Copy;
    auto skipped = std::make_shared<int>(0);
    // The conflict answer belongs to this job, so a queued job never inherits
    // "Replace All" from the one before it. The callback is built here, on the
    // window's thread, and holds a guard: the worker never touches the window.
    auto conflictMode = std::make_shared<int>(0);
    const auto conflict = workerConflict(conflictMode);

    startTask(title, [entries, sourceDir, targetDir, moveFiles, record, skipped,
                      conflict](FileOps::Progress &progress, QString *error) {
        // An existing destination is answered by the ordinary transfer's own
        // question, with the same sticky "All" answers for the rest of this job.
        progress.conflict = conflict;

        QStringList failed;
        for (const Entry &entry : entries) {
            if (progress.current)
                progress.current(entry.name);
            const QByteArray source = RawName::path(sourceDir, entry.rawName);
            QByteArray destination = RawName::path(targetDir, entry.rawName);

            // Copying or moving an entry onto itself leaves the original alone,
            // exactly like the ordinary transfer, and is not recorded for Undo.
            if (RawName::sameEntry(source, destination))
                continue;

            // A destination that will not take the bytes is refused before any
            // data moves, with the sentence every other refusal uses.
            if (!RawName::destinationAcceptsName(targetDir, entry.rawName)) {
                failed.append(entry.name);
                if (error)
                    *error = RawName::unsupported(entry.name, tr("copying to this folder"));
                continue;
            }

            // Keep both takes the ordinary " (2)" spelling, written by bytes, so
            // the name that lands on disk is exact. Replace swaps the entry
            // only for a complete copy; Skip leaves both sides as they are.
            bool replaceExisting = false;
            if (source != destination && RawName::exists(destination)) {
                const int action = progress.conflict(RawName::display(source),
                                                     RawName::display(destination));
                if (action == FileOps::ConflictSkip || action == FileOps::ConflictSkipAll) {
                    ++*skipped;
                    continue;
                }
                if (action == FileOps::ConflictAbort) {
                    if (progress.requestCancel)
                        progress.requestCancel();
                    break;
                }
                if (action == FileOps::ConflictKeepBoth
                    || action == FileOps::ConflictKeepBothAll) {
                    const QByteArray kept = RawName::uniqueName(targetDir, entry.rawName);
                    if (kept.isEmpty()) {
                        failed.append(entry.name);
                        if (error)
                            *error = tr("Could not find a free name for %1").arg(entry.name);
                        continue;
                    }
                    destination = RawName::path(targetDir, kept);
                } else {
                    replaceExisting = true;
                }
            }

            QString rawError;
            QByteArray digest;
            const bool ok = moveFiles
                ? RawName::moveEntry(source, destination, progress, &rawError, &digest,
                                     replaceExisting)
                : RawName::copyEntry(source, destination, progress, &rawError, &digest,
                                     replaceExisting);
            if (ok) {
                record->rawSources.append(source);
                record->rawDestinations.append(destination);
                record->rawFingerprints.append(digest);
                continue;
            }
            failed.append(entry.name);
            if (error)
                *error = rawError;
        }
        return failed;
    }, QString(), [this, record, skipped, doneText](const TaskOutcome &outcome) {
        m_lastJobSkipped = *skipped;
        if (outcome.cancelled || !outcome.failed.isEmpty() || !outcome.error.isEmpty())
            return;
        if (!record->rawDestinations.isEmpty())
            m_undoStack.push(*record);
        statusBar()->showMessage(doneText.arg(itemCount(int(record->rawDestinations.size()))), 6000);
        refreshBoth();
    });
}

bool MainWindow::refuseRawSelection(const QString &operation)
{
    for (const Entry &entry : activePanel()->selectedEntries()) {
        if (entry.rawName.isEmpty())
            continue;
        statusBar()->showMessage(RawName::unsupported(entry.name, operation), 6000);
        return true;
    }
    return false;
}

// The undo journal only lives for this session, so a delete from an earlier run
// is reachable through its records in the bin instead. Everything shown here is
// read from disk, with the same shape check the journal uses when restoring.
void MainWindow::showRecoveryBin()
{
    const QVector<RecoveryBin::StoredEntry> entries = RecoveryBin::list();
    if (entries.isEmpty()) {
        QMessageBox::information(this, tr("Deleted files"),
                                 tr("The recovery bin is empty.\n\nItems land here when a "
                                    "folder has no trash and you delete them, or when you "
                                    "empty the trash."));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Deleted files"));
    dialog.resize(760, 420);

    auto *layout = new QVBoxLayout(&dialog);
    auto *intro = new QLabel(
        tr("These entries are still on disk. Restoring puts one back where it came from, if "
           "that name is free and the entry has not changed here. \"Empty deleted files\" "
           "removes them for good."),
        &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *tree = new QTreeWidget(&dialog);
    tree->setColumnCount(4);
    tree->setHeaderLabels({tr("Name"), tr("Deleted from"), tr("Size"), tr("Status")});
    tree->setRootIsDecorated(false);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);

    for (int i = 0; i < entries.size(); ++i) {
        const RecoveryBin::StoredEntry &entry = entries.at(i);
        auto *row = new QTreeWidgetItem(tree);
        row->setText(0, entry.name);
        row->setText(1, entry.restorable
                            ? QFileInfo(entry.item.originalPath).absolutePath()
                            : tr("(unknown)"));
        row->setText(2, tr("%1 KiB").arg((entry.bytes + 1023) / 1024));
        row->setText(3, entry.restorable ? tr("Ready") : entry.problem);
        row->setToolTip(1, entry.restorable ? entry.item.originalPath : entry.problem);
        row->setData(0, Qt::UserRole, i);
        if (!entry.restorable)
            row->setForeground(0, palette().color(QPalette::Disabled, QPalette::Text));
    }
    tree->resizeColumnToContents(0);
    tree->resizeColumnToContents(2);
    layout->addWidget(tree, 1);

    auto *buttons = new QDialogButtonBox(&dialog);
    auto *restoreButton = buttons->addButton(tr("Restore selected"), QDialogButtonBox::AcceptRole);
    auto *purgeButton
        = buttons->addButton(tr("Delete selected for good"), QDialogButtonBox::DestructiveRole);
    buttons->addButton(QDialogButtonBox::Close);
    layout->addWidget(buttons);

    // Both actions move real data, so they run as a task after this dialog is
    // gone: a restore can be a cross-filesystem copy and a purge can walk a
    // whole tree, and neither may freeze the window.
    bool purging = false;
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(restoreButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(purgeButton, &QPushButton::clicked, &dialog, [&dialog, &purging]() {
        purging = true;
        dialog.accept();
    });

    if (dialog.exec() != QDialog::Accepted)
        return;

    QList<QTreeWidgetItem *> selected = tree->selectedItems();
    if (selected.isEmpty()) {
        statusBar()->showMessage(tr("Select an entry first."), 4000);
        return;
    }

    QVector<RecoveryBin::Item> wanted;
    QStringList skipped;
    for (QTreeWidgetItem *row : selected) {
        const int index = row->data(0, Qt::UserRole).toInt();
        if (index < 0 || index >= entries.size())
            continue;
        const RecoveryBin::StoredEntry &entry = entries.at(index);
        // An entry with no record cannot be restored, but it can still be
        // deleted for good, so purging takes whatever was selected.
        if (!purging && !entry.restorable) {
            skipped.append(tr("%1: %2").arg(entry.name, entry.problem));
            continue;
        }
        wanted.append(entry.item);
    }

    if (wanted.isEmpty()) {
        QMessageBox::warning(this, tr("Deleted files"),
                             tr("Nothing here can be restored.\n\n%1")
                                 .arg(skipped.join(QLatin1Char('\n'))));
        return;
    }

    if (purging
        && QMessageBox::question(this, tr("Delete for good"),
                                 tr("Delete %1 entry(s) from the recovery bin for good?\n\n"
                                    "This cannot be undone.")
                                     .arg(wanted.size()),
                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
               != QMessageBox::Yes) {
        return;
    }

    struct Outcome {
        int done = 0;
        QStringList problems;
    };
    auto outcome = std::make_shared<Outcome>();
    const QString title = purging ? tr("Deleting from the deleted files")
                                  : tr("Restoring from the deleted files");
    const int total = wanted.size();

    // The batch helpers own the item accounting: one shared loop reports each
    // entry that fully succeeded exactly once, whether it was restored or
    // purged, so the dialog and the job report count the same entries.
    startTask(
        title,
        [wanted, purging, outcome](FileOps::Progress &progress, QString *error) {
            const RecoveryBin::BatchResult batch
                = purging ? RecoveryBin::purgeEach(wanted, progress)
                          : RecoveryBin::restoreEach(wanted, progress);
            outcome->done = batch.done;
            outcome->problems = batch.problems;
            if (error && !batch.error.isEmpty())
                *error = batch.error;
            return batch.failed;
        },
        QString(), [this, outcome, purging, skipped, total](const TaskOutcome &task) {
            QStringList problems = skipped + outcome->problems;
            if (task.cancelled)
                problems.append(tr("Stopped after %1 of %2 entry(s); the rest are still in "
                                   "the bin.")
                                    .arg(outcome->done)
                                    .arg(total));
            if (!problems.isEmpty()) {
                QMessageBox::warning(
                    this, tr("Deleted files"),
                    tr("%1 entry(s) were %2; these were left in the bin:\n\n%3")
                        .arg(outcome->done)
                        .arg(purging ? tr("deleted") : tr("restored"))
                        .arg(problems.join(QLatin1Char('\n'))));
                return;
            }
            statusBar()->showMessage(
                purging ? tr("Deleted %1 entry(s) for good.").arg(outcome->done)
                        : tr("Restored %1 entry(s) from the recovery bin.").arg(outcome->done),
                6000);
        });
}

bool MainWindow::undoLast(QString *error)
{
    if (!m_undoStack.canUndo()) {
        if (error)
            *error = tr("Nothing to undo.");
        return false;
    }

    const UndoStack::Entry entry = m_undoStack.pop();
    QString reason;
    if (!applyUndo(entry, &reason)) {
        // A refused undo must not erase the operation from the history.
        m_undoStack.pushBack(entry);
        if (error)
            *error = reason.isEmpty() ? tr("Could not undo.") : reason;
        return false;
    }
    // What was just undone can be redone from the same journal entry.
    m_undoStack.pushRedo(entry);
    return true;
}

bool MainWindow::applyUndo(const UndoStack::Entry &entry, QString *error)
{
    switch (entry.type) {
    case UndoStack::OpType::Rename: {
        // A rename of a name with no QString form is recorded by bytes at both
        // ends, so Undo puts the exact original name back and never targets the
        // decoded text.
        if (!entry.rawSources.isEmpty() || !entry.rawDestinations.isEmpty()) {
            if (entry.rawSources.size() != 1 || entry.rawDestinations.size() != 1) {
                if (error)
                    *error = tr("Cannot undo this rename.");
                return false;
            }
            QString renameError;
            if (!RawName::renameEntry(entry.rawDestinations.first(), entry.rawSources.first(),
                                      &renameError)) {
                if (error) {
                    *error = renameError.isEmpty() ? tr("Could not undo rename.") : renameError;
                }
                return false;
            }
            return true;
        }
        if (entry.sources.size() != 1 || entry.destinations.size() != 1) {
            if (error)
                *error = tr("Cannot undo this rename.");
            return false;
        }
        const QString src = entry.destinations.first();
        const QString dst = entry.sources.first();
        if (Vfs::isLocal(src) && Vfs::isLocal(dst)) {
            QString renameError;
            if (!RawName::renameEntry(QFile::encodeName(Vfs::localPathOf(src)),
                                      QFile::encodeName(Vfs::localPathOf(dst)), &renameError)) {
                if (error)
                    *error = renameError.isEmpty() ? tr("Could not undo rename.")
                                                   : renameError;
                return false;
            }
        } else {
            QString newUri;
            QString err;
            if (!Vfs::instance().rename(src, QFileInfo(dst).fileName(), &newUri, &err)) {
                if (error)
                    *error = err.isEmpty() ? tr("Could not undo rename.") : err;
                return false;
            }
        }
        return true;
    }
    case UndoStack::OpType::Mkdir: {
        for (const QString &dest : entry.destinations) {
            QString err;
            if (Vfs::isLocal(dest)) {
                if (!QDir().rmdir(dest) && QFileInfo(dest).exists()) {
                    if (error)
                        *error = tr("Could not remove the created folder (not empty?).");
                    return false;
                }
            } else {
                if (!Vfs::instance().remove(dest, false, &err)) {
                    if (error)
                        *error = err.isEmpty() ? tr("Could not remove the created folder.") : err;
                    return false;
                }
            }
        }
        return true;
    }
    case UndoStack::OpType::Trash: {
        if (entry.trashNames.isEmpty()) {
            if (error)
                *error = tr("Cannot undo this trash operation.");
            return false;
        }
        QString err;
        if (!FileOps::restoreFromTrash(entry.trashNames, &err)) {
            if (error)
                *error = err.isEmpty() ? tr("Could not restore from trash.") : err;
            return false;
        }
        return true;
    }
    case UndoStack::OpType::Copy: {
        for (int i = 0; i < entry.destinations.size(); ++i) {
            const QString dest = entry.destinations.at(i);
            const QString expected
                = i < entry.fingerprints.size() ? entry.fingerprints.at(i) : QString();
            QString err;
            if (Vfs::isLocal(dest)) {
                const QString path = Vfs::localPathOf(dest);
                if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
                    continue; // already gone; nothing to remove

                // Never delete a target that changed after the copy finished:
                // it is no longer (only) the file this job created.
                if (!expected.isEmpty() && TreeSnapshot::fingerprint(path) != expected) {
                    if (error)
                        *error = tr("%1 has changed since it was copied; it was not removed.")
                                     .arg(QFileInfo(path).fileName());
                    return false;
                }

                if (!FileOps::removePermanently({path}, &err)) {
                    if (error)
                        *error = err.isEmpty() ? tr("Could not remove %1.").arg(path) : err;
                    return false;
                }
            } else {
                if (!Vfs::instance().remove(dest, true, &err)) {
                    if (error)
                        *error = err.isEmpty() ? tr("Could not remove %1.").arg(dest) : err;
                    return false;
                }
            }
        }

        // Copies of a name with no QString form are removed by their bytes.
        // The recorded digest proves the target is still the copy this job
        // wrote, so Undo never deletes a file the user changed afterwards.
        for (int i = 0; i < entry.rawDestinations.size(); ++i) {
            const QByteArray dest = entry.rawDestinations.at(i);
            if (!RawName::exists(dest))
                continue;
            const QByteArray expected
                = i < entry.rawFingerprints.size() ? entry.rawFingerprints.at(i) : QByteArray();
            if (!expected.isEmpty() && RawName::fileDigest(dest) != expected) {
                if (error)
                    *error = tr("%1 has changed since it was copied; it was not removed.")
                                 .arg(RawName::display(dest.mid(dest.lastIndexOf('/') + 1)));
                return false;
            }
            QString removeError;
            if (!RawName::removeTree(dest, &removeError)) {
                if (error)
                    *error = removeError.isEmpty() ? tr("Could not remove the copy.")
                                                   : removeError;
                return false;
            }
        }
        return true;
    }
    case UndoStack::OpType::Move: {
        // Move back: destination -> source.
        for (int i = 0; i < entry.destinations.size() && i < entry.sources.size(); ++i) {
            const QString src = entry.destinations.at(i);
            const QString dst = entry.sources.at(i);
            if (Vfs::isLocal(src) && Vfs::isLocal(dst)) {
                const QString path = Vfs::localPathOf(src);
                const QString original = Vfs::localPathOf(dst);
                const QString expected
                    = i < entry.fingerprints.size() ? entry.fingerprints.at(i) : QString();
                if (!expected.isEmpty() && QFileInfo::exists(path)
                    && TreeSnapshot::fingerprint(path) != expected) {
                    if (error)
                        *error = tr("%1 has changed since it was moved; it was not moved back.")
                                     .arg(QFileInfo(path).fileName());
                    return false;
                }
                if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink()) {
                    if (error)
                        *error = tr("%1 is no longer there.").arg(QFileInfo(path).fileName());
                    return false;
                }
                QString renameError;
                if (!RawName::renameEntry(QFile::encodeName(path), QFile::encodeName(original),
                                          &renameError)) {
                    if (error)
                        *error = renameError.isEmpty()
                            ? tr("Could not move %1 back.").arg(QFileInfo(path).fileName())
                            : renameError;
                    return false;
                }
            } else {
                if (error)
                    *error = tr("Undo of remote move is not supported.");
                return false;
            }
        }

        // The byte paths go back the way they came, with the same verified
        // copy the move used. A destination that changed is left alone.
        for (int i = 0; i < entry.rawDestinations.size() && i < entry.rawSources.size(); ++i) {
            const QByteArray from = entry.rawDestinations.at(i);
            const QByteArray to = entry.rawSources.at(i);
            if (!RawName::exists(from)) {
                if (error)
                    *error = tr("%1 is no longer there.")
                                 .arg(RawName::display(from.mid(from.lastIndexOf('/') + 1)));
                return false;
            }
            const QByteArray expected
                = i < entry.rawFingerprints.size() ? entry.rawFingerprints.at(i) : QByteArray();
            if (!expected.isEmpty() && RawName::fileDigest(from) != expected) {
                if (error)
                    *error = tr("%1 has changed since it was moved; it was not moved back.")
                                 .arg(RawName::display(from.mid(from.lastIndexOf('/') + 1)));
                return false;
            }
            QString moveError;
            if (!RawName::moveEntry(from, to, FileOps::Progress(), &moveError)) {
                if (error)
                    *error = moveError.isEmpty() ? tr("Could not move the entry back.")
                                                 : moveError;
                return false;
            }
        }
        return true;
    }
    case UndoStack::OpType::Upload: {
        // Normally handled on a worker by edit.undo; the synchronous path is
        // kept correct for any other caller.
        QString err;
        const FileOps::Result result
            = FileOps::undoUploadsResult(entry.uploads, &err, FileOps::Progress());
        if (!result.failed.isEmpty() || !err.isEmpty()) {
            if (error)
                *error = err.isEmpty() ? tr("Could not undo the upload.") : err;
            return false;
        }
        return true;
    }
    case UndoStack::OpType::MoveOut: {
        QString err;
        const FileOps::Result result
            = FileOps::undoMovesOutResult(entry.movesOut, &err, FileOps::Progress());
        if (!result.failed.isEmpty() || !err.isEmpty()) {
            if (error)
                *error = err.isEmpty() ? tr("Could not undo the move.") : err;
            return false;
        }
        return true;
    }
    case UndoStack::OpType::RemoteMove: {
        QString err;
        const FileOps::Result result
            = FileOps::undoRemoteMovesResult(entry.movesRemote, &err, FileOps::Progress());
        if (!result.failed.isEmpty() || !err.isEmpty()) {
            if (error)
                *error = err.isEmpty() ? tr("Could not undo the move.") : err;
            return false;
        }
        return true;
    }
    case UndoStack::OpType::Delete: {
        // Every entry is checked before any of them moves, and one already
        // put back counts as done, so a retried undo does not get stuck.
        const RecoveryBin::BatchResult restored
            = RecoveryBin::restoreEach(entry.removed, FileOps::Progress(),
                                       tr("The deleted entries were not all put back."));
        if (!restored.failed.isEmpty() || !restored.error.isEmpty()) {
            if (error)
                *error = restored.error.isEmpty() ? tr("Could not undo the delete.")
                                                  : restored.error;
            return false;
        }
        return true;
    }
    }

    if (error)
        *error = tr("Nothing to undo.");
    return false;
}

bool MainWindow::redoLast(QString *error)
{
    if (!m_undoStack.canRedo()) {
        if (error)
            *error = tr("Nothing to redo.");
        return false;
    }

    UndoStack::Entry entry = m_undoStack.popRedo();
    QString reason;
    const Redo::Status status = Redo::run(&entry, &reason, FileOps::Progress());
    if (status == Redo::Status::Done) {
        m_undoStack.pushBack(entry);
        return true;
    }
    if (status == Redo::Status::Refused) {
        // Nothing changed, so the operation stays redoable once the reason is
        // dealt with (a name freed, a folder restored).
        m_undoStack.pushRedo(entry);
    }
    if (error) {
        *error = reason.isEmpty() ? (status == Redo::Status::Partial
                                         ? tr("The redo did not finish; nothing was recorded as "
                                              "complete.")
                                         : tr("Could not redo."))
                                 : reason;
    }
    return false;
}

void MainWindow::previewTransfer(bool reportPlan)
{
    if (singlePaneWorkspace()) {
        statusBar()->showMessage(tr("A transfer preview needs a two-panel workspace."), 4000);
        return;
    }

    Panel *from = activePanel();
    Panel *to = inactivePanel();
    if (!Vfs::isLocal(to->uri())) {
        QMessageBox::information(this, tr("Transfer preview"),
                                 tr("Destination checks work with a local destination."));
        return;
    }

    const QStringList selectedUris = from->selectedUris();
    const QVector<Entry> selectedEntries = from->selectedEntries();
    const int selectedCount = int(qMin(selectedUris.size(), selectedEntries.size()));
    if (selectedCount == 0) {
        statusBar()->showMessage(tr("Select something first."), 3000);
        return;
    }

    bool accepted = false;
    const QStringList filesystems{
        tr("No checks"), QStringLiteral("FAT32"), QStringLiteral("exFAT"),
        QStringLiteral("NTFS"), QStringLiteral("ext4"), QStringLiteral("HFS+"),
        QStringLiteral("APFS")};
    const QString fsChoice = QInputDialog::getItem(
        this, tr("Transfer preview"), tr("Destination filesystem:"), filesystems, 0,
        false, &accepted);
    if (!accepted)
        return;

    Destination::Filesystem filesystem = Destination::Filesystem::None;
    if (fsChoice == QStringLiteral("FAT32"))
        filesystem = Destination::Filesystem::Fat32;
    else if (fsChoice == QStringLiteral("exFAT"))
        filesystem = Destination::Filesystem::ExFat;
    else if (fsChoice == QStringLiteral("NTFS"))
        filesystem = Destination::Filesystem::Ntfs;
    else if (fsChoice == QStringLiteral("ext4"))
        filesystem = Destination::Filesystem::Ext4;
    else if (fsChoice == QStringLiteral("HFS+"))
        filesystem = Destination::Filesystem::HfsPlus;
    else if (fsChoice == QStringLiteral("APFS"))
        filesystem = Destination::Filesystem::Apfs;

    const QStringList actions{tr("Copy"), tr("Move")};
    const QString action = QInputDialog::getItem(
        this, tr("Transfer preview"), tr("Action:"), actions, 0, false, &accepted);
    if (!accepted)
        return;
    const bool moveFiles = action == actions.at(1);

    int conflict = FileOps::ConflictKeepBothAll;
    if (reportPlan) {
        const QStringList policies{tr("Keep both"), tr("Replace"), tr("Skip"), tr("Abort")};
        const QString policy = QInputDialog::getItem(
            this, tr("Transfer preview"), tr("When a destination exists:"), policies, 0,
            false, &accepted);
        if (!accepted)
            return;
        if (policy == policies.at(1))
            conflict = FileOps::ConflictReplaceAll;
        else if (policy == policies.at(2))
            conflict = FileOps::ConflictSkipAll;
        else if (policy == policies.at(3))
            conflict = FileOps::ConflictAbort;
    }

    QVector<FileOps::CopyItem> items;
    items.reserve(selectedCount);
    for (int i = 0; i < selectedCount; ++i) {
        FileOps::CopyItem item;
        item.uri = selectedUris.at(i);
        item.isDir = selectedEntries.at(i).isDir;
        items.append(item);
    }

    const QString targetDir = Vfs::localPathOf(to->uri());
    auto plan = std::make_shared<QVector<FileOps::PlanItem>>();
    startTask(reportPlan ? tr("Previewing transfer") : tr("Checking destination"),
              [items, targetDir, filesystem, conflict, plan, moveFiles](
                  FileOps::Progress &progress, QString *) {
        progress.filesystem = filesystem;
        progress.planned = plan.get();
        // A preview cannot open the modal conflict dialog, so the same
        // conflict code path is answered up front with the chosen policy.
        progress.conflict = [conflict](const QString &, const QString &) {
            return conflict;
        };
        QString error;
        FileOps::copyUrisResult(items, targetDir, moveFiles, &error, progress);
        return QStringList();
    }, QString(), [this, plan, reportPlan, filesystem, moveFiles](const TaskOutcome &outcome) {
        if (outcome.cancelled)
            return;
        showTransferPlan(*plan, reportPlan, filesystem, moveFiles);
    });
}

void MainWindow::showTransferPlan(const QVector<FileOps::PlanItem> &plan, bool reportPlan,
                                  Destination::Filesystem filesystem, bool moveFiles)
{
    int creates = 0;
    int overwrites = 0;
    int keepBoths = 0;
    int skips = 0;
    int rejects = 0;
    int warnings = 0;
    QStringList rows;

    for (const FileOps::PlanItem &item : plan) {
        QString action;
        switch (item.action) {
        case FileOps::PlanItem::Action::Create:
            ++creates;
            action = tr("create");
            break;
        case FileOps::PlanItem::Action::Overwrite:
            ++overwrites;
            action = tr("overwrite");
            break;
        case FileOps::PlanItem::Action::KeepBoth:
            ++keepBoths;
            action = tr("keep both as %1").arg(item.name);
            break;
        case FileOps::PlanItem::Action::Skip:
            ++skips;
            action = tr("skip");
            break;
        case FileOps::PlanItem::Action::Reject:
            ++rejects;
            action = tr("reject");
            break;
        }

        bool warned = false;
        for (const Destination::Problem &problem : item.problems) {
            if (problem.severity == Destination::Severity::Warning)
                warned = true;
        }
        if (warned)
            ++warnings;

        if (reportPlan)
            rows.append(tr("%1 — %2").arg(item.name, action));
        if (!reportPlan && item.problems.isEmpty())
            continue;
        for (const Destination::Problem &problem : item.problems)
            rows.append(tr("%1: %2").arg(item.name, problem.detail));
    }

    QString summary;
    if (reportPlan) {
        summary = (moveFiles ? tr("Would move: ") : tr("Would copy: "))
            + tr("%1 to create, %2 to overwrite, %3 to keep as new copies, "
                 "%4 to skip, %5 rejected.")
                  .arg(creates)
                  .arg(overwrites)
                  .arg(keepBoths)
                  .arg(skips)
                  .arg(rejects);
    } else if (rejects == 0 && warnings == 0) {
        summary = tr("No destination problems found for %1 item(s).").arg(plan.size());
    } else {
        summary = tr("%1 rejected, %2 would lose metadata.").arg(rejects).arg(warnings);
    }

    if (filesystem != Destination::Filesystem::None)
        summary += tr("\nChecked against %1.").arg(Destination::label(filesystem));

    if (!rows.isEmpty()) {
        const int shown = qMin(rows.size(), 40);
        summary += QStringLiteral("\n\n") + rows.mid(0, shown).join(QLatin1Char('\n'));
        if (rows.size() > shown)
            summary += tr("\n… and %1 more").arg(rows.size() - shown);
    }

    QMessageBox::information(this, tr("Transfer preview"), summary);
}

void MainWindow::runTransfer(const QVector<FileOps::CopyItem> &items, const QString &targetUri,
                             bool moveFiles)
{
    if (items.isEmpty()) {
        statusBar()->showMessage(tr("Select something first, or drag the files over."), 4000);
        return;
    }

    // A local destination is checked the way a drop checks it. A queued job
    // cannot dismiss a modal box, so the refusal is the status-line message a
    // drop gets instead.
    if (!Vfs::writableLocation(targetUri)) {
        statusBar()->showMessage(DirModel::refusalMessage(targetUri), 6000);
        return;
    }

    const int count = int(items.size());
    // A move really moves a local source into an archive or a remote folder
    // (after the upload is verified), and between two archives or servers
    // (after a verified download and a verified upload). A source that lives
    // inside an archive or on a server and is copied into a local folder is
    // handled by the local move path instead.
    bool allSourcesLocal = true;
    bool allSourcesRemote = true;
    for (const FileOps::CopyItem &item : items) {
        const bool local = Vfs::isLocal(item.uri);
        allSourcesLocal = allSourcesLocal && local;
        allSourcesRemote = allSourcesRemote && !local;
    }
    // Between two archives or servers the entries are staged locally, checked
    // against their source listing, uploaded with a read-back check and only
    // then removed, so this is a real move and not a copy.
    const bool remoteToRemoteMove = moveFiles && !Vfs::isLocal(targetUri) && allSourcesRemote;
    const bool reallyMoves = moveFiles && (Vfs::isLocal(targetUri) || allSourcesLocal
                                           || remoteToRemoteMove);
    const QString title = reallyMoves
        ? tr("Moving %1 to %2").arg(itemCount(count), Panel::displayFor(targetUri))
        : tr("Copying %1 to %2").arg(itemCount(count), Panel::displayFor(targetUri));

    // The undo journal is written from the outcome of the job, and only for
    // destinations that did not exist before. Restoring something that was
    // replaced or never finished is what made Undo delete unrelated data.
    QVector<QPair<QString, QString>> created;
    if (Vfs::isLocal(targetUri)) {
        for (const FileOps::CopyItem &item : items) {
            // A source inside an archive or on a server is undone by MoveOut,
            // which can put the member back where it came from.
            if (moveFiles && !Vfs::isLocal(item.uri))
                continue;
            const QString destinationUri = VfsUri::childUri(targetUri, vfsLeafName(item.uri));
            const QString destinationPath = Vfs::localPathOf(destinationUri);
            if (!QFileInfo::exists(destinationPath) && !QFileInfo(destinationPath).isSymLink())
                created.append(qMakePair(item.uri, destinationUri));
        }
    }

    auto skipped = std::make_shared<int>(0);
    auto movedOut = std::make_shared<QVector<UploadRecord::MoveOutItem>>();
    // Undo records a fingerprint (a digest over every byte) of each destination
    // this job created. It is taken on the worker thread right after the copy,
    // not here: hashing a large copied or extracted file on the window thread
    // froze the window for as long as the hashing took.
    auto createdFingerprints = std::make_shared<QStringList>();
    const auto completion = [this, created, createdFingerprints, reallyMoves, skipped,
                             movedOut](const TaskOutcome &outcome) {
        m_lastJobSkipped = *skipped;
        if (outcome.cancelled || !outcome.failed.isEmpty() || !outcome.error.isEmpty())
            return;

        UndoStack::Entry ue;
        ue.type = reallyMoves ? UndoStack::OpType::Move : UndoStack::OpType::Copy;
        for (int i = 0; i < created.size(); ++i) {
            const QString path = Vfs::localPathOf(created.at(i).second);
            if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
                continue;
            ue.sources.append(created.at(i).first);
            ue.destinations.append(created.at(i).second);
            ue.fingerprints.append(createdFingerprints->value(i));
        }
        if (!ue.destinations.isEmpty())
            m_undoStack.push(ue);

        if (!movedOut->isEmpty()) {
            UndoStack::Entry moveOut;
            moveOut.type = UndoStack::OpType::MoveOut;
            moveOut.movesOut = *movedOut;
            m_undoStack.push(moveOut);
        }
    };

    if (Vfs::isLocal(targetUri)) {
        const QString targetDir = Vfs::localPathOf(targetUri);
        // The conflict answer belongs to this job, so a queued job never
        // inherits "Replace All" from the one before it.
        auto conflictMode = std::make_shared<int>(0);
        const auto conflict = workerConflict(conflictMode);
        auto createdNow = std::make_shared<QVector<QPair<QString, QString>>>(created);
        startTask(title, [items, targetDir, moveFiles, conflict, skipped,
                          movedOut, createdNow,
                          createdFingerprints](FileOps::Progress &progress, QString *error) {
            progress.conflict = conflict;
            const FileOps::Result result
                = FileOps::copyUrisResult(items, targetDir, moveFiles, error, progress);
            *skipped = result.itemsSkipped;
            *movedOut = result.movesOut;
            if (result.failed.isEmpty() && !FileOps::cancelled(progress)
                && (!error || error->isEmpty())) {
                createdFingerprints->reserve(createdNow->size());
                for (const auto &pair : *createdNow) {
                    const QString path = Vfs::localPathOf(pair.second);
                    createdFingerprints->append(
                        (QFileInfo::exists(path) || QFileInfo(path).isSymLink())
                            ? TreeSnapshot::fingerprint(path)
                            : QString());
                }
            }
            return result.failed;
        }, QString(), completion);
        return;
    }

    if (remoteToRemoteMove) {
        // Moving between two archives or servers: stage, verify, upload with a
        // read-back check, and remove the original only after that.
        auto remoteConflictMode = std::make_shared<int>(0);
        const auto remoteConflict = workerConflict(remoteConflictMode);
        auto movedRemote = std::make_shared<QVector<UploadRecord::RemoteMoveItem>>();
        startTask(title, [items, targetUri, skipped, remoteConflict,
                          movedRemote](FileOps::Progress &progress, QString *error) {
            progress.conflict = remoteConflict;
            const FileOps::Result result
                = FileOps::moveRemoteToRemoteResult(items, targetUri, error, progress);
            *skipped = result.itemsSkipped;
            *movedRemote = result.movesRemote;
            return result.failed;
        }, QString(), [this, movedRemote](const TaskOutcome &outcome) {
            if (outcome.cancelled || !outcome.failed.isEmpty() || !outcome.error.isEmpty()
                || movedRemote->isEmpty()) {
                return;
            }
            UndoStack::Entry undo;
            undo.type = UndoStack::OpType::RemoteMove;
            undo.movesRemote = *movedRemote;
            m_undoStack.push(undo);
        });
        return;
    }

    // Writing into an archive or remote folder: upload each item through the
    // VFS. Every uploaded file is read back and compared with its source, and a
    // local source is removed only after that verification.
    auto conflictMode = std::make_shared<int>(0);
    const auto conflict = workerConflict(conflictMode);
    auto uploadNotes = std::make_shared<QStringList>();
    auto uploaded = std::make_shared<QVector<UploadRecord::Item>>();
    startTask(title, [items, targetUri, moveFiles, conflict, skipped, uploadNotes,
                      uploaded](FileOps::Progress &progress, QString *error) {
        progress.conflict = conflict;
        const FileOps::Result result
            = FileOps::uploadUrisResult(items, targetUri, moveFiles, error, progress);
        *skipped = result.itemsSkipped;
        *uploadNotes = result.notes;
        *uploaded = result.uploads;
        return result.failed;
    }, QString(), [this, completion, uploadNotes, uploaded](const TaskOutcome &outcome) {
        completion(outcome);
        if (!outcome.cancelled && outcome.failed.isEmpty() && outcome.error.isEmpty()
            && !uploaded->isEmpty()) {
            UndoStack::Entry undo;
            undo.type = UndoStack::OpType::Upload;
            undo.uploads = *uploaded;
            m_undoStack.push(undo);
        }
        if (!uploadNotes->isEmpty())
            QMessageBox::information(this, tr("Upload"), uploadNotes->join(QLatin1Char('\n')));
    });
}

int MainWindow::resolveConflict(const QString &source, const QString &target, int *mode)
{
    const int current = mode ? *mode : 0;
    if (current == 1)
        return FileOps::ConflictReplace;
    if (current == 2)
        return FileOps::ConflictSkip;
    if (current == 3)
        return FileOps::ConflictKeepBoth;

    QMessageBox box(this);
    box.setWindowTitle(tr("File already exists"));
    box.setText(tr("\"%1\" already exists at the destination.").arg(QFileInfo(target).fileName()));
    box.setInformativeText(tr("Source: %1\nDestination: %2").arg(source, target));
    QAbstractButton *replaceBtn = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
    QAbstractButton *skipBtn = box.addButton(tr("Skip"), QMessageBox::RejectRole);
    QAbstractButton *keepBothBtn = box.addButton(tr("Keep both"), QMessageBox::AcceptRole);
    QAbstractButton *replaceAllBtn = box.addButton(tr("Replace All"), QMessageBox::AcceptRole);
    QAbstractButton *skipAllBtn = box.addButton(tr("Skip All"), QMessageBox::RejectRole);
    QAbstractButton *keepBothAllBtn = box.addButton(tr("Keep both All"), QMessageBox::AcceptRole);
    box.addButton(tr("Abort"), QMessageBox::DestructiveRole);
    box.setDefaultButton(qobject_cast<QPushButton *>(skipBtn));
    box.exec();
    QAbstractButton *clicked = box.clickedButton();
    if (clicked == replaceBtn)
        return FileOps::ConflictReplace;
    if (clicked == skipBtn)
        return FileOps::ConflictSkip;
    if (clicked == replaceAllBtn) {
        if (mode)
            *mode = 1;
        return FileOps::ConflictReplace;
    }
    if (clicked == skipAllBtn) {
        if (mode)
            *mode = 2;
        return FileOps::ConflictSkip;
    }
    if (clicked == keepBothBtn)
        return FileOps::ConflictKeepBoth;
    if (clicked == keepBothAllBtn) {
        if (mode)
            *mode = 3;
        return FileOps::ConflictKeepBoth;
    }
    return FileOps::ConflictAbort;
}

std::function<int(const QString &, const QString &)> MainWindow::workerConflict(
    const std::shared_ptr<int> &mode)
{
    // The question is posted to the application object, which outlives every
    // window, and the window is used only while the guard still points at it.
    // Closing the window during a copy therefore skips the item instead of
    // calling into a destroyed object from the worker thread.
    QPointer<MainWindow> guard(this);
    return [guard, mode](const QString &source, const QString &target) {
        int result = FileOps::ConflictSkip;
        QMetaObject::invokeMethod(qApp, [guard, &result, source, target, mode]() {
            if (guard)
                result = guard->resolveConflict(source, target, mode.get());
        }, Qt::BlockingQueuedConnection);
        return result;
    };
}

void MainWindow::cancelPreviewFetch(Panel *panel)
{
    if (panel && m_previewPanel != panel)
        return;
    if (m_previewTask)
        m_previewTask->cancel();
    if (m_previewDialog) {
        QPointer<OperationDialog> dialog = m_previewDialog;
        m_previewDialog = nullptr;
        dialog->close();
    }
}

void MainWindow::startPreviewFetch(Panel *panel, const QString &uri, const QString &name,
                                   int generation, const QSize &paneSize)
{
    // One preview runs at a time. A newer position replaces the older one:
    // its download is stopped and its temporary file removed by its own job.
    cancelPreviewFetch(nullptr);

    const QString title = tr("Previewing %1").arg(name);
    auto content = std::make_shared<PreviewContent>();

    FileTask *task = FileTask::start(
        title,
        [uri, name, paneSize, content](FileOps::Progress &progress, QString *) {
            if (progress.current)
                progress.current(name);

            qint64 reported = 0;
            const auto onBytes = [&progress, &reported](qint64 done, qint64 total) {
                if (total > 0 && progress.total)
                    progress.total(total);
                if (progress.step && done > reported) {
                    progress.step(done - reported);
                    reported = done;
                }
            };
            // Pause sleeps here on the worker thread, so the download stops
            // asking for bytes until it is resumed; a stop ends the read.
            const auto stop = [&progress]() {
                FileOps::waitIfPaused(progress);
                return FileOps::cancelled(progress);
            };

            // Head first: the pane shows the first lines of a text entry or
            // the name and kind of any other, and neither needs more than a
            // few KiB. Reading only that head means a huge archive member or
            // remote file is never written to a temp file at all. Only a
            // picture that has to be decoded whole is fetched below.
            QByteArray head;
            QString error;
            const bool headOk
                = Vfs::instance().fetchHead(uri, kPreviewHeadBytes, &head, &error, onBytes, stop);
            if (FileOps::cancelled(progress))
                return QStringList();
            if (headOk) {
                if (previewFromHead(name, head, paneSize, content.get()))
                    return QStringList();
            } else if (!error.isEmpty()) {
                content->text = error;
                return QStringList();
            }

            // The whole entry into a temp file, for a picture too large for
            // the head. The file is removed on every way out.
            const QString localPath = previewTempPath(name);
            error.clear();
            const bool fetched = Vfs::instance().fetch(uri, localPath, &error, onBytes, stop);
            if (!fetched) {
                QFile::remove(localPath);
                if (FileOps::cancelled(progress))
                    return QStringList();
                content->text = error.isEmpty() ? MainWindow::tr("No preview") : error;
                return QStringList();
            }
            if (FileOps::cancelled(progress)) {
                QFile::remove(localPath);
                return QStringList();
            }

            // The fetched file is described here, on the worker thread: a
            // picture is decoded at the pane's size, text is read up to the
            // same bound, anything else is named by its kind.
            *content = previewOfLocalFile(localPath, name, paneSize);
            QFile::remove(localPath);
            return QStringList();
        },
        this);

    auto *dialog = new OperationDialog(title, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    QPointer<OperationDialog> ownDialog(dialog);
    QPointer<Panel> safePanel(panel);
    m_previewTask = task;
    m_previewDialog = dialog;
    m_previewPanel = panel;

    connect(task, &FileTask::progress, dialog,
            [dialog](qint64 bytes, qint64 total, const QString &current, int items) {
                dialog->showProgress(bytes, total, current, items);
            });
    connect(dialog, &OperationDialog::cancelRequested, task, [task]() { task->cancel(); });
    connect(dialog, &OperationDialog::pauseRequested, task, [task, dialog](bool paused) {
        if (paused)
            task->pause();
        else
            task->resume();
        dialog->setPaused(paused);
    });
    connect(task, &FileTask::finished, this,
            [this, safePanel, generation, content, task, name,
             ownDialog](const TaskOutcome &outcome) {
                if (ownDialog && ownDialog->isVisible())
                    ownDialog->close();
                if (m_previewTask == task) {
                    m_previewTask = nullptr;
                    m_previewDialog = nullptr;
                    m_previewPanel = nullptr;
                }
                if (!safePanel)
                    return;
                if (outcome.cancelled) {
                    safePanel->applyPreviewOutcome(
                        generation, QImage(), tr("%1\nPreview cancelled").arg(name));
                } else {
                    safePanel->applyPreviewOutcome(generation, content->image, content->text);
                }
            });

    dialog->showProgress(0, 0, QString(), 0);
    dialog->show();
}

bool MainWindow::startTask(const QString &title, const FileTask::Job &job,
                           const QString &jobId,
                           const std::function<void(const TaskOutcome &)> &onDone)
{
    if (m_task) {
        const QString queuedId = m_jobReports.enqueue(title);
        m_pendingTasks.enqueue(PendingTask{title, job, queuedId, onDone});
        refreshOperationsView();
        statusBar()->showMessage(tr("“%1” queued — %2 waiting.")
                                     .arg(title)
                                     .arg(m_pendingTasks.size()),
                                 5000);
        return false;
    }

    const QString activeId = jobId.isEmpty() ? m_jobReports.enqueue(title) : jobId;
    m_jobReports.start(activeId);
    m_currentJobId = activeId;
    m_currentCompletion = onDone;
    m_lastJobSkipped = 0;
    refreshOperationsView();

    setWatchersPaused(true);
    m_task = FileTask::start(title, job, this);

    auto *dialog = new OperationDialog(title, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    m_operation = dialog;

    connect(m_task, &FileTask::progress, dialog,
            [this](qint64 bytes, qint64 total, const QString &current, int items) {
                if (m_operation)
                    m_operation->showProgress(bytes, total, current, items);
                if (!m_currentJobId.isEmpty())
                    m_jobReports.progress(m_currentJobId, bytes, total, items, 0);
                scheduleOperationsRefresh();
            });
    connect(dialog, &OperationDialog::cancelRequested, this, [this]() {
        if (m_task)
            m_task->cancel();
    });
    connect(dialog, &OperationDialog::pauseRequested, this, [this](bool paused) {
        if (!m_task)
            return;
        if (paused)
            m_task->pause();
        else
            m_task->resume();
        if (m_operation)
            m_operation->setPaused(paused);
    });
    connect(m_task, &FileTask::finished, this, &MainWindow::taskFinished);

    statusBar()->showMessage(title);
    dialog->showProgress(0, 0, QString(), 0);
    dialog->show();
    return true;
}

void MainWindow::startNextTask()
{
    if (m_task || m_pendingTasks.isEmpty())
        return;

    const PendingTask next = m_pendingTasks.dequeue();
    startTask(next.title, next.job, next.jobId, next.onDone);
}

void MainWindow::taskFinished(const TaskOutcome &outcome)
{
    FileTask *task = m_task;
    m_task = nullptr;
    Q_UNUSED(task)

    if (m_operation) {
        QPointer<OperationDialog> dialog = m_operation;
        m_operation = nullptr;
        dialog->close();
    }

    refreshBoth();
    setWatchersPaused(false);

    if (!m_currentJobId.isEmpty()) {
        m_jobReports.progress(m_currentJobId, outcome.bytesTransferred,
                             outcome.bytesTotal, outcome.transferred,
                             outcome.transferred);
        if (outcome.cancelled)
            m_jobReports.cancel(m_currentJobId);
        else if (!outcome.failed.isEmpty() || !outcome.error.isEmpty())
            m_jobReports.fail(m_currentJobId,
                             outcome.error.isEmpty() ? tr("Transfer failed") : outcome.error);
        else
            m_jobReports.complete(m_currentJobId);
        m_currentJobId.clear();
    }
    if (m_operationsRefreshTimer)
        m_operationsRefreshTimer->stop();
    refreshOperationsView();

    // The job's completion hook decides whether an undo entry may be written.
    const auto completion = m_currentCompletion;
    m_currentCompletion = nullptr;
    if (completion)
        completion(outcome);

    if (outcome.cancelled) {
        statusBar()->showMessage(tr("Cancelled after %1.").arg(itemCount(outcome.transferred)),
                                 6000);
        startNextTask();
        return;
    }

    if (!outcome.failed.isEmpty() || !outcome.error.isEmpty()) {
        QMessageBox::warning(this, tr("The operation stopped"),
                             outcome.error.isEmpty()
                                 ? tr("%1 could not be transferred.")
                                       .arg(itemCount(int(outcome.failed.size())))
                                 : outcome.error);
        startNextTask();
        return;
    }

    if (m_lastJobSkipped > 0) {
        statusBar()->showMessage(tr("Done — %1, %2 skipped.")
                                     .arg(itemCount(outcome.transferred))
                                     .arg(m_lastJobSkipped),
                                 6000);
    } else {
        statusBar()->showMessage(tr("Done — %1.").arg(itemCount(outcome.transferred)), 5000);
    }
    startNextTask();
}

void MainWindow::buildMenus()
{
    // Rebuild from scratch so dynamically registered commands (e.g. external
    // tools edited at runtime) replace the previous menu entries instead of
    // duplicating them.
    menuBar()->clear();

    // Menus are generated from the command registry, grouped by category, so a
    // new command shows up in the menu, the palette and the shortcut sheet at
    // once.
    static const QStringList order = {
        QStringLiteral("Navigation"), QStringLiteral("View"), QStringLiteral("Selection"),
        QStringLiteral("Files"),      QStringLiteral("Windows"), QStringLiteral("Application"),
    };

    const CommandRegistry &registry = CommandRegistry::instance();
    QStringList categories = order;
    for (const Command &command : registry.all()) {
        if (!command.category.isEmpty() && !categories.contains(command.category))
            categories.append(command.category);
    }

    for (const QString &category : categories) {
        if (category == QLatin1String("Help"))
            continue;

        QMenu *menu = menuBar()->addMenu(category);
        for (const Command &command : registry.all()) {
            if (command.category != category)
                continue;

            // The key is part of the item text, which is how a menu shows a
            // shortcut; a tooltip is never visible on a menu item.
            const QString shortcut = registry.shortcutFor(command.id);
            QAction *action = menu->addAction(shortcut.isEmpty()
                                                 ? command.title
                                                 : command.title + QLatin1Char('\t')
                                                       + shortcut);
            action->setData(command.id);
            connect(action, &QAction::triggered, this, [this, id = command.id]() {
                CommandContext context;
                context.sourcePath = m_source->uri();
                context.destPath = m_dest->uri();
                context.selection = activePanel()->selection();
                CommandRegistry::instance().run(id, context);
            });
        }

        // The menu bar is built once, so its actions would keep the state
        // they had when it was built. Refreshing on open keeps a toggle's
        // check and a selection command's enablement current, the way a
        // context menu that is built per open already is.
        connect(menu, &QMenu::aboutToShow, this, [this, menu]() { refreshMenuState(menu); });
        refreshMenuState(menu);
    }

    QMenu *help = menuBar()->addMenu(tr("Help"));
    for (const Command &command : registry.all()) {
        if (command.category != QLatin1String("Help"))
            continue;
        const QString shortcut = registry.shortcutFor(command.id);
        QAction *action = help->addAction(shortcut.isEmpty()
                                              ? command.title
                                              : command.title + QLatin1Char('\t')
                                                    + shortcut);
        connect(action, &QAction::triggered, this, [this, id = command.id]() {
            CommandContext context;
            CommandRegistry::instance().run(id, context);
        });
    }
}

void MainWindow::buildPlaces()
{
    struct Place
    {
        QString label;
        QString themeIcon;
        QStyle::StandardPixmap fallback;
        QString path;
    };

    QVector<Place> places;
    const auto addStandard = [&places](const QString &label, const QString &themeIcon,
                                       QStyle::StandardPixmap fallback, const QString &path) {
        if (path.isEmpty() || !QFileInfo(path).isDir())
            return;
        places.append({label, themeIcon, fallback, path});
    };

    addStandard(tr("Home"), QStringLiteral("go-home"), QStyle::SP_DirHomeIcon, QDir::homePath());
    addStandard(tr("Documents"), QStringLiteral("folder-documents"), QStyle::SP_DirIcon,
                QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    addStandard(tr("Downloads"), QStringLiteral("folder-download"), QStyle::SP_DirIcon,
                QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    addStandard(tr("Pictures"), QStringLiteral("folder-pictures"), QStyle::SP_DirIcon,
                QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    addStandard(tr("Music"), QStringLiteral("folder-music"), QStyle::SP_DirIcon,
                QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
    addStandard(tr("Videos"), QStringLiteral("folder-videos"), QStyle::SP_DirIcon,
                QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
    addStandard(tr("Trash"), QStringLiteral("user-trash"), QStyle::SP_TrashIcon,
                QDir::homePath() + QStringLiteral("/.local/share/Trash/files"));

    // Only volumes a person would recognise as a place. Pseudo filesystems and
    // container mounts are noise in a sidebar.
    const auto isUserVolume = [](const QStorageInfo &volume) {
        static const QStringList skipFileSystems = {
            QStringLiteral("tmpfs"),     QStringLiteral("devtmpfs"), QStringLiteral("squashfs"),
            QStringLiteral("overlay"),   QStringLiteral("proc"),     QStringLiteral("sysfs"),
            QStringLiteral("cgroup2"),   QStringLiteral("cgroup"),   QStringLiteral("devpts"),
            QStringLiteral("ramfs"),     QStringLiteral("autofs"),   QStringLiteral("nsfs"),
        };
        if (skipFileSystems.contains(QString::fromUtf8(volume.fileSystemType())))
            return false;

        static const QStringList skipPaths = {
            QStringLiteral("/run"),     QStringLiteral("/sys"),
            QStringLiteral("/proc"),    QStringLiteral("/dev"),
            QStringLiteral("/snap"),    QStringLiteral("/boot/efi"),
            QStringLiteral("/var/lib/docker"),
        };
        const QString root = volume.rootPath();
        for (const QString &skip : skipPaths) {
            if (root == skip || root.startsWith(skip + QLatin1Char('/')))
                return false;
        }

        return volume.bytesTotal() >= 100LL * 1024 * 1024;
    };

    QSet<QString> seenPaths;
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo &volume : volumes) {
        if (!volume.isValid() || !volume.isReady() || !isUserVolume(volume))
            continue;
        if (seenPaths.contains(volume.rootPath()))
            continue;
        seenPaths.insert(volume.rootPath());

        const QString name = volume.displayName().isEmpty() ? volume.rootPath()
                                                           : volume.displayName();
        addStandard(name, QStringLiteral("drive-harddisk"), QStyle::SP_DriveHDIcon,
                    volume.rootPath());
    }

    QStringList bookmarks = QSettings().value(QStringLiteral("ui/bookmarks")).toStringList();
    for (const QString &bookmark : bookmarks) {
        const QString label = vfsLeafName(bookmark).isEmpty() ? bookmark : vfsLeafName(bookmark);
        places.append({label, QStringLiteral("bookmark-new"), QStyle::SP_DirLinkIcon, bookmark});
    }

    // A sidebar row that opens generated content instead of a folder: the
    // one-click way to the recently modified files.
    const QString recentCommand = QStringLiteral("command:recently-modified");
    places.append({tr("Recently modified"), QStringLiteral("document-open-recent"),
                   QStyle::SP_FileDialogListView, recentCommand});

    m_places->clear();
    for (const Place &place : places) {
        QIcon icon = QIcon::fromTheme(place.themeIcon);
        if (icon.isNull())
            icon = style()->standardIcon(place.fallback);

        auto *item = new QListWidgetItem(icon, place.label, m_places);
        const bool isCommand = place.path.startsWith(QStringLiteral("command:"));
        const bool isUri = place.path.contains(QStringLiteral("://"));
        item->setData(Qt::UserRole, isCommand ? place.path
                                         : isUri ? place.path
                                                 : VfsUri::parse(place.path).toString());
        item->setToolTip(isCommand ? place.label : place.path);
    }

    // buildPlaces runs again after a bookmark changes; the old handler must
    // not stay connected, or one click would open the same thing twice.
    disconnect(m_places, &QListWidget::itemClicked, nullptr, nullptr);
    connect(m_places, &QListWidget::itemClicked, this,
            [this, recentCommand](QListWidgetItem *item) {
                if (!item)
                    return;
                const QString target = item->data(Qt::UserRole).toString();
                if (target == recentCommand) {
                    recentlyModified();
                    return;
                }
                activePanel()->setUri(target);
                activePanel()->focusLister();
            });
}

void MainWindow::applyWorkspace(Workspace workspace)
{
    m_workspace = workspace;

    const bool twoPanels = !singlePaneWorkspace();
    const bool tree = workspace == Workspace::Askr || workspace == Workspace::Smidja;
    // Tvískipt is the two-panel copying desk: the Places column would take
    // width from the panels by default, so it starts hidden there.
    const bool places = workspace == Workspace::Askr || workspace == Workspace::Smidja;

    if (m_folderTreeDock)
        m_folderTreeDock->setVisible(tree);

    if (m_placesBox)
        m_placesBox->setVisible(places);

    // The preview sits under each panel in every workspace, as ranger and lf
    // show one; the user can still turn it off.
    const bool preview = m_previewVisible;
    for (const Tab &tab : m_tabs) {
        if (tab.source)
            tab.source->setPreviewVisible(preview);
        if (tab.dest)
            tab.dest->setPreviewVisible(preview);
    }

    // Einn and Askr show the active panel; the other one stays alive so its
    // location and selection are still there when a two-panel workspace returns.
    if (!twoPanels && m_active != m_source && m_active != m_dest)
        setActivePanel(m_source);
    updatePanelVisibility();

    persistWorkspace();

    // A workspace is a choice of layout, so its Places and folder tree are
    // remembered too. Restoring a session keeps the stored toggles instead: the
    // workspace only supplies the defaults there.
    if (!m_restoringSession) {
        if (m_folderTreeDock)
            persistViewToggle(QStringLiteral("view/folderTree"), tree);
        if (m_placesBox)
            persistViewToggle(QStringLiteral("view/places"), places);
    }

    statusBar()->showMessage(tr("%1 workspace.").arg(workspaceName(workspace)), 2500);
}

void MainWindow::updatePanelVisibility()
{
    if (!m_source || !m_dest)
        return;

    const bool twoPanels = !singlePaneWorkspace();
    if (twoPanels) {
        m_source->setVisible(true);
        m_dest->setVisible(true);
        return;
    }

    // Keep the panel the user was working in visible. If the active pointer is
    // stale, fall back to the source panel rather than hiding both.
    if (m_active != m_source && m_active != m_dest)
        m_active = m_source;
    m_source->setVisible(m_active == m_source);
    m_dest->setVisible(m_active == m_dest);
}

bool MainWindow::singlePaneWorkspace() const
{
    return m_workspace == Workspace::Einn || m_workspace == Workspace::Askr;
}

Workspace MainWindow::loadWorkspace() const
{
    const QSettings settings;

    // Numeric ids are the stable on-disk form; the ASCII id is easier to read
    // and is what a newer build writes beside it.
    if (settings.contains(QStringLiteral("workspace/current"))) {
        // A value that is not a number is not workspace 0: fall through to
        // the readable id instead of opening the wrong layout.
        bool ok = false;
        const int stored = settings.value(QStringLiteral("workspace/current")).toInt(&ok);
        if (ok && stored >= 0 && stored <= 3)
            return static_cast<Workspace>(stored);
    }

    if (settings.contains(QStringLiteral("workspace/id"))) {
        const QString id = settings.value(QStringLiteral("workspace/id")).toString();
        if (id == QStringLiteral("einn"))
            return Workspace::Einn;
        if (id == QStringLiteral("askr"))
            return Workspace::Askr;
        if (id == QStringLiteral("smidja"))
            return Workspace::Smidja;
        if (id == QStringLiteral("tviskipt"))
            return Workspace::Tviskipt;
    }

    // The pre-workspace configuration only had a single-panel flag.
    return settings.value(QStringLiteral("ui/singlePanel"), false).toBool()
        ? Workspace::Einn
        : Workspace::Tviskipt;
}

void MainWindow::persistWorkspace()
{
    QMap<QString, QVariant> updates;
    updates.insert(QStringLiteral("workspace/current"), static_cast<int>(m_workspace));
    updates.insert(QStringLiteral("workspace/id"), workspaceId(m_workspace));
    // Keep the old flag in sync so a rollback to the previous build still opens
    // the same number of panels.
    updates.insert(QStringLiteral("ui/singlePanel"), singlePaneWorkspace());

    // Through the validated writer, like the session: a settings file that
    // cannot be read must not be replaced just to record the workspace.
    QSettings settings;
    QString error;
    if (!SettingsSafety::updateSettings(settings.fileName(), updates, &error)) {
        statusBar()->showMessage(tr("Could not save the workspace: %1").arg(error), 5000);
    }
}

void MainWindow::togglePlaces()
{
    if (!m_placesBox)
        return;
    const bool show = m_placesBox->isHidden();
    m_placesBox->setVisible(show);
    persistViewToggle(QStringLiteral("view/places"), show);
}

void MainWindow::togglePreview()
{
    m_previewVisible = !m_previewVisible;
    for (const Tab &tab : m_tabs) {
        if (tab.source)
            tab.source->setPreviewVisible(m_previewVisible);
        if (tab.dest)
            tab.dest->setPreviewVisible(m_previewVisible);
    }
    persistViewToggle(QStringLiteral("view/preview"), m_previewVisible);
    statusBar()->showMessage(m_previewVisible ? tr("Preview shown.") : tr("Preview hidden."),
                             2500);
}

void MainWindow::restoreViewToggles()
{
    const QSettings settings;

    // The workspace has already set its own layout, so each toggle only
    // overrides it with a value that can actually be read. A missing, empty or
    // invalid value must not hide every pane at once.
    if (m_placesBox)
        m_placesBox->setVisible(SessionStore::storedToggle(
            settings.value(QStringLiteral("view/places")), !m_placesBox->isHidden()));
    if (m_folderTreeDock)
        m_folderTreeDock->setVisible(SessionStore::storedToggle(
            settings.value(QStringLiteral("view/folderTree")),
            !m_folderTreeDock->isHidden()));
    if (m_shelfDock)
        m_shelfDock->setVisible(SessionStore::storedToggle(
            settings.value(QStringLiteral("view/shelf")), !m_shelfDock->isHidden()));
    if (m_operationsDock)
        m_operationsDock->setVisible(SessionStore::storedToggle(
            settings.value(QStringLiteral("view/operations")),
            !m_operationsDock->isHidden()));
    if (m_shellDock)
        m_shellDock->setVisible(SessionStore::storedToggle(
            settings.value(QStringLiteral("view/shell")), !m_shellDock->isHidden()));

    // The preview is on unless an earlier run turned it off.
    m_previewVisible = SessionStore::storedToggle(
        settings.value(QStringLiteral("view/preview")), true);
    for (const Tab &tab : m_tabs) {
        if (tab.source)
            tab.source->setPreviewVisible(m_previewVisible);
        if (tab.dest)
            tab.dest->setPreviewVisible(m_previewVisible);
    }
}

void MainWindow::persistViewToggle(const QString &key, bool visible)
{
    QSettings settings;
    QMap<QString, QVariant> updates;
    updates.insert(key, visible);
    QString error;
    if (!SettingsSafety::updateSettings(settings.fileName(), updates, &error)) {
        qWarning("Listista: could not save the view layout: %s", qPrintable(error));
        return;
    }
    // SettingsSafety writes the file itself, so the QSettings cache in this
    // process still holds the old value. A window rebuilt in the same run, as
    // the tests do and as a second window does, would read that stale value
    // back and undo the choice.
    settings.setValue(key, visible);
}

MainWindow::ActionRequirement MainWindow::requirementFor(const QString &commandId)
{
    // Only the file context menu is checked here: a command in it acts on
    // the selected entries unless it is one of the commands that work on the
    // folder itself, and a command outside it never needs a selection.
    if (!fileContextMenu().contains(commandId))
        return ActionRequirement::None;
    if (commandId == QLatin1String("tab.openFolder")
        || commandId == QLatin1String("file.clipboardPaste")
        || commandId == QLatin1String("file.clipboardToFile")) {
        return ActionRequirement::None;
    }
    // "Export file list" writes the whole visible listing when nothing is
    // selected; it needs rows, not a selection.
    if (commandId == QLatin1String("file.exportList"))
        return ActionRequirement::Rows;
    return ActionRequirement::Selection;
}

bool MainWindow::commandIsToggle(const QString &commandId)
{
    static const QStringList ids = {
        QStringLiteral("lister.toggleHidden"),   QStringLiteral("view.togglePlaces"),
        QStringLiteral("view.toggleFolderTree"), QStringLiteral("view.showShelf"),
        QStringLiteral("view.toggleOperations"), QStringLiteral("view.toggleShell"),
    };
    return ids.contains(commandId);
}

bool MainWindow::commandIsOn(const QString &commandId, Panel *panel) const
{
    if (commandId == QLatin1String("lister.toggleHidden"))
        return panel && panel->model()->showHidden();
    if (commandId == QLatin1String("view.togglePlaces"))
        return m_placesBox && !m_placesBox->isHidden();
    if (commandId == QLatin1String("view.toggleFolderTree"))
        return m_folderTreeDock && !m_folderTreeDock->isHidden();
    if (commandId == QLatin1String("view.showShelf"))
        return m_shelfDock && !m_shelfDock->isHidden();
    if (commandId == QLatin1String("view.toggleOperations"))
        return m_operationsDock && !m_operationsDock->isHidden();
    if (commandId == QLatin1String("view.toggleShell"))
        return m_shellDock && !m_shellDock->isHidden();
    return false;
}

void MainWindow::applyActionState(QAction *action, Panel *panel)
{
    if (!action)
        return;
    const QString commandId = action->data().toString();
    if (commandId.isEmpty())
        return;

    bool enabled = true;
    switch (requirementFor(commandId)) {
    case ActionRequirement::None:
        break;
    case ActionRequirement::Rows:
        enabled = panel && panel->model()->rowCount() > 0;
        break;
    case ActionRequirement::Selection:
        // An empty, unloaded or failed scan has no selection, so the action
        // is greyed out instead of silently doing nothing.
        enabled = panel && !panel->selection().isEmpty();
        break;
    }
    action->setEnabled(enabled);

    if (commandIsToggle(commandId)) {
        action->setCheckable(true);
        action->setChecked(commandIsOn(commandId, panel));
    }
}

void MainWindow::refreshMenuState(QMenu *menu)
{
    if (!menu)
        return;
    Panel *panel = activePanel();
    for (QAction *action : menu->actions())
        applyActionState(action, panel);
}

void MainWindow::refreshShelfView()
{
    if (!m_shelfList)
        return;
    m_shelfList->clear();
    for (const Shelf::Entry &entry : m_shelf.entries()) {
        auto *item = new QListWidgetItem(entry.name, m_shelfList);
        item->setData(Qt::UserRole, entry.uri);
        item->setData(Qt::UserRole + 1, entry.isDir);
        item->setToolTip(VfsUri::redactCredentials(entry.uri));
    }
}

void MainWindow::refreshOperationsView()
{
    if (!m_operationsDock || !m_operationsDock->isVisible())
        return;
    if (!m_operationsList)
        return;
    // A direct rebuild supersedes any throttled refresh that is still pending.
    if (m_operationsRefreshTimer)
        m_operationsRefreshTimer->stop();
    m_operationsList->clear();
    for (const JobReport::Report &report : m_jobReports.all()) {
        QString state;
        switch (report.state) {
        case JobReport::State::Waiting:
            state = tr("waiting");
            break;
        case JobReport::State::Running:
            state = tr("running");
            break;
        case JobReport::State::Completed:
            state = tr("completed");
            break;
        case JobReport::State::Failed:
            state = tr("failed");
            break;
        case JobReport::State::Cancelled:
            state = tr("cancelled");
            break;
        }
        QString text = tr("%1 — %2").arg(report.title, state);
        if (report.itemsTotal > 0)
            text += tr(" (%1/%2)").arg(report.itemsDone).arg(report.itemsTotal);
        if (!report.error.isEmpty())
            text += QStringLiteral(" — ") + report.error;
        auto *item = new QListWidgetItem(text, m_operationsList);
        item->setData(Qt::UserRole, report.id);
    }
}

void MainWindow::scheduleOperationsRefresh()
{
    if (!m_operationsDock || !m_operationsDock->isVisible())
        return;
    if (!m_operationsRefreshTimer || m_operationsRefreshTimer->isActive())
        return;
    m_operationsRefreshTimer->start(250);
}

void MainWindow::cancelJob(const QString &id)
{
    if (id.isEmpty())
        return;
    if (id == m_currentJobId && m_task) {
        m_task->cancel();
        return;
    }
    for (int i = 0; i < m_pendingTasks.size(); ++i) {
        if (m_pendingTasks.at(i).jobId != id)
            continue;
        m_pendingTasks.removeAt(i);
        m_jobReports.cancel(id);
        refreshOperationsView();
        statusBar()->showMessage(tr("Cancelled queued job."), 2500);
        return;
    }
    // Already finished or unknown: nothing to cancel.
    refreshOperationsView();
}

void MainWindow::showWelcome()
{
    QSettings().setValue(QStringLiteral("ui/welcomeShown"), true);

    QMessageBox box(this);
    box.setWindowTitle(tr("Welcome to Listista"));
    box.setTextFormat(Qt::RichText);
    box.setText(tr("<b>Two panels, one workflow.</b>"));
    box.setInformativeText(
        tr("<p>The left panel is your source, the right one is the target. <b>Tab</b> "
           "switches between them, and the active panel has a coloured frame.</p>"
           "<p><b>Enter</b> opens a folder — and a zip, tar or 7z is a folder too. "
           "<b>Backspace</b> takes you up one level.</p>"
           "<p><b>Alt+C</b> copies and <b>Alt+M</b> moves what you have selected to the "
           "other panel. You can drag the files across as well.</p>"
           "<p>Heading for FTP, SFTP, SMB or an archive? Press <b>Ctrl+L</b> and type the "
           "address, for example <i>ftp://host/folder</i>.</p>"
           "<p>Everything the program can do is a command: press <b>Ctrl+K</b> and type "
           "what you want to do. <b>Ctrl+Shift+K</b> lists every shortcut.</p>"
           "<p><i>A proud member of the Listi fan club.</i></p>"));
    box.setStandardButtons(QMessageBox::Ok);
    box.button(QMessageBox::Ok)->setText(tr("Get started"));
    box.exec();
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle(tr("About Listista"));
    box.setIcon(QMessageBox::Information);
    box.setTextFormat(Qt::RichText);
    box.setTextInteractionFlags(Qt::TextBrowserInteraction);
    box.setText(tr("<h2>Listista</h2>"
                   "<p><i>A proud member of the Listi fan club.</i></p>"));
    box.setInformativeText(
        tr("<p>Listista is a fan-made, independently developed adaptation of "
           "<a href=\"https://github.com/kambuziarendal/listi\">Listi</a> for Haiku. "
           "It brings Listi's familiar interface to other operating systems while "
           "following its own release schedule.</p>"
           "<p>Listi on Haiku remains the original. A Listista is a fan of Listi, and "
           "this adaptation is developed independently, with its own version numbers "
           "and releases, and may implement ideas from Listi's roadmap at its own pace.</p>"
           "<p>Version %1 · MIT License<br>"
           "Copyright © 2026 joddsus</p>"
           "<p>Listista is MIT licensed. Listi is Copyright © 2026 Kambuzi EDB "
           "and is also MIT licensed.</p>"
           "<p><a href=\"https://github.com/joddsus/listilin\">Project repository</a></p>")
            .arg(QCoreApplication::applicationVersion()));
    box.setStandardButtons(QMessageBox::Ok);
    box.exec();
}

void MainWindow::showContextMenu(Panel *panel, const QPoint &globalPos, bool fileMenu)
{
    QMenu *menu = createContextMenu(panel, fileMenu);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->exec(globalPos);
}

QMenu *MainWindow::createContextMenu(Panel *panel, bool fileMenu)
{
    auto *menu = new QMenu(this);
    CommandRegistry &registry = CommandRegistry::instance();

    // The switch sits at the top of both menus. Right-clicking a file and then
    // wanting "New folder" should cost one click, not a trip to the menu bar.
    const bool hasCurrent = panel->view()->currentIndex().isValid();
    if (fileMenu || hasCurrent) {
        // Worded as an action, not as a submenu: it swaps this menu for the other.
        QAction *flip = menu->addAction(fileMenu ? tr("Show folder menu")
                                                : tr("Show file menu"));
        flip->setStatusTip(fileMenu ? tr("Commands for the folder itself")
                                    : tr("Commands for the selected item"));
        connect(flip, &QAction::triggered, this, [this, flip, panel, fileMenu]() {
            // Reopen where this menu was, once it has closed, so the platform does
            // not hand the pending mouse release to the new menu. The menu's own
            // position beats the cursor: the switch also works from the keyboard.
            QPoint at = QCursor::pos();
            if (auto *owner = qobject_cast<QMenu *>(flip->parent()))
                at = owner->pos();

            QTimer::singleShot(0, this, [this, panel, at, fileMenu]() {
                showContextMenu(panel, at, !fileMenu);
            });
        });
        menu->addSeparator();
    }

    const QStringList &ids = fileMenu ? fileContextMenu() : folderContextMenu();
    for (const QString &commandId : ids) {
        if (commandId == QLatin1String("-")) {
            menu->addSeparator();
            continue;
        }

        const Command *command = registry.find(commandId);
        if (!command)
            continue;

        QString label = command->title;
        const QString shortcut = registry.shortcutFor(commandId);
        if (!shortcut.isEmpty())
            label += QLatin1Char('\t') + shortcut;

        QAction *action = menu->addAction(label);
        // The id lets the menu grey out or check the action like the command
        // it triggers; the menu is built per open, so it is always current.
        action->setData(commandId);
        applyActionState(action, panel);
        connect(action, &QAction::triggered, this, [this, commandId]() {
            CommandContext context;
            context.sourcePath = m_source->uri();
            context.destPath = m_dest->uri();
            context.selection = activePanel()->selection();
            CommandRegistry::instance().run(commandId, context);
        });
    }

    return menu;
}

void MainWindow::restoreSession(const QString &startPath)
{
    const QSettings settings;

    // Every open tab is stored. A value this build cannot read (a truncated
    // session) falls back to the one-pair layout an older configuration has,
    // which is still read from startup/source and startup/dest.
    SessionStore::Session session;
    const QString stored = settings.value(QStringLiteral("session/tabs")).toString();
    const bool restored = !stored.isEmpty() && SessionStore::deserialize(stored, &session);

    if (!restored) {
        SessionStore::Tab tab;
        tab.source = VfsUri::redactCredentials(
            settings.value(QStringLiteral("startup/source"), QDir::homePath()).toString());
        tab.dest = VfsUri::redactCredentials(
            settings.value(QStringLiteral("startup/dest"), QDir::homePath()).toString());
        session.tabs = {tab};
        session.current = 0;
    }

    // A folder given on the command line still wins over the saved first tab.
    // It can be a plain path ("..", "/home/ola"), which is not a URI yet: the
    // usable() check below only understands URIs, so a plain path used to fail
    // it and the window opened at home instead of the folder that was named.
    if (!startPath.isEmpty()) {
        QString start = startPath;
        if (!VfsUri::parse(start).isValid())
            start = VfsUri::parse(QFileInfo(startPath).absoluteFilePath()).toString();
        session.tabs[0].source = start;
    }

    const bool showHidden = settings.value(QStringLiteral("view/showHidden"), true).toBool();
    m_source->model()->setShowHidden(showHidden);
    m_dest->model()->setShowHidden(showHidden);
    const bool folderSizes = settings.value(QStringLiteral("view/folderSizes"), true).toBool();
    m_source->setFolderSizesEnabled(folderSizes);
    m_dest->setFolderSizesEnabled(folderSizes);

    // The last sort is a display preference like the hidden-file choice: it
    // applies to the first listing instead of being forgotten each launch.
    const SortState::State sort = SortState::load();
    m_source->setSort(sort.column, sort.order);
    m_dest->setSort(sort.column, sort.order);

    const auto usable = [](const QString &uri) {
        if (uri.isEmpty())
            return false;
        const VfsUri parsed = VfsUri::parse(uri);
        return QFileInfo(Vfs::localPathOf(uri)).isDir() || parsed.isRemote()
            || parsed.isArchive();
    };

    int index = 0;
    for (const SessionStore::Tab &saved : session.tabs) {
        // A folder that no longer exists reopens at home: the tab itself (and
        // the side it was last used on) is kept rather than dropped.
        const QString source = usable(saved.source) ? saved.source : QDir::homePath();
        const QString dest = usable(saved.dest) ? saved.dest : QDir::homePath();

        if (index > 0)
            newTab();

        Tab &tab = m_tabs[index];
        if (tab.source) {
            tab.source->setUri(source);
            // Filter is applied to the model immediately, so it does not have
            // to wait for the folder to finish loading.
            tab.source->setFilterText(saved.sourceFilter);
            // Selection and scroll position need the rows to exist, so they
            // are restored once the folder has actually loaded.
            const QStringList srcSel = saved.sourceSelection;
            const int srcScroll = saved.sourceScroll;
            if (!srcSel.isEmpty() || srcScroll != 0) {
                auto conn = std::make_shared<QMetaObject::Connection>();
                *conn = connect(tab.source->model(), &DirModel::loaded,
                                tab.source, [conn, tabPtr = tab.source, srcSel, srcScroll](int count) {
                    if (count <= 0)
                        return;
                    QItemSelectionModel *srcSm = tabPtr->view()->selectionModel();
                    if (srcSm)
                        srcSm->clearSelection();
                    bool srcFirst = true;
                    for (const QString &name : srcSel) {
                        const int row = tabPtr->model()->indexOf(name);
                        if (row < 0)
                            continue;
                        const QModelIndex idx = tabPtr->model()->index(row, 0);
                        if (srcSm)
                            srcSm->select(idx, srcFirst
                                ? QItemSelectionModel::ClearAndSelect
                                : QItemSelectionModel::Select);
                        if (srcFirst) {
                            tabPtr->view()->setCurrentIndex(idx);
                            srcFirst = false;
                        }
                    }
                    if (srcScroll != 0 && tabPtr->view()->verticalScrollBar())
                        tabPtr->view()->verticalScrollBar()->setValue(srcScroll);
                    QObject::disconnect(*conn);
                });
            }
        }
        if (tab.dest) {
            tab.dest->setUri(dest);
            tab.dest->setFilterText(saved.destFilter);
            const QStringList dstSel = saved.destSelection;
            const int dstScroll = saved.destScroll;
            if (!dstSel.isEmpty() || dstScroll != 0) {
                auto conn = std::make_shared<QMetaObject::Connection>();
                *conn = connect(tab.dest->model(), &DirModel::loaded,
                                tab.dest, [conn, tabPtr = tab.dest, dstSel, dstScroll](int count) {
                    if (count <= 0)
                        return;
                    QItemSelectionModel *dstSm = tabPtr->view()->selectionModel();
                    if (dstSm)
                        dstSm->clearSelection();
                    bool dstFirst = true;
                    for (const QString &name : dstSel) {
                        const int row = tabPtr->model()->indexOf(name);
                        if (row < 0)
                            continue;
                        const QModelIndex idx = tabPtr->model()->index(row, 0);
                        if (dstSm)
                            dstSm->select(idx, dstFirst
                                ? QItemSelectionModel::ClearAndSelect
                                : QItemSelectionModel::Select);
                        if (dstFirst) {
                            tabPtr->view()->setCurrentIndex(idx);
                            dstFirst = false;
                        }
                    }
                    if (dstScroll != 0 && tabPtr->view()->verticalScrollBar())
                        tabPtr->view()->verticalScrollBar()->setValue(dstScroll);
                    QObject::disconnect(*conn);
                });
            }
        }
        if (tab.source && tab.dest)
            tab.active = saved.destActive ? tab.dest : tab.source;
        ++index;
    }

    // The workspace supplies the default panes, folder tree and Places. The
    // stored toggles are applied afterwards, so a chosen layout survives a
    // restart while a missing or unreadable value keeps the workspace's own.
    m_restoringSession = true;
    applyWorkspace(loadWorkspace());
    m_restoringSession = false;

    switchTab(qBound(0, session.current, int(m_tabs.size()) - 1));
    restoreViewToggles();

    const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
}

void MainWindow::saveSession()
{
    persistWorkspace();

    SessionStore::Session session;
    session.tabs.reserve(m_tabs.size());
    for (const Tab &tab : m_tabs) {
        SessionStore::Tab saved;
        if (tab.source) {
            saved.source = VfsUri::redactCredentials(tab.source->uri());
            saved.sourceFilter = tab.source->filterText();
            saved.sourceSelection = tab.source->selection();
            saved.sourceScroll = tab.source->view()->verticalScrollBar()
                ? tab.source->view()->verticalScrollBar()->value() : 0;
        }
        if (tab.dest) {
            saved.dest = VfsUri::redactCredentials(tab.dest->uri());
            saved.destFilter = tab.dest->filterText();
            saved.destSelection = tab.dest->selection();
            saved.destScroll = tab.dest->view()->verticalScrollBar()
                ? tab.dest->view()->verticalScrollBar()->value() : 0;
        }
        saved.destActive = tab.active == tab.dest;
        session.tabs.append(saved);
    }
    session.current = m_tabWidget ? m_tabWidget->currentIndex() : 0;

    // Persist through the validated, atomic writer so a crash or tampered
    // settings file cannot leave a half-written configuration behind.
    QMap<QString, QVariant> updates;
    updates.insert(QStringLiteral("session/tabs"), SessionStore::serialize(session));
    // Keep the active pair in the older keys, so a rollback to the previous
    // build still opens the folder the user was working in.
    updates.insert(QStringLiteral("startup/source"),
                   VfsUri::redactCredentials(m_source->uri()));
    updates.insert(QStringLiteral("startup/dest"),
                   VfsUri::redactCredentials(m_dest->uri()));
    updates.insert(QStringLiteral("view/showHidden"), m_source->model()->showHidden());
    updates.insert(QStringLiteral("view/folderSizes"),
                   m_source->model()->folderSizesEnabled());
    // The view toggles also round-trip on a clean exit, so a path that showed
    // or hid a pane without persisting it is still remembered.
    if (m_placesBox)
        updates.insert(QStringLiteral("view/places"), !m_placesBox->isHidden());
    if (m_folderTreeDock)
        updates.insert(QStringLiteral("view/folderTree"), !m_folderTreeDock->isHidden());
    if (m_shelfDock)
        updates.insert(QStringLiteral("view/shelf"), !m_shelfDock->isHidden());
    if (m_operationsDock)
        updates.insert(QStringLiteral("view/operations"), !m_operationsDock->isHidden());
    if (m_shellDock)
        updates.insert(QStringLiteral("view/shell"), !m_shellDock->isHidden());
    updates.insert(QStringLiteral("view/sortColumn"), m_source->sortColumn());
    updates.insert(QStringLiteral("view/sortOrder"),
                   SortState::orderName(m_source->sortOrder()));
    updates.insert(QStringLiteral("window/geometry"), saveGeometry());

    QString error;
    QSettings settings;
    if (!SettingsSafety::updateSettings(settings.fileName(), updates, &error))
        qWarning("Listista: could not save settings: %s", qPrintable(error));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_operationsRefreshTimer)
        m_operationsRefreshTimer->stop();
    saveSession();
    QMainWindow::closeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_shelfList
        || (m_shelfList && watched == m_shelfList->viewport())) {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto *drag = static_cast<QDragMoveEvent *>(event);
            const QMimeData *mime = drag->mimeData();
            if (mime && (mime->hasUrls()
                         || mime->hasFormat(QStringLiteral("application/x-lister-items")))) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::Drop) {
            auto *drop = static_cast<QDropEvent *>(event);
            const QList<Shelf::Entry> entries = Shelf::entriesFromMimeData(drop->mimeData());
            for (const Shelf::Entry &entry : entries)
                m_shelf.addUnique(entry);
            if (!entries.isEmpty()) {
                refreshShelfView();
                if (!m_shelfDock->isVisible())
                    m_shelfDock->show();
                statusBar()->showMessage(
                    tr("Shelf holds %1 entries.").arg(m_shelf.count()), 3000);
                drop->acceptProposedAction();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::openPreferences()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Preferences"));
    dialog.resize(720, 620);

    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Keys are global, except inside text fields. "
                                   "Clear a key to disable it."),
                                 &dialog));

    // The function keys are a preset, not the default: a person who wants the
    // Commander keyset turns it on here, and every one of those commands keeps
    // its plain key in the table below either way.
    const QSettings initial;
    auto *commander = new QCheckBox(
        tr("Function keys work too (Commander keyset)"), &dialog);
    commander->setObjectName(QStringLiteral("commanderKeys"));
    commander->setChecked(initial.value(QStringLiteral("keys/commander"), false).toBool());
    layout->addWidget(commander);
    // The keys are spelled out on a wrapped line instead of on the checkbox:
    // one long checkbox label would widen the dialog or be cut off, and a
    // wrapped label always fits the 720-pixel dialog.
    auto *commanderHelp = new QLabel(
        tr("Adds F3 view, F4 edit, F5 copy, F6 move, F7 new folder and F8 "
           "delete alongside the normal shortcuts, so both work. Off by "
           "default; a key you rebind yourself still wins."),
        &dialog);
    commanderHelp->setObjectName(QStringLiteral("commanderKeysHelp"));
    commanderHelp->setWordWrap(true);
    commanderHelp->setContentsMargins(22, 0, 0, 0);
    layout->addWidget(commanderHelp);

    // Recursive folder sizes cost a background walk of every folder. They are
    // on by default and can be turned off, or capped by the worker limits, so a
    // very large folder stays quick to browse.
    auto *folderSizes = new QCheckBox(
        tr("Show recursive folder sizes in the Size column"), &dialog);
    folderSizes->setObjectName(QStringLiteral("folderSizes"));
    folderSizes->setChecked(initial.value(QStringLiteral("view/folderSizes"), true).toBool());
    layout->addWidget(folderSizes);
    auto *folderSizesHelp = new QLabel(
        tr("Counts the bytes inside each folder in the background. Very large "
           "trees stop at a fixed work limit, so browsing stays fast."),
        &dialog);
    folderSizesHelp->setObjectName(QStringLiteral("folderSizesHelp"));
    folderSizesHelp->setWordWrap(true);
    folderSizesHelp->setContentsMargins(22, 0, 0, 0);
    layout->addWidget(folderSizesHelp);

    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({tr("Command"), tr("Category"), tr("Key")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->verticalHeader()->hide();
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);

    CommandRegistry &registry = CommandRegistry::instance();
    QVector<QKeySequenceEdit *> editors;
    QStringList original;
    for (const Command &command : registry.all()) {
        const int row = table->rowCount();
        table->insertRow(row);
        table->setItem(row, 0, new QTableWidgetItem(command.title));
        table->setItem(row, 1, new QTableWidgetItem(command.category));
        const QString current = registry.shortcutsFor(command.id).value(0);
        auto *editor = new QKeySequenceEdit(table);
        editor->setKeySequence(QKeySequence(current));
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        editor->setMaximumSequenceLength(1);
#endif
        table->setCellWidget(row, 2, editor);
        editors.append(editor);
        original.append(current);
    }
    // The Key column has to fit a key-sequence editor rather than just the
    // word "Key": the editors are cell widgets, and a ResizeToContents header
    // measures only the header text, so "Press shortcut" and long key names
    // were cut off at the column's right edge.
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    // An empty editor shows "Press shortcut", which is wider than its own
    // size hint, so measure that text too; 140 is the floor.
    int keyWidth = 140;
    const int placeholderWidth =
        table->fontMetrics().horizontalAdvance(tr("Press shortcut")) + 40;
    keyWidth = qMax(keyWidth, placeholderWidth);
    if (!editors.isEmpty())
        keyWidth = qMax(keyWidth, editors.first()->sizeHint().width() + 16);
    table->setColumnWidth(2, keyWidth);
    layout->addWidget(table, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
        return;

    QMap<QString, QVariant> updates;
    const bool commanderWasOn = initial.value(QStringLiteral("keys/commander"), false).toBool();
    if (commander->isChecked() != commanderWasOn)
        updates.insert(QStringLiteral("keys/commander"), commander->isChecked());
    const bool folderSizesWasOn =
        initial.value(QStringLiteral("view/folderSizes"), true).toBool();
    if (folderSizes->isChecked() != folderSizesWasOn)
        updates.insert(QStringLiteral("view/folderSizes"), folderSizes->isChecked());
    for (int row = 0; row < editors.size(); ++row) {
        const QString id = registry.all().value(row).id;
        const QString updated = editors.value(row)->keySequence().toString(QKeySequence::PortableText);
        if (updated == original.value(row))
            continue;
        updates.insert(QStringLiteral("keymap/") + id, updated);
    }

    if (!updates.isEmpty()) {
        QSettings settings;
        QString error;
        if (!SettingsSafety::updateSettings(settings.fileName(), updates, &error)) {
            QMessageBox::warning(this, tr("Preferences"),
                                 tr("The settings were not saved. %1").arg(error));
            return;
        }
    }

    // Apply the folder-size choice to every open panel at once.
    for (const Tab &tab : m_tabs) {
        if (tab.source)
            tab.source->setFolderSizesEnabled(folderSizes->isChecked());
        if (tab.dest)
            tab.dest->setFolderSizesEnabled(folderSizes->isChecked());
    }

    loadBindings();
    // The menu bar and the button bank read the key text when they are built:
    // rebuild both so a new key shows up at once instead of after a restart.
    buildMenus();
    buildButtonBank();
    statusBar()->showMessage(tr("Preferences updated."), 3000);
}

void MainWindow::loadBindings()
{
    CommandRegistry &registry = CommandRegistry::instance();
    registry.clearBindings();
    qDeleteAll(m_globalShortcuts);
    m_globalShortcuts.clear();

    // No function keys by default: on a laptop they are volume, brightness
    // and media, and on a desktop they are simply out of reach. Every default
    // sits under the left hand instead. The Commander keyset below is the
    // opt-in way back for the people who want function keys.
    const QVector<QPair<QString, QString>> defaults = {
        {QStringLiteral("lister.open"), QStringLiteral("Return")},
        {QStringLiteral("lister.parent"), QStringLiteral("Backspace")},
        {QStringLiteral("lister.parent"), QStringLiteral("Alt+Up")},
        {QStringLiteral("lister.home"), QStringLiteral("Ctrl+H")},
        {QStringLiteral("lister.refresh"), QStringLiteral("Ctrl+R")},
        {QStringLiteral("lister.focusPath"), QStringLiteral("Ctrl+L")},
        {QStringLiteral("lister.historyBack"), QStringLiteral("Alt+Left")},
        {QStringLiteral("lister.historyForward"), QStringLiteral("Alt+Right")},
        {QStringLiteral("lister.toggleHidden"), QStringLiteral("Ctrl+Shift+H")},
        {QStringLiteral("view.icons"), QStringLiteral("Ctrl+I")},
        {QStringLiteral("view.filter"), QStringLiteral("Ctrl+F")},
        {QStringLiteral("tools.terminal"), QStringLiteral("Ctrl+T")},
        {QStringLiteral("tools.find"), QStringLiteral("Ctrl+Shift+F")},
        {QStringLiteral("go.recentFiles"), QStringLiteral("Ctrl+Shift+O")},
        {QStringLiteral("bookmark.add"), QStringLiteral("Ctrl+D")},
        {QStringLiteral("selection.all"), QStringLiteral("Ctrl+A")},
        {QStringLiteral("selection.none"), QStringLiteral("Ctrl+Shift+A")},
        {QStringLiteral("selection.invert"), QStringLiteral("Ctrl+Shift+I")},
        {QStringLiteral("selection.toggle"), QStringLiteral("Space")},
        {QStringLiteral("file.copy"), QStringLiteral("Alt+C")},
        {QStringLiteral("file.move"), QStringLiteral("Alt+M")},
        {QStringLiteral("file.mkdir"), QStringLiteral("Ctrl+Shift+N")},
        {QStringLiteral("file.rename"), QStringLiteral("Alt+R")},
        {QStringLiteral("file.trash"), QStringLiteral("Delete")},
        {QStringLiteral("file.properties"), QStringLiteral("Alt+Enter")},
        {QStringLiteral("file.view"), QStringLiteral("Alt+V")},
        {QStringLiteral("file.edit"), QStringLiteral("Alt+E")},
        {QStringLiteral("file.clipboardCopy"), QStringLiteral("Ctrl+C")},
        {QStringLiteral("file.clipboardCut"), QStringLiteral("Ctrl+X")},
        {QStringLiteral("file.clipboardPaste"), QStringLiteral("Ctrl+V")},
        {QStringLiteral("file.copyPath"), QStringLiteral("Ctrl+Shift+C")},
        {QStringLiteral("panel.next"), QStringLiteral("Tab")},
        {QStringLiteral("edit.undo"), QStringLiteral("Ctrl+Z")},
        {QStringLiteral("edit.redo"), QStringLiteral("Ctrl+Shift+Z")},
        {QStringLiteral("edit.redo"), QStringLiteral("Ctrl+Y")},
        {QStringLiteral("app.palette"), QStringLiteral("Ctrl+K")},
        {QStringLiteral("app.preferences"), QStringLiteral("Ctrl+,")},
        {QStringLiteral("help.shortcuts"), QStringLiteral("Ctrl+Shift+K")},
        {QStringLiteral("view.togglePlaces"), QStringLiteral("Alt+P")},
        {QStringLiteral("app.quit"), QStringLiteral("Ctrl+Q")},
    };

    QHash<QString, QStringList> byCommand;
    for (const auto &binding : defaults)
        byCommand[binding.first].append(binding.second);

    // User overrides from the config file: keymap/<command id> = sequence.
    // An empty value means “this command has no key”, which is how a default
    // can be removed without losing it from the built-in set.
    const QSettings settings;
    QHash<QString, QString> overrides;
    // Listi 0.31.1 renamed the workspace commands. Carry a keymap written by
    // the previous build over to the new ids instead of dropping the binding.
    static const QHash<QString, QString> legacyWorkspaceCommands = {
        {QStringLiteral("view.simple"), QStringLiteral("view.einn")},
        {QStringLiteral("view.explorer"), QStringLiteral("view.askr")},
        {QStringLiteral("view.commander"), QStringLiteral("view.tviskipt")},
        {QStringLiteral("view.workbench"), QStringLiteral("view.smidja")},
    };
    QHash<QString, QString> keymap;
    for (const QString &key : settings.allKeys()) {
        if (key.startsWith(QStringLiteral("keymap/")))
            keymap.insert(key.mid(7), settings.value(key).toString());
    }
    // First the ids the current build knows, then the old workspace aliases.
    // Relying on the order of allKeys() made the old id win whenever the file
    // listed it after the new one, which is the sorted order of the INI file.
    for (auto it = keymap.constBegin(); it != keymap.constEnd(); ++it) {
        if (legacyWorkspaceCommands.contains(it.key()))
            continue;
        overrides.insert(it.key(), it.value());
    }
    for (auto it = keymap.constBegin(); it != keymap.constEnd(); ++it) {
        const QString target = legacyWorkspaceCommands.value(it.key(), it.key());
        if (target == it.key() || overrides.contains(target))
            continue;
        overrides.insert(target, it.value());
    }

    for (const Command &command : registry.all()) {
        QStringList sequences;
        if (overrides.contains(command.id)) {
            const QString override = overrides.value(command.id);
            if (!override.isEmpty())
                sequences = {override};
        } else {
            sequences = byCommand.value(command.id);
        }
        for (const QString &sequence : sequences)
            registry.bind(QKeySequence(sequence), command.id);
    }

    // The Commander keyset is opt-in: it adds F3–F8 next to the plain combos
    // above instead of replacing them, so a person who wants the function keys
    // from Norton/Midnight Commander keeps the default keys too. A key the
    // person chose themselves, for this command or for another one, always
    // wins over the preset.
    static const QVector<QPair<QString, QString>> commanderKeys = {
        {QStringLiteral("file.view"), QStringLiteral("F3")},
        {QStringLiteral("file.edit"), QStringLiteral("F4")},
        {QStringLiteral("file.copy"), QStringLiteral("F5")},
        {QStringLiteral("file.move"), QStringLiteral("F6")},
        {QStringLiteral("file.mkdir"), QStringLiteral("F7")},
        {QStringLiteral("file.trash"), QStringLiteral("F8")},
    };
    if (settings.value(QStringLiteral("keys/commander"), false).toBool()) {
        for (const auto &binding : commanderKeys) {
            if (overrides.contains(binding.first))
                continue;
            if (!registry.commandFor(QKeySequence(binding.second)).isEmpty())
                continue;
            registry.bind(QKeySequence(binding.second), binding.first);
        }
    }

    // Tab is not a window-wide shortcut: a QShortcut with WindowShortcut is
    // handled before the focused widget, so one for Tab swallowed Tab in every
    // path bar, filter bar and other text field and did nothing there. A file
    // list routes Tab through the registry itself, so it still switches panes.

    // Global shortcuts: every binding works even when a panel does not have
    // focus, but never steal keys from a text field.
    // Keys that belong to text editing or to the lister itself are left alone:
    // a window-wide shortcut would swallow them before the focused line edit
    // ever saw them. They still work whenever a lister has focus.
    static const QStringList textOwned = {
        QStringLiteral("Tab"),        QStringLiteral("Return"),
        QStringLiteral("Enter"),      QStringLiteral("Backspace"),
        QStringLiteral("Delete"),     QStringLiteral("Space"),
        QStringLiteral("Ctrl+C"),     QStringLiteral("Ctrl+X"),
        QStringLiteral("Ctrl+V"),     QStringLiteral("Ctrl+H"),
        QStringLiteral("Ctrl+L"),     QStringLiteral("Ctrl+A"),
        QStringLiteral("Alt+Left"),
        QStringLiteral("Alt+Right"),  QStringLiteral("Alt+Up"),
    };

    for (const Command &command : CommandRegistry::instance().all()) {
        for (const QString &sequence : CommandRegistry::instance().shortcutsFor(command.id)) {
            if (textOwned.contains(sequence))
                continue;
            auto *shortcut = new QShortcut(QKeySequence(sequence), this);
            shortcut->setContext(Qt::WindowShortcut);
            m_globalShortcuts.append(shortcut);
            connect(shortcut, &QShortcut::activated, this, [this, id = command.id]() {
                if (qobject_cast<QLineEdit *>(QApplication::focusWidget())
                    || qobject_cast<QTextEdit *>(QApplication::focusWidget())
                    || qobject_cast<QPlainTextEdit *>(QApplication::focusWidget()))
                    return;
                CommandContext context;
                context.sourcePath = m_source->uri();
                context.destPath = m_dest->uri();
                context.selection = activePanel()->selection();
                CommandRegistry::instance().run(id, context);
            });
        }
    }
}

void MainWindow::buildButtonBank()
{
    // Rebuilding the bank must replace it; adding a toolbar each time would
    // leave the previous one (with its old shortcuts) on screen.
    if (m_toolbar)
        delete m_toolbar;
    m_toolbar = addToolBar(tr("Buttons"));
    m_toolbar->setObjectName(QStringLiteral("buttonBank"));
    m_toolbar->setMovable(false);
    m_toolbar->setFloatable(false);
    m_toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toolbar->setIconSize(QSize(18, 18));

    CommandRegistry &registry = CommandRegistry::instance();

    // The bank is configuration, not code: first run writes the default so it
    // can be edited, and "-" inserts a separator.
    QStringList defaultBank;
    for (const char *id : kButtonBank)
        defaultBank.append(QString::fromLatin1(id));

    QSettings settings;
    QStringList bank = settings.value(QStringLiteral("ui/buttons")).toStringList();
    if (bank.isEmpty()) {
        bank = defaultBank;
        // Persist the default through the validated writer: an unreadable
        // settings file is never replaced to write the first-run button bank.
        QMap<QString, QVariant> updates;
        updates.insert(QStringLiteral("ui/buttons"), bank);
        QString error;
        if (!SettingsSafety::updateSettings(settings.fileName(), updates, &error))
            qWarning("Listista: could not save the button bank: %s", qPrintable(error));
    }

    for (const QString &commandId : bank) {
        if (commandId == QLatin1String("-")) {
            m_toolbar->addSeparator();
            continue;
        }

        const Command *command = registry.find(commandId);
        if (!command)
            continue;

        auto *button = new QToolButton(m_toolbar);
        button->setObjectName(commandId);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(16, 16));

        const QString shortcut = registry.shortcutFor(commandId);
        button->setToolTip(shortcut.isEmpty()
                               ? command->title
                               : QStringLiteral("%1 (%2)").arg(command->title, shortcut));

        // Directory Opus keeps its actions readable: icon plus a word, never an
        // unlabelled glyph. Without an icon theme the word still stands alone.
        button->setText(command->title);
        button->setAccessibleName(command->title);
        const QIcon icon = iconForCommand(commandId);
        if (!icon.isNull()) {
            button->setIcon(icon);
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        } else {
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        }
        connect(button, &QToolButton::clicked, this, [this, commandId]() {
            CommandContext context;
            context.sourcePath = m_source->uri();
            context.destPath = m_dest->uri();
            context.selection = activePanel()->selection();
            CommandRegistry::instance().run(commandId, context);
        });
        m_toolbar->addWidget(button);
    }
}
