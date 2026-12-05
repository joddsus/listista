#include <QtTest/QtTest>

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QSettings>
#include <QShortcut>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_local.h"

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

} // namespace

// The window chrome that no other suite drives: the keyboard, the generated
// menus, the settings the window writes itself, and a drop on the file list.
class TestWindowUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void tabKeyIsNotStolenFromTextFields();
    void menuActionsNameTheirKey();
    void droppedFolderSymlinkStaysALink();
    void newTabKeepsTheActiveSide();
    void unreadableWorkspaceFallsBackToTheId();
    void legacyKeymapDoesNotOverrideTheNewId();
    void firstRunSavesTheSession();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestWindowUi::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(writeFile(m_sourceFolder.path() + QStringLiteral("/a.txt"), QByteArray("x")));
    QVERIFY(writeFile(m_destFolder.path() + QStringLiteral("/b.txt"), QByteArray("y")));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WindowUiTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestWindowUi::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
    QCOMPARE(settings.status(), QSettings::NoError);
}

void TestWindowUi::tabKeyIsNotStolenFromTextFields()
{
    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);

    // A window-wide Tab shortcut is handled before the focused widget, so it
    // eats Tab in the path bar, the filter bar and every other text field.
    int windowWideTab = 0;
    for (QShortcut *shortcut : window.findChildren<QShortcut *>()) {
        if (shortcut->context() == Qt::WindowShortcut
            && shortcut->key() == QKeySequence(Qt::Key_Tab))
            ++windowWideTab;
    }
    QCOMPARE(windowWideTab, 0);

    // Tab still switches panes from a file list: the binding survives, and a
    // file list routes it through the registry in keyPressEvent.
    QCOMPARE(CommandRegistry::instance().commandFor(QKeySequence(Qt::Key_Tab)),
             QStringLiteral("panel.next"));
    QVERIFY(source->view());
    QVERIFY(dest);
    window.close();
}

void TestWindowUi::menuActionsNameTheirKey()
{
    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);

    CommandRegistry &registry = CommandRegistry::instance();
    int checked = 0;
    for (QAction *top : window.menuBar()->actions()) {
        if (!top->menu())
            continue;
        for (QAction *action : top->menu()->actions()) {
            if (action->isSeparator() || action->menu())
                continue;
            const QString title = action->text().section(QLatin1Char('\t'), 0, 0);
            const Command *command = nullptr;
            for (const Command &candidate : registry.all()) {
                if (candidate.title == title) {
                    command = &candidate;
                    break;
                }
            }
            if (!command)
                continue;
            const QString shortcut = registry.shortcutFor(command->id);
            if (shortcut.isEmpty())
                continue;
            ++checked;
            QCOMPARE(action->text(), title + QLatin1Char('\t') + shortcut);
        }
    }
    QVERIFY2(checked > 20, qPrintable(QString::number(checked)));
    window.close();
}

void TestWindowUi::droppedFolderSymlinkStaysALink()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString real = dir.path() + QStringLiteral("/real");
    QVERIFY(QDir().mkpath(real));
    const QString link = dir.path() + QStringLiteral("/link");
    QVERIFY(QFile::link(real, link));

    DirModel model;
    model.setUri(QUrl::fromLocalFile(dir.path()).toString());

    QVector<FileOps::CopyItem> captured;
    bool move = true;
    QObject::connect(&model, &DirModel::transferRequested,
                     [&captured, &move](const QVector<FileOps::CopyItem> &items,
                                        const QString &, bool moveFiles) {
                         captured = items;
                         move = moveFiles;
                     });

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(link)});
    QVERIFY(model.dropMimeData(&mime, Qt::CopyAction, -1, -1, QModelIndex()));
    QCOMPARE(captured.size(), 1);
    // The dropped link is a link: copying it must not copy the folder it
    // names, which is what isDir would ask the transfer to do.
    QVERIFY(!captured.first().isDir);
    QVERIFY(!move);
}

void TestWindowUi::newTabKeepsTheActiveSide()
{
    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    window.setActivePanel(window.destPanel());

    // A new tab used to force the left panel active: in Einn and Askr only
    // the active panel is visible, so the user's panel disappeared.
    CommandContext context;
    CommandRegistry::instance().run(QStringLiteral("tab.new"), context);
    QCOMPARE(window.activePanel(), window.destPanel());

    QTabWidget *tabs = window.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 2);
    window.close();
}

void TestWindowUi::unreadableWorkspaceFallsBackToTheId()
{
    QSettings settings;
    // A workspace value that is not a number is not workspace 0; the readable
    // id decides instead of opening the default two-panel layout.
    settings.setValue(QStringLiteral("workspace/current"), QStringLiteral("smidja"));
    settings.setValue(QStringLiteral("workspace/id"), QStringLiteral("einn"));
    settings.sync();

    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    // Einn shows one panel, so the destination panel is explicitly hidden.
    QVERIFY(window.destPanel()->isHidden());
    window.close();
}

void TestWindowUi::legacyKeymapDoesNotOverrideTheNewId()
{
    QSettings settings;
    // An upgraded configuration holds both the old workspace command id and
    // the new one; the new key must win whatever order the file lists them
    // in, and the INI file lists the old one last.
    settings.setValue(QStringLiteral("keymap/view.simple"), QStringLiteral("F8"));
    settings.setValue(QStringLiteral("keymap/view.einn"), QStringLiteral("F9"));
    settings.sync();

    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);

    CommandRegistry &registry = CommandRegistry::instance();
    QCOMPARE(registry.shortcutsFor(QStringLiteral("view.einn")),
             QStringList{QStringLiteral("F9")});
    window.close();
}

void TestWindowUi::firstRunSavesTheSession()
{
    // A first launch has no configuration folder at all. The window used to
    // rely on a raw QSettings write to create it; with the writes routed
    // through the validated writer, nothing was saved and the session was
    // forgotten at every exit.
    QTemporaryDir fresh;
    QVERIFY(fresh.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, fresh.path());

    QSettings probe;
    const QString path = probe.fileName();
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!QFileInfo::exists(QFileInfo(path).absolutePath()));

    MainWindow window{m_sourceUri};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    window.close();

    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    QSettings saved(path, QSettings::IniFormat);
    QCOMPARE(saved.value(QStringLiteral("startup/source")).toString(), m_sourceUri);

    // Leave the suite's own configuration path in place for the next test.
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
}

QTEST_MAIN(TestWindowUi)
#include "test_windowui.moc"
