#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "golocations.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_local.h"

namespace {

bool writeFile(const QString &path, int bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const bool written = file.write(QByteArray(bytes, 'x')) == bytes;
    file.close();
    return written;
}

bool seedSource(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/alpha"))
        && writeFile(root + QStringLiteral("/alpha/a1.txt"), 10)
        && writeFile(root + QStringLiteral("/root.txt"), 20);
}

bool seedDest(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/other"))
        && writeFile(root + QStringLiteral("/other/one.txt"), 10);
}

QStringList folderNames(const QString &path)
{
    return QDir(path).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot,
                                QDir::Name);
}

} // namespace

// Listi's Go menu can jump to the filesystem root, the desktop and the trash.
// The real window must go there, leave the other panel alone, and refuse - with
// no reload, history, settings, focus or filesystem side effect - when the
// platform has no such place or the panel is already there.
class TestGoLocations : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void goToRootMovesOnlyTheActivePanel();
    void goToRootAgainRefusesWithoutSideEffects();
    void goToHomeOpensPathWithReservedCharacters();
    void goToDesktopRefusesWhenMissingThenOpensIt();
    void goToTrashRefusesUntilItExistsThenOpensIt();
    void allThreeAreInTheNavigationCategory();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
    QString m_desktopPath;
    QString m_trashPath;
};

void TestGoLocations::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("GoLocationsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();

    // main() redirected HOME and the XDG folders, so these resolve inside the
    // test's own temporary tree and no real user folder is touched.
    const QString home = QString::fromLocal8Bit(qgetenv("HOME"));
    const QString data = QString::fromLocal8Bit(qgetenv("XDG_DATA_HOME"));
    m_desktopPath = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    m_trashPath = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Trash/files");
    // The HOME/XDG redirect that isolates this suite only takes effect on
    // platforms that honour the freedesktop user-dirs file; on macOS and
    // Windows QStandardPaths resolves the real desktop and trash, so the
    // isolation guarantees do not hold there.
    if (!QDir::cleanPath(m_desktopPath).startsWith(QDir::cleanPath(home)))
        QSKIP("desktop isolation is not available on this platform");
    if (!QDir::cleanPath(m_trashPath).startsWith(QDir::cleanPath(data)))
        QSKIP("trash isolation is not available on this platform");
    QVERIFY2(QDir::cleanPath(m_trashPath).startsWith(QDir::cleanPath(data)),
             qPrintable(m_trashPath));
}

void TestGoLocations::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestGoLocations::goToRootMovesOnlyTheActivePanel()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 1, 10000);
    QCOMPARE(window.activePanel(), source);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.root"), context));

    const QString rootUri = QUrl::fromLocalFile(QDir::rootPath()).toString();
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), rootUri, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    QCOMPARE(dest->uri(), m_destUri);
    QVERIFY(source->canGoBack());
    QCOMPARE(window.activePanel(), source);
    QCOMPARE(QApplication::focusWidget(),
             static_cast<QWidget *>(source->visibleListView()));
    window.close();
}

void TestGoLocations::goToRootAgainRefusesWithoutSideEffects()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.root"), context));
    const QString rootUri = QUrl::fromLocalFile(QDir::rootPath()).toString();
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), rootUri, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);

    const QStringList historyBefore = source->recentFolders();
    const QStringList settingsBefore = QSettings().allKeys();
    const QStringList rootNamesBefore = folderNames(QDir::rootPath());
    QWidget *const focusBefore = QApplication::focusWidget();
    QSignalSpy loaded(source->model(), &DirModel::loaded);

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.root"), context));
    QCOMPARE(source->uri(), rootUri);
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(source->recentFolders(), historyBefore);
    QCOMPARE(QSettings().allKeys(), settingsBefore);
    QCOMPARE(folderNames(QDir::rootPath()), rootNamesBefore);
    QCOMPARE(QApplication::focusWidget(), focusBefore);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("already at")));
    window.close();
}

void TestGoLocations::goToHomeOpensPathWithReservedCharacters()
{
    const QString homePath = QDir::homePath();
    if (!homePath.contains(QLatin1Char('#')) || !homePath.contains(QLatin1Char('%')))
        QSKIP("this platform does not keep the redirected HOME path");

    const QString marker = homePath + QStringLiteral("/home marker.txt");
    QVERIFY(writeFile(marker, 7));

    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    // QUrl::fromLocalFile() would encode '#' and '%' in the home path, so the
    // panel would try to list a folder whose name still contains "%23" and
    // "%25". The home folder has to open under its real path.
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.home"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), QStringLiteral("file://") + homePath, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->indexOf(QStringLiteral("home marker.txt")) >= 0,
                             10000);
    window.close();
}

