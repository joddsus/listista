#include "folderwatcher.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QTimer>

#include <functional>

#if defined(Q_OS_WIN)
#include <QByteArray>
#include <QWinEventNotifier>

#include "winpath.h"
#elif defined(Q_OS_LINUX) && defined(__has_include)
#if __has_include(<sys/inotify.h>)
#define LISTISTA_INOTIFY 1
#endif
#endif

#if defined(LISTISTA_INOTIFY)
#include <QSocketNotifier>

#include <sys/inotify.h>
#include <unistd.h>

#include <cerrno>
#endif

// FreeBSD and OpenBSD use Qt's kqueue backend. It reports a write on the file's
// own vnode, not on the folder that holds it, so the files in each watched
// folder are watched as well.
#if defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
#define LISTISTA_KQUEUE_FILE_WATCH 1
#include <sys/resource.h>
#endif

#if defined(Q_OS_WIN)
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

#elif defined(LISTISTA_INOTIFY)

namespace {

// A folder watched with inotify: one watch per folder in the tree, one
// descriptor, one socket notifier. Qt's Linux watcher watches a single folder
// and asks only for its entry changes, so a change below it is never seen and a
// file written in place is not reported either; this one asks for both, for
// every folder under the watched one.
//
// The cost: one inotify watch per folder (a few hundred bytes in the kernel,
// one for each folder in the tree, capped below), one event read when something
// changes, and, only for a folder that changed, one directory listing to pick
// up folders made since the last look. Watching a folder costs one stat a
// second, so a deleted or renamed folder is still noticed when no event comes.
class InotifyFolderWatch : public QObject
{
public:
    explicit InotifyFolderWatch(QObject *parent) : QObject(parent)
    {
        m_check = new QTimer(this);
        m_check->setInterval(1000);
        QObject::connect(m_check, &QTimer::timeout, this, [this]() { confirmPath(); });
        m_walk = new QTimer(this);
        m_walk->setInterval(0);
        QObject::connect(m_walk, &QTimer::timeout, this, [this]() { walkSlice(); });
    }

    ~InotifyFolderWatch() override { stop(); }

    std::function<void()> onChange;
    std::function<void()> onLost;

    bool start(const QString &folder)
    {
        stop();
        m_folder = folder;
        m_lost = false;
        m_lossPosted = false;

        m_fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (m_fd < 0)
            return false;
        m_buffer.resize(64 * 1024);
        m_notifier = new QSocketNotifier(qintptr(m_fd), QSocketNotifier::Read, this);
        QObject::connect(m_notifier, &QSocketNotifier::activated, this,
                         [this]() { readEvents(); });

        // The watched folder itself is registered here, so a caller that gets
        // true has a working watch at once; the folders below it follow in
        // slices, off the painting thread.
        addWatch(m_folder);
        if (!m_byPath.contains(m_folder)) {
            stop();
            return false;
        }
        enqueueChildren(m_folder);
        if (!m_pending.isEmpty())
            m_walk->start();
        m_check->start();
        return true;
    }

    void stop()
    {
        m_check->stop();
        m_walk->stop();
        m_pending.clear();
        if (m_notifier) {
            m_notifier->setEnabled(false);
            delete m_notifier;
            m_notifier = nullptr;
        }
        // Closing the descriptor drops every watch with it.
        m_byWatch.clear();
        m_byPath.clear();
        if (m_fd >= 0) {
            ::close(m_fd);
            m_fd = -1;
        }
    }

private:
    // One watch per folder. A tree with more folders than this keeps the folders
    // nearest the top; the rest are not reported rather than spending a
    // descriptor and a kernel entry on every one of them.
    static constexpr int kMaxWatches = 4096;

    static quint32 watchMask()
    {
        return IN_ATTRIB | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO
            | IN_MODIFY | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR;
    }

    void addWatch(const QString &path)
    {
        if (path.isEmpty() || m_fd < 0)
            return;
        if (m_byPath.contains(path) || m_byPath.size() >= kMaxWatches)
            return;
        const QByteArray native = QFile::encodeName(path);
        const int wd = ::inotify_add_watch(m_fd, native.constData(), watchMask());
        if (wd < 0)
            return;
        // The same folder can be added under a new name after a move, and the
        // kernel hands back the same descriptor: the old name goes with it.
        if (m_byWatch.contains(wd))
            m_byPath.remove(m_byWatch.value(wd));
        m_byWatch.insert(wd, path);
        m_byPath.insert(path, wd);
    }

