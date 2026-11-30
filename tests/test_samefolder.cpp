#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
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
#include "millercolumnsview.h"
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
        && QDir().mkpath(root + QStringLiteral("/beta"))
        && writeFile(root + QStringLiteral("/alpha/a1.txt"), 10)
        && writeFile(root + QStringLiteral("/alpha/a2.txt"), 20)
        && writeFile(root + QStringLiteral("/root.txt"), 40);
}

bool seedDest(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/other"))
        && writeFile(root + QStringLiteral("/other/one.txt"), 10)
        && writeFile(root + QStringLiteral("/dest.txt"), 20);
}

QString childUri(const QString &parent, const QString &name)
{
    return parent + QLatin1Char('/') + name;
}

} // namespace

// "Same folder in other panel" through the real window: the other side must
// really list the folder, the active side must keep focus and its history, and
// a hidden or already-matching other panel must say so instead of pretending.
class TestSameFolder : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void opensTheActiveFolderInTheOtherPanel();
    void millerColumnsOpenTheFolderBeingRead();
    void flatViewOpensTheFolderTheListStartsFrom();
    void refusesWhenTheOtherPanelAlreadyShowsIt();
    void refusesInASinglePanelWorkspace();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestSameFolder::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SameFolderTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestSameFolder::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestSameFolder::opensTheActiveFolderInTheOtherPanel()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);
    QCOMPARE(window.activePanel(), source);

    const Command *command = CommandRegistry::instance().find(
        QStringLiteral("panel.sameFolder"));
    QVERIFY(command);
    QCOMPARE(command->category, QStringLiteral("Windows"));

    const QString alpha = childUri(m_sourceUri, QStringLiteral("alpha"));
    source->setUri(alpha);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("panel.sameFolder"), context));

    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), alpha, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);
    QCOMPARE(dest->model()->indexOf(QStringLiteral("a1.txt")) >= 0, true);

    // The folder is opened for the next copy or move, not instead of the one
    // the user is reading.
    QCOMPARE(window.activePanel(), source);
    QVERIFY(source->isActive());
    QVERIFY(!dest->isActive());
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("other panel")));
    window.close();
}

void TestSameFolder::millerColumnsOpenTheFolderBeingRead()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);

    ListerView *rootColumn = miller->visibleListView();
    QVERIFY(rootColumn);
    auto *rootModel = qobject_cast<DirModel *>(rootColumn->model());
    QVERIFY(rootModel);
    const int alphaRow = rootModel->indexOf(QStringLiteral("alpha"));
    QVERIFY(alphaRow >= 0);
    const QModelIndex alphaIndex = rootModel->index(alphaRow, 0);
    rootColumn->selectionModel()->select(alphaIndex, QItemSelectionModel::ClearAndSelect);
    rootColumn->selectionModel()->setCurrentIndex(alphaIndex, QItemSelectionModel::NoUpdate);
    QVERIFY(QMetaObject::invokeMethod(rootColumn, "itemActivated", Qt::DirectConnection,
                                      Q_ARG(QModelIndex, alphaIndex)));

    const QString alpha = childUri(m_sourceUri, QStringLiteral("alpha"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alpha, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->openUris().size(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 2, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("panel.sameFolder"), context));
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), alpha, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);

    // The source keeps its column stack and the browser mode.
    QVERIFY(source->millerView());
    QCOMPARE(miller->openUris(), QStringList({m_sourceUri, alpha}));
    window.close();
}

void TestSameFolder::flatViewOpensTheFolderTheListStartsFrom()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->setFlatView(true);
    QVERIFY(source->flatView());
    // The flat list reaches into alpha and beta; its folder is still the root.
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 3, 10000);

    const QString alpha = childUri(m_sourceUri, QStringLiteral("alpha"));
    dest->setUri(alpha);
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), alpha, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("panel.sameFolder"), context));

    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 3, 10000);
    QVERIFY(!dest->flatView());
    window.close();
}

void TestSameFolder::refusesWhenTheOtherPanelAlreadyShowsIt()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    dest->setUri(m_sourceUri);
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 3, 10000);

    // A second open of the same folder would reload the listing and add a
    // history entry that Back would only undo.
    QSignalSpy loaded(dest->model(), &DirModel::loaded);
    const int historyDepthBefore = dest->recentFolders().size();

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("panel.sameFolder"), context));
    QCOMPARE(dest->uri(), m_sourceUri);
    QCOMPARE(dest->recentFolders().size(), historyDepthBefore);
    QCOMPARE(loaded.count(), 0);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("already showing")));
    window.close();
}

void TestSameFolder::refusesInASinglePanelWorkspace()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    const QString alpha = childUri(m_sourceUri, QStringLiteral("alpha"));
    dest->setUri(alpha);
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), alpha, 10000);

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("view.singlePanel"), context));
    QTRY_VERIFY_WITH_TIMEOUT(!dest->isVisible(), 10000);
    QVERIFY(source->isVisible());

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("panel.sameFolder"), context));
    QCOMPARE(dest->uri(), alpha);
    QCOMPARE(window.activePanel(), source);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("hidden")));
    window.close();
}

QTEST_MAIN(TestSameFolder)
#include "test_samefolder.moc"