void TestGoLocations::goToDesktopRefusesWhenMissingThenOpensIt()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 1, 10000);

    QVERIFY(!QFileInfo::exists(m_desktopPath));
    source->focusLister();
    QWidget *const focusBefore = QApplication::focusWidget();
    const QStringList namesBefore = folderNames(m_sourceFolder.path());
    const QStringList settingsBefore = QSettings().allKeys();
    const QStringList historyBefore = source->recentFolders();
    QSignalSpy loaded(source->model(), &DirModel::loaded);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.desktop"), context));
    QCOMPARE(source->uri(), m_sourceUri);
    QVERIFY(!QFileInfo::exists(m_desktopPath)); // the refusal must not create it
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(source->recentFolders(), historyBefore);
    QCOMPARE(QSettings().allKeys(), settingsBefore);
    QCOMPARE(folderNames(m_sourceFolder.path()), namesBefore);
    QCOMPARE(QApplication::focusWidget(), focusBefore);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("desktop")));

    QVERIFY(QDir().mkpath(m_desktopPath));
    QVERIFY(writeFile(m_desktopPath + QStringLiteral("/desktop.txt"), 10));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.desktop"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), QStringLiteral("file://") + m_desktopPath, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);
    QCOMPARE(dest->uri(), m_destUri);
    QCOMPARE(window.activePanel(), source);
    window.close();
}

void TestGoLocations::goToTrashRefusesUntilItExistsThenOpensIt()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    QVERIFY(!QFileInfo::exists(m_trashPath));
    source->focusLister();
    QWidget *const focusBefore = QApplication::focusWidget();
    const QStringList settingsBefore = QSettings().allKeys();
    const QStringList historyBefore = source->recentFolders();
    QSignalSpy loaded(source->model(), &DirModel::loaded);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.trash"), context));
    QCOMPARE(source->uri(), m_sourceUri);
    QVERIFY(!QFileInfo::exists(m_trashPath)); // opening the trash must not create it
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(source->recentFolders(), historyBefore);
    QCOMPARE(QSettings().allKeys(), settingsBefore);
    QCOMPARE(QApplication::focusWidget(), focusBefore);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("trash")));

    QVERIFY(QDir().mkpath(m_trashPath));
    QVERIFY(writeFile(m_trashPath + QStringLiteral("/deleted.txt"), 10));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.trash"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), QStringLiteral("file://") + m_trashPath,
                              10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);
    QCOMPARE(dest->uri(), m_destUri);
    window.close();
}

void TestGoLocations::allThreeAreInTheNavigationCategory()
{
    const QStringList ids = {QStringLiteral("lister.root"), QStringLiteral("lister.desktop"),
                             QStringLiteral("lister.trash")};
    for (const QString &id : ids) {
        const Command *command = CommandRegistry::instance().find(id);
        QVERIFY2(command, qPrintable(id));
        QCOMPARE(command->category, QStringLiteral("Navigation"));
        QVERIFY(!command->title.isEmpty());
    }
}

int main(int argc, char *argv[])
{
    // QStandardPaths reads HOME and the XDG variables, so the redirect has to
    // happen before QApplication is created. These temporary folders also give
    // the suite a desktop and a trash it can create and remove itself.
    QTemporaryDir homeRoot;
    QTemporaryDir config;
    QTemporaryDir data;
    if (!homeRoot.isValid() || !config.isValid() || !data.isValid())
        return 1;

    // A home folder with legal characters that a URL encoder would escape:
    // the Go commands must open the real folder, not a literal "%23" / "%25".
    const QString homePath = homeRoot.path() + QStringLiteral("/Home #100%");
    if (!QDir().mkpath(homePath))
        return 1;
    qputenv("HOME", homePath.toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", config.path().toLocal8Bit());
    qputenv("XDG_DATA_HOME", data.path().toLocal8Bit());

    QFile userDirs(config.path() + QStringLiteral("/user-dirs.dirs"));
    if (userDirs.open(QIODevice::WriteOnly | QIODevice::Text)) {
        userDirs.write("XDG_DESKTOP_DIR=\"$HOME/Desktop\"\n");
        userDirs.close();
    }

    QApplication app(argc, argv);
    TestGoLocations test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_golocations.moc"
