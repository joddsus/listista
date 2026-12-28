#include "vfs.h"
#include "rawname.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

namespace {

QString joinPath(const QString &base, const QString &name)
{
    if (base.isEmpty() || base == QLatin1String("/"))
        return QLatin1Char('/') + name;

    QString trimmed = base;
    while (trimmed.endsWith(QLatin1Char('/')))
        trimmed.chop(1);

    return trimmed + QLatin1Char('/') + name;
}

// A drive by itself is the current folder of that drive, not a usable parent:
// the folder above "D:/a" is "D:/".
bool isDriveOnly(const QString &path)
{
    return path.size() == 2 && path.at(1) == QLatin1Char(':') && path.at(0).isLetter();
}

QString parentPath(const QString &path)
{
    if (path.isEmpty() || path == QLatin1String("/"))
        return QStringLiteral("/");

    QString trimmed = path;
    while (trimmed.size() > 1 && trimmed.endsWith(QLatin1Char('/')))
        trimmed.chop(1);

    const int slash = trimmed.lastIndexOf(QLatin1Char('/'));
    if (slash <= 0)
        return isDriveOnly(trimmed) ? trimmed + QLatin1Char('/') : QStringLiteral("/");

    const QString parent = trimmed.left(slash);
    return isDriveOnly(parent) ? parent + QLatin1Char('/') : parent;
}

// A Windows file URI names a drive, not a folder under "/": "file:///C:/dir"
// and "archive:///C:/a.zip" have to become "C:/dir" and "C:/a.zip". The
// third slash is what a URL needs before a drive letter; a filesystem path has
// none, and a path that begins "/C:" is one no Windows call can open — which
// broke every copy, archive write and restored folder that came from a QUrl.
QString cleanLocalPath(QString path)
{
    if (path.isEmpty())
        return QStringLiteral("/");

#ifdef Q_OS_WIN
    if (path.size() >= 3 && path.at(0) == QLatin1Char('/') && path.at(2) == QLatin1Char(':')
        && path.at(1).isLetter()) {
        path.remove(0, 1);
    }
#endif

    return QDir::cleanPath(path);
}

QString normaliseInner(const QString &inner)
{
    if (inner.isEmpty())
        return QString();
    QString value = inner;
    if (!value.startsWith(QLatin1Char('/')))
        value.prepend(QLatin1Char('/'));
    while (value.endsWith(QLatin1Char('/')) && value.size() > 1)
        value.chop(1);
    return value;
}

} // namespace

QString VfsUri::toString() const
{
    if (scheme == QLatin1String("file")) {
        // A drive path needs the third slash in a URL ("file:///C:/dir"). That is
        // the form QUrl::fromLocalFile gives, and the form session files and
        // other programs use, so one folder cannot end up with two spellings that
        // compare unequal.
        if (path.size() >= 2 && path.at(1) == QLatin1Char(':') && path.at(0).isLetter())
            return QStringLiteral("file:///") + path;
        return QStringLiteral("file://") + path;
    }

    if (scheme == QLatin1String("archive")) {
        const QString innerPath = inner.isEmpty() ? QString() : QStringLiteral("!") + inner;
        return QStringLiteral("archive://") + path + innerPath;
    }

    return scheme + QStringLiteral("://") + authority + path;
}

QString VfsUri::toLocalPath() const
{
    return isLocal() ? path : QString();
}

bool VfsUri::sameFolder(const QString &a, const QString &b)
{
    const VfsUri first = parse(a);
    const VfsUri second = parse(b);
    if (!first.isValid() || !second.isValid())
        return false;
    if (first.scheme != second.scheme || first.inner != second.inner)
        return false;
    if (first.isRemote())
        return first.authority.compare(second.authority, Qt::CaseInsensitive) == 0
            && first.path == second.path;

#ifdef Q_OS_WIN
    // Windows folds case, so "C:/Temp" and "c:/temp" are one folder.
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity sensitivity = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(first.path).compare(QDir::cleanPath(second.path), sensitivity) == 0;
}