    // Symbolic links are left out: a link back up the tree would be walked
    // again and again, and a change inside a linked folder is not a change in
    // this folder's own listing.
    static QStringList childFolders(const QString &path)
    {
        QStringList children;
        QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden
                                  | QDir::System);
        while (it.hasNext())
            children.append(it.next());
        return children;
    }

    void enqueueChildren(const QString &path)
    {
        if (m_byPath.size() + m_pending.size() >= kMaxWatches)
            return;
        m_pending.append(childFolders(path));
    }

    void addTree(const QString &path)
    {
        // Watch this folder now, walk the tree below it a slice at a time. A
        // folder with thousands of subfolders used to be walked inside
        // setFolder(), on the thread that paints the window, so navigating to a
        // big tree froze the window for the length of the walk. On a scratch
        // tree of 1,200 folders that was 35-44 ms here and far more on a CI
        // runner's overlay filesystem.
        addWatch(path);
        enqueueChildren(path);
        if (!m_pending.isEmpty() && !m_walk->isActive())
            m_walk->start();
    }

    // Eight milliseconds of walking, then back to the event loop. The watch is
    // fully in place for the folders reached so far, and the folders nearest
    // the top are the ones that get watched first.
    void walkSlice()
    {
        QElapsedTimer slice;
        slice.start();
        while (!m_pending.isEmpty() && slice.elapsed() < 8) {
            const QString path = m_pending.takeFirst();
            if (m_byPath.contains(path))
                continue;
            if (m_byPath.size() >= kMaxWatches) {
                m_pending.clear();
                break;
            }
            addWatch(path);
            enqueueChildren(path);
        }
        if (m_pending.isEmpty())
            m_walk->stop();
    }

    void dropWatch(int wd)
    {
        const auto it = m_byWatch.find(wd);
        if (it == m_byWatch.end())
            return;
        if (m_fd >= 0)
            ::inotify_rm_watch(m_fd, wd);
        m_byPath.remove(it.value());
        m_byWatch.erase(it);
    }

    void dropFolder(const QString &path)
    {
        const auto it = m_byPath.constFind(path);
        if (it == m_byPath.constEnd())
            return;
        dropWatch(it.value());
    }

    QString childPath(const inotify_event *event) const
    {
        const QString parent = m_byWatch.value(int(event->wd));
        if (parent.isEmpty() || event->len == 0)
            return QString();
        // The name is padded with zeros to the end of the record.
        int length = int(event->len);
        while (length > 0 && event->name[length - 1] == '\0')
            --length;
        if (length == 0)
            return QString();
        return QDir(parent).filePath(QString::fromLocal8Bit(event->name, length));
    }

