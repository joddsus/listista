#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>

#include <memory>

#include "fileops.h"
#include "recoverybin.h"
#include "redo.h"
#include "undostack.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

// An in-memory archive/server that can hold folders as well as files, so the
// redo of a move between two of them can be driven end to end.
class MemoryBackend : public VfsBackend
{
public:
    explicit MemoryBackend(QString name)
        : m_scheme(std::move(name))
    {
    }

    QString scheme() const override { return m_scheme; }
    bool writable() const override { return true; }

    bool list(const VfsUri &uri, bool, QVector<Entry> *entries, QString *) override
    {
        entries->clear();
        const QString prefix = uri.toString();
        QHash<QString, bool> children;
        for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
            if (!it.key().startsWith(prefix + QLatin1Char('/')))
                continue;
            const QString rest = it.key().mid(prefix.size() + 1);
            const int slash = rest.indexOf(QLatin1Char('/'));
            if (rest.isEmpty())
                continue;
            const QString name = slash < 0 ? rest : rest.left(slash);
            children[name] = children.value(name, false) || slash >= 0;
        }
        for (const QString &dir : dirs) {
            if (!dir.startsWith(prefix + QLatin1Char('/')))
                continue;
            const QString rest = dir.mid(prefix.size() + 1);
            if (rest.isEmpty())
                continue;
            const int slash = rest.indexOf(QLatin1Char('/'));
            children[slash < 0 ? rest : rest.left(slash)] = true;
        }
        for (auto it = children.constBegin(); it != children.constEnd(); ++it) {
            Entry entry;
            entry.name = it.key();
            entry.isDir = it.value();
            if (!entry.isDir) {
                entry.size = files.value(VfsUri::childUri(prefix, entry.name)).size();
                entry.hasSize = true;
            }
            entries->append(entry);
        }
        return true;
    }

    bool fetch(const VfsUri &uri, const QString &target, QString *) override
    {
        const auto it = files.constFind(uri.toString());
        if (it == files.constEnd())
            return false;
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        out.write(it.value());
        return true;
    }

    bool put(const VfsUri &targetDir, const QString &name, const QString &localFile,
             QString *error) override
    {
        if (refusePut) {
            if (error)
                *error = QStringLiteral("This server refuses uploads.");
            return false;
        }
        QFile in(localFile);
        if (!in.open(QIODevice::ReadOnly))
            return false;
        files.insert(VfsUri::childUri(targetDir.toString(), name), in.readAll());
        return true;
    }

    bool mkdir(const VfsUri &targetDir, const QString &name, QString *) override
    {
        dirs.insert(VfsUri::childUri(targetDir.toString(), name));
        return true;
    }

    bool remove(const VfsUri &uri, bool recursive, QString *error) override
    {
        if (refuseRemove) {
            if (error)
                *error = QStringLiteral("This server does not allow deletes.");
            return false;
        }
        const QString key = uri.toString();
        if (files.remove(key) > 0)
            return true;

        QSet<QString> nested;
        for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
            if (it.key().startsWith(key + QLatin1Char('/')))
                nested.insert(it.key());
        }
        QSet<QString> nestedDirs;
        for (const QString &dir : dirs) {
            if (dir.startsWith(key + QLatin1Char('/')))
                nestedDirs.insert(dir);
        }
        if (nested.isEmpty() && nestedDirs.isEmpty() && !dirs.contains(key)) {
            if (error)
                *error = QStringLiteral("%1 is not on this server").arg(vfsLeafName(key));
            return false;
        }
        if (!recursive && !nested.isEmpty()) {
            if (error)
                *error = QStringLiteral("%1 is not empty").arg(vfsLeafName(key));
            return false;
        }
        for (const QString &entry : nested)
            files.remove(entry);
        for (const QString &dir : nestedDirs)
            dirs.remove(dir);
        dirs.remove(key);
        return true;
    }

    QHash<QString, QByteArray> files;
    QSet<QString> dirs;
    bool refusePut = false;
    bool refuseRemove = false;

