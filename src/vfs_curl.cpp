#include "atomicfile.h"
#include "pathsafety.h"
#include "sshauth.h"
#include "vfs_curl.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QStringList>

#include <curl/curl.h>

namespace {

QMutex g_sshMutex;
SshAuth::Options g_sshOptions;
QMutex g_sshPromptMutex;
SshHostKeyPrompt g_sshHostKeyPrompt;

SshAuth::Options sshOptions()
{
    QMutexLocker locker(&g_sshMutex);
    return g_sshOptions;
}

// What one SFTP transfer learned about the server host key. The libcurl
// callback fills `error` when it refuses the server, so the operation returns
// the real reason instead of a generic SSL error.
struct SshHostKeyState
{
    QString authority;
    QString knownHostsFile;
    QString error;
};

// Only the host and port belong in a prompt or an error message; the URI's
// authority may also hold a user name and a password.
QString hostOnly(const QString &authority)
{
    const int at = authority.lastIndexOf(QLatin1Char('@'));
    return at >= 0 ? authority.mid(at + 1) : authority;
}

QString sshKeyTypeName(curl_khtype type)
{
    switch (type) {
    case CURLKHTYPE_RSA:
        return QStringLiteral("ssh-rsa");
    case CURLKHTYPE_DSS:
        return QStringLiteral("ssh-dss");
    case CURLKHTYPE_ECDSA:
        return QStringLiteral("ecdsa");
    case CURLKHTYPE_ED25519:
        return QStringLiteral("ssh-ed25519");
    default:
        return QStringLiteral("unknown");
    }
}

// OpenSSH's SHA-256 fingerprint spelling: SHA256: + unpadded base64 of the
// digest of the raw public-key blob.
QString sshKeyFingerprint(const curl_khkey *key)
{
    if (!key || !key->key)
        return QString();
    const QByteArray blob = key->len > 0
        ? QByteArray(key->key, int(key->len))
        : QByteArray::fromBase64(QByteArray(key->key));
    if (blob.isEmpty())
        return QString();
    const QByteArray digest = QCryptographicHash::hash(blob, QCryptographicHash::Sha256);
    return QStringLiteral("SHA256:")
        + QString::fromLatin1(digest.toBase64(QByteArray::OmitTrailingEquals));
}

// Making sure the known_hosts file can take a new line. The default
// ~/.ssh/known_hosts may not exist on a first connection; accepting the key
// then creates it the way ssh does. If it cannot be created, the key is still
// trusted for this connection, but not remembered.
bool ensureKnownHostsWritable(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    const QDir folder = info.absoluteDir();
    if (!folder.exists() && !QDir().mkpath(folder.absolutePath()))
        return false;
    if (!info.exists()) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return false;
        file.close();
#ifndef Q_OS_WIN
        QFile::setPermissions(path,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
    }
    return QFileInfo(path).isWritable();
}

int sshHostKeyCallback(CURL *, const struct curl_khkey *knownKey,
                       const struct curl_khkey *foundKey, enum curl_khmatch match,
                       void *clientp)
{
    Q_UNUSED(knownKey)
    auto *state = static_cast<SshHostKeyState *>(clientp);
    if (!state)
        return CURLKHSTAT_REJECT;

    if (match == CURLKHMATCH_OK)
        return CURLKHSTAT_FINE;

    if (match == CURLKHMATCH_MISMATCH) {
        // A changed key is never accepted and never asked about: the server may
        // be an impostor, or the network may be redirected.
        state->error = QObject::tr(
            "The host key for %1 has changed since it was recorded in known_hosts. "
            "The connection was refused because the server may not be the one you "
            "connected to before. If the change is expected, remove the old key from "
            "known_hosts and connect again.")
                           .arg(state->authority);
        return CURLKHSTAT_REJECT;
    }

    if (match == CURLKHMATCH_MISSING) {
        SshHostKeyInfo info;
        info.host = state->authority;
        info.keyType = sshKeyTypeName(foundKey ? foundKey->keytype : CURLKHTYPE_UNKNOWN);
        info.fingerprint = sshKeyFingerprint(foundKey);
        SshHostKeyPrompt prompt;
        {
            QMutexLocker locker(&g_sshPromptMutex);
            prompt = g_sshHostKeyPrompt;
        }
        const bool accepted = prompt && prompt(info);
        if (!accepted) {
            state->error = QObject::tr(
                "The host key for %1 is not known and was not accepted. No connection "
                "was made.")
                               .arg(state->authority);
            return CURLKHSTAT_REJECT;
        }
        return ensureKnownHostsWritable(state->knownHostsFile)
            ? CURLKHSTAT_FINE_ADD_TO_FILE
            : CURLKHSTAT_FINE;
    }

    state->error = QObject::tr("The host key for %1 could not be verified.")
                       .arg(state->authority);
    return CURLKHSTAT_REJECT;
}

// Every SFTP handle gets host-key checking against the configured known_hosts
// file, or ~/.ssh/known_hosts when none is selected. libcurl copies every
// string option, so temporaries are safe here.
void applySsh(CURL *handle, const QString &scheme, const QString &authority,
              SshHostKeyState *state)
{
    if (scheme != QLatin1String("sftp"))
        return;
    const SshAuth::Options options = sshOptions();
    const QString knownHosts = SshAuth::knownHostsFor(options);
    if (!options.identityFile.isEmpty())
        curl_easy_setopt(handle, CURLOPT_SSH_PRIVATE_KEYFILE, options.identityFile.toUtf8().constData());
    if (!options.publicKeyFile.isEmpty())
        curl_easy_setopt(handle, CURLOPT_SSH_PUBLIC_KEYFILE, options.publicKeyFile.toUtf8().constData());
    if (!options.passphrase.isEmpty())
        curl_easy_setopt(handle, CURLOPT_KEYPASSWD, options.passphrase.toUtf8().constData());

    const QByteArray knownBytes = knownHosts.toUtf8();
    curl_easy_setopt(handle, CURLOPT_SSH_KNOWNHOSTS, knownBytes.constData());
    if (state) {
        state->authority = hostOnly(authority);
        state->knownHostsFile = knownHosts;
        state->error.clear();
        curl_easy_setopt(handle, CURLOPT_SSH_KEYDATA, state);
        curl_easy_setopt(handle, CURLOPT_SSH_KEYFUNCTION, sshHostKeyCallback);
    }
}

QString describeCurlError(CURLcode result)
{
    QString text = QString::fromUtf8(curl_easy_strerror(result));
    if (result == CURLE_SSH) {
        text += QStringLiteral(" (check the SSH private key, its passphrase and the "
                               "known_hosts file in Connect to server)");
    }
    return text;
}

QString sshError(CURLcode result, const SshHostKeyState &state)
{
    return state.error.isEmpty() ? describeCurlError(result) : state.error;
}

void applyTls(CURL *handle, const QString &scheme);

// FTP/SFTP commands are sent one per QUOTE entry, but an embedded CRLF in a
// path would still be read as a second command by the server. Reject any
// control character before it can leave the process.
bool hasControlChars(const QString &text)
{
    for (const QChar &ch : text) {
        if (ch == QLatin1Char('\r') || ch == QLatin1Char('\n') || ch.unicode() < 0x20)
            return true;
    }
    return false;
}

struct CurlGlobal
{
    CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlGlobal() { curl_global_cleanup(); }
};

void ensureCurl()
{
    static CurlGlobal global;
    Q_UNUSED(global)
}

// libcurl reads ftps:// as implicit TLS and has no scheme of its own for the
// explicit (AUTH TLS) flavour, which is what most servers offer. ftpes:// is
// spoken as plain FTP with a request to upgrade both channels.
QString transportScheme(const QString &scheme)
{
    return scheme == QLatin1String("ftpes") ? QStringLiteral("ftp") : scheme;
}

void applyTls(CURL *handle, const QString &scheme)
{
    if (scheme == QLatin1String("ftpes"))
        curl_easy_setopt(handle, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
}

QString urlFor(const VfsUri &uri)
{
    QString path = uri.path;
    if (path.isEmpty())
        path = QStringLiteral("/");
    if (!path.endsWith(QLatin1Char('/')))
        path += QLatin1Char('/');

    return transportScheme(uri.scheme) + QStringLiteral("://") + uri.authority + path;
}

size_t collect(char *data, size_t size, size_t nmemb, void *userdata)
{
    auto *buffer = static_cast<QByteArray *>(userdata);
    buffer->append(data, static_cast<int>(size * nmemb));
    return size * nmemb;
}

size_t writeToFile(char *data, size_t size, size_t nmemb, void *userdata)
{
    auto *file = static_cast<QFile *>(userdata);
    const qint64 written = file->write(data, static_cast<qint64>(size * nmemb));
    return written < 0 ? 0 : static_cast<size_t>(written);
}

// FTP servers answer LIST in whatever dialect they like; this handles the two
// common shapes (Unix long format and plain names) and gives up gracefully on
// anything else by treating the line as a name.
Entry parseListingLine(const QString &line)
{
    Entry entry;
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return entry;

    if (trimmed.startsWith(QLatin1String("total ")))
        return entry;

    const QStringList parts = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() >= 9 && parts.first().size() >= 10
        && (parts.first().startsWith(QLatin1Char('d')) || parts.first().startsWith(QLatin1Char('-'))
            || parts.first().startsWith(QLatin1Char('l')))) {
        entry.isDir = parts.first().startsWith(QLatin1Char('d'));
        entry.isSymLink = parts.first().startsWith(QLatin1Char('l'));

        bool ok = false;
        const qint64 size = parts.at(4).toLongLong(&ok);
        entry.size = ok && !entry.isDir ? size : 0;
        entry.hasSize = ok && !entry.isDir;

        QString name = parts.mid(8).join(QLatin1Char(' '));
        const int arrow = name.indexOf(QLatin1String(" -> "));
        if (arrow > 0)
            name = name.left(arrow);
        entry.name = name;

        static const QStringList months = {
            QStringLiteral("Jan"), QStringLiteral("Feb"), QStringLiteral("Mar"),
            QStringLiteral("Apr"), QStringLiteral("May"), QStringLiteral("Jun"),
            QStringLiteral("Jul"), QStringLiteral("Aug"), QStringLiteral("Sep"),
            QStringLiteral("Oct"), QStringLiteral("Nov"), QStringLiteral("Dec"),
        };
        // Two common orderings turn up in the wild: "Nov 17 01:25" (Unix ls)
        // and "17 Nov 01:25" (libcurl's SFTP listing). Accept either.
        int dayIndex = 6;
        int timeIndex = 7;
        int month = months.indexOf(parts.at(5)) + 1;
        if (month == 0 && parts.size() >= 9) {
            month = months.indexOf(parts.at(6)) + 1;
            if (month > 0) {
                dayIndex = 5;
                timeIndex = 7;
            }
        }
        if (month > 0) {
            const int day = parts.at(dayIndex).toInt();
            const QString timePart = parts.at(timeIndex);
            QDate date(QDate::currentDate().year(), month, day);
            if (timePart.contains(QLatin1Char(':'))) {
                const QTime time = QTime::fromString(timePart, QStringLiteral("HH:mm"));
                entry.modified = QDateTime(date, time.isValid() ? time : QTime(0, 0));
            } else {
                const int year = timePart.toInt();
                if (year > 1900)
                    date.setDate(year, month, day);
                entry.modified = QDateTime(date, QTime(0, 0));
            }
        }

        return entry;
    }

    entry.name = trimmed;
    return entry;
}

} // namespace

