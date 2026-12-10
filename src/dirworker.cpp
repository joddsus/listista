#include "dirworker.h"
#include "flatscan.h"
#include "vfs.h"
#include "winpath.h"

#include <QDir>
#include <QFile>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#endif

// Below this many names a normal folder lists almost instantly, and a
// provisional paint would only cause a visible flash and a second reset.
static constexpr int kProvisionalRows = 2000;

namespace {

// Names only, from one directory read (POSIX readdir, Windows FindFirstFileW).
// QDir::entryList() is not used here: with QDir::System in its filters it stats
// every entry to decide what to include, which is the very cost this pass
// exists to avoid. A folder that cannot be opened yields an empty list and the
// full listing then reports the error.
QStringList readLocalNames(const QString &path, bool showHidden)
{
#if defined(Q_OS_UNIX)
    QStringList names;
    DIR *dir = ::opendir(QFile::encodeName(path).constData());
    if (!dir)
        return names;
    while (const dirent *item = ::readdir(dir)) {
        const char *raw = item->d_name;
        if (raw[0] == '.' && (raw[1] == '\0' || (raw[1] == '.' && raw[2] == '\0')))
            continue;
        if (!showHidden && raw[0] == '.')
            continue;
        names.append(QFile::decodeName(raw));
    }
    ::closedir(dir);
    return names;
#elif defined(Q_OS_WIN)
    QStringList names;
    // The same call and flags Qt's own listing uses: FindExInfoBasic leaves out
    // the 8.3 short name, and LARGE_FETCH asks the folder for bigger blocks.
    // Both save work, and the name still comes from the directory read itself,
    // so this pass does no stat per entry.
    WIN32_FIND_DATAW data;
    const QString pattern = WinPath::folderPattern(path);
    const HANDLE handle = ::FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),
                                             FindExInfoBasic, &data, FindExSearchNameMatch,
                                             nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE)
        return names;
    do {
        const wchar_t *raw = data.cFileName;
        if (raw[0] == L'.' && (raw[1] == L'\0' || (raw[1] == L'.' && raw[2] == L'\0')))
            continue;
        // On Windows QDir::Hidden means the hidden attribute, not a leading
        // dot, so the filter has to follow the attribute to match the full
        // listing.
        if (!showHidden && (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN))
            continue;
        names.append(QString::fromWCharArray(raw));
    } while (::FindNextFileW(handle, &data));
    ::FindClose(handle);
    return names;
#else
    // No cheap directory read here; the full listing is the only path, so no
    // provisional rows are sent.
    Q_UNUSED(path)
    Q_UNUSED(showHidden)
    return QStringList();
#endif
}

} // namespace

void DirWorker::scan(const QString &uri, quint64 token, bool showHidden, bool flat)
{
    QVector<Entry> entries;
    QString error;

    if (uri.isEmpty())
        return;

    if (flat) {
        if (!Vfs::isLocal(uri)) {
            emit failed(uri, token, QObject::tr("Flat View works in local folders."));
            return;
        }
        entries = FlatScan::scanLocal(Vfs::localPathOf(uri), showHidden, &error);
        if (!error.isEmpty()) {
            emit failed(uri, token, error);
            return;
        }
        emit scanned(uri, token, entries);
        return;
    }

    // A folder with thousands of entries takes seconds to list because every
    // entry is stat'ed for its size, date and kind. The names alone come from
    // one readdir pass, so publish them first: the window paints rows instead
    // of an empty list, and the full listing replaces them a moment later.
    if (Vfs::isLocal(uri)) {
        const QStringList names = readLocalNames(Vfs::localPathOf(uri), showHidden);
        if (names.size() >= kProvisionalRows) {
            QVector<Entry> provisional;
            provisional.reserve(names.size());
            for (const QString &name : names) {
                Entry entry;
                entry.name = name;
                provisional.append(entry);
            }
            emit this->provisional(uri, token, provisional);
        }
    }

    if (!Vfs::instance().list(uri, showHidden, &entries, &error)) {
        emit failed(uri, token, error);
        return;
    }

    emit scanned(uri, token, entries);
}