    void readEvents()
    {
        bool changed = false;
        for (;;) {
            const ssize_t got = ::read(m_fd, m_buffer.data(), size_t(m_buffer.size()));
            if (got < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (got == 0)
                break;

            int offset = 0;
            while (offset + int(sizeof(inotify_event)) <= int(got)) {
                const auto *event =
                    reinterpret_cast<const inotify_event *>(m_buffer.constData() + offset);
                offset += int(sizeof(inotify_event)) + int(event->len);

                if (event->mask & IN_Q_OVERFLOW) {
                    // The queue could not hold the burst: some events are lost,
                    // and a folder made during the surge may be unwatched, so
                    // look again and report.
                    addTree(m_folder);
                    changed = true;
                    continue;
                }

                const QString path = m_byWatch.value(int(event->wd));
                if (event->mask & IN_IGNORED) {
                    // The kernel ended this watch: the folder is gone or was
                    // moved out of the tree.
                    m_byPath.remove(path);
                    m_byWatch.remove(int(event->wd));
                    changed = true;
                    continue;
                }
                if (path.isEmpty())
                    continue;

                if (event->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) {
                    if (path == m_folder) {
                        reportLoss();
                        return;
                    }
                    dropWatch(int(event->wd));
                    changed = true;
                    continue;
                }

                if (event->mask & IN_ISDIR) {
                    const QString child = childPath(event);
                    if (event->mask & (IN_CREATE | IN_MOVED_TO))
                        addTree(child);
                    else if (event->mask & (IN_DELETE | IN_MOVED_FROM))
                        dropFolder(child);
                }
                changed = true;
            }
        }

        if (changed && !m_lossPosted) {
            if (onChange)
                onChange();
            confirmPath();
        }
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
        // Deferred: the loss is found while events are being read, and the
        // notifier that woke us must not be deleted from inside that handler.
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

    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QTimer *m_check = nullptr;
    QTimer *m_walk = nullptr;
    QStringList m_pending;
    QHash<int, QString> m_byWatch;
    QHash<QString, int> m_byPath;
    QByteArray m_buffer;
    QString m_folder;
    bool m_lost = false;
    bool m_lossPosted = false;
};

} // namespace

#endif

// Portable Qt, so it is compiled on every platform: on macOS, FreeBSD and
// OpenBSD it is the watcher, and on Linux and Windows this keeps it building.
namespace {

// The same tree, built on Qt's watcher: one watched folder per folder in the
// tree, each one asked for separately. Qt's backends here watch a single
// folder, so this walks the tree once when the watch starts and adds a folder
// the moment it appears.
//
// The cost: one watched folder per folder in the tree (an open descriptor on
// kqueue, a stream on FSEvents), a directory listing only for the folder that
// reported a change, and one stat a second so a deleted or renamed folder is
// noticed even when no event comes. FreeBSD and OpenBSD additionally watch the
// files in those folders, because kqueue reports a write on the vnode of the
// file that was written and not on its folder; see watchFiles().
class QtTreeWatch : public QObject
{
public:
    explicit QtTreeWatch(QObject *parent) : QObject(parent)
    {
        m_watcher = new QFileSystemWatcher(this);
        QObject::connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
                         [this](const QString &path) { handleChange(path); });
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
        // kqueue raises EVFILT_VNODE NOTE_WRITE on the vnode of the file that was
        // written, so a file's content change is reported only when that file
        // itself is watched (Qt's kqueue engine, qfilesystemwatcher_kqueue.cpp:
        // NOTE_DELETE | NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME |
        // NOTE_REVOKE on the opened path).
        QObject::connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
                         [this](const QString &path) { handleFileChange(path); });
#endif
        m_check = new QTimer(this);
        m_check->setInterval(1000);
        QObject::connect(m_check, &QTimer::timeout, this, [this]() { confirmPath(); });
        m_walk = new QTimer(this);
        m_walk->setInterval(0);
        QObject::connect(m_walk, &QTimer::timeout, this, [this]() { walkSlice(); });
        m_watchLimit = defaultWatchLimit();
    }

    ~QtTreeWatch() override { stop(); }

    std::function<void()> onChange;
    std::function<void()> onLost;

    bool start(const QString &folder)
    {
        stop();
        m_folder = folder;
        m_lost = false;
        m_lossPosted = false;
        // The watched folder itself is registered here, so a caller that gets
        // true has a working watch at once; the folders below it follow in
        // slices, off the painting thread.
        if (!watchFolder(folder)) {
            stop();
            return false;
        }
        enqueueChildren(folder);
        if (!m_pending.isEmpty())
            m_walk->start();
        m_check->start();
        return true;
    }

    void stop()
    {
        m_check->stop();
        m_walk->stop();
        m_pending.clear();
        if (!m_paths.isEmpty()) {
            m_watcher->removePaths(QStringList(m_paths.cbegin(), m_paths.cend()));
            m_paths.clear();
        }
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
        if (!m_files.isEmpty()) {
            m_watcher->removePaths(QStringList(m_files.cbegin(), m_files.cend()));
            m_files.clear();
        }
        m_fileOrder.clear();
#endif
    }

private:
    // One watched folder per folder in the tree. A tree with more folders than
    // this keeps the folders nearest the top; the rest are not watched rather
    // than opening a descriptor for every folder of a huge tree.
    static constexpr int kMaxFolders = 1024;
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
    // File watches cost one open descriptor each on kqueue, so they are capped
    // and the oldest goes first. A folder that holds thousands of files keeps
    // the files looked at last; the folder watch still reports every entry
    // change in it.
    static constexpr int kMaxFiles = 512;
#endif