void setSshOptions(const SshAuth::Options &options)
{
    QMutexLocker locker(&g_sshMutex);
    g_sshOptions = options;
}

void setSshHostKeyPrompt(SshHostKeyPrompt prompt)
{
    QMutexLocker locker(&g_sshPromptMutex);
    g_sshHostKeyPrompt = std::move(prompt);
}

CurlBackend::CurlBackend(QString scheme)
    : m_scheme(std::move(scheme))
{
}

bool CurlBackend::list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                       QString *error)
{
    Q_UNUSED(includeHidden)
    ensureCurl();

    CURL *handle = curl_easy_init();
    if (!handle) {
        if (error)
            *error = QStringLiteral("Could not start the network client");
        return false;
    }

    QByteArray listing;
    const QByteArray url = urlFor(uri).toUtf8();

    curl_easy_setopt(handle, CURLOPT_URL, url.constData());
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &listing);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
    curl_easy_setopt(handle, CURLOPT_FILETIME, 1L);
    applyTls(handle, m_scheme);
    SshHostKeyState sshState;
    applySsh(handle, m_scheme, uri.authority, &sshState);

    const CURLcode result = curl_easy_perform(handle);
    if (result != CURLE_OK) {
        if (error)
            *error = sshError(result, sshState);
        curl_easy_cleanup(handle);
        return false;
    }

    curl_easy_cleanup(handle);

    entries->clear();
    const QStringList lines = QString::fromUtf8(listing).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    entries->reserve(lines.size());

    for (const QString &line : lines) {
        const Entry entry = parseListingLine(line);
        if (entry.name.isEmpty() || entry.name == QLatin1String(".") || entry.name == QLatin1String("..")
            || !PathSafety::isSafePathComponent(entry.name))
            continue;
        entries->append(entry);
    }

    if (error)
        error->clear();
    return true;
}