VfsUri VfsUri::parse(const QString &text)
{
    VfsUri uri;
    // Never trim: a trailing space is part of a valid file name on every Unix
    // filesystem, and trimming here made Delete act on a neighbour file.
    const QString value = text;
    if (value.isEmpty())
        return uri;

    const int marker = value.indexOf(QStringLiteral("://"));
    if (marker < 0) {
        // A bare path is a local path; that keeps the address bar usable for
        // people who type /home/ola instead of a URI.
        uri.scheme = QStringLiteral("file");
        const bool absolute = value.startsWith(QLatin1Char('/'))
            || value.startsWith(QLatin1Char('\\'))
            || (value.size() >= 2 && value.at(1) == QLatin1Char(':') && value.at(0).isLetter());
        uri.path = cleanLocalPath(absolute ? value : QDir::current().absoluteFilePath(value));
        return uri;
    }

    uri.scheme = value.left(marker).toLower();

    QString remainder = value.mid(marker + 3);

    if (uri.scheme == QLatin1String("file")) {
        uri.path = cleanLocalPath(remainder);
        return uri;
    }

    // Only the archive scheme uses '!' as its member separator. A '!' is a
    // perfectly ordinary character in a server path (for example
    // /srv/Festival!/photos), so a network address must never be mistaken for
    // an archive because of it.
    if (uri.scheme == QLatin1String("archive")) {
        // A local archive file may itself contain '!', and a folder on the way to
        // it may as well, so a "!" followed by "/" is not automatically the
        // member separator. The separator is the first "!/" whose left side is an
        // archive: that is where the archive file ends and the member path begins.
        // A member path of its own may contain "!/", but by then the archive has
        // already been identified.
        int bang = -1;
        int searchFrom = 0;
        while (true) {
            const int candidate = remainder.indexOf(QStringLiteral("!/"), searchFrom);
            if (candidate < 0)
                break;
            const QString left = remainder.left(candidate);
            if (VfsUri::looksLikeArchive(QStringLiteral("file://") + left)) {
                bang = candidate;
                break;
            }
            searchFrom = candidate + 2;
        }
        if (bang >= 0) {
            uri.inner = normaliseInner(remainder.mid(bang + 1));
            remainder = remainder.left(bang);
        }
        uri.scheme = QStringLiteral("archive");
        uri.path = cleanLocalPath(remainder.startsWith(QLatin1Char('/'))
                                      ? remainder
                                      : QLatin1Char('/') + remainder);
        return uri;
    }

    const int slash = remainder.indexOf(QLatin1Char('/'));
    if (slash < 0) {
        uri.authority = remainder;
        uri.path = QStringLiteral("/");
    } else {
        uri.authority = remainder.left(slash);
        uri.path = remainder.mid(slash);
        if (uri.path.isEmpty())
            uri.path = QStringLiteral("/");
    }

    return uri;
}

QString VfsUri::childUri(const QString &parentUri, const QString &name)
{
    VfsUri uri = parse(parentUri);

    if (uri.isArchive()) {
        const QString inner = joinPath(uri.inner, name);
        uri.inner = inner;
        return uri.toString();
    }

    uri.path = joinPath(uri.path, name);
    return uri.toString();
}

QString VfsUri::parentUri(const QString &uriText)
{
    VfsUri uri = parse(uriText);

    if (uri.isArchive()) {
        if (!uri.inner.isEmpty() && uri.inner != QLatin1String("/")) {
            const QString parent = parentPath(uri.inner);
            uri.inner = parent == QLatin1String("/") ? QString() : parent;
            return uri.toString();
        }

        // At the archive root: step out to the directory holding the archive.
        VfsUri local;
        local.scheme = QStringLiteral("file");
        local.path = parentPath(uri.path);
        return local.toString();
    }

    if (uri.isLocal()) {
        const QString parent = parentPath(uri.path);
        if (parent == uri.path)
            return uri.toString();
        uri.path = parent;
        return uri.toString();
    }

    if (uri.path.isEmpty() || uri.path == QLatin1String("/"))
        return uri.toString();

    uri.path = parentPath(uri.path);
    return uri.toString();
}

