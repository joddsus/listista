#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "vfs.h"
#include "vfs_curl.h"

namespace {

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool written = file.write(data) == data.size();
    file.close();
    return written;
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

// A local WebDAV server on 127.0.0.1, started from tests/webdav_test_server.py.
// Nothing outside this machine is contacted.
class LocalWebDavServer
{
public:
    ~LocalWebDavServer() { stop(); }

    bool start(const QString &root, const QString &user, const QString &password,
               const QString &scriptPath, QString *error)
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
        m_process.start(python,
                        {scriptPath, QStringLiteral("--root"), root, QStringLiteral("--user"),
                         user, QStringLiteral("--password"), password});
        if (!m_process.waitForStarted(10000)) {
            if (error)
                *error = QStringLiteral("could not start the local WebDAV server");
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
                const QByteArray errorOutput = m_process.readAllStandardError();
                *error = QStringLiteral("the local WebDAV server did not start: %1 %2")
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
            *error = QStringLiteral("the local WebDAV server printed no port");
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

} // namespace

class TestWebDav : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void listsFolderWithMetadataAndFiltersHidden();
    void fetchReadsExactBytesAndRefusesOverwrite();
    void putMkdirRenameRemoveRoundTrip();
    void authAndMissingItemFailWithUsefulErrors();
    void unsafeNamesAreRefused();

private:
    QString uriFor(const QString &path) const;
    QVector<Entry> entriesFor(CurlBackend &backend, const QString &path, bool includeHidden,
                              QString *error);

    QTemporaryDir m_root;
    LocalWebDavServer m_server;
    int m_port = 0;
};

QString TestWebDav::uriFor(const QString &path) const
{
    return QStringLiteral("webdav://alice:s3cret@127.0.0.1:%1%2").arg(m_port).arg(path);
}

QVector<Entry> TestWebDav::entriesFor(CurlBackend &backend, const QString &path, bool includeHidden,
                                      QString *error)
{
    QVector<Entry> entries;
    if (!backend.list(VfsUri::parse(uriFor(path)), includeHidden, &entries, error))
        return {};
    return entries;
}

void TestWebDav::initTestCase()
{
    QVERIFY(m_root.isValid());
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral("hello.txt")),
                      QByteArrayLiteral("hello webdav")));
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral("two words.txt")),
                      QByteArrayLiteral("spaced name")));
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral("unicodé.txt")),
                      QByteArrayLiteral("unicode name")));
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral(".secret")),
                      QByteArrayLiteral("hidden")));
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("folder")));
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral("folder/inside.txt")),
                      QByteArrayLiteral("inside the folder")));

    QString error;
    if (!m_server.start(m_root.path(), QStringLiteral("alice"), QStringLiteral("s3cret"),
                        QStringLiteral(TEST_WEBDAV_SERVER_SCRIPT), &error)) {
        QSKIP(qPrintable(error));
    }
    m_port = m_server.port();
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("webdav")));
}

void TestWebDav::cleanupTestCase()
{
    m_server.stop();
}