private:
    QString m_scheme;
};

class TestRedo : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void renamesAgain();
    void refusesARenameWhenTheNameIsTaken();
    void refusesARenameThatIsGone();
    void createsTheFolderAgain();
    void refusesAFolderThatIsAlreadyThere();
    void copiesAgain();
    void refusesToCopyOntoAnExistingFile();
    void movesAgain();
    void refusesToMoveWhenTheSourceIsGone();
    void recreatesAnEmptyFileForNewFile();
    void trashesAgainWithFreshTrashNames();
    void refusesToTrashAMissingFile();
    void uploadsAgainFromTheRestoredSource();
    void refusesToUploadWithoutALocalOriginal();
    void refusesToUploadWhenTheDestinationIsTaken();
    void movesOutOfAnArchiveAgain();
    void movesBetweenServersAgain();
    void refusesAServerMoveWhenTheDestinationIsTaken();
    void deletesIntoTheRecoveryBinAgain();
    void refusesToRedoADeleteWhenTheEntryIsGone();
    void recordsOnlyEditsThatFinished();
};

static void registerBackends()
{
    if (!Vfs::instance().backendFor(QStringLiteral("file")))
        Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    if (!Vfs::instance().backendFor(QStringLiteral("archive")))
        Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
}

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(data), qint64(data.size()));
    f.close();
}

static QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray();
    return f.readAll();
}

static QStringList namesOf(const QString &uri)
{
    QVector<Entry> entries;
    QString error;
    if (!Vfs::instance().list(uri, true, &entries, &error))
        return {QStringLiteral("<list failed: ") + error + QLatin1Char('>')};
    QStringList names;
    for (const Entry &entry : entries)
        names.append(entry.name);
    names.sort();
    return names;
}

static QString localUri(const QString &path)
{
    return QStringLiteral("file://") + path;
}

void TestRedo::initTestCase()
{
    registerBackends();
    // Keep the trash of these tests away from the real one.
    QDir().mkpath(QDir::tempPath() + QStringLiteral("/listista-redo-test-home"));
    qputenv("XDG_DATA_HOME", QDir::tempPath().toUtf8()
                                 + QByteArray("/listista-redo-test-home"));
}

void TestRedo::renamesAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString original = tmp.path() + QStringLiteral("/before.txt");
    writeFile(original, "contents");
    const QString renamed = tmp.path() + QStringLiteral("/after.txt");

    // The state an undo leaves behind: the original name is back.
    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Rename;
    entry.sources = {localUri(original)};
    entry.destinations = {localUri(renamed)};

    QString error;
    const Redo::Status status = Redo::run(&entry, &error, FileOps::Progress());
    QVERIFY2(status == Redo::Status::Done, qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!QFile::exists(original));
    QCOMPARE(readFile(renamed), QByteArray("contents"));
}

void TestRedo::refusesARenameWhenTheNameIsTaken()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString original = tmp.path() + QStringLiteral("/one.txt");
    const QString taken = tmp.path() + QStringLiteral("/two.txt");
    writeFile(original, "one");
    writeFile(taken, "two");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Rename;
    entry.sources = {localUri(original)};
    entry.destinations = {localUri(taken)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(readFile(original), QByteArray("one"));
    QCOMPARE(readFile(taken), QByteArray("two"));
}

void TestRedo::refusesARenameThatIsGone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Rename;
    entry.sources = {localUri(tmp.path() + QStringLiteral("/missing.txt"))};
    entry.destinations = {localUri(tmp.path() + QStringLiteral("/new.txt"))};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("no longer there")), qPrintable(error));
    QVERIFY(!QFile::exists(tmp.path() + QStringLiteral("/new.txt")));
}

void TestRedo::createsTheFolderAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path() + QStringLiteral("/projects");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Mkdir;
    entry.destinations = {localUri(folder)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY(QFileInfo(folder).isDir());
}