bool VfsUri::looksLikeArchive(const QString &uriText)
{
    const VfsUri uri = parse(uriText);
    if (!uri.isLocal())
        return false;

    const QString lower = uri.path.toLower();
    static const QStringList suffixes = {
        QStringLiteral(".zip"),   QStringLiteral(".tar"),   QStringLiteral(".tar.gz"),
        QStringLiteral(".tgz"),   QStringLiteral(".tar.bz2"), QStringLiteral(".tbz"),
        QStringLiteral(".tbz2"),  QStringLiteral(".tar.xz"), QStringLiteral(".txz"),
        QStringLiteral(".tar.zst"), QStringLiteral(".tzst"), QStringLiteral(".7z"),
        QStringLiteral(".rar"),   QStringLiteral(".iso"),    QStringLiteral(".cpio"),
        QStringLiteral(".ar"),    QStringLiteral(".deb"),    QStringLiteral(".rpm"),
        QStringLiteral(".lha"),   QStringLiteral(".lzh"),    QStringLiteral(".cab"),
        QStringLiteral(".zst"),   QStringLiteral(".xz"),     QStringLiteral(".bz2"),
        QStringLiteral(".gz"),
    };

    for (const QString &suffix : suffixes) {
        if (lower.endsWith(suffix))
            return true;
    }

    // One part of a split set is also an archive as far as the user is
    // concerned: a.zip.001, a.zip.z01 and the old a.rar.r00 naming.
    const QString span = lower.mid(lower.lastIndexOf(QLatin1Char('.')) + 1);
    if (span.size() == 3 && span.at(1).isDigit() && span.at(2).isDigit()) {
        if (span.at(0) == QLatin1Char('z') || span.at(0) == QLatin1Char('r')
            || (span.at(0) == QLatin1Char('0') && span.at(1) == QLatin1Char('0')))
            return true;
    }
    return false;
}

QString VfsUri::archiveUriFor(const QString &fileUri)
{
    const VfsUri uri = VfsUri::parse(fileUri);

    VfsUri archive;
    archive.scheme = QStringLiteral("archive");
    archive.path = uri.isLocal() ? uri.path : uri.toLocalPath();
    return archive.toString();
}

QString VfsUri::redactCredentials(const QString &text)
{
    VfsUri uri = parse(text);
    const int at = uri.authority.lastIndexOf(QLatin1Char('@'));
    if (at >= 0) {
        const QString userinfo = uri.authority.left(at);
        const QString host = uri.authority.mid(at + 1);
        const int colon = userinfo.indexOf(QLatin1Char(':'));
        if (colon >= 0)
            uri.authority = userinfo.left(colon) + QLatin1Char('@') + host;
    }
    return uri.toString();
}

QString vfsLeafName(const QString &uriText)
{
    const VfsUri uri = VfsUri::parse(uriText);

    const QString tail = uri.isArchive() ? uri.inner : uri.path;
    if (tail.isEmpty() || tail == QLatin1String("/"))
        return uri.isArchive() ? QFileInfo(uri.path).fileName() : QStringLiteral("/");

    QString trimmed = tail;
    while (trimmed.endsWith(QLatin1Char('/')))
        trimmed.chop(1);

    const int slash = trimmed.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? trimmed : trimmed.mid(slash + 1);
}

Vfs &Vfs::instance()
{
    static Vfs vfs;
    return vfs;
}

void Vfs::addBackend(std::shared_ptr<VfsBackend> backend)
{
    if (backend)
        m_backends.insert(backend->scheme(), backend);
}

VfsBackend *Vfs::backendFor(const QString &scheme) const
{
    const auto it = m_backends.constFind(scheme);
    return it == m_backends.constEnd() ? nullptr : it.value().get();
}

bool Vfs::list(const QString &uri, bool includeHidden, QVector<Entry> *entries, QString *error,
               const std::function<bool()> &cancelled)
{
    const VfsUri parsed = VfsUri::parse(uri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend) {
        if (error)
            *error = QStringLiteral("Unknown protocol: %1").arg(parsed.scheme);
        return false;
    }

    if (cancelled)
        return backend->listCancellable(parsed, includeHidden, entries, error, cancelled);
    return backend->list(parsed, includeHidden, entries, error);
}

bool Vfs::listNames(const QString &uri, bool includeHidden, QVector<Entry> *entries,
                    QString *error)
{
    const VfsUri parsed = VfsUri::parse(uri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend) {
        if (error)
            *error = QStringLiteral("Unknown protocol: %1").arg(parsed.scheme);
        return false;
    }
    if (error)
        error->clear();
    return backend->listNames(parsed, includeHidden, entries, error);
}