namespace {

// libcurl calls this while a download runs: the transfer is stopped by
// returning non-zero, and the count so far lets a progress window follow it.
struct CurlXferState
{
    const std::function<void(qint64, qint64)> *progress = nullptr;
    const std::function<bool()> *cancelled = nullptr;
};

int curlXferInfo(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t)
{
    auto *state = static_cast<CurlXferState *>(clientp);
    if (state->cancelled && *state->cancelled && (*state->cancelled)())
        return 1;
    if (state->progress && *state->progress)
        (*state->progress)(qint64(dlnow), dltotal > 0 ? qint64(dltotal) : 0);
    return 0;
}

} // namespace

bool CurlBackend::fetch(const VfsUri &uri, const QString &targetFile, QString *error)
{
    return fetchWithReplace(uri, targetFile, error, false);
}

bool CurlBackend::fetchWithReplace(const VfsUri &uri, const QString &targetFile,
                                   QString *error, bool replaceExisting)
{
    return fetchCancellableWithReplace(uri, targetFile, error,
                                       std::function<void(qint64, qint64)>(),
                                       std::function<bool()>(), replaceExisting);
}

namespace {

// Where the head of a remote file goes: a byte array that is allowed to grow
// up to `maxBytes`. Taking fewer bytes than curl offered makes curl stop the
// transfer, so a huge remote file is never downloaded to its end.
struct HeadSink
{
    QByteArray *data = nullptr;
    qint64 maxBytes = 0;
    bool capped = false;
};

size_t writeHead(char *data, size_t size, size_t nmemb, void *userdata)
{
    auto *sink = static_cast<HeadSink *>(userdata);
    const qint64 received = static_cast<qint64>(size * nmemb);
    const qint64 room = sink->maxBytes - sink->data->size();
    if (room <= 0) {
        sink->capped = true;
        return 0;
    }
    const qint64 take = qMin(received, room);
    sink->data->append(data, static_cast<qsizetype>(take));
    if (take < received) {
        sink->capped = true;
        return 0;
    }
    return static_cast<size_t>(received);
}

} // namespace