void TestRedo::refusesAFolderThatIsAlreadyThere()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString folder = tmp.path() + QStringLiteral("/projects");
    QVERIFY(QDir().mkpath(folder));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Mkdir;
    entry.destinations = {localUri(folder)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
}

void TestRedo::copiesAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/a");
    const QString targetDir = tmp.path() + QStringLiteral("/b");
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));
    const QString source = sourceDir + QStringLiteral("/note.txt");
    const QString destination = targetDir + QStringLiteral("/note.txt");
    writeFile(source, "copied text");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Copy;
    entry.sources = {localUri(source)};
    entry.destinations = {localUri(destination)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QCOMPARE(readFile(destination), QByteArray("copied text"));
    QCOMPARE(readFile(source), QByteArray("copied text"));

    // Doing it twice does not replace what is already there.
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
}

void TestRedo::refusesToCopyOntoAnExistingFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/a.txt");
    const QString destination = tmp.path() + QStringLiteral("/b.txt");
    writeFile(source, "source");
    writeFile(destination, "destination");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Copy;
    entry.sources = {localUri(source)};
    entry.destinations = {localUri(destination)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QCOMPARE(readFile(destination), QByteArray("destination"));
}

void TestRedo::movesAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString sourceDir = tmp.path() + QStringLiteral("/a");
    const QString targetDir = tmp.path() + QStringLiteral("/b");
    QVERIFY(QDir().mkpath(sourceDir));
    QVERIFY(QDir().mkpath(targetDir));
    const QString source = sourceDir + QStringLiteral("/move.txt");
    const QString destination = targetDir + QStringLiteral("/move.txt");
    writeFile(source, "moved text");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Move;
    entry.sources = {localUri(source)};
    entry.destinations = {localUri(destination)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY(!QFile::exists(source));
    QCOMPARE(readFile(destination), QByteArray("moved text"));
}

void TestRedo::refusesToMoveWhenTheSourceIsGone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Move;
    entry.sources = {localUri(tmp.path() + QStringLiteral("/gone.txt"))};
    entry.destinations = {localUri(tmp.path() + QStringLiteral("/there.txt"))};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("no longer there")), qPrintable(error));
    QVERIFY(!QFile::exists(tmp.path() + QStringLiteral("/there.txt")));
}

void TestRedo::recreatesAnEmptyFileForNewFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/empty.txt");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Copy; // New file is recorded this way
    entry.destinations = {localUri(file)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY(QFile::exists(file));
    QCOMPARE(QFileInfo(file).size(), qint64(0));

    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
}

void TestRedo::trashesAgainWithFreshTrashNames()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString first = tmp.path() + QStringLiteral("/first.txt");
    const QString second = tmp.path() + QStringLiteral("/second.txt");
    writeFile(first, "first");
    writeFile(second, "second");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Trash;
    entry.sources = {localUri(first), localUri(second)};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY(!QFile::exists(first));
    QVERIFY(!QFile::exists(second));
    QCOMPARE(entry.trashNames.size(), 2);
    QCOMPARE(entry.trashBases.size(), 2);
    QCOMPARE(entry.sources.size(), 2);

    // The recorded trash names and folders are the ones a later undo needs.
    QVector<FileOps::TrashRef> refs;
    for (int i = 0; i < entry.trashNames.size(); ++i)
        refs.append({entry.trashBases.value(i), entry.trashNames.at(i)});
    QString restoreError;
    QVERIFY2(FileOps::restoreTrash(refs, &restoreError), qPrintable(restoreError));
    QCOMPARE(readFile(first), QByteArray("first"));
    QCOMPARE(readFile(second), QByteArray("second"));
}