bool Vfs::fetch(const QString &uri, const QString &targetFile, QString *error,
                const std::function<void(qint64, qint64)> &progress,
                const std::function<bool()> &cancelled, bool replaceExisting)
{
    const VfsUri parsed = VfsUri::parse(uri);

    if (parsed.scheme == QLatin1String("file")) {
        if (!replaceExisting && QFile::exists(targetFile)) {
            if (error)
                *error = QStringLiteral("%1 already exists").arg(targetFile);
            return false;
        }
#if defined(Q_OS_UNIX)
        // The verified byte copy stages, checks and publishes atomically and
        // keeps sparse holes; it also refuses when the destination volume has
        // no room. A source read through a link fetches the file it names.
        const QString canonical = QFileInfo(parsed.path).canonicalFilePath();
        const QString source = canonical.isEmpty() ? parsed.path : canonical;
        FileOps::Progress copyProgress;
        copyProgress.cancelled = cancelled;
        QString copyError;
        if (!RawName::copyEntry(QFile::encodeName(source), QFile::encodeName(targetFile),
                                copyProgress, &copyError, nullptr, replaceExisting)) {
            if (error)
                *error = copyError.isEmpty() ? QStringLiteral("Could not copy %1").arg(parsed.path)
                                             : copyError;
            return false;
        }
        if (progress) {
            const qint64 size = QFileInfo(targetFile).size();
            progress(size, size);
        }
        return true;
#else
        // QFile::copy refuses a name that is already taken, so a fresh copy
        // can never replace a file the user did not approve. Only an approved
        // replacement removes the old target first.
        if (replaceExisting && QFile::exists(targetFile))
            QFile::remove(targetFile);
        if (!QFile::copy(parsed.path, targetFile)) {
            if (error)
                *error = QFile::exists(targetFile)
                    ? QStringLiteral("%1 already exists").arg(targetFile)
                    : QStringLiteral("Could not copy %1").arg(parsed.path);
            return false;
        }
        if (progress) {
            const qint64 size = QFileInfo(targetFile).size();
            progress(size, size);
        }
        return true;
#endif
    }

    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend) {
        if (error)
            *error = QStringLiteral("Unknown protocol: %1").arg(parsed.scheme);
        return false;
    }

    if (progress || cancelled)
        return backend->fetchCancellableWithReplace(parsed, targetFile, error, progress, cancelled,
                                                    replaceExisting);
    return backend->fetchWithReplace(parsed, targetFile, error, replaceExisting);
}

bool Vfs::fetchHead(const QString &uri, qint64 maxBytes, QByteArray *data, QString *error,
                    const std::function<void(qint64, qint64)> &progress,
                    const std::function<bool()> &cancelled)
{
    const VfsUri parsed = VfsUri::parse(uri);

    if (parsed.scheme == QLatin1String("file")) {
        QFile file(parsed.path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("Could not open %1").arg(parsed.path);
            return false;
        }
        data->append(file.read(maxBytes));
        if (progress)
            progress(data->size(), data->size());
        return true;
    }

    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend) {
        if (error)
            *error = QStringLiteral("Unknown protocol: %1").arg(parsed.scheme);
        return false;
    }

    if (error)
        error->clear();
    return backend->fetchHead(parsed, maxBytes, data, error, progress, cancelled);
}

bool Vfs::writable(const QString &uri) const
{
    const VfsUri parsed = VfsUri::parse(uri);
    const VfsBackend *backend = backendFor(parsed.scheme);
    return backend && backend->writable();
}

bool Vfs::writableLocation(const QString &uri)
{
    // The local backend answers true for every path, whatever the folder's mode,
    // so a local folder looked writable and New folder, Rename and Compress
    // went on to build a path the filesystem then refused.
    if (isLocal(uri))
        return QFileInfo(localPathOf(uri)).isWritable();
    return instance().writable(uri);
}

bool Vfs::mkdir(const QString &parentUri, const QString &name, QString *error)
{
    const VfsUri parsed = VfsUri::parse(parentUri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend)
        return false;
    return backend->mkdir(parsed, name, error);
}

bool Vfs::remove(const QString &uri, bool recursive, QString *error)
{
    const VfsUri parsed = VfsUri::parse(uri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend)
        return false;
    return backend->remove(parsed, recursive, error);
}

bool Vfs::rename(const QString &uri, const QString &newName, QString *newUri, QString *error)
{
    const VfsUri parsed = VfsUri::parse(uri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend)
        return false;
    return backend->rename(parsed, newName, newUri, error);
}

bool Vfs::put(const QString &targetUri, const QString &name, const QString &localFile, QString *error,
              bool replaceExisting)
{
    const VfsUri parsed = VfsUri::parse(targetUri);
    VfsBackend *backend = backendFor(parsed.scheme);
    if (!backend)
        return false;
    return backend->putWithReplace(parsed, name, localFile, error, replaceExisting);
}

QStringList Vfs::schemes() const
{
    return m_backends.keys();
}

QString Vfs::localPathOf(const QString &uri)
{
    return VfsUri::parse(uri).toLocalPath();
}

bool Vfs::isLocal(const QString &uri)
{
    return VfsUri::parse(uri).isLocal();
}