void TestWebDav::listsFolderWithMetadataAndFiltersHidden()
{
    CurlBackend backend(QStringLiteral("webdav"));
    QString error;
    const QVector<Entry> entries = entriesFor(backend, QStringLiteral("/"), false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QStringList names;
    for (const Entry &entry : entries)
        names.append(entry.name);
    QVERIFY2(names.contains(QStringLiteral("hello.txt")), qPrintable(names.join(QLatin1Char(','))));
    QVERIFY(names.contains(QStringLiteral("two words.txt")));
    QVERIFY(names.contains(QStringLiteral("unicodé.txt")));
    QVERIFY(names.contains(QStringLiteral("folder")));
    QVERIFY(!names.contains(QStringLiteral(".secret")));

    for (const Entry &entry : entries) {
        if (entry.name == QLatin1String("hello.txt")) {
            QVERIFY(!entry.isDir);
            QVERIFY(entry.hasSize);
            QCOMPARE(entry.size, qint64(12));
            QVERIFY(entry.modified.isValid());
        } else if (entry.name == QLatin1String("folder")) {
            QVERIFY(entry.isDir);
        }
    }

    const QVector<Entry> hidden = entriesFor(backend, QStringLiteral("/"), true, &error);
    QStringList hiddenNames;
    for (const Entry &entry : hidden)
        hiddenNames.append(entry.name);
    QVERIFY2(hiddenNames.contains(QStringLiteral(".secret")),
             qPrintable(hiddenNames.join(QLatin1Char(','))));

    const QVector<Entry> nested = entriesFor(backend, QStringLiteral("/folder"), false, &error);
    QCOMPARE(nested.size(), 1);
    QCOMPARE(nested.first().name, QStringLiteral("inside.txt"));
    QVERIFY(!nested.first().isDir);
}

void TestWebDav::fetchReadsExactBytesAndRefusesOverwrite()
{
    CurlBackend backend(QStringLiteral("webdav"));
    QTemporaryDir target;
    QVERIFY(target.isValid());
    const QString local = QDir(target.path()).filePath(QStringLiteral("hello.txt"));

    QString error;
    QVERIFY2(backend.fetch(VfsUri::parse(uriFor(QStringLiteral("/hello.txt"))), local, &error),
             qPrintable(error));
    QCOMPARE(readFile(local), QByteArrayLiteral("hello webdav"));

    // A plain fetch must not replace an existing local file.
    QVERIFY(!backend.fetch(VfsUri::parse(uriFor(QStringLiteral("/two words.txt"))), local, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(readFile(local), QByteArrayLiteral("hello webdav"));

    QVERIFY2(backend.fetchWithReplace(VfsUri::parse(uriFor(QStringLiteral("/two words.txt"))),
                                      local, &error, true),
             qPrintable(error));
    QCOMPARE(readFile(local), QByteArrayLiteral("spaced name"));

    QByteArray head;
    QVERIFY2(backend.fetchHead(VfsUri::parse(uriFor(QStringLiteral("/hello.txt"))), 5, &head, &error,
                               {}, {}),
             qPrintable(error));
    QCOMPARE(head, QByteArrayLiteral("hello"));
}

void TestWebDav::putMkdirRenameRemoveRoundTrip()
{
    CurlBackend backend(QStringLiteral("webdav"));
    QString error;
    const VfsUri root = VfsUri::parse(uriFor(QStringLiteral("/")));

    QVERIFY2(backend.mkdir(root, QStringLiteral("new folder"), &error), qPrintable(error));
    const VfsUri folder = VfsUri::parse(VfsUri::childUri(uriFor(QStringLiteral("/")),
                                                         QStringLiteral("new folder")));
    const QVector<Entry> afterMkdir = entriesFor(backend, QStringLiteral("/"), false, &error);
    bool foundFolder = false;
    for (const Entry &entry : afterMkdir) {
        if (entry.name == QLatin1String("new folder") && entry.isDir)
            foundFolder = true;
    }
    QVERIFY(foundFolder);

    QTemporaryDir localDir;
    QVERIFY(localDir.isValid());
    const QString upload = QDir(localDir.path()).filePath(QStringLiteral("upload.txt"));
    QVERIFY(writeFile(upload, QByteArrayLiteral("uploaded bytes")));
    QVERIFY2(backend.put(folder, QStringLiteral("upload.txt"), upload, &error), qPrintable(error));

    const VfsUri uploaded = VfsUri::parse(VfsUri::childUri(folder.toString(),
                                                           QStringLiteral("upload.txt")));
    QTemporaryDir fetchedDir;
    const QString fetched = QDir(fetchedDir.path()).filePath(QStringLiteral("fetched.txt"));
    QVERIFY2(backend.fetch(uploaded, fetched, &error), qPrintable(error));
    QCOMPARE(readFile(fetched), QByteArrayLiteral("uploaded bytes"));

    // PUT without replace must refuse to overwrite an existing remote file.
    QVERIFY(writeFile(upload, QByteArrayLiteral("new bytes")));
    QVERIFY(!backend.put(folder, QStringLiteral("upload.txt"), upload, &error));
    QVERIFY2(error.contains(QStringLiteral("412")), qPrintable(error));
    QVERIFY2(backend.putWithReplace(folder, QStringLiteral("upload.txt"), upload, &error, true),
             qPrintable(error));

    const QString replaced = QDir(fetchedDir.path()).filePath(QStringLiteral("replaced.txt"));
    QVERIFY2(backend.fetch(uploaded, replaced, &error), qPrintable(error));
    QCOMPARE(readFile(replaced), QByteArrayLiteral("new bytes"));

    QString renamedUri;
    QVERIFY2(backend.rename(uploaded, QStringLiteral("renamed.txt"), &renamedUri, &error),
             qPrintable(error));
    QCOMPARE(renamedUri, VfsUri::childUri(folder.toString(), QStringLiteral("renamed.txt")));
    QVERIFY(!backend.fetch(uploaded, fetched, &error));
    const QString renamed = QDir(fetchedDir.path()).filePath(QStringLiteral("renamed.txt"));
    QVERIFY2(backend.fetch(VfsUri::parse(renamedUri), renamed, &error), qPrintable(error));
    QCOMPARE(readFile(renamed), QByteArrayLiteral("new bytes"));

    // A rename must not overwrite an existing destination.
    QVERIFY(writeFile(upload, QByteArrayLiteral("second file")));
    QVERIFY2(backend.put(folder, QStringLiteral("second.txt"), upload, &error), qPrintable(error));
    const VfsUri second = VfsUri::parse(VfsUri::childUri(folder.toString(),
                                                         QStringLiteral("second.txt")));
    QVERIFY(!backend.rename(second, QStringLiteral("renamed.txt"), nullptr, &error));
    QVERIFY2(error.contains(QStringLiteral("412")), qPrintable(error));

    QVERIFY2(backend.remove(VfsUri::parse(renamedUri), false, &error), qPrintable(error));
    QVERIFY(!backend.fetch(VfsUri::parse(renamedUri), fetched, &error));
    // Recursive folder removal must remove the child before the folder.
    QVERIFY2(backend.remove(folder, true, &error), qPrintable(error));
    const QVector<Entry> afterRemove = entriesFor(backend, QStringLiteral("/"), false, &error);
    for (const Entry &entry : afterRemove)
        QVERIFY(entry.name != QLatin1String("new folder"));
}

void TestWebDav::authAndMissingItemFailWithUsefulErrors()
{
    CurlBackend backend(QStringLiteral("webdav"));
    QString error;
    const VfsUri wrong = VfsUri::parse(
        QStringLiteral("webdav://alice:wrong@127.0.0.1:%1/").arg(m_port));
    QVector<Entry> entries;
    QVERIFY(!backend.list(wrong, false, &entries, &error));
    QVERIFY2(error.contains(QStringLiteral("401")), qPrintable(error));

    QTemporaryDir target;
    QVERIFY(!backend.fetch(VfsUri::parse(uriFor(QStringLiteral("/missing.txt"))),
                           QDir(target.path()).filePath(QStringLiteral("missing.txt")), &error));
    QVERIFY2(error.contains(QStringLiteral("404")), qPrintable(error));
}

void TestWebDav::unsafeNamesAreRefused()
{
    CurlBackend backend(QStringLiteral("webdav"));
    QString error;
    const VfsUri root = VfsUri::parse(uriFor(QStringLiteral("/")));
    QVERIFY(!backend.mkdir(root, QStringLiteral("../escape"), &error));
    QVERIFY(!error.isEmpty());

    QTemporaryDir localDir;
    QVERIFY(localDir.isValid());
    const QString upload = QDir(localDir.path()).filePath(QStringLiteral("upload.txt"));
    QVERIFY(writeFile(upload, QByteArrayLiteral("bytes")));
    error.clear();
    QVERIFY(!backend.put(root, QStringLiteral("../upload.txt"), upload, &error));
    QVERIFY(!error.isEmpty());
}

QTEST_MAIN(TestWebDav)
#include "test_webdav.moc"
