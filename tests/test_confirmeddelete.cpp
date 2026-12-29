#include <QtTest/QtTest>

#include <memory>

#include "confirmeddelete.h"
#include "memoryremote.h"
#include "vfs.h"

namespace {

std::shared_ptr<MemoryRemoteBackend> addServer(const QString &scheme)
{
    auto backend = std::make_shared<MemoryRemoteBackend>(scheme);
    Vfs::instance().addBackend(backend);
    return backend;
}

QStringList receiptLines(const ConfirmedDelete::Result &result)
{
    return ConfirmedDelete::receiptText(result).split(QLatin1Char('\n'),
                                                      Qt::SkipEmptyParts);
}

QString rowFor(const ConfirmedDelete::Result &result, const QString &uri)
{
    for (const ConfirmedDelete::Row &row : result.rows) {
        if (row.uri == uri)
            return ConfirmedDelete::outcomeLabel(row.outcome) + QStringLiteral("|")
                + row.detail;
    }
    return QString();
}

void verifyOneRowPerPath(const ConfirmedDelete::Result &result, const QStringList &uris)
{
    const QStringList lines = receiptLines(result);
    QCOMPARE(result.rows.size(), uris.size());
    QCOMPARE(lines.size(), uris.size()); // one line per path, also on stop and abort
    for (const QString &uri : uris) {
        int seen = 0;
        for (const QString &line : lines) {
            if (line.startsWith(uri + QStringLiteral(" — ")))
                ++seen;
        }
        QCOMPARE(seen, 1);
    }
}

} // namespace

class TestConfirmedDelete : public QObject
{
    Q_OBJECT
private slots:
    void newEntryAfterConfirmationStaysAndStopsTheFolder();
    void changedFileIdentityKeepsTheFile();
    void unclearIdentityStopsBeforeAndDuringTheDelete();
    void abortGivesEveryPathAnOutcomeAndKeepsTheRest();
    void noAnswerGivesEveryPathAnOutcomeAndDeletesNothing();
    void smbFolderWithoutMetadataIsDeletedFromTheApprovedList();
};