    // Folder and file watches share the process's descriptor table on kqueue.
    // A default OpenBSD login has 512 descriptors, and a root walk can ask for
    // far more than that; filling the table would also stop the app's own
    // files and settings from opening. Keep at most half of the soft limit for
    // watches, with a small floor so a low limit still watches the top folder.
    static int defaultWatchLimit()
    {
        int limit = kMaxFolders;
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
        limit += kMaxFiles;
        struct rlimit limits = {};
        if (::getrlimit(RLIMIT_NOFILE, &limits) == 0 && limits.rlim_cur != RLIM_INFINITY) {
            const qint64 half = qint64(limits.rlim_cur) / 2;
            limit = int(qMin<qint64>(limit, qMax<qint64>(8, half)));
        }
#endif
        return limit;
    }

    int watchedPathCount() const
    {
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
        return int(m_paths.size() + m_files.size());
#else
        return int(m_paths.size());
#endif
    }

    bool watchFolder(const QString &path)
    {
        if (path.isEmpty() || watchedPathCount() >= m_watchLimit)
            return false;
        if (!m_paths.contains(path)) {
            if (!m_watcher->addPath(path))
                return false;
            m_paths.insert(path);
        }
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
        watchFiles(path);
#endif
        return true;
    }

    // Symbolic links are left out: a link back up the tree would be walked
    // again and again, and a change inside a linked folder is not a change in
    // this folder's own listing.
    static QStringList childFolders(const QString &path)
    {
        QStringList children;
        QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden
                                  | QDir::System);
        while (it.hasNext())
            children.append(it.next());
        return children;
    }

    void enqueueChildren(const QString &path)
    {
        if (watchedPathCount() + m_pending.size() >= m_watchLimit)
            return;
        m_pending.append(childFolders(path));
    }

    void addTree(const QString &path)
    {
        // Watch this folder now, walk the tree below it a slice at a time, so
        // navigating to a big tree does not wait for the walk.
        if (!watchFolder(path))
            return;
        enqueueChildren(path);
        if (!m_pending.isEmpty() && !m_walk->isActive())
            m_walk->start();
    }

    // Eight milliseconds of walking, then back to the event loop.
    void walkSlice()
    {
        QElapsedTimer slice;
        slice.start();
        while (!m_pending.isEmpty() && slice.elapsed() < 8) {
            const QString path = m_pending.takeFirst();
            if (m_paths.contains(path))
                continue;
            if (watchedPathCount() >= m_watchLimit) {
                m_pending.clear();
                break;
            }
            watchFolder(path);
            enqueueChildren(path);
        }
        if (m_pending.isEmpty())
            m_walk->stop();
    }

#if defined(LISTISTA_KQUEUE_FILE_WATCH)
    // Every regular file directly in a watched folder, up to the cap. A symbolic
    // link is left out: opening it would watch the file it points at, which may
    // be anywhere, and a FIFO would block the open itself.
    void watchFiles(const QString &folder)
    {
        const QFileInfoList files =
            QDir(folder).entryInfoList(QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QFileInfo &file : files) {
            const QString path = file.filePath();
            if (m_files.contains(path) || !file.isFile())
                continue;
            while (m_fileOrder.size() >= kMaxFiles
                   || watchedPathCount() >= m_watchLimit) {
                if (m_fileOrder.isEmpty())
                    return;
                dropOldestFile();
            }
            if (!m_watcher->addPath(path))
                return;
            m_files.insert(path);
            m_fileOrder.append(path);
        }
    }

    void dropOldestFile()
    {
        if (m_fileOrder.isEmpty())
            return;
        const QString oldest = m_fileOrder.takeFirst();
        m_files.remove(oldest);
        // It may already have been removed with the file itself.
        m_watcher->removePath(oldest);
    }

    void handleFileChange(const QString &path)
    {
        if (m_lost || m_lossPosted)
            return;
        if (!QFileInfo::exists(path)) {
            // The file was removed or renamed, and its watch ends with it.
            m_files.remove(path);
            m_fileOrder.removeAll(path);
        }
        if (onChange)
            onChange();
        confirmPath();
    }
