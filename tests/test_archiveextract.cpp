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

#include <memory>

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

// True when the row was found and selected. A missing row is a failure the
// case reports at once, instead of a command that quietly runs with nothing
// selected and a fifteen-second wait for a file that was never asked for.
bool selectOnly(Panel *panel, const QString &name)
{
    DirModel *model = panel->model();
    const int row = model->indexOf(name);
    if (row < 0)
        return false;
    panel->view()->selectionModel()->setCurrentIndex(model->index(row, 0),
                                                     QItemSelectionModel::ClearAndSelect);
    return true;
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
    void cleanup();
    void extractCreatesANewFolderAndDoesNotMerge();
    void extractHerePutsMembersNextToTheArchive();
    void aSecondExtractUsesAFreshFolderName();
    void refusingWithoutAnArchiveChangesNothing();

private:
    QString sourcePath() const { return m_case ? m_case->path() + QStringLiteral("/source") : QString(); }
    QString destPath() const { return m_case ? m_case->path() + QStringLiteral("/dest") : QString(); }

    QTemporaryDir m_config;
    // A fresh root for every case. No case can see a folder, an archive or an
    // extracted result that an earlier one left, and a handle the previous
    // window still held cannot block this case's setup.
    std::unique_ptr<QTemporaryDir> m_case;
    QString m_sourceUri;
    QString m_destUri;
};

void TestArchiveExtract::initTestCase()
{
    QVERIFY(m_config.isValid());

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("ArchiveExtractTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
}

void TestArchiveExtract::init()
{
    // A ZIP with one member, built through the same archive backend the app
    // uses, so the fixture does not depend on an external zip program.
    m_case = std::make_unique<QTemporaryDir>();
    QVERIFY(m_case->isValid());
    QVERIFY(QDir().mkpath(sourcePath()));
    QVERIFY(QDir().mkpath(destPath() + QStringLiteral("/other")));

    const QString staged = m_case->path() + QStringLiteral("/doc.txt");
    QVERIFY(writeFile(staged, QStringLiteral("hello from the archive")));
    const QString archivePath = sourcePath() + QStringLiteral("/sample.zip");
    ArchiveBackend backend;
    const VfsUri root = VfsUri::parse(QStringLiteral("archive://") + archivePath);
    QString error;
    QVERIFY2(backend.put(root, QStringLiteral("doc.txt"), staged, &error), qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(QFileInfo::exists(archivePath));
    QVERIFY(writeFile(sourcePath() + QStringLiteral("/plain.txt"),
                      QStringLiteral("not an archive")));

    m_sourceUri = QUrl::fromLocalFile(sourcePath()).toString();
    m_destUri = QUrl::fromLocalFile(destPath()).toString();

    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestArchiveExtract::cleanup()
{
    // The window of the case is gone by now, so the whole tree can go. A
    // removal that fails leaves an unused folder in the system temp; the next
    // case has its own root and is not affected.
    m_case.reset();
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

    QVERIFY(selectOnly(source, QStringLiteral("sample.zip")));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));

    const QString resultPath = sourcePath() + QStringLiteral("/sample extracted/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(resultPath), 15000);
    QFile result(resultPath);
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll(), QByteArray("hello from the archive"));

    // Nothing was merged next to the archive, and the archive itself is intact.
    QVERIFY(!QFileInfo::exists(sourcePath() + QStringLiteral("/doc.txt")));
    QVERIFY(QFileInfo::exists(sourcePath() + QStringLiteral("/sample.zip")));

    // The new folder appears in the panel the extraction was aimed at.
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->indexOf(QStringLiteral("sample extracted")) >= 0,
                             10000);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("extracted"))
            || window.statusBar()->currentMessage().contains(QStringLiteral("Done")));
    // Let the job report before the window goes away, so the test never
    // destroys a window while its worker still writes.
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);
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

    QVERIFY(selectOnly(source, QStringLiteral("sample.zip")));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extractHere"), context));

    const QString memberPath = sourcePath() + QStringLiteral("/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(memberPath), 15000);
    QFile member(memberPath);
    QVERIFY(member.open(QIODevice::ReadOnly));
    QCOMPARE(member.readAll(), QByteArray("hello from the archive"));

    // No "... extracted" folder was made, and the archive was not consumed.
    QVERIFY(!QFileInfo::exists(sourcePath() + QStringLiteral("/sample extracted")));
    QVERIFY(QFileInfo::exists(sourcePath() + QStringLiteral("/sample.zip")));

    // The member joins the listing of the folder that holds the archive.
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->indexOf(QStringLiteral("doc.txt")) >= 0, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);
    window.close();
}

void TestArchiveExtract::aSecondExtractUsesAFreshFolderName()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    CommandContext context;
    QVERIFY(selectOnly(source, QStringLiteral("sample.zip")));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo::exists(sourcePath() + QStringLiteral("/sample extracted/doc.txt")), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);

    QVERIFY(selectOnly(source, QStringLiteral("sample.zip")));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    const QString second = sourcePath() + QStringLiteral("/sample extracted (2)/doc.txt");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(second), 15000);

    // The first result is untouched rather than silently replaced.
    QVERIFY(QFileInfo::exists(sourcePath() + QStringLiteral("/sample extracted/doc.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);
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
    const QStringList namesBefore = folderNames(sourcePath());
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
    QVERIFY(selectOnly(source, QStringLiteral("plain.txt")));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.extract"), context));
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Select an archive")));

    QCOMPARE(folderNames(sourcePath()), namesBefore);
    QVERIFY(!QFileInfo::exists(sourcePath() + QStringLiteral("/plain extracted")));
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