void TestConfirmedDelete::newEntryAfterConfirmationStaysAndStopsTheFolder()
{
    auto backend = addServer(QStringLiteral("sftp"));
    const QString root = QStringLiteral("sftp://host/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString a = VfsUri::childUri(docs, QStringLiteral("a.txt"));
    const QString b = VfsUri::childUri(docs, QStringLiteral("b.txt"));
    const QString added = VfsUri::childUri(docs, QStringLiteral("added.txt"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addFile(a, "alpha");
    backend->addFile(b, "bravo");

    const ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({docs});
    QVERIFY2(snapshot.unclear.isEmpty(), qPrintable(snapshot.unclear.join(QLatin1Char(','))));
    QCOMPARE(snapshot.items.size(), 3);

    // The job can be queued: this entry appears after the user confirmed the
    // list and before the delete runs.
    backend->addFile(added, "late entry");

    const ConfirmedDelete::Result result = ConfirmedDelete::execute(snapshot);
    QVERIFY(result.stopped);
    QVERIFY(!result.allDeleted());
    verifyOneRowPerPath(result, {docs, a, b});
    QVERIFY(rowFor(result, a).startsWith(QStringLiteral("deleted|")));
    QVERIFY(rowFor(result, b).startsWith(QStringLiteral("deleted|")));
    QVERIFY(rowFor(result, docs).startsWith(QStringLiteral("kept, changed|")));
    QVERIFY(rowFor(result, docs).contains(QStringLiteral("new entry appeared")));

    QVERIFY(!backend->containsFile(a));
    QVERIFY(!backend->containsFile(b));
    QVERIFY(backend->containsFile(added));
    QCOMPARE(backend->fileData(added), QByteArray("late entry"));
    QVERIFY(backend->containsDir(docs));
    QVERIFY(!ConfirmedDelete::receiptText(result).contains(added));
}

void TestConfirmedDelete::changedFileIdentityKeepsTheFile()
{
    auto backend = addServer(QStringLiteral("sftp"));
    const QString root = QStringLiteral("sftp://host/root");
    const QString report = VfsUri::childUri(root, QStringLiteral("report.txt"));
    backend->addDir(root);
    backend->addFile(report, "12345", 1000);

    const ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({report});
    QVERIFY(snapshot.unclear.isEmpty());
    QCOMPARE(snapshot.items.size(), 1);

    backend->changeFile(report, "123456789", 1000);
    const ConfirmedDelete::Result result = ConfirmedDelete::execute(snapshot);
    QVERIFY(result.stopped);
    verifyOneRowPerPath(result, {report});
    QVERIFY(rowFor(result, report).startsWith(QStringLiteral("kept, changed|")));
    QVERIFY(rowFor(result, report).contains(QStringLiteral("size changed")));
    QVERIFY(backend->containsFile(report));
    QCOMPARE(backend->fileData(report), QByteArray("123456789"));
}

void TestConfirmedDelete::unclearIdentityStopsBeforeAndDuringTheDelete()
{
    auto backend = addServer(QStringLiteral("sftp"));
    const QString root = QStringLiteral("sftp://host/root");
    const QString note = VfsUri::childUri(root, QStringLiteral("note.txt"));
    backend->addDir(root);
    backend->addFile(note, "hello");

    // The parent folder cannot be listed while the selection is approved.
    backend->failAllList = true;
    ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({note});
    QCOMPARE(snapshot.items.size(), 0);
    QCOMPARE(snapshot.unclear, QStringList{note});
    ConfirmedDelete::Result result = ConfirmedDelete::execute(snapshot);
    QVERIFY(result.stopped);
    verifyOneRowPerPath(result, {note});
    QVERIFY(rowFor(result, note).startsWith(QStringLiteral("kept, identity unclear|")));
    QVERIFY(backend->containsFile(note));

    // The identity was clear at approval, then the server stops answering
    // before the delete runs.
    backend->failAllList = false;
    snapshot = ConfirmedDelete::capture({note});
    QVERIFY(snapshot.unclear.isEmpty());
    backend->failAllList = true;
    result = ConfirmedDelete::execute(snapshot);
    QVERIFY(result.stopped);
    verifyOneRowPerPath(result, {note});
    QVERIFY(rowFor(result, note).startsWith(QStringLiteral("kept, identity unclear|")));
    QVERIFY(backend->containsFile(note));
    QCOMPARE(backend->fileData(note), QByteArray("hello"));
}

void TestConfirmedDelete::abortGivesEveryPathAnOutcomeAndKeepsTheRest()
{
    auto backend = addServer(QStringLiteral("sftp"));
    const QString root = QStringLiteral("sftp://host/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString a = VfsUri::childUri(docs, QStringLiteral("a.txt"));
    const QString b = VfsUri::childUri(docs, QStringLiteral("b.txt"));
    const QString c = VfsUri::childUri(docs, QStringLiteral("c.txt"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addFile(a, "a");
    backend->addFile(b, "b");
    backend->addFile(c, "c");

    const ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({docs});
    QCOMPARE(snapshot.items.size(), 4);

    bool cancelRequested = false;
    backend->beforeRemove = [&cancelRequested, a](const QString &uri) {
        if (uri == a)
            cancelRequested = true;
    };
    const ConfirmedDelete::Result result
        = ConfirmedDelete::execute(snapshot, [&cancelRequested]() { return cancelRequested; });

    QVERIFY(result.cancelled);
    verifyOneRowPerPath(result, {docs, a, b, c});
    QVERIFY(rowFor(result, a).startsWith(QStringLiteral("deleted|")));
    for (const QString &left : {docs, b, c}) {
        QVERIFY2(rowFor(result, left).startsWith(QStringLiteral("not attempted|")),
                 qPrintable(rowFor(result, left)));
        QVERIFY(rowFor(result, left).contains(QStringLiteral("cancelled")));
    }
    QVERIFY(!backend->containsFile(a));
    QVERIFY(backend->containsFile(b));
    QVERIFY(backend->containsFile(c));
    QVERIFY(backend->containsDir(docs));
}

void TestConfirmedDelete::noAnswerGivesEveryPathAnOutcomeAndDeletesNothing()
{
    auto backend = addServer(QStringLiteral("sftp"));
    const QString root = QStringLiteral("sftp://host/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString a = VfsUri::childUri(docs, QStringLiteral("a.txt"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addFile(a, "a");

    const ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({docs});
    QCOMPARE(snapshot.items.size(), 2);
    const ConfirmedDelete::Result result = ConfirmedDelete::notConfirmed(snapshot);

    QVERIFY(!result.allDeleted());
    verifyOneRowPerPath(result, {docs, a});
    QVERIFY(rowFor(result, docs).startsWith(QStringLiteral("not deleted, not confirmed|")));
    QVERIFY(rowFor(result, a).startsWith(QStringLiteral("not deleted, not confirmed|")));
    QVERIFY(backend->removeUris.isEmpty());
    QVERIFY(backend->containsFile(a));
    QVERIFY(backend->containsDir(docs));
}

void TestConfirmedDelete::smbFolderWithoutMetadataIsDeletedFromTheApprovedList()
{
    auto backend = addServer(QStringLiteral("smb"));
    backend->omitMetadata = true; // SMB lists names and kinds, not size and date
    const QString root = QStringLiteral("smb://server/share/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString inner = VfsUri::childUri(docs, QStringLiteral("inner.txt"));
    const QString empty = VfsUri::childUri(docs, QStringLiteral("empty"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addDir(empty);
    backend->addFile(inner, "inner");

    const ConfirmedDelete::Snapshot snapshot = ConfirmedDelete::capture({docs});
    QVERIFY2(snapshot.unclear.isEmpty(), qPrintable(snapshot.unclear.join(QLatin1Char(','))));
    QCOMPARE(snapshot.items.size(), 3);

    const ConfirmedDelete::Result result = ConfirmedDelete::execute(snapshot);
    QVERIFY2(result.allDeleted(), qPrintable(ConfirmedDelete::receiptText(result)));
    QVERIFY(!result.stopped);
    verifyOneRowPerPath(result, {docs, inner, empty});
    QVERIFY(backend->removeUris.contains(inner));
    QVERIFY(backend->removeUris.contains(empty));
    QVERIFY(backend->removeUris.contains(docs));
    // Every remove is non-recursive: the approved children go before the folder.
    QVERIFY(backend->removeUris.indexOf(inner) < backend->removeUris.indexOf(docs));
    QVERIFY(backend->removeUris.indexOf(empty) < backend->removeUris.indexOf(docs));
    QVERIFY(!backend->containsFile(inner));
    QVERIFY(!backend->containsDir(empty));
    QVERIFY(!backend->containsDir(docs));
}

QTEST_GUILESS_MAIN(TestConfirmedDelete)
#include "test_confirmeddelete.moc"