#endif

    void handleChange(const QString &path)
    {
        if (m_lost || m_lossPosted)
            return;
        if (m_paths.contains(path)) {
            // A folder made or moved in since the last look needs its own watch,
            // and the files it holds need one each for a write in place.
            const QFileInfoList children = QDir(path).entryInfoList(
                QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden
                | QDir::System);
            for (const QFileInfo &child : children) {
                if (!m_paths.contains(child.filePath()))
                    addTree(child.filePath());
            }
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
            watchFiles(path);
#endif
        }
        if (onChange)
            onChange();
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
        // Deferred: a loss is found inside the watcher's own signal, and the
        // paths must not be removed while that signal is being delivered.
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

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_check = nullptr;
    QTimer *m_walk = nullptr;
    QStringList m_pending;
    QSet<QString> m_paths;
#if defined(LISTISTA_KQUEUE_FILE_WATCH)
    QSet<QString> m_files;
    QList<QString> m_fileOrder; // oldest watch first, for the eviction order
#endif
    int m_watchLimit = kMaxFolders;
    QString m_folder;
    bool m_lost = false;
    bool m_lossPosted = false;
};

} // namespace

#if defined(LISTISTA_INOTIFY)
using PlatformFolderWatch = InotifyFolderWatch;
#elif !defined(Q_OS_WIN)
using PlatformFolderWatch = QtTreeWatch;
#endif

FolderWatcher::FolderWatcher(QObject *parent)
    : QObject(parent)
    , m_watcher(new QFileSystemWatcher(this))
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    m_timer->setInterval(250);

    connect(m_timer, &QTimer::timeout, this, [this]() {
        if (!m_folder.isEmpty() && !m_paused)
            emit folderChanged(m_folder);
    });
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString &) { noteChange(); });
}

FolderWatcher::~FolderWatcher() = default;

void FolderWatcher::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    // A report already waiting for its timer belongs to the change that paused
    // it, so it is dropped, not replayed when the task ends. From then on every
    // change during the pause is dropped at once.
    if (m_paused)
        m_timer->stop();
}

void FolderWatcher::noteChange()
{
    if (m_paused)
        return;
    m_timer->start();
}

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
    // One handle per watched folder, opened in the extended-length form, so a
    // short path and a path past MAX_PATH behave the same and both report the
    // whole tree below the folder. The prefixed form also keeps a name that
    // ends in a dot or a space as written.
    {
        auto *watch = new DeepFolderWatch(this);
        watch->onChange = [this]() { noteChange(); };
        watch->onLost = [this]() { notifyLoss(); };
        if (watch->start(m_folder)) {
            m_platformWatch = watch;
            return;
        }
        delete watch;
    }
    // The handle could not be opened; Qt's own watcher at least reports the
    // folder's own entries.
    m_watcher->addPath(m_folder);
#else
    // Every folder in the tree is watched, so a change several levels down is
    // reported as one in the folder itself would be.
    auto *watch = new PlatformFolderWatch(this);
    watch->onChange = [this]() { noteChange(); };
    watch->onLost = [this]() { notifyLoss(); };
    if (watch->start(m_folder)) {
        m_platformWatch = watch;
        return;
    }
    delete watch;
    // The tree could not be watched; Qt's own watcher at least reports the
    // folder's own entries.
    m_watcher->addPath(m_folder);
#endif
}

void FolderWatcher::removeWatch()
{
    if (!m_folder.isEmpty())
        m_watcher->removePath(m_folder);
    delete m_platformWatch;
    m_platformWatch = nullptr;
}

void FolderWatcher::notifyLoss()
{
    if (m_folder.isEmpty())
        return;
    m_watchLost = true;
    // One reload lets a view that still shows the old path show that it is
    // gone, and the loss names itself so a caller can follow the folder to its
    // new name or drop it.
    emit folderChanged(m_folder);
    emit watchLost(m_folder);
}