bool CurlBackend::fetchHead(const VfsUri &uri, qint64 maxBytes, QByteArray *data, QString *error,
                            const std::function<void(qint64, qint64)> &progress,
                            const std::function<bool()> &cancelled)
{
    ensureCurl();

    CURL *handle = curl_easy_init();
    if (!handle) {
        if (error)
            *error = QStringLiteral("Could not start the network client");
        return false;
    }

    const QString remote = transportScheme(uri.scheme) + QStringLiteral("://") + uri.authority
                           + uri.path;
    const QByteArray url = remote.toUtf8();

    HeadSink sink{data, maxBytes, false};
    curl_easy_setopt(handle, CURLOPT_URL, url.constData());
    applyTls(handle, m_scheme);
    SshHostKeyState sshState;
    applySsh(handle, m_scheme, uri.authority, &sshState);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, writeHead);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
    // The byte counts are reported within the bounded read, so a progress
    // window fills up while the head arrives instead of comparing it to the
    // whole file.
    const std::function<void(qint64, qint64)> bounded = [&progress, maxBytes](qint64 done,
                                                                            qint64 total) {
        if (progress)
            progress(qMin(done, maxBytes), total > 0 ? qMin(total, maxBytes) : 0);
    };
    CurlXferState xfer{&bounded, &cancelled};
    if (progress || cancelled) {
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, curlXferInfo);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &xfer);
    }

    const CURLcode result = curl_easy_perform(handle);
    curl_easy_cleanup(handle);

    // A write callback that took only what it wanted ends the transfer with
    // CURLE_WRITE_ERROR; that is the normal way this read ends.
    if (result == CURLE_OK || (sink.capped && result == CURLE_WRITE_ERROR)) {
        if (error)
            error->clear();
        return true;
    }
    if (error) {
        if ((result == CURLE_ABORTED_BY_CALLBACK || result == CURLE_WRITE_ERROR) && cancelled
            && cancelled())
            *error = QStringLiteral("Cancelled");
        else
            *error = sshError(result, sshState);
    }
    return false;
}

