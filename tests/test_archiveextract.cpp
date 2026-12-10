#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QSettings>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

namespace {

bool writeFile(const QString &path, const QString &text)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = text.toUtf8();
    const bool written = file.write(bytes) == bytes.size();
    file.close();
    return written;
}

QStringList folderNames(const QString &path)
{
    return QDir(path).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot,
                                QDir::Name);
}

void selectOnly(Panel *panel, const QString &name)
{
    DirModel *model = panel->model();
    const int row = model->indexOf(name);
    Q_ASSERT(row >= 0);
    panel->view()->selectionModel()->setCurrentIndex(model->index(row, 0),
                                                     QItemSelectionModel::ClearAndSelect);
}

} // namespace

// Listi's extraction step puts an archive's members into their own "... extracted"
// folder instead of merging them into the destination. The real window must do
// that, never reuse or overwrite an existing result, and refuse a selection with
// no archive without creating anything.
class TestArchiveExtract : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void extractCreatesANewFolderAndDoesNotMerge();
    void extractHerePutsMembersNextToTheArchive();
    void aSecondExtractUsesAFreshFolderName();
    void refusingWithoutAnArchiveChangesNothing();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestArchiveExtract::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());

    // A ZIP with one member, built through the same archive backend the app
    // uses, so the fixture does not depend on an external zip program.
    const QString staged = m_config.path() + QStringLiteral("/doc.txt");
    QVERIFY(writeFile(staged, QStringLiteral("hello from the archive")));
    const QString archivePath = m_sourceFolder.path() + QStringLiteral("/sample.zip");
    ArchiveBackend backend;
    const VfsUri root = VfsUri::parse(QStringLiteral("archive://") + archivePath);
    QString error;
    QVERIFY(backend.put(root, QStringLiteral("doc.txt"), staged, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(QFileInfo::exists(archivePath));

    QVERIFY(QDir().mkpath(m_destFolder.path() + QStringLiteral("/other")));
    QVERIFY(writeFile(m_sourceFolder.path() + QStringLiteral("/plain.txt"),
                      QStringLiteral("not an archive")));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("ArchiveExtractTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestArchiveExtract::init()
{
    // Start each case from the same two-entry source folder.
    QDir source(m_sourceFolder.path());
    QVERIFY(source.removeRecursively() || !source.exists());
    QVERIFY(source.mkpath(m_sourceFolder.path()));
    const QString staged = m_config.path() + QStringLiteral("/doc.txt");
    QVERIFY(writeFile(staged, QStringLiteral("hello from the archive")));
    const QString archivePath = m_sourceFolder.path() + QStringLiteral("/sample.zip");
    ArchiveBackend backend;
    const VfsUri root = VfsUri::parse(QStringLiteral("archive://") + archivePath);
    QString error;
    QVERIFY(backend.put(root, QStringLiteral("doc.txt"), staged, &error));
    QVERIFY(writeFile(m_sourceFolder.path() + QStringLiteral("/plain.txt"),
                      QStringLiteral("not an archive")));

    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestArchiveExtract::extractCreatesANewFolderAndDoesNotMerge()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    // The command is still reachable from the Files menu and the palette.
    const Command *const command = CommandRegistry::instance().find(
        QStringLiteral("file.extract"));
    QVERIFY(command);
    QCOMPARE(command->category, QStringLiteral("Files"));
    QCOMPARE(command->title, QStringLiteral("Extract to new folder"));

    selectOnly(source, QStringLiteral("sample.zip"));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));

    const QString resultPath =
        m_sourceFolder.path() + QStringLiteral("/sample extracted/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(resultPath), 15000);
    QFile result(resultPath);
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll(), QByteArray("hello from the archive"));

    // Nothing was merged next to the archive, and the archive itself is intact.
    QVERIFY(!QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/doc.txt")));
    QVERIFY(QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/sample.zip")));

    // The new folder appears in the panel the extraction was aimed at.
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->indexOf(QStringLiteral("sample extracted")) >= 0,
                             10000);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("extracted"))
            || window.statusBar()->currentMessage().contains(QStringLiteral("Done")));
    window.close();
}

// The plain action every mainstream file manager offers: the members of the
// archive land in the folder the archive is in, with no folder in between. The
// new-folder command above must keep behaving exactly as it did.
void TestArchiveExtract::extractHerePutsMembersNextToTheArchive()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    const Command *const command = CommandRegistry::instance().find(
        QStringLiteral("file.extractHere"));
    QVERIFY(command);
    QCOMPARE(command->category, QStringLiteral("Files"));
    QCOMPARE(command->title, QStringLiteral("Extract here"));

    selectOnly(source, QStringLiteral("sample.zip"));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extractHere"), context));

    const QString memberPath = m_sourceFolder.path() + QStringLiteral("/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(memberPath), 15000);
    QFile member(memberPath);
    QVERIFY(member.open(QIODevice::ReadOnly));
    QCOMPARE(member.readAll(), QByteArray("hello from the archive"));

    // No "... extracted" folder was made, and the archive was not consumed.
    QVERIFY(!QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/sample extracted")));
    QVERIFY(QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/sample.zip")));

    // The member joins the listing of the folder that holds the archive.
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->indexOf(QStringLiteral("doc.txt")) >= 0, 10000);
    window.close();
}

void TestArchiveExtract::aSecondExtractUsesAFreshFolderName()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    CommandContext context;
    selectOnly(source, QStringLiteral("sample.zip"));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/sample extracted/doc.txt")),
        15000);

    selectOnly(source, QStringLiteral("sample.zip"));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    const QString second =
        m_sourceFolder.path() + QStringLiteral("/sample extracted (2)/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(second), 15000);

    // The first result is untouched rather than silently replaced.
    QVERIFY(QFileInfo::exists(
        m_sourceFolder.path() + QStringLiteral("/sample extracted/doc.txt")));
    window.close();
}

void TestArchiveExtract::refusingWithoutAnArchiveChangesNothing()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    source->focusLister();
    QWidget *const focusBefore = QApplication::focusWidget();
    const QStringList namesBefore = folderNames(m_sourceFolder.path());
    const QStringList settingsBefore = QSettings().allKeys();
    const QStringList historyBefore = source->recentFolders();
    QSignalSpy loaded(source->model(), &DirModel::loaded);

    CommandContext context;
    // Nothing selected at all.
    source->view()->selectionModel()->clearSelection();
    source->view()->selectionModel()->setCurrentIndex(QModelIndex(),
                                                      QItemSelectionModel::NoUpdate);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Select an archive")));
    QCOMPARE(loaded.count(), 0);

    // A plain file is not an archive.
    selectOnly(source, QStringLiteral("plain.txt"));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Select an archive")));

    QCOMPARE(folderNames(m_sourceFolder.path()), namesBefore);
    QVERIFY(!QFileInfo::exists(m_sourceFolder.path() + QStringLiteral("/plain extracted")));
    // No queued job was started for a refused selection either.
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("Copying")));
    QCOMPARE(source->recentFolders(), historyBefore);
    QCOMPARE(QSettings().allKeys(), settingsBefore);
    QCOMPARE(QApplication::focusWidget(), focusBefore);
    QCOMPARE(loaded.count(), 0);
    window.close();
}

QTEST_MAIN(TestArchiveExtract)
#include "test_archiveextract.moc"
