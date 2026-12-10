#pragma once

#include <QObject>
#include <QString>

class QFileSystemWatcher;
class QTimer;

// Watches one local folder and reports when its contents may have changed.
// Notifications are coalesced into a single signal so a copy or extraction
// that creates many entries causes one reload, not one per file.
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

signals:
    void folderChanged(const QString &folder);

    // The folder can no longer be watched: it was deleted or renamed, or the
    // system refused the handle. `folderChanged` is sent first, so a view that
    // still shows the old path shows that it is gone.
    void watchLost(const QString &folder);

private:
    void removeWatch();

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_timer = nullptr;
    QString m_folder;
    // A deep Windows folder is watched through a directory handle opened in the
    // extended-length form; Qt's watcher cannot reach it. Null everywhere else
    // and for an ordinary path.
    class QObject *m_deepWatch = nullptr;
    bool m_watchLost = false;
};
