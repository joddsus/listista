#include "folderwatcher.h"

#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>

#if defined(Q_OS_WIN)
#include <QByteArray>
#include <QWinEventNotifier>

#include "winpath.h"

namespace {

// A folder watched through a handle opened in the extended-length form. Qt's
// own watcher calls FindFirstChangeNotification with the plain path, which
// stops at MAX_PATH, so a folder deeper than that would never report a change.
// This one opens the folder with CreateFileW("\\\\?\\...") and asks
// ReadDirectoryChangesW to signal an event, which the event loop waits on.
class DeepFolderWatch : public QObject
{
public:
    explicit DeepFolderWatch(QObject *parent) : QObject(parent) {}
    ~DeepFolderWatch() override { stop(); }

    std::function<void()> onChange;

    bool start(const QString &folder)
    {
        stop();
        const QString path = WinPath::extended(folder);
        m_directory = ::CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (m_directory == INVALID_HANDLE_VALUE)
            return false;

        // An auto-reset event: the wait clears it, so a change is never missed.
        m_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_event) {
            stop();
            return false;
        }

        m_notifier = new QWinEventNotifier(m_event, this);
        QObject::connect(m_notifier, &QWinEventNotifier::activated, this, [this]() {
            DWORD transferred = 0;
            ::GetOverlappedResult(m_directory, &m_overlapped, &transferred, FALSE);
            // Ask for the next change before reporting this one, so a change
            // made while the folder is reloaded is not lost.
            arm();
            if (onChange)
                onChange();
        });

        return arm();
    }

    void stop()
    {
        if (m_notifier) {
            m_notifier->setEnabled(false);
            delete m_notifier;
            m_notifier = nullptr;
        }
        if (m_directory != INVALID_HANDLE_VALUE) {
            ::CancelIoEx(m_directory, &m_overlapped);
            ::CloseHandle(m_directory);
            m_directory = INVALID_HANDLE_VALUE;
        }
        if (m_event) {
            ::CloseHandle(m_event);
            m_event = nullptr;
        }
    }

private:
    bool arm()
    {
        ::ZeroMemory(&m_overlapped, sizeof(m_overlapped));
        m_overlapped.hEvent = m_event;
        const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
            | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE
            | FILE_NOTIFY_CHANGE_LAST_WRITE;
        return ::ReadDirectoryChangesW(m_directory, m_buffer.data(), DWORD(m_buffer.size()),
                                       FALSE, filter, nullptr, &m_overlapped, nullptr)
            != FALSE;
    }

    HANDLE m_directory = INVALID_HANDLE_VALUE;
    HANDLE m_event = nullptr;
    QWinEventNotifier *m_notifier = nullptr;
    OVERLAPPED m_overlapped{};
    QByteArray m_buffer = QByteArray(4096, 0);
};

} // namespace
#endif

FolderWatcher::FolderWatcher(QObject *parent)
    : QObject(parent)
    , m_watcher(new QFileSystemWatcher(this))
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    m_timer->setInterval(250);

    connect(m_timer, &QTimer::timeout, this, [this]() {
        if (!m_folder.isEmpty())
            emit folderChanged(m_folder);
    });
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString &) { m_timer->start(); });
}

void FolderWatcher::setFolder(const QString &folder)
{
    if (folder == m_folder)
        return;

    if (!m_folder.isEmpty()) {
        m_watcher->removePath(m_folder);
#if defined(Q_OS_WIN)
        delete m_deepWatch;
        m_deepWatch = nullptr;
#endif
    }
    m_folder = folder;
    m_timer->stop();

    if (m_folder.isEmpty() || !QFileInfo(m_folder).isDir())
        return;

#if defined(Q_OS_WIN)
    // A deep folder needs the handle form above; an ordinary one keeps Qt's
    // watcher, which is cheaper and already tested.
    if (WinPath::needsExtended(m_folder)) {
        auto *watch = new DeepFolderWatch(this);
        watch->onChange = [this]() { m_timer->start(); };
        if (watch->start(m_folder)) {
            m_deepWatch = watch;
            return;
        }
        delete watch;
    }
#endif

    m_watcher->addPath(m_folder);
}
