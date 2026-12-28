#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "atomicfile.h"
#include "sshauth.h"
#include "vfs_curl.h"

namespace {

// A local SFTP server on 127.0.0.1, started from tests/sftp_test_server.py.
// Nothing outside this machine is contacted.
class LocalSftpServer
{
public:
    ~LocalSftpServer() { stop(); }

    bool start(const QString &hostKeyPath, int port, const QString &scriptPath, QString *error)
    {
        stop();
        QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (python.isEmpty())
            python = QStandardPaths::findExecutable(QStringLiteral("python"));
        if (python.isEmpty()) {
            if (error)
                *error = QStringLiteral("python3 or python was not found");
            return false;
        }
        m_process.setProcessChannelMode(QProcess::SeparateChannels);
        // The test process points HOME at its sandbox so the default
        // ~/.ssh/known_hosts is isolated. The Python server needs the real
        // HOME to find a user-installed paramiko.
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        const QString realHome = environment.value(QStringLiteral("TEST_SFTP_REAL_HOME"));
        if (!realHome.isEmpty())
            environment.insert(QStringLiteral("HOME"), realHome);
        const QString realProfile = environment.value(QStringLiteral("TEST_SFTP_REAL_USERPROFILE"));
        if (!realProfile.isEmpty())
            environment.insert(QStringLiteral("USERPROFILE"), realProfile);
        m_process.setProcessEnvironment(environment);
        m_process.start(python,
                        {scriptPath, QStringLiteral("--port"), QString::number(port),
                         QStringLiteral("--host-key"), hostKeyPath});
        if (!m_process.waitForStarted(10000)) {
            if (error)
                *error = QStringLiteral("could not start the local SFTP server");
            return false;
        }
        QByteArray output;
        QElapsedTimer timer;
        timer.start();
        while (!output.contains("PORT ") && timer.elapsed() < 15000) {
            if (!m_process.waitForReadyRead(500)) {
                if (m_process.state() == QProcess::NotRunning)
                    break;
                continue;
            }
            output += m_process.readAllStandardOutput();
        }
        if (!output.contains("PORT ")) {
            if (error) {
                // Not named stderr: that is a macro in the Windows C library.
                const QByteArray errorOutput = m_process.readAllStandardError();
                *error = QStringLiteral("the local SFTP server did not start: %1 %2")
                             .arg(QString::fromUtf8(output), QString::fromUtf8(errorOutput));
            }
            stop();
            return false;
        }
        const QList<QByteArray> lines = output.split('\n');
        for (const QByteArray &line : lines) {
            if (line.startsWith("PORT ")) {
                bool ok = false;
                m_port = line.mid(5).trimmed().toInt(&ok);
                if (ok && m_port > 0)
                    return true;
            }
        }
        stop();
        if (error)
            *error = QStringLiteral("the local SFTP server printed no port");
        return false;
    }

    void stop()
    {
        if (m_process.state() == QProcess::NotRunning)
            return;
        m_process.terminate();
        if (!m_process.waitForFinished(3000)) {
            m_process.kill();
            m_process.waitForFinished(2000);
        }
        m_process.close();
    }

    int port() const { return m_port; }

private:
    QProcess m_process;
    int m_port = 0;
};

QString readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

} // namespace

class TestSftp : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    void unknownHostKeyShowsFingerprintAndCancelRefuses();
    void acceptedHostKeyIsSavedAndChangedKeyIsRejected();

private:
    QString knownHostsPath() const
    {
        return QDir::homePath() + QStringLiteral("/.ssh/known_hosts");
    }

    QTemporaryDir m_root;
    QString m_rootPath;
};

