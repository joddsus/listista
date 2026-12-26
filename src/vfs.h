#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "entry.h"

// A location in the unified namespace. Everything the program browses is a
// URI, which is what makes an archive, an FTP site and a local directory look
// identical to the rest of the program.
//
//   file:///home/ola/dokumenter
//   archive:///home/ola/pakke.zip!/src
//   ftp://bruker@host/pub
//   sftp://bruker@host/var/www
//   smb://host/delning
struct VfsUri
{
    QString scheme;    // file, archive, ftp, ftpes, ftps, sftp, smb
    QString authority; // host[:port], or empty for local
    QString path;      // container path (archive file) or remote/local path
    QString inner;     // path inside an archive

    bool isValid() const { return !scheme.isEmpty(); }
    bool isLocal() const { return scheme == QLatin1String("file"); }
    bool isArchive() const { return scheme == QLatin1String("archive"); }
    bool isRemote() const { return !isLocal() && !isArchive(); }

    QString toString() const;
    QString toLocalPath() const;

    static VfsUri parse(const QString &text);
    // Returns a copy of `text` with any password in its authority removed, so
    // URIs can be persisted or displayed without leaking credentials.
    static QString redactCredentials(const QString &text);
    static QString childUri(const QString &parentUri, const QString &name);
    static QString parentUri(const QString &uri);
    // True when two URIs name the same place. Comparing the strings is not
    // enough: "file:///C:/dir" and "file://C:/dir" are the same folder, and
    // Windows folds case.
    static bool sameFolder(const QString &a, const QString &b);
    // True when this URI points at something that can be browsed as a folder
    // even though it is a file: zip, tar, 7z, rar, iso and friends.
    static bool looksLikeArchive(const QString &uri);
    static QString archiveUriFor(const QString &fileUri);
};

class VfsBackend
{
public:
    virtual ~VfsBackend() = default;

    virtual QString scheme() const = 0;
    virtual bool list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                      QString *error) = 0;
    // Listing for a caller that only needs names and kinds: size and date may
    // be left out (hasSize false). The local backend reads the names with no
    // stat per entry on Unix; backends that get attributes with the names can
    // fall back to list().
    virtual bool listNames(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                           QString *error)
    {
        return list(uri, includeHidden, entries, error);
    }
    // Listing that can be stopped while a backend reads a long stream: the
    // archive reader decompresses the whole archive to list it. `cancelled` is
    // polled while reading; backends that cannot stop mid-read list whole and
    // ignore it. Returns false with an error when stopped.
    virtual bool listCancellable(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                                 QString *error, const std::function<bool()> &cancelled)
    {
        Q_UNUSED(cancelled)
        return list(uri, includeHidden, entries, error);
    }
    // Materialise a file into a local path. Used for opening and for copying
    // out of archives and remote locations. A target that already exists is
    // refused: publishing a fresh copy never replaces a file the user did not
    // approve. fetchWithReplace takes the caller's approval for that file.
    virtual bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) = 0;
    virtual bool fetchWithReplace(const VfsUri &uri, const QString &targetFile, QString *error,
                                  bool replaceExisting)
    {
        Q_UNUSED(replaceExisting)
        return fetch(uri, targetFile, error);
    }
    // Fetch that can be watched and stopped: `progress` is called with the
    // bytes written so far and the total when known (0 when not), and
    // `cancelled` is polled while reading; a true answer stops the fetch and
    // removes whatever was staged. Backends that cannot stop mid-read fall
    // back to fetch().
    virtual bool fetchCancellable(const VfsUri &uri, const QString &targetFile, QString *error,
                                  const std::function<void(qint64, qint64)> &progress,
                                  const std::function<bool()> &cancelled)
    {
        Q_UNUSED(progress)
        Q_UNUSED(cancelled)
        return fetch(uri, targetFile, error);
    }
    virtual bool fetchCancellableWithReplace(
        const VfsUri &uri, const QString &targetFile, QString *error,
        const std::function<void(qint64, qint64)> &progress,
        const std::function<bool()> &cancelled, bool replaceExisting)
    {
        Q_UNUSED(replaceExisting)
        return fetchCancellable(uri, targetFile, error, progress, cancelled);
    }
    // Read only the first `maxBytes` bytes of an entry into `data`, without
    // writing the entry anywhere. A backend that cannot read a head on its own
    // returns false and leaves `error` empty, so the caller fetches the whole
    // entry instead; a real failure or a cancel sets `error`.
    virtual bool fetchHead(const VfsUri &uri, qint64 maxBytes, QByteArray *data, QString *error,
                           const std::function<void(qint64, qint64)> &progress,
                           const std::function<bool()> &cancelled)
    {
        Q_UNUSED(uri)
        Q_UNUSED(maxBytes)
        Q_UNUSED(data)
        Q_UNUSED(error)
        Q_UNUSED(progress)
        Q_UNUSED(cancelled)
        return false;
    }
    virtual bool writable() const { return false; }

    // Writing. Defaults report read-only so a backend only has to implement
    // what it can actually do. URIs passed in are already parsed by the caller.
    virtual bool mkdir(const VfsUri &parent, const QString &name, QString *error)
    {
        Q_UNUSED(parent)
        Q_UNUSED(name)
        if (error)
            *error = QStringLiteral("This location is read-only.");
        return false;
    }
    virtual bool remove(const VfsUri &uri, bool recursive, QString *error)
    {
        Q_UNUSED(uri)
        Q_UNUSED(recursive)
        if (error)
            *error = QStringLiteral("This location is read-only.");
        return false;
    }
    virtual bool rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error)
    {
        Q_UNUSED(uri)
        Q_UNUSED(newName)
        Q_UNUSED(newUri)
        if (error)
            *error = QStringLiteral("This location is read-only.");
        return false;
    }
    virtual bool put(const VfsUri &targetDir, const QString &name, const QString &localFile,
                     QString *error)
    {
        Q_UNUSED(targetDir)
        Q_UNUSED(name)
        Q_UNUSED(localFile)
        if (error)
            *error = QStringLiteral("This location is read-only.");
        return false;
    }
    virtual bool putWithReplace(const VfsUri &targetDir, const QString &name,
                                const QString &localFile, QString *error, bool replaceExisting)
    {
        Q_UNUSED(replaceExisting)
        return put(targetDir, name, localFile, error);
    }
};

