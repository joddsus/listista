#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <QVector>

#include <QDockWidget>
#include <QTabWidget>

#include <functional>
#include <memory>

#include "entry.h"
#include "fileops.h"
#include "golocations.h"
#include "filetask.h"
#include "jobreport.h"
#include "layoutstore.h"
#include "shelf.h"
#include "undostack.h"

// The four Listista workspaces, inherited from Listi and kept in the same
// numeric order as the upstream settings so existing configurations keep their
// meaning.
enum class Workspace
{
    Tviskipt = 0,
    Einn = 1,
    Askr = 2,
    Smidja = 3,
};

class OperationDialog;
class Panel;
class QAction;
class ShellWidget;
class QStackedWidget;
class QMenu;
class QListWidget;
class QTreeView;
class QFileSystemModel;
class QDockWidget;
class QToolBar;
class QShortcut;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(const QString &startPath, QWidget *parent = nullptr);

    Panel *sourcePanel() const { return m_source; }
    Panel *destPanel() const { return m_dest; }
    Panel *activePanel() const { return m_active; }
    Panel *inactivePanel() const;

    void setActivePanel(Panel *panel);

    // Builds one of the two context menus. Separate from showing it so the menu
    // can be inspected (and the switch row tested) without a running popup.
    QMenu *createContextMenu(Panel *panel, bool fileMenu);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void registerCommands();
    void loadBindings();
    void buildButtonBank();
    void buildMenus();
    void buildPlaces();
    void showWelcome();
    void showAbout();
    void togglePlaces();
    void togglePreview();
    void refreshShelfView();
    void refreshOperationsView();
    void syncShellToActivePanel();
    ShellWidget *shellPage(Panel *panel);
    void removeShellPage(Panel *panel);
    void scheduleOperationsRefresh();
    void cancelJob(const QString &id);
    void registerExternalTools();
    void applyWorkspace(Workspace workspace);
    void updatePanelVisibility();
    bool singlePaneWorkspace() const;
    Workspace loadWorkspace() const;
    void persistWorkspace();
    void wirePanel(Panel *panel);
    // fileMenu picks which of the two context menus opens; the other one is one
    // click away through the switch row at the top.
    void showContextMenu(Panel *panel, const QPoint &globalPos, bool fileMenu);
    void restoreSession(const QString &startPath);
    void saveSession();
    // The view toggles (Places, folder tree, docks) are remembered like the
    // tabs: a chosen layout survives, a missing value falls back to the
    // workspace's own.
    void restoreViewToggles();
    void persistViewToggle(const QString &key, bool visible);

    // What a menu command needs from its pane before it can act, and
    // whether a pane toggle is currently on. The menu builders ask these
    // so an action is greyed out or checked like the command it triggers.
    enum class ActionRequirement { None, Rows, Selection };
    static ActionRequirement requirementFor(const QString &commandId);
    static bool commandIsToggle(const QString &commandId);
    bool commandIsOn(const QString &commandId, Panel *panel) const;
    void applyActionState(QAction *action, Panel *panel);
    void refreshMenuState(QMenu *menu);

    void navigateInto(Panel *panel);
    // Sorting is a panel-wide choice: the commands set it for both visible
    // panels, while the Details header can still leave the two sides different.
    void applySort(int column, Qt::SortOrder order);
    void applySortOrder(Qt::SortOrder order);
    void refreshBoth();
    // A Go destination: refuse honestly when the platform has none or when the
    // panel is already there, instead of reloading and adding history.
    void goToTarget(const GoLocations::Target &target, const QString &title);
    void newTab(const QString &sourceUri = QString());
    void updateTabTitle(int index);
    void closeTab(int index);
    void switchTab(int index);
    void viewFiles(bool edit);
    void findFiles();
    // Files under the home folder that changed in the last days, newest first,
    // with Open and Show in folder. The list is generated on demand; nothing
    // is remembered between runs.
    void recentlyModified();
    void compareFolders();
    void openPreferences();
    void clipboardCopy(bool cut);
    void clipboardPaste();
    void copyToOtherPanel(bool moveFiles);
    // Copies or moves entries whose names have no QString form into a local
    // folder, on the task worker, with the byte copy and its verified digest.
    // The copy command and the clipboard paste both call exactly this, so the
    // two cannot drift apart. `doneText` takes the item count in `%1`.
    void startRawTransfer(const QVector<Entry> &entries, const QByteArray &sourceDir,
                          const QByteArray &targetDir, bool moveFiles, const QString &title,
                          const QString &doneText);
    // True, with the reason in the status line, when the selection holds a
    // name that has no QString form and this command cannot take its bytes.
    bool refuseRawSelection(const QString &operation);
    // The two sides of the pre-transfer check: a dry run reports the whole
    // plan, while the destination check reports only the problems.
    void previewTransfer(bool reportPlan);
    void showTransferPlan(const QVector<FileOps::PlanItem> &plan, bool reportPlan,
                          Destination::Filesystem filesystem, bool moveFiles);
    void runTransfer(const QVector<FileOps::CopyItem> &items, const QString &targetUri,
                     bool moveFiles);
    bool startTask(const QString &title, const FileTask::Job &job,
                   const QString &jobId = QString(),
                   const std::function<void(const TaskOutcome &)> &onDone = {});
    void startNextTask();
    void taskFinished(const TaskOutcome &outcome);
    // Pauses every panel's folder watcher while a task runs, so the task's own
    // writes do not set off a full rescan of the folder it is changing. The
    // panels are refreshed when the task ends.
    void setWatchersPaused(bool paused);
    // The pane of a panel needs a file read from an archive or a server. It
    // runs on its own task, apart from the transfer queue, so a cursor that
    // keeps moving never waits behind a copy and a copy never waits behind a
    // preview. One preview runs at a time; the next position cancels the old.
    void startPreviewFetch(Panel *panel, const QString &uri, const QString &name,
                           int generation, const QSize &paneSize);
    void cancelPreviewFetch(Panel *panel);
    int resolveConflict(const QString &source, const QString &target, int *mode = nullptr);
    // The same question as a callback a task worker can call. It is built on
    // the window's own thread and holds a guard, so a window closed while the
    // copy runs is never called into after it is gone.
    std::function<int(const QString &, const QString &)>
    workerConflict(const std::shared_ptr<int> &mode);
    bool undoLast(QString *error = nullptr);
    // Repeats the operation at the top of the redo branch. Uploads and moves
    // between archives/servers go through redoLast's worker path in edit.redo.
    bool redoLast(QString *error = nullptr);
    // Browses and restores entries the recovery bin still holds, including
    // those deleted before a restart (their records live next to the data).
    void showRecoveryBin();
    // The undo body, split out so the journal entry can be put back when it
    // cannot be reversed.
    bool applyUndo(const UndoStack::Entry &entry, QString *error);

    Panel *m_source = nullptr;
    Panel *m_dest = nullptr;
    Panel *m_active = nullptr;
    QToolBar *m_toolbar = nullptr;
    QWidget *m_placesBox = nullptr;
    // The preview under each panel, in every workspace. ranger and lf show
    // one by default; this is remembered across runs.
    bool m_previewVisible = true;
    QListWidget *m_places = nullptr;
    QDockWidget *m_folderTreeDock = nullptr;
    QTreeView *m_folderTree = nullptr;
    QFileSystemModel *m_folderTreeModel = nullptr;
    QDockWidget *m_shelfDock = nullptr;
    QListWidget *m_shelfList = nullptr;
    QDockWidget *m_operationsDock = nullptr;
    QListWidget *m_operationsList = nullptr;
    QDockWidget *m_shellDock = nullptr;
    QStackedWidget *m_shellStack = nullptr;
    QHash<Panel *, ShellWidget *> m_shellPages;
    QTimer *m_operationsRefreshTimer = nullptr;

    struct Tab {
        Panel *source = nullptr;
        Panel *dest = nullptr;
        QWidget *page = nullptr;
        // Which side was active when this tab was last used. Returning to a
        // tab must not silently point commands at its left panel.
        Panel *active = nullptr;
    };
    QVector<Tab> m_tabs;
    QTabWidget *m_tabWidget = nullptr;

    struct PendingTask
    {
        QString title;
        FileTask::Job job;
        QString jobId;
        std::function<void(const TaskOutcome &)> onDone;
    };

    FileTask *m_task = nullptr;
    QQueue<PendingTask> m_pendingTasks;
    std::function<void(const TaskOutcome &)> m_currentCompletion;
    Workspace m_workspace = Workspace::Tviskipt;
    // While a session is restored, applying the workspace's defaults must not
    // overwrite the toggles the session is about to restore.
    bool m_restoringSession = false;
    QVector<QShortcut *> m_globalShortcuts;
    QPointer<OperationDialog> m_operation;
    QPointer<FileTask> m_previewTask;
    QPointer<OperationDialog> m_previewDialog;
    Panel *m_previewPanel = nullptr;
    // Identifies files this window put on the clipboard as a cut, so a copy
    // made in another application is never turned into a move.
    QString m_cutToken;

    JobReport::Store m_jobReports;
    Shelf::Store m_shelf;
    UndoStack::Stack m_undoStack;
    QString m_currentJobId;
    int m_lastJobSkipped = 0;
};