bool CurlBackend::fetchCancellable(const VfsUri &uri, const QString &targetFile,
                                   QString *error,
                                   const std::function<void(qint64, qint64)> &progress,
                                   const std::function<bool()> &cancelled)
{
    return fetchCancellableWithReplace(uri, targetFile, error, progress, cancelled, false);
}

bool CurlBackend::fetchCancellableWithReplace(
    const VfsUri &uri, const QString &targetFile, QString *error,
    const std::function<void(qint64, qint64)> &progress,
    const std::function<bool()> &cancelled, bool replaceExisting)
{
    ensureCurl();

    CURL *handle = curl_easy_init();
    if (!handle) {
        if (error)
            *error = QStringLiteral("Could not start the network client");
        return false;
    }

    // Download to a sibling first; a dropped connection must leave any existing
    // target file exactly as it was.
    const QString staged = AtomicFile::stagingPath(targetFile, QStringLiteral("download"));
    QFile out(staged);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("Could not write %1").arg(targetFile);
        curl_easy_cleanup(handle);
        return false;
    }

    const QString remote = transportScheme(uri.scheme) + QStringLiteral("://") + uri.authority
                           + uri.path;
    const QByteArray url = remote.toUtf8();

    curl_easy_setopt(handle, CURLOPT_URL, url.constData());
    applyTls(handle, m_scheme);
    SshHostKeyState sshState;
    applySsh(handle, m_scheme, uri.authority, &sshState);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, writeToFile);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
    CurlXferState xfer{&progress, &cancelled};
    if (progress || cancelled) {
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, curlXferInfo);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &xfer);
    }

    const CURLcode result = curl_easy_perform(handle);
    const bool flushed = out.flush();
    out.close();
    curl_easy_cleanup(handle);

    if (result != CURLE_OK || !flushed || out.error() != QFileDevice::NoError) {
        if (error) {
            if (result == CURLE_ABORTED_BY_CALLBACK && cancelled && cancelled())
                *error = QStringLiteral("Cancelled");
            else
                *error = result != CURLE_OK
                    ? sshError(result, sshState)
                    : QStringLiteral("Could not finish writing %1").arg(targetFile);
        }
        QFile::remove(staged);
        return false;
    }

    if (!AtomicFile::publish(staged, targetFile, error, false, true, replaceExisting)) {
        QFile::remove(staged);
        return false;
    }

    if (error)
        error->clear();
    return true;
}