void TestRedo::refusesToTrashAMissingFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString present = tmp.path() + QStringLiteral("/present.txt");
    writeFile(present, "present");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Trash;
    entry.sources = {localUri(present), localUri(tmp.path() + QStringLiteral("/missing.txt"))};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("no longer there")), qPrintable(error));
    // Preflight means the present file never left its folder.
    QCOMPARE(readFile(present), QByteArray("present"));
    QVERIFY(entry.trashNames.isEmpty());
}

void TestRedo::uploadsAgainFromTheRestoredSource()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/upload.txt");
    writeFile(source, "uploaded text");
    const QString archive = VfsUri::archiveUriFor(localUri(tmp.path()
                                                          + QStringLiteral("/redo.zip")));

    FileOps::CopyItem item;
    item.uri = localUri(source);
    QString error;
    const FileOps::Result uploaded
        = FileOps::uploadUrisResult({item}, archive, true, &error, FileOps::Progress());
    QVERIFY2(uploaded.failed.isEmpty(), qPrintable(error));
    QCOMPARE(uploaded.uploads.size(), 1);
    QVERIFY(!QFile::exists(source));

    // Undo brings the source back, which is the state a redo starts from.
    const FileOps::Result undone
        = FileOps::undoUploadsResult(uploaded.uploads, &error, FileOps::Progress());
    QVERIFY2(undone.failed.isEmpty(), qPrintable(error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Upload;
    entry.uploads = uploaded.uploads;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(namesOf(archive), QStringList{QStringLiteral("upload.txt")});
    QVERIFY(!QFile::exists(source));
    QVERIFY(!entry.uploads.isEmpty());
}

void TestRedo::refusesToUploadWithoutALocalOriginal()
{
    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Upload;
    UploadRecord::Item record;
    record.destinationUri = QStringLiteral("archive:///tmp/repo.zip!/member.txt");
    record.digest = QString(64, QLatin1Char('0'));
    entry.uploads = {record};

    QString error;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("no local original")), qPrintable(error));
}