void TestSftp::init()
{
    QVERIFY(m_root.isValid());
    m_rootPath = m_root.path() + QStringLiteral("/served");
    QVERIFY(QDir().mkpath(m_rootPath));
    QFile file(QDir(m_rootPath).filePath(QStringLiteral("hello.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("hello over sftp\n");
    file.close();

    // Each test starts with no stored host keys and no SSH options, so the
    // default ~/.ssh/known_hosts under the test HOME is the one used.
    QDir(QDir::homePath() + QStringLiteral("/.ssh")).removeRecursively();
    setSshOptions(SshAuth::Options());
    setSshHostKeyPrompt(SshHostKeyPrompt());
}

void TestSftp::cleanup()
{
    setSshHostKeyPrompt(SshHostKeyPrompt());
    setSshOptions(SshAuth::Options());
    if (!m_rootPath.isEmpty())
        QDir(m_rootPath).removeRecursively();
}

void TestSftp::unknownHostKeyShowsFingerprintAndCancelRefuses()
{
    LocalSftpServer server;
    QString serverError;
    const QString keyA = m_root.path() + QStringLiteral("/host_a");
    if (!server.start(keyA, 0, QStringLiteral(TEST_SERVER_SCRIPT), &serverError))
        QSKIP(qPrintable(serverError));

    int prompts = 0;
    SshHostKeyInfo seen;
    setSshHostKeyPrompt([&](const SshHostKeyInfo &info) {
        ++prompts;
        seen = info;
        return false; // the default answer: Cancel
    });

    CurlBackend backend(QStringLiteral("sftp"));
    const QString uri = QStringLiteral("sftp://user:pass@127.0.0.1:%1%2")
                            .arg(server.port())
                            .arg(m_rootPath);
    QVector<Entry> entries;
    QString error;
    const bool listed = backend.list(VfsUri::parse(uri), true, &entries, &error);

    // Before host-key checking this connected without asking.
    QVERIFY2(!listed, qPrintable(error));
    QCOMPARE(prompts, 1);
    QVERIFY(seen.host.contains(QStringLiteral("127.0.0.1")));
    QVERIFY2(!seen.host.contains(QStringLiteral("pass")),
             qPrintable(QStringLiteral("credentials leaked into the prompt: ") + seen.host));
    QVERIFY2(!seen.keyType.isEmpty(), qPrintable(seen.keyType));
    QVERIFY2(seen.fingerprint.startsWith(QStringLiteral("SHA256:")),
             qPrintable(seen.fingerprint));
    QVERIFY2(seen.fingerprint.size() > 7, qPrintable(seen.fingerprint));
    QVERIFY(error.contains(QStringLiteral("host key"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(knownHostsPath()));
}

void TestSftp::acceptedHostKeyIsSavedAndChangedKeyIsRejected()
{
    LocalSftpServer server;
    QString serverError;
    const QString keyA = m_root.path() + QStringLiteral("/host_a");
    if (!server.start(keyA, 0, QStringLiteral(TEST_SERVER_SCRIPT), &serverError))
        QSKIP(qPrintable(serverError));
    const int port = server.port();

    int prompts = 0;
    SshHostKeyInfo firstSeen;
    setSshHostKeyPrompt([&](const SshHostKeyInfo &info) {
        ++prompts;
        firstSeen = info;
        return true;
    });

    CurlBackend backend(QStringLiteral("sftp"));
    const QString folderUri = QStringLiteral("sftp://user:pass@127.0.0.1:%1%2")
                                  .arg(port)
                                  .arg(m_rootPath);
    QVector<Entry> entries;
    QString error;
    QVERIFY2(backend.list(VfsUri::parse(folderUri), true, &entries, &error), qPrintable(error));
    QCOMPARE(prompts, 1);
    QVERIFY2(firstSeen.fingerprint.startsWith(QStringLiteral("SHA256:")),
             qPrintable(firstSeen.fingerprint));

    // No known_hosts file was selected, so the accepted key went to the
    // default ~/.ssh/known_hosts under HOME.
    QVERIFY2(QFileInfo::exists(knownHostsPath()), qPrintable(knownHostsPath()));
    const QString saved = readAll(knownHostsPath());
    QVERIFY2(saved.contains(QStringLiteral("127.0.0.1")), qPrintable(saved));

    // A second operation with the saved key does not ask again.
    prompts = 0;
    setSshHostKeyPrompt([&](const SshHostKeyInfo &) {
        ++prompts;
        return false;
    });
    QTemporaryDir out;
    const QString target = out.path() + QStringLiteral("/hello.txt");
    const QString fileUri = QStringLiteral("sftp://user:pass@127.0.0.1:%1%2/hello.txt")
                                .arg(port)
                                .arg(m_rootPath);
    QVERIFY2(backend.fetch(VfsUri::parse(fileUri), target, &error), qPrintable(error));
    QCOMPARE(prompts, 0);
    QCOMPARE(readAll(target), QStringLiteral("hello over sftp\n"));

    // Stop this server and start another on the same address with a different
    // host key. A changed key must be refused without asking the user, and the
    // saved key must not be replaced.
    server.stop();
    const QString keyB = m_root.path() + QStringLiteral("/host_b");
    if (!server.start(keyB, port, QStringLiteral(TEST_SERVER_SCRIPT), &serverError))
        QFAIL(qPrintable(serverError));

    prompts = 0;
    SshHostKeyInfo secondSeen;
    setSshHostKeyPrompt([&](const SshHostKeyInfo &info) {
        ++prompts;
        secondSeen = info;
        return true;
    });

    error.clear();
    const bool listedAgain = backend.list(VfsUri::parse(folderUri), true, &entries, &error);
    QVERIFY2(!listedAgain, qPrintable(error));
    QCOMPARE(prompts, 0);
    QVERIFY2(error.contains(QStringLiteral("changed"), Qt::CaseInsensitive), qPrintable(error));
    QVERIFY2(error.contains(QStringLiteral("known_hosts")), qPrintable(error));
    QCOMPARE(readAll(knownHostsPath()), saved);

    // Every operation verifies the host key, not just listing.
    const QString rejectedTarget = out.path() + QStringLiteral("/rejected.txt");
    error.clear();
    const bool fetched = backend.fetch(VfsUri::parse(fileUri), rejectedTarget, &error);
    QVERIFY2(!fetched, qPrintable(error));
    QCOMPARE(prompts, 0);
    QVERIFY2(error.contains(QStringLiteral("changed"), Qt::CaseInsensitive), qPrintable(error));
    QVERIFY(!QFileInfo::exists(rejectedTarget));
}

// Run with HOME pointing at a private folder before Qt creates anything, so
// the default ~/.ssh/known_hosts path is inside the test sandbox.
int main(int argc, char **argv)
{
    QTemporaryDir home;
    if (home.isValid()) {
        qputenv("TEST_SFTP_REAL_HOME", qgetenv("HOME"));
        qputenv("HOME", home.path().toUtf8());
        qputenv("TEST_SFTP_REAL_USERPROFILE", qgetenv("USERPROFILE"));
        qputenv("USERPROFILE", home.path().toUtf8());
    }
    QCoreApplication app(argc, argv);
    TestSftp test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_sftp.moc"