bool CurlBackend::mkdir(const VfsUri &parent, const QString &name, QString *error)
{
    if (hasControlChars(parent.path) || hasControlChars(name)) {
        if (error)
            *error = QStringLiteral("Invalid characters in the path.");
        return false;
    }
    ensureCurl();
    const QString url = urlFor(parent);

    auto runQuote = [&](const QString &command) -> bool {
        CURL *handle = curl_easy_init();
        if (!handle) {
            if (error)
                *error = QStringLiteral("Could not start the network client");
            return false;
        }
        struct curl_slist *quotes = nullptr;
        const QByteArray cmd = command.toUtf8();
        quotes = curl_slist_append(quotes, cmd.constData());
        curl_easy_setopt(handle, CURLOPT_URL, url.toUtf8().constData());
        curl_easy_setopt(handle, CURLOPT_QUOTE, quotes);
        curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 60L);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
        applyTls(handle, m_scheme);
        SshHostKeyState sshState;
        applySsh(handle, m_scheme, parent.authority, &sshState);

        const CURLcode result = curl_easy_perform(handle);
        curl_slist_free_all(quotes);
        curl_easy_cleanup(handle);

        if (result != CURLE_OK) {
            if (error)
                *error = sshError(result, sshState);
            return false;
        }
        if (error)
            error->clear();
        return true;
    };

    QString full = parent.path;
    while (full.endsWith(QLatin1Char('/')))
        full.chop(1);
    full += QLatin1Char('/') + name;
    const QString command = m_scheme == QLatin1String("sftp")
                                ? QStringLiteral("mkdir ") + full
                                : QStringLiteral("MKD ") + full;
    return runQuote(command);
}

bool CurlBackend::remove(const VfsUri &uri, bool recursive, QString *error)
{
    if (hasControlChars(uri.path)) {
        if (error)
            *error = QStringLiteral("Invalid characters in the path.");
        return false;
    }
    const QString parentUrl = urlFor(VfsUri::parse(VfsUri::parentUri(uri.toString())));

    if (recursive) {
        // Best effort: list the target if it is a directory and remove its
        // children first. We only know it is a directory if listing succeeds
        // and returns entries; otherwise treat it as a file. A trailing slash
        // on the URI must not skip this, or a non-empty directory fails RMD.
        QVector<Entry> entries;
        QString listError;
        // uri.path may be a file path; listing a file fails, which is fine.
        // Only the names are needed to remove the children.
        if (Vfs::instance().listNames(uri.toString(), true, &entries, &listError)) {
            for (const Entry &entry : entries) {
                const QString childUri = VfsUri::childUri(uri.toString(), entry.name);
                if (!remove(VfsUri::parse(childUri), true, error))
                    return false;
            }
        }
    }

    auto runQuote = [&](const QString &command) -> bool {
        CURL *handle = curl_easy_init();
        if (!handle) {
            if (error)
                *error = QStringLiteral("Could not start the network client");
            return false;
        }
        struct curl_slist *quotes = nullptr;
        const QByteArray cmd = command.toUtf8();
        quotes = curl_slist_append(quotes, cmd.constData());
        curl_easy_setopt(handle, CURLOPT_URL, parentUrl.toUtf8().constData());
        curl_easy_setopt(handle, CURLOPT_QUOTE, quotes);
        curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 60L);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
        applyTls(handle, m_scheme);
        SshHostKeyState sshState;
        applySsh(handle, m_scheme, uri.authority, &sshState);

        const CURLcode result = curl_easy_perform(handle);
        curl_slist_free_all(quotes);
        curl_easy_cleanup(handle);

        if (result != CURLE_OK) {
            if (error)
                *error = sshError(result, sshState);
            return false;
        }
        if (error)
            error->clear();
        return true;
    };

    // Try directory removal first, then file removal.
    const QString full = uri.path;
    const QString rmd = m_scheme == QLatin1String("sftp")
                            ? QStringLiteral("rmdir ") + full
                            : QStringLiteral("RMD ") + full;
    if (runQuote(rmd))
        return true;

    const QString del = m_scheme == QLatin1String("sftp")
                            ? QStringLiteral("rm ") + full
                            : QStringLiteral("DELE ") + full;
    return runQuote(del);
}