// The single entry point to every backend. Callers never talk to a backend
// directly, which is what keeps the UI free of protocol knowledge.
class Vfs
{
public:
    static Vfs &instance();

    void addBackend(std::shared_ptr<VfsBackend> backend);
    VfsBackend *backendFor(const QString &scheme) const;

    bool list(const QString &uri, bool includeHidden, QVector<Entry> *entries, QString *error,
              const std::function<bool()> &cancelled = std::function<bool()>());
    // Names and kinds only, for a caller that has no use for sizes or dates.
    // A local folder is read without one stat per entry on Unix; the entries
    // leave hasSize false, size zero and an invalid date.
    bool listNames(const QString &uri, bool includeHidden, QVector<Entry> *entries, QString *error);
    bool fetch(const QString &uri, const QString &targetFile, QString *error,
               const std::function<void(qint64, qint64)> &progress = std::function<void(qint64, qint64)>(),
               const std::function<bool()> &cancelled = std::function<bool()>(),
               bool replaceExisting = false);
    // The same for just the head of an entry. See VfsBackend::fetchHead.
    bool fetchHead(const QString &uri, qint64 maxBytes, QByteArray *data, QString *error,
                   const std::function<void(qint64, qint64)> &progress = std::function<void(qint64, qint64)>(),
                   const std::function<bool()> &cancelled = std::function<bool()>());
    bool writable(const QString &uri) const;
    bool mkdir(const QString &parentUri, const QString &name, QString *error);
    bool remove(const QString &uri, bool recursive, QString *error);
    bool rename(const QString &uri, const QString &newName, QString *newUri, QString *error);
    bool put(const QString &targetUri, const QString &name, const QString &localFile, QString *error,
             bool replaceExisting = true);
    QStringList schemes() const;

    // Convenience used by the UI and by drop targets.
    static QString localPathOf(const QString &uri);
    static bool isLocal(const QString &uri);

    // True when the location can be written. A local folder is checked against
    // the filesystem, because the local backend answers true for every path;
    // an archive or a server asks its backend.
    static bool writableLocation(const QString &uri);

private:
    Vfs() = default;

    QHash<QString, std::shared_ptr<VfsBackend>> m_backends;
};

// Extracts the display name of the last component, used in path bars and
// window titles.
QString vfsLeafName(const QString &uri);