void TestRedo::refusesToUploadWhenTheDestinationIsTaken()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString source = tmp.path() + QStringLiteral("/again.txt");
    const QString other = tmp.path() + QStringLiteral("/other.txt");
    writeFile(source, "again");
    writeFile(other, "other");
    const QString archive = VfsUri::archiveUriFor(localUri(tmp.path()
                                                          + QStringLiteral("/taken.zip")));

    QString error;
    QVERIFY2(Vfs::instance().put(archive, QStringLiteral("again.txt"), other, &error),
             qPrintable(error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Upload;
    UploadRecord::Item record;
    record.sourcePath = source;
    record.destinationUri = VfsUri::childUri(archive, QStringLiteral("again.txt"));
    record.digest = QString(64, QLatin1Char('1'));
    entry.uploads = {record};

    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QVERIFY(QFile::exists(source));

    const QString fetched = tmp.path() + QStringLiteral("/fetched.txt");
    QVERIFY(Vfs::instance().fetch(VfsUri::childUri(archive, QStringLiteral("again.txt")),
                                  fetched, &error));
    QCOMPARE(readFile(fetched), QByteArray("other"));
}

void TestRedo::movesOutOfAnArchiveAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString payload = tmp.path() + QStringLiteral("/member.txt");
    writeFile(payload, "member text");
    const QString archive = VfsUri::archiveUriFor(localUri(tmp.path()
                                                          + QStringLiteral("/out.zip")));
    QString error;
    QVERIFY2(Vfs::instance().put(archive, QStringLiteral("member.txt"), payload, &error),
             qPrintable(error));

    const QString targetDir = tmp.path() + QStringLiteral("/out");
    QVERIFY(QDir().mkpath(targetDir));

    FileOps::CopyItem item;
    item.uri = VfsUri::childUri(archive, QStringLiteral("member.txt"));
    const FileOps::Result moved
        = FileOps::copyUrisResult({item}, targetDir, true, &error, FileOps::Progress());
    QVERIFY2(moved.failed.isEmpty(), qPrintable(error));
    QCOMPARE(moved.movesOut.size(), 1);

    // Simulate the undo, then redo it.
    const FileOps::Result undone
        = FileOps::undoMovesOutResult(moved.movesOut, &error, FileOps::Progress());
    QVERIFY2(undone.failed.isEmpty(), qPrintable(error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::MoveOut;
    entry.movesOut = moved.movesOut;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(readFile(targetDir + QStringLiteral("/member.txt")), QByteArray("member text"));
    QVERIFY(namesOf(archive).isEmpty());
    QCOMPARE(entry.movesOut.size(), 1);
    QVERIFY(!entry.movesOut.first().fingerprint.isEmpty());
}

void TestRedo::movesBetweenServersAgain()
{
    auto source = std::make_shared<MemoryBackend>(QStringLiteral("redosrc"));
    auto destination = std::make_shared<MemoryBackend>(QStringLiteral("redodst"));
    Vfs::instance().addBackend(source);
    Vfs::instance().addBackend(destination);

    const QString sourceRoot = QStringLiteral("redosrc://host/src");
    const QString targetRoot = QStringLiteral("redodst://host/dst");
    QTemporaryDir seed;
    QVERIFY(seed.isValid());
    const QString local = seed.path() + QStringLiteral("/remote.txt");
    writeFile(local, "server text");
    QString error;
    QVERIFY2(Vfs::instance().put(sourceRoot, QStringLiteral("remote.txt"), local, &error),
             qPrintable(error));

    FileOps::CopyItem item;
    item.uri = VfsUri::childUri(sourceRoot, QStringLiteral("remote.txt"));
    const FileOps::Result moved
        = FileOps::moveRemoteToRemoteResult({item}, targetRoot, &error, FileOps::Progress());
    QVERIFY2(moved.failed.isEmpty(), qPrintable(error));
    QCOMPARE(moved.movesRemote.size(), 1);

    const FileOps::Result undone
        = FileOps::undoRemoteMovesResult(moved.movesRemote, &error, FileOps::Progress());
    QVERIFY2(undone.failed.isEmpty(), qPrintable(error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::RemoteMove;
    entry.movesRemote = moved.movesRemote;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Done);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(namesOf(sourceRoot).isEmpty());
    QCOMPARE(namesOf(targetRoot), QStringList{QStringLiteral("remote.txt")});
    QCOMPARE(entry.movesRemote.size(), 1);
}

void TestRedo::refusesAServerMoveWhenTheDestinationIsTaken()
{
    auto source = std::make_shared<MemoryBackend>(QStringLiteral("takensrc"));
    auto destination = std::make_shared<MemoryBackend>(QStringLiteral("takendst"));
    Vfs::instance().addBackend(source);
    Vfs::instance().addBackend(destination);

    const QString sourceRoot = QStringLiteral("takensrc://host/src");
    const QString targetRoot = QStringLiteral("takendst://host/dst");
    QTemporaryDir seed;
    QVERIFY(seed.isValid());
    const QString local = seed.path() + QStringLiteral("/remote.txt");
    writeFile(local, "server text");
    QString error;
    QVERIFY2(Vfs::instance().put(sourceRoot, QStringLiteral("remote.txt"), local, &error),
             qPrintable(error));

    FileOps::CopyItem item;
    item.uri = VfsUri::childUri(sourceRoot, QStringLiteral("remote.txt"));
    const FileOps::Result moved
        = FileOps::moveRemoteToRemoteResult({item}, targetRoot, &error, FileOps::Progress());
    QVERIFY2(moved.failed.isEmpty(), qPrintable(error));
    const FileOps::Result undone
        = FileOps::undoRemoteMovesResult(moved.movesRemote, &error, FileOps::Progress());
    QVERIFY2(undone.failed.isEmpty(), qPrintable(error));

    // Somebody else's file now sits under the name the redo would use.
    destination->files.insert(VfsUri::childUri(targetRoot, QStringLiteral("remote.txt")),
                              "somebody else");

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::RemoteMove;
    entry.movesRemote = moved.movesRemote;
    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("already exists")), qPrintable(error));
    QCOMPARE(namesOf(sourceRoot), QStringList{QStringLiteral("remote.txt")});
    QCOMPARE(destination->files.value(
                 VfsUri::childUri(targetRoot, QStringLiteral("remote.txt"))),
             QByteArray("somebody else"));
}

void TestRedo::deletesIntoTheRecoveryBinAgain()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/deleted.txt");
    writeFile(file, "deleted text");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Delete;
    entry.removed = taken.stored;

    // Undo puts it back; that is the state a redo starts from.
    QString error;
    QVERIFY2(RecoveryBin::restore(entry.removed.first(), &error), qPrintable(error));
    QCOMPARE(readFile(file), QByteArray("deleted text"));

    const Redo::Status status = Redo::run(&entry, &error, FileOps::Progress());
    QVERIFY2(status == Redo::Status::Done, qPrintable(error));
    QVERIFY(!QFile::exists(file));
    QCOMPARE(entry.removed.size(), 1);
    QVERIFY(QFile::exists(entry.removed.first().storedPath));
    QCOMPARE(readFile(entry.removed.first().storedPath), QByteArray("deleted text"));
    QCOMPARE(entry.removed.first().binRoot, QDir::cleanPath(bin));
}