bool CurlBackend::rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error)
{
    if (hasControlChars(uri.path) || hasControlChars(newName)) {
        if (error)
            *error = QStringLiteral("Invalid characters in the path.");
        return false;
    }
    ensureCurl();
    const QString parentUrl = urlFor(VfsUri::parse(VfsUri::parentUri(uri.toString())));
    const QString leaf = vfsLeafName(uri.toString());

    CURL *handle = curl_easy_init();
    if (!handle) {
        if (error)
            *error = QStringLiteral("Could not start the network client");
        return false;
    }

    QString oldFull = uri.path;
    QString newFull = oldFull;
    const int lastSlash = newFull.lastIndexOf(QLatin1Char('/'));
    if (lastSlash >= 0)
        newFull = newFull.left(lastSlash + 1) + newName;
    else
        newFull = QLatin1Char('/') + newName;

    struct curl_slist *quotes = nullptr;
    const QString fromCmd = m_scheme == QLatin1String("sftp")
                                ? QStringLiteral("rename ") + oldFull + QLatin1Char(' ') + newFull
                                : QStringLiteral("RNFR ") + oldFull;
    quotes = curl_slist_append(quotes, fromCmd.toUtf8().constData());
    if (m_scheme != QLatin1String("sftp")) {
        const QByteArray toCmd = (QStringLiteral("RNTO ") + newFull).toUtf8();
        quotes = curl_slist_append(quotes, toCmd.constData());
    }

    curl_easy_setopt(handle, CURLOPT_URL, parentUrl.toUtf8().constData());
    curl_easy_setopt(handle, CURLOPT_QUOTE, quotes);
    curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");
    applyTls(handle, m_scheme);
    SshHostKeyState sshState;
    applySsh(handle, m_scheme, uri.authority, &sshState);

    const CURLcode result = curl_easy_perform(handle);
    curl_slist_free_all(quotes);
    curl_easy_cleanup(handle);

    if (result != CURLE_OK) {
        if (error)
            *error = sshError(result, sshState);
        return false;
    }

    if (newUri) {
        VfsUri u = uri;
        // replace last component
        int slash = u.path.lastIndexOf(QLatin1Char('/'));
        if (slash >= 0)
            u.path = u.path.left(slash + 1) + newName;
        else
            u.path = QLatin1Char('/') + newName;
        *newUri = u.toString();
    }
    if (error)
        error->clear();
    return true;
}

bool CurlBackend::put(const VfsUri &targetDir, const QString &name, const QString &localFile,
                      QString *error)
{
    return putWithReplace(targetDir, name, localFile, error, false);
}

bool CurlBackend::putWithReplace(const VfsUri &targetDir, const QString &name,
                                 const QString &localFile, QString *error, bool replaceExisting)
{
    Q_UNUSED(replaceExisting)
    ensureCurl();
    FILE *fp = nullptr;
#ifdef _WIN32
    _wfopen_s(&fp, reinterpret_cast<const wchar_t *>(localFile.utf16()), L"rb");
#else
    fp = fopen(localFile.toUtf8().constData(), "rb");
#endif
    if (!fp) {
        if (error)
            *error = QStringLiteral("Could not read %1").arg(localFile);
        return false;
    }

    fseek(fp, 0, SEEK_END);
    const long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    CURL *handle = curl_easy_init();
    if (!handle) {
        fclose(fp);
        if (error)
            *error = QStringLiteral("Could not start the network client");
        return false;
    }

    const QString url = urlFor(targetDir) + name;
    curl_easy_setopt(handle, CURLOPT_URL, url.toUtf8().constData());
    applyTls(handle, m_scheme);
    SshHostKeyState sshState;
    applySsh(handle, m_scheme, targetDir.authority, &sshState);
    curl_easy_setopt(handle, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(handle, CURLOPT_READDATA, fp);
    if (size >= 0)
        curl_easy_setopt(handle, CURLOPT_INFILESIZE_LARGE, (curl_off_t)size);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Listista/0.1");

    const CURLcode result = curl_easy_perform(handle);
    curl_easy_cleanup(handle);
    fclose(fp);

    if (result != CURLE_OK) {
        if (error)
            *error = sshError(result, sshState);
        return false;
    }
    if (error)
        error->clear();
    return true;
}
