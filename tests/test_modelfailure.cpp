#include <QtTest/QtTest>

#include <archive.h>
#include <archive_entry.h>

#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include "dirmodel.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

#include <memory>

namespace {

bool writeTar(const QString &path, const QString &member)
{
    struct archive *handle = archive_write_new();
    if (archive_write_set_format_pax(handle) != ARCHIVE_OK
        || archive_write_open_filename(handle, QFile::encodeName(path).constData())
            != ARCHIVE_OK) {
        archive_write_free(handle);
        return false;
    }

    const QByteArray contents = "hello\n";
    struct archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname(entry, QFile::encodeName(member).constData());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_entry_set_size(entry, contents.size());
    bool ok = archive_write_header(handle, entry) == ARCHIVE_OK;
    ok = ok && archive_write_data(handle, contents.constData(), size_t(contents.size()))
                   == contents.size();
    archive_entry_free(entry);

    archive_write_close(handle);
    archive_write_free(handle);
    return ok;
}

// Wait for the row count a load produces, without relying on a fixed delay.
bool waitForRows(DirModel &model, int expected, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (model.rowCount() == expected)
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return model.rowCount() == expected;
}

} // namespace

// A listing that fails to reload must not keep the rows of the listing it
// replaced: rowCount() is what a view trusts, and every role asks the entry
// list for that row.
class TestModelFailure : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void failedReloadEmptiesTheListing();
    void failedFirstLoadHasNoRows();
};

void TestModelFailure::initTestCase()
{
    // The model reads through the VFS registry, which the window fills in at
    // startup; a test has to do the same before it can list anything.
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
}

void TestModelFailure::failedReloadEmptiesTheListing()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString tarPath = tmp.path() + QStringLiteral("/fixture.tar");
    QVERIFY(writeTar(tarPath, QStringLiteral("inside.txt")));

    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.setUri(QStringLiteral("archive://") + tarPath);
    QVERIFY(waitForRows(model, 1));
    QCOMPARE(model.rowCount(), 1);

    // The archive disappears while it is open — the same thing as a share that
    // goes away or a file that is unmounted.
    QVERIFY(QFile::remove(tarPath));
    model.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(failed.count() > 0, 5000);

    QCOMPARE(model.rowCount(), 0);
    // Reading the model after the failure used to index an empty entry list
    // with the stale row number.
    QVERIFY(!model.data(model.index(0, 0), Qt::DisplayRole).isValid());
    QVERIFY(!model.data(model.index(0, 0), DirModel::IsDirRole).toBool());
    QCOMPARE(model.visibleCounts().total, 0);
    QVERIFY(model.entriesForRows({0, 1}).isEmpty());
}

void TestModelFailure::failedFirstLoadHasNoRows()
{
    DirModel model;
    QSignalSpy failed(&model, &DirModel::loadFailed);
    model.setUri(QStringLiteral("archive:///nonexistent/does-not-exist.tar"));
    QTRY_VERIFY_WITH_TIMEOUT(failed.count() > 0, 5000);
    QCOMPARE(model.rowCount(), 0);
    QVERIFY(!model.data(model.index(0, 0), Qt::DisplayRole).isValid());
}

QTEST_MAIN(TestModelFailure)
#include "test_modelfailure.moc"