void TestRedo::refusesToRedoADeleteWhenTheEntryIsGone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString file = tmp.path() + QStringLiteral("/gone.txt");
    writeFile(file, "gone");
    const QString bin = tmp.path() + QStringLiteral("/bin");

    const RecoveryBin::TakeResult taken
        = RecoveryBin::take({file}, bin, FileOps::Progress());
    QVERIFY2(taken.failed.isEmpty(), qPrintable(taken.error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::Delete;
    entry.removed = taken.stored;

    QString error;
    QVERIFY2(RecoveryBin::restore(entry.removed.first(), &error), qPrintable(error));
    QVERIFY(QFile::remove(file));

    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QVERIFY2(error.contains(QStringLiteral("no longer there")), qPrintable(error));
    // Nothing was recorded as a finished delete.
    QCOMPARE(entry.removed.size(), 1);
    QVERIFY(QDir(bin).exists());
    QVERIFY(QDir(bin).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
}

void TestRedo::recordsOnlyEditsThatFinished()
{
    // A refused redo must not look like a success: the journal entry is left
    // without any of the records a finished run would add.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString payload = tmp.path() + QStringLiteral("/payload.txt");
    writeFile(payload, "payload");
    const QString archive = VfsUri::archiveUriFor(localUri(tmp.path()
                                                          + QStringLiteral("/partial.zip")));
    QString error;
    QVERIFY2(Vfs::instance().put(archive, QStringLiteral("payload.txt"), payload, &error),
             qPrintable(error));

    UndoStack::Entry entry;
    entry.type = UndoStack::OpType::MoveOut;
    UploadRecord::MoveOutItem record;
    record.localPath = tmp.path() + QStringLiteral("/payload.txt"); // already occupied
    record.sourceParentUri = archive;
    record.sourceName = QStringLiteral("payload.txt");
    record.fingerprint = QStringLiteral("stale");
    entry.movesOut = {record};

    QCOMPARE(Redo::run(&entry, &error, FileOps::Progress()), Redo::Status::Refused);
    QCOMPARE(readFile(record.localPath), QByteArray("payload"));
    // The archive still holds the member; nothing was moved out.
    QCOMPARE(namesOf(archive), QStringList{QStringLiteral("payload.txt")});
    QCOMPARE(entry.movesOut.size(), 1);
    QCOMPARE(entry.movesOut.first().fingerprint, QStringLiteral("stale"));
}

QTEST_MAIN(TestRedo)
#include "test_redo.moc"
