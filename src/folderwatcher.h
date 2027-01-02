#pragma once

#include <QObject>
#include <QString>

class QFileSystemWatcher;
class QTimer;

// Watches one local folder and reports when its contents may have changed,
// including a change anywhere below it: a file made, written, renamed or
// removed in a subfolder several levels down counts, and so does a subfolder
// made or renamed after watching started.
//
// Notifications are coalesced into a single signal so a copy or extraction that
// creates many entries causes one reload, not one per file.
class FolderWatcher : public QObject
{
    Q_OBJECT

public:
    explicit FolderWatcher(QObject *parent = nullptr);
    ~FolderWatcher() override;

    // Watches `folder`, or stops watching when it is empty or not a folder.
    // Asking for the same path again after `watchLost` starts a new watch.
    void setFolder(const QString &folder);
    QString folder() const { return m_folder; }

    // While paused, changes are not reported and a pending report is dropped.
    // The window pauses its panels while a task runs, because the task's own
    // writes would otherwise rescan the folder again and again, and it
    // refreshes the panels when the task ends. The watch itself stays open.
    void setPaused(bool paused);
    bool isPaused() const { return m_paused; }

signals:
    void folderChanged(const QString &folder);

    // The folder can no longer be watched: it was deleted or renamed, or the
    // system refused the handle. `folderChanged` is sent first, so a view that
    // still shows the old path shows that it is gone.
    void watchLost(const QString &folder);

private:
    void removeWatch();
    void notifyLoss();
    void noteChange();

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_timer = nullptr;
    QString m_folder;
    bool m_paused = false;
    // The watcher of the whole tree below the folder: the handle form on
    // Windows for every folder, inotify on Linux, a watched folder (and on
    // FreeBSD and OpenBSD a watched file) per entry on macOS, FreeBSD and
    // OpenBSD. Null when Qt's own watcher is in use.
    class QObject *m_platformWatch = nullptr;
    bool m_watchLost = false;
};
