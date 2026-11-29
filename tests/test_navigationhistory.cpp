#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QItemSelectionModel>
#include <QSettings>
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
        && writeFile(root + QStringLiteral("/beta/b1.txt"), 30)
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

// Back, Forward and Up through the real window. The assertions are about the
// cursor and selection a person sees after the folder has loaded again, not
// about the history bookkeeping behind it.
class TestNavigationHistory : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void backAndForwardRestoreCursorAndSelection();
    void goingUpPutsTheCursorOnTheFolderJustLeft();
    void millerColumnsRestoreTheOpenColumnsAndCursor();
    void panelsKeepTheirOwnHistoryAndFocus();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestNavigationHistory::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("NavigationHistoryTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestNavigationHistory::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestNavigationHistory::backAndForwardRestoreCursorAndSelection()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(window.destPanel()->model()->rowCount(), 2, 10000);

    // Leave the source root with a cursor and a second selected row.
    source->selectName(QStringLiteral("alpha"));
    QItemSelectionModel *selection = source->view()->selectionModel();
    const int rootRow = source->model()->indexOf(QStringLiteral("root.txt"));
    QVERIFY(rootRow >= 0);
    selection->select(source->model()->index(rootRow, 0), QItemSelectionModel::Select);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("alpha"), QStringLiteral("root.txt")}));

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.open"), context));
    const QString alphaUri = childUri(m_sourceUri, QStringLiteral("alpha"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alphaUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);

    // Inside the folder, a different multi-selection and current row.
    const int a1Row = source->model()->indexOf(QStringLiteral("a1.txt"));
    const int a2Row = source->model()->indexOf(QStringLiteral("a2.txt"));
    QVERIFY(a1Row >= 0 && a2Row >= 0);
    selection->select(source->model()->index(a1Row, 0), QItemSelectionModel::Select);
    selection->select(source->model()->index(a2Row, 0), QItemSelectionModel::Select);
    selection->setCurrentIndex(source->model()->index(a2Row, 0), QItemSelectionModel::NoUpdate);
    QCOMPARE(source->currentName(), QStringLiteral("a2.txt"));
    QCOMPARE(source->selection(), QStringList({QStringLiteral("a1.txt"), QStringLiteral("a2.txt")}));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyBack"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("alpha"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("alpha"), QStringLiteral("root.txt")}));
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(source->view()));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyForward"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alphaUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("a2.txt"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("a1.txt"), QStringLiteral("a2.txt")}));
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(source->view()));
    window.close();
}

void TestNavigationHistory::goingUpPutsTheCursorOnTheFolderJustLeft()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);

    source->selectName(QStringLiteral("beta"));
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.open"), context));
    const QString betaUri = childUri(m_sourceUri, QStringLiteral("beta"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), betaUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);

    source->selectName(QStringLiteral("b1.txt"));
    QCOMPARE(source->currentName(), QStringLiteral("b1.txt"));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.parent"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("beta"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("beta")}));
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(source->view()));
    window.close();
}

void TestNavigationHistory::millerColumnsRestoreTheOpenColumnsAndCursor()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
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
    const int rootRow = rootModel->indexOf(QStringLiteral("root.txt"));
    QVERIFY(alphaRow >= 0 && rootRow >= 0);
    const QModelIndex alphaIndex = rootModel->index(alphaRow, 0);
    rootColumn->selectionModel()->select(alphaIndex, QItemSelectionModel::ClearAndSelect);
    rootColumn->selectionModel()->select(rootModel->index(rootRow, 0),
                                         QItemSelectionModel::Select);
    rootColumn->selectionModel()->setCurrentIndex(alphaIndex, QItemSelectionModel::NoUpdate);

    // Activate the folder as a double click would. The off-screen platform does
    // not deliver the view's own double-click activation, so emit the same
    // signal the view emits to the Miller browser's navigation slot.
    QVERIFY(QMetaObject::invokeMethod(rootColumn, "itemActivated", Qt::DirectConnection,
                                      Q_ARG(QModelIndex, alphaIndex)));
    const QString alphaUri = childUri(m_sourceUri, QStringLiteral("alpha"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alphaUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->openUris().size(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 2, 10000);

    ListerView *alphaColumn = miller->visibleListView();
    QVERIFY(alphaColumn != rootColumn);
    auto *alphaModel = qobject_cast<DirModel *>(alphaColumn->model());
    QVERIFY(alphaModel);
    const int a1Row = alphaModel->indexOf(QStringLiteral("a1.txt"));
    const int a2Row = alphaModel->indexOf(QStringLiteral("a2.txt"));
    QVERIFY(a1Row >= 0 && a2Row >= 0);
    alphaColumn->selectionModel()->select(alphaModel->index(a1Row, 0),
                                          QItemSelectionModel::ClearAndSelect);
    alphaColumn->selectionModel()->select(alphaModel->index(a2Row, 0),
                                          QItemSelectionModel::Select);
    alphaColumn->selectionModel()->setCurrentIndex(alphaModel->index(a2Row, 0),
                                                   QItemSelectionModel::NoUpdate);
    QCOMPARE(source->currentName(), QStringLiteral("a2.txt"));

    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyBack"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->openUris(), QStringList({m_sourceUri}), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("alpha"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("alpha"), QStringLiteral("root.txt")}));

    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyForward"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alphaUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->openUris(), QStringList({m_sourceUri, alphaUri}), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("a2.txt"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("a1.txt"), QStringLiteral("a2.txt")}));
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(miller->visibleListView()));

    // Up collapses the column stack to the parent and selects the folder the
    // user just left, just as it does in the flat views.
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.parent"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->openUris(), QStringList({m_sourceUri}), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("alpha"), 5000);
    QCOMPARE(source->selection(), QStringList({QStringLiteral("alpha")}));
    window.close();
}

void TestNavigationHistory::panelsKeepTheirOwnHistoryAndFocus()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);

    CommandContext context;
    window.setActivePanel(source);
    source->selectName(QStringLiteral("alpha"));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.open"), context));
    const QString alphaUri = childUri(m_sourceUri, QStringLiteral("alpha"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alphaUri, 10000);

    window.setActivePanel(dest);
    dest->selectName(QStringLiteral("other"));
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.open"), context));
    const QString otherUri = childUri(m_destUri, QStringLiteral("other"));
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), otherUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 1, 10000);
    dest->selectName(QStringLiteral("one.txt"));

    // Back acts on the panel the window considers active and restores that
    // panel's cursor. The other side keeps its own folder, cursor and history.
    window.setActivePanel(source);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyBack"), context));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), m_sourceUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentName(), QStringLiteral("alpha"), 5000);
    QCOMPARE(dest->uri(), otherUri);
    QCOMPARE(dest->currentName(), QStringLiteral("one.txt"));
    QCOMPARE(window.activePanel(), source);

    window.setActivePanel(dest);
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("lister.historyBack"), context));
    QTRY_COMPARE_WITH_TIMEOUT(dest->uri(), m_destUri, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->currentName(), QStringLiteral("other"), 5000);
    QCOMPARE(dest->selection(), QStringList({QStringLiteral("other")}));
    QCOMPARE(source->uri(), m_sourceUri);
    QCOMPARE(source->currentName(), QStringLiteral("alpha"));
    QCOMPARE(window.activePanel(), dest);
    QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(dest->view()));
    window.close();
}

QTEST_MAIN(TestNavigationHistory)
#include "test_navigationhistory.moc"
