#include "folderwatcher.h"

#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>

#if defined(Q_OS_WIN)
#include <QByteArray>
#include <QWinEventNotifier>

#include <functional>

#include "winpath.h"

namespace {

// A folder watched through a handle opened in the extended-length form. Qt's
// own watcher calls FindFirstChangeNotification with the plain path, which
// stops at MAX_PATH, so a folder deeper than that would never report a change.
// This one opens the folder with CreateFileW("\\\\?\\..."), asks
// ReadDirectoryChangesW for changes anywhere under it, and waits on the event
// that call signals.
class DeepFolderWatch : public QObject
{
public:
    explicit DeepFolderWatch(QObject *parent) : QObject(parent)
    {
        // ReadDirectoryChangesW reports what happens inside a folder, not the
        // folder's own name, so a folder that is renamed or deleted produces no
        // notification by itself. The path is checked on every notification and
        // once a second besides, and the caller is told once when it is gone.
        m_check = new QTimer(this);
        m_check->setInterval(1000);
        QObject::connect(m_check, &QTimer::timeout, this, [this]() { confirmPath(); });
    }

    ~DeepFolderWatch() override { stop(); }

    // Called for a change in the folder or anywhere below it.
    std::function<void()> onChange;
    // Called once when the folder can no longer be watched. The handle is
    // already closed by then, so the caller may delete or rename it.
    std::function<void()> onLost;

    bool start(const QString &folder)
    {
        stop();
        m_folder = folder;
        m_lost = false;
        m_lossPosted = false;

        const QString path = WinPath::extended(folder);
        m_directory = ::CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (m_directory == INVALID_HANDLE_VALUE)
            return false;

        // An auto-reset event: the wait clears it, so a later change is never
        // swallowed by a signal that was still standing.
        m_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_event) {
            stop();
            return false;
        }

        m_notifier = new QWinEventNotifier(m_event, this);
        QObject::connect(m_notifier, &QWinEventNotifier::activated, this,
                         [this]() { handleNotification(); });
        m_notifier->setEnabled(true);

        if (!arm()) {
            stop();
            return false;
        }
        m_check->start();
        return true;
    }

    void stop()
    {
        m_check->stop();
        if (m_notifier) {
            m_notifier->setEnabled(false);
            delete m_notifier;
            m_notifier = nullptr;
        }
        if (m_directory != INVALID_HANDLE_VALUE) {
            if (m_armed) {
                ::CancelIoEx(m_directory, &m_overlapped);
                // CloseHandle alone does not promise that the kernel has stopped
                // writing into the buffer this read points at, so wait for the
                // cancelled read before the buffer and the handle are freed.
                DWORD transferred = 0;
                ::GetOverlappedResult(m_directory, &m_overlapped, &transferred, TRUE);
                m_armed = false;
            }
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
        if (m_directory == INVALID_HANDLE_VALUE || !m_event)
            return false;
        ::ZeroMemory(&m_overlapped, sizeof(m_overlapped));
        m_overlapped.hEvent = m_event;
        const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
            | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE
            | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
        // TRUE: the whole tree below the folder, not only its own entries, so a
        // change in a subfolder made after watching started is reported too.
        m_armed = ::ReadDirectoryChangesW(m_directory, m_buffer.data(), DWORD(m_buffer.size()),
                                          TRUE, filter, nullptr, &m_overlapped, nullptr)
            != FALSE;
        return m_armed;
    }

    void handleNotification()
    {
        if (!m_armed)
            return;
        m_armed = false;

        DWORD transferred = 0;
        if (!::GetOverlappedResult(m_directory, &m_overlapped, &transferred, FALSE)) {
            // The read failed, so no further change can be reported through it.
            // Say so instead of waiting for notifications that cannot come.
            reportLoss();
            return;
        }

        if (transferred == 0) {
            // The burst was larger than the buffer could describe: Windows
            // answers with an overflow (ERROR_NOTIFY_ENUM_DIR) and no names, so
            // the caller is told to reload and the buffer grows for next time.
            growBuffer();
        }

        if (!arm()) {
            reportLoss();
            return;
        }
        if (onChange)
            onChange();
        // The change may have been the folder being renamed or removed.
        confirmPath();
    }

    void confirmPath()
    {
        if (m_lost || m_lossPosted || m_folder.isEmpty())
            return;
        if (QFileInfo(m_folder).isDir())
            return;
        reportLoss();
    }

    void reportLoss()
    {
        if (m_lost || m_lossPosted)
            return;
        m_lossPosted = true;
        m_check->stop();
        // Deferred: a loss is usually found inside the notifier's own signal,
        // and the notifier must not be deleted while it is emitting.
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (m_lost)
                    return;
                m_lost = true;
                stop();
                if (onLost)
                    onLost();
            },
            Qt::QueuedConnection);
    }

    void growBuffer()
    {
        const int next = qMin(m_buffer.size() * 2, 1024 * 1024);
        if (next > m_buffer.size())
            m_buffer.resize(next);
    }

    QString m_folder;
    HANDLE m_directory = INVALID_HANDLE_VALUE;
    HANDLE m_event = nullptr;
    QWinEventNotifier *m_notifier = nullptr;
    QTimer *m_check = nullptr;
    OVERLAPPED m_overlapped{};
    QByteArray m_buffer = QByteArray(64 * 1024, 0);
    bool m_armed = false;
    bool m_lost = false;
    bool m_lossPosted = false;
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

FolderWatcher::~FolderWatcher() = default;

void FolderWatcher::setFolder(const QString &folder)
{
    // The same path asked for again after the watch was lost means "watch it
    // again", so that request must not be taken as no change.
    if (folder == m_folder && !m_watchLost)
        return;

    removeWatch();
    m_folder = folder;
    m_watchLost = false;
    m_timer->stop();

    if (m_folder.isEmpty() || !QFileInfo(m_folder).isDir())
        return;

#if defined(Q_OS_WIN)
    // A deep folder needs the handle form above; an ordinary one keeps Qt's
    // watcher, which is cheaper and already tested.
    if (WinPath::needsExtended(m_folder)) {
        auto *watch = new DeepFolderWatch(this);
        watch->onChange = [this]() { m_timer->start(); };
        watch->onLost = [this]() {
            if (m_folder.isEmpty())
                return;
            m_watchLost = true;
            // One reload lets a view that still shows the old path show that it
            // is gone, and the loss names itself so a caller can follow the
            // folder to its new name or drop it.
            emit folderChanged(m_folder);
            emit watchLost(m_folder);
        };
        if (watch->start(m_folder)) {
            m_deepWatch = watch;
            return;
        }
        delete watch;
    }
#endif

    m_watcher->addPath(m_folder);
}

void FolderWatcher::removeWatch()
{
    if (!m_folder.isEmpty())
        m_watcher->removePath(m_folder);
#if defined(Q_OS_WIN)
    delete m_deepWatch;
    m_deepWatch = nullptr;
#endif
}
