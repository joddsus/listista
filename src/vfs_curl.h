#pragma once

#include <QString>

#include <functional>

#include "sshauth.h"
#include "vfs.h"

// Process-wide SFTP key settings, applied to every handle the Curl backend
// creates. The Connect dialog updates them; paths are persisted by the caller,
// while an optional key passphrase only ever lives in memory.
void setSshOptions(const SshAuth::Options &options);

// One server host key that is not in known_hosts yet.
struct SshHostKeyInfo
{
    QString host;        // host or host:port, without the user name or password
    QString keyType;     // ssh-ed25519, ssh-rsa, ecdsa, ...
    QString fingerprint; // OpenSSH form: SHA256:<base64>
};

// Asked when an SFTP server presents a key that is not recorded in
// known_hosts. Return true to trust the key for this connection and add it to
// known_hosts; false refuses the connection. With no prompt installed, an
// unknown key is refused. A changed key is always refused and never prompted.
using SshHostKeyPrompt = std::function<bool(const SshHostKeyInfo &)>;
void setSshHostKeyPrompt(SshHostKeyPrompt prompt);

// FTP, FTPS and SFTP through libcurl, which already knows how to talk to all
// of them and how to authenticate against them. SFTP can use an explicit
// private key, its public key, a passphrase and a known_hosts file. "ftps" is the implicit TLS
// flavour; "ftpes" asks libcurl to upgrade a normal FTP connection with AUTH
// TLS, which is what most "FTPS" servers in the wild speak.
class CurlBackend : public VfsBackend
{
public:
    explicit CurlBackend(QString scheme);

    QString scheme() const override { return m_scheme; }
    bool list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
              QString *error) override;
    bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) override;
    bool fetchWithReplace(const VfsUri &uri, const QString &targetFile, QString *error,
                          bool replaceExisting) override;
    bool fetchCancellable(const VfsUri &uri, const QString &targetFile, QString *error,
                          const std::function<void(qint64, qint64)> &progress,
                          const std::function<bool()> &cancelled) override;
    bool fetchCancellableWithReplace(const VfsUri &uri, const QString &targetFile,
                                     QString *error,
                                     const std::function<void(qint64, qint64)> &progress,
                                     const std::function<bool()> &cancelled,
                                     bool replaceExisting) override;
    bool fetchHead(const VfsUri &uri, qint64 maxBytes, QByteArray *data, QString *error,
                   const std::function<void(qint64, qint64)> &progress,
                   const std::function<bool()> &cancelled) override;
    bool writable() const override { return true; }
    bool mkdir(const VfsUri &parent, const QString &name, QString *error) override;
    bool remove(const VfsUri &uri, bool recursive, QString *error) override;
    bool rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error) override;
    bool put(const VfsUri &targetDir, const QString &name, const QString &localFile,
             QString *error) override;
    bool putWithReplace(const VfsUri &targetDir, const QString &name, const QString &localFile,
                        QString *error, bool replaceExisting) override;

private:
    QString m_scheme;
};
