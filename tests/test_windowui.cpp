#include <QtTest/QtTest>

#include <QAction>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QSettings>
#include <QShortcut>
#include <QSignalSpy>
#include <QStatusBar>
#include <QAbstractButton>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QLineEdit>
#include <QSet>
#include <QTimer>
#include <QTreeWidget>

#include <atomic>
#include <memory>

#include <sys/stat.h>
#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include "command.h"
#include "testplatform.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "millercolumnsview.h"
#include "panel.h"
#include "rawname.h"
#include "searchtask.h"
#include "findresults.h"
#include "shelf.h"
#include "memoryremote.h"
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

// A menu action named by the command it runs, falling back to its title so
// a build without the id still shows what the menu offered.
QAction *menuAction(QMenu *menu, const QString &commandId, const QString &title)
{
    if (!menu)
        return nullptr;
    for (QAction *action : menu->actions()) {
        if (action->isSeparator() || action->menu())
            continue;
        if (action->data().toString() == commandId)
            return action;
        if (action->text().section(QLatin1Char('\t'), 0, 0) == title)
            return action;
    }
    return nullptr;
}

QMenu *menuFor(MainWindow &window, const QString &title)
{
    for (QAction *top : window.menuBar()->actions()) {
        if (top->menu() && top->text() == title)
            return top->menu();
    }
    return nullptr;
}

// What one real Preferences dialog showed and whether pressing its buttons
// went through. The dialog is modal, so a single-shot timer fills this in
// from inside QDialog::exec's own event loop.
struct PreferencesProbe
{
    bool sawDialog = false;
    bool sawCheckbox = false;
    bool sawHelp = false;
    bool uncheckedByDefault = false;
    bool labelNamesEveryKey = false;
    bool laidOutWithoutClipping = false;
    bool imageSaved = false;
    bool imageHasContent = false;
    bool pressedOk = false;
    QSize dialogSize;
    QSize dialogMinimum;
    QSize checkboxSize;
    QSize checkboxHint;
    QSize helpSize;
    QSize imageSize;
    int helpNeededHeight = 0;
    QString text;
    QString helpText;
    QString imagePath;
};

// Inspects the modal Preferences dialog, optionally turns the Commander
// checkbox on, grabs the dialog as a PNG and then presses OK.
void inspectPreferencesDialog(PreferencesProbe &probe, bool pressCheckbox,
                              const QString &imagePath)
{
    auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if (!dialog)
        return;
    probe.sawDialog = true;
    probe.dialogSize = dialog->size();
    probe.dialogMinimum = dialog->minimumSizeHint();

    auto *commander = dialog->findChild<QCheckBox *>(QStringLiteral("commanderKeys"));
    if (commander) {
        probe.sawCheckbox = true;
        probe.text = commander->text();
        probe.checkboxSize = commander->size();
        probe.checkboxHint = commander->sizeHint();
        probe.uncheckedByDefault = !commander->isChecked();
    }

    auto *help = dialog->findChild<QLabel *>(QStringLiteral("commanderKeysHelp"));
    if (help) {
        probe.sawHelp = true;
        probe.helpText = help->text();
        probe.helpSize = help->size();
        const int needed = help->heightForWidth(help->width());
        probe.helpNeededHeight = needed < 0 ? help->sizeHint().height() : needed;
    }

    const QString all = probe.text + QLatin1Char(' ') + probe.helpText;
    probe.labelNamesEveryKey =
        all.contains(QLatin1String("F3 view"))
        && all.contains(QLatin1String("F4 edit"))
        && all.contains(QLatin1String("F5 copy"))
        && all.contains(QLatin1String("F6 move"))
        && all.contains(QLatin1String("F7 new folder"))
        && all.contains(QLatin1String("F8 delete"))
        && all.contains(QLatin1String("alongside the normal shortcuts"))
        && all.contains(QLatin1String("Off by default"));

    // Nothing may hang past the dialog's edges: the dialog itself has to be
    // as large as its layout asks for, the checkbox as wide as its own text,
    // and the wrapped explanation as tall as its own wrapping asks for.
    probe.laidOutWithoutClipping =
        probe.sawCheckbox && probe.sawHelp
        && probe.dialogSize.width() >= probe.dialogMinimum.width()
        && probe.dialogSize.height() >= probe.dialogMinimum.height()
        && probe.checkboxSize.width() >= probe.checkboxHint.width()
        && probe.checkboxSize.height() >= probe.checkboxHint.height()
        && probe.helpSize.height() >= probe.helpNeededHeight
        && dialog->rect().contains(commander->geometry().bottomLeft())
        && dialog->rect().contains(commander->geometry().topRight())
        && dialog->rect().contains(help->geometry().bottomLeft());

    if (pressCheckbox && commander) {
        // Press the control as a person would. A QCheckBox only toggles over
        // its indicator and label (QCheckBox::hitButton), and its label ends
        // well before the middle of the wide row, so click the indicator.
        QTest::mouseClick(commander, Qt::LeftButton, Qt::NoModifier,
                          QPoint(commander->height() / 2, commander->height() / 2));
    }

    const QPixmap pixmap = dialog->grab();
    probe.imageSize = pixmap.size();
    if (!imagePath.isEmpty()) {
        probe.imagePath = imagePath;
        probe.imageSaved = !pixmap.isNull() && pixmap.save(imagePath);
        const QImage image = pixmap.toImage();
        QSet<QRgb> colors;
        for (int y = 0; y < image.height() && colors.size() <= 8; y += 4) {
            for (int x = 0; x < image.width() && colors.size() <= 8; x += 4)
                colors.insert(image.pixel(x, y));
        }
        probe.imageHasContent = colors.size() > 8;
    }

    if (auto *buttons = dialog->findChild<QDialogButtonBox *>()) {
        if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) {
            probe.pressedOk = true;
            QTest::mouseClick(ok, Qt::LeftButton, Qt::NoModifier,
                              ok->rect().center());
        }
    }
}

#if defined(Q_OS_UNIX)
bool createRawFile(const QByteArray &path, const QByteArray &content)
{
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    const bool written = ::write(fd, content.constData(), size_t(content.size())) >= 0;
    ::close(fd);
    return written;
}

QByteArray readRawFile(const QByteArray &path)
{
    QByteArray data;
    const int fd = ::open(path.constData(), O_RDONLY);
    if (fd < 0)
        return data;
    char buffer[64 * 1024];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got <= 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(fd);
    return data;
}
#endif

// Catches QDesktopServices::openUrl("file:...") so a test can see the exact
// URL a raw-named binary is handed to the system, without launching anything.
class UrlCatcher : public QObject
{
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void handle(const QUrl &url) { urls.append(url); }
};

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
    void commanderFunctionKeysAreOptIn();
    void preferencesDialogShowsAndPersistsTheCommanderKeyset();
    void firstRunSavesTheSession();
    void openTabsSurviveARestart();
    void sessionWithUnusableTabsIsSanitised();
    void damagedSessionFallsBackToTheOldLayout();
    void hiddenPlacesSurviveARestart();
    void unreadableViewToggleKeepsTheWorkspaceDefault();
    void contextMenuFollowsThePaneState();
    void menusMarkTogglesAsChecked();
    void menuBarFollowsTheActivePane();
    void automaticRefreshKeepsTheSelectionAndCurrent();
    void hiddenToggleAndFilterKeepTheSelectionAndCurrent();
    void millerColumnsKeepTheirPlaceAcrossRescans();
    void dropsBetweenPanesAndTooltips();
    void multiFileDropsAndStaleMime();
    void crossFilesystemAndUnwritableDrops();
    void readOnlyCopyIsRefusedInTheStatusLine();
    void readOnlyCommandsRefuseInTheStatusLine();
    void rawNamedTextFileOpensEditsAndSavesInBuiltInEditor();
    void rawNamedBinaryOpensExternally();
    void rawNamedTextSaveConflictOverwrite();
    void rawNamedTextSaveConflictReload();
    void remoteDeleteKeepsNewEntryAndShowsPerPathReceipt();
    void remoteDeleteWithoutAnAnswerShowsReceiptAndKeepsFiles();
    void diskUsageDialogShowsRecursiveFolderSizesAndLargestItems();
    void findResultsListIsSortableMultiSelectAndSendsToShelf();
    void remoteFindResultsRedactCredentialsAndSortMissingLast();
    void findResultsCancelShowsCancelledAndRerunHasFreshResults();
    void findResultsLargeTableStaysFast();
    void preferencesDialogTurnsFolderSizesOffAndOn();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QTemporaryDir m_secondFolder;
    QTemporaryDir m_emptyFolder;
    QString m_sourceUri;
    QString m_destUri;
    QString m_secondUri;
    QString m_emptyUri;
};

void TestWindowUi::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(m_secondFolder.isValid());
    QVERIFY(m_emptyFolder.isValid());
    QVERIFY(writeFile(m_sourceFolder.path() + QStringLiteral("/a.txt"), QByteArray("x")));
    QVERIFY(writeFile(m_destFolder.path() + QStringLiteral("/b.txt"), QByteArray("y")));
    QVERIFY(writeFile(m_secondFolder.path() + QStringLiteral("/c.txt"), QByteArray("z")));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WindowUiTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
    m_secondUri = QUrl::fromLocalFile(m_secondFolder.path()).toString();
    m_emptyUri = QUrl::fromLocalFile(m_emptyFolder.path()).toString();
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
    if (!TestPlatform::canCreateSymlinks(dir.path()))
        QSKIP("This machine cannot make symbolic links, so the drop has no link to keep.");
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

void TestWindowUi::commanderFunctionKeysAreOptIn()
{
    CommandRegistry &registry = CommandRegistry::instance();

    // The default keys use no function key at all; F5 is what a laptop sends
    // for volume and is out of reach on many keyboards.
    MainWindow window{m_sourceUri};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    QCOMPARE(registry.shortcutsFor(QStringLiteral("file.copy")),
             QStringList{QStringLiteral("Alt+C")});
    QVERIFY(registry.commandFor(QKeySequence(Qt::Key_F5)).isEmpty());
    window.close();

    // The Commander keyset is one setting away: it adds F3–F8 next to the
    // plain combos instead of replacing them, so both keysets work.
    QSettings settings;
    settings.setValue(QStringLiteral("keys/commander"), true);
    settings.sync();

    MainWindow commanderWindow{m_sourceUri};
    QTRY_COMPARE_WITH_TIMEOUT(commanderWindow.sourcePanel()->model()->rowCount(), 1, 10000);
    QCOMPARE(registry.shortcutsFor(QStringLiteral("file.copy")),
             (QStringList{QStringLiteral("Alt+C"), QStringLiteral("F5")}));
    QCOMPARE(registry.shortcutsFor(QStringLiteral("file.mkdir")),
             (QStringList{QStringLiteral("Ctrl+Shift+N"), QStringLiteral("F7")}));
    QCOMPARE(registry.commandFor(QKeySequence(Qt::Key_F5)), QStringLiteral("file.copy"));

    // Each preset key is a real window shortcut, so it fires even when no file
    // list has focus.
    bool f5IsGlobal = false;
    for (QShortcut *shortcut : commanderWindow.findChildren<QShortcut *>()) {
        if (shortcut->key() == QKeySequence(Qt::Key_F5)
            && shortcut->context() == Qt::WindowShortcut)
            f5IsGlobal = true;
    }
    QVERIFY2(f5IsGlobal, "the Commander F5 was not a window-wide shortcut");
    commanderWindow.close();
}

void TestWindowUi::preferencesDialogShowsAndPersistsTheCommanderKeyset()
{
    CommandRegistry &registry = CommandRegistry::instance();
    // The screenshot goes into this case's own folder. A fixed name in the
    // working directory was shared by every suite that ran in the same build
    // directory, and one run removing it made another run's check fail.
    QTemporaryDir shots;
    QVERIFY(shots.isValid());
    // Set LISTISTA_SCREENSHOT_DIR to write the README capture into the docs.
    const QString docsDir = qEnvironmentVariable("LISTISTA_SCREENSHOT_DIR");
    QString imagePath = shots.filePath(QStringLiteral("preferences-commander.png"));
    if (!docsDir.isEmpty()) {
        QDir().mkpath(docsDir);
        imagePath = QDir(docsDir).filePath(QStringLiteral("preferences.png"));
    }

    MainWindow window{m_sourceUri};
    window.resize(900, 600);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);

    // Ctrl+, opens a modal dialog, so the probe runs from a single-shot timer
    // inside QDialog::exec's own event loop: it inspects the real widgets,
    // presses the checkbox and OK, and grabs the dialog as a PNG.
    PreferencesProbe probe;
    QTimer::singleShot(300, [&probe, imagePath]() {
        inspectPreferencesDialog(probe, true, imagePath);
    });
    CommandContext context;
    QVERIFY(registry.run(QStringLiteral("app.preferences"), context));

    QVERIFY2(probe.sawDialog, "the Preferences dialog never opened");
    QVERIFY2(probe.pressedOk, "the Preferences dialog had no OK button");
    QVERIFY2(probe.sawCheckbox, "the Commander function-key checkbox is missing");
    QVERIFY2(probe.sawHelp, "the checkbox has no explanation");
    QVERIFY2(probe.uncheckedByDefault,
             "the Commander keyset was already on in a fresh window");
    QVERIFY2(probe.labelNamesEveryKey,
             qPrintable(QStringLiteral("the label does not describe the preset: %1 / %2")
                            .arg(probe.text, probe.helpText)));
    QVERIFY2(probe.laidOutWithoutClipping,
             qPrintable(QStringLiteral("the dialog is %1x%2 (needs %3x%4), checkbox "
                                        "%5x%6 (needs %7x%8), explanation %9 tall "
                                        "(needs %10)")
                            .arg(probe.dialogSize.width())
                            .arg(probe.dialogSize.height())
                            .arg(probe.dialogMinimum.width())
                            .arg(probe.dialogMinimum.height())
                            .arg(probe.checkboxSize.width())
                            .arg(probe.checkboxSize.height())
                            .arg(probe.checkboxHint.width())
                            .arg(probe.checkboxHint.height())
                            .arg(probe.helpSize.height())
                            .arg(probe.helpNeededHeight)));
    QVERIFY2(probe.imageSaved, "could not save the Preferences screenshot");
    QVERIFY2(!probe.imageSize.isEmpty(), "the Preferences screenshot is empty");
    QVERIFY2(probe.imageHasContent, "the Preferences screenshot is blank");
    QVERIFY2(probe.imageSize.width() >= probe.dialogSize.width()
                 && probe.imageSize.height() >= probe.dialogSize.height(),
             "the screenshot does not cover the whole dialog");
    QVERIFY2(QFile::exists(imagePath), "the Preferences screenshot is not on disk");

    // Pressing the checkbox went through the validated settings writer, and
    // the bindings changed in this window at once.
    {
        const QSettings saved;
        QVERIFY2(saved.value(QStringLiteral("keys/commander")).toBool(),
                 "the checkbox did not persist keys/commander");
    }
    QCOMPARE(registry.commandFor(QKeySequence(Qt::Key_F5)), QStringLiteral("file.copy"));

    // A fresh launch reads the saved setting: F3–F8 come back, and the plain
    // combos stay bound next to them.
    {
        MainWindow relaunch{m_sourceUri};
        relaunch.resize(900, 600);
        relaunch.show();
        QTRY_COMPARE_WITH_TIMEOUT(relaunch.sourcePanel()->model()->rowCount(), 1, 10000);
        QCOMPARE(registry.shortcutsFor(QStringLiteral("file.copy")),
                 (QStringList{QStringLiteral("Alt+C"), QStringLiteral("F5")}));
        QCOMPARE(registry.shortcutsFor(QStringLiteral("file.mkdir")),
                 (QStringList{QStringLiteral("Ctrl+Shift+N"), QStringLiteral("F7")}));
        QCOMPARE(registry.commandFor(QKeySequence(Qt::Key_F3)), QStringLiteral("file.view"));
        QCOMPARE(registry.commandFor(QKeySequence(Qt::Key_F8)), QStringLiteral("file.trash"));
        relaunch.close();
    }
    window.close();

    // The same dialog turns the preset off again, and an F-key disappears
    // with it while Alt+C and Ctrl+Shift+N keep working.
    MainWindow offWindow{m_sourceUri};
    offWindow.resize(900, 600);
    offWindow.show();
    QTRY_COMPARE_WITH_TIMEOUT(offWindow.sourcePanel()->model()->rowCount(), 1, 10000);
    PreferencesProbe offProbe;
    QTimer::singleShot(300, [&offProbe]() {
        inspectPreferencesDialog(offProbe, true, QString());
    });
    CommandContext offContext;
    QVERIFY(registry.run(QStringLiteral("app.preferences"), offContext));
    QVERIFY2(offProbe.sawDialog, "the Preferences dialog did not open again");
    QVERIFY2(!offProbe.uncheckedByDefault,
             "the saved preset was not shown as on in the dialog");
    QVERIFY2(offProbe.pressedOk, "the second Preferences dialog had no OK button");
    {
        const QSettings saved;
        QVERIFY2(!saved.value(QStringLiteral("keys/commander")).toBool(),
                 "unchecking the checkbox did not clear keys/commander");
    }
    offWindow.close();

    MainWindow quietWindow{m_sourceUri};
    quietWindow.resize(900, 600);
    quietWindow.show();
    QTRY_COMPARE_WITH_TIMEOUT(quietWindow.sourcePanel()->model()->rowCount(), 1, 10000);
    QVERIFY(registry.commandFor(QKeySequence(Qt::Key_F5)).isEmpty());
    QCOMPARE(registry.shortcutsFor(QStringLiteral("file.copy")),
             QStringList{QStringLiteral("Alt+C")});
    QCOMPARE(registry.shortcutsFor(QStringLiteral("file.mkdir")),
             QStringList{QStringLiteral("Ctrl+Shift+N")});
    quietWindow.close();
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

void TestWindowUi::openTabsSurviveARestart()
{
    {
        MainWindow window{QString()};
        QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);

        // A second tab in another folder, with its right side active. The
        // window used to save only the active tab's pair, so every other tab
        // vanished at the next launch.
        window.setActivePanel(window.destPanel());
        CommandContext context;
        CommandRegistry::instance().run(QStringLiteral("tab.new"), context);
        window.sourcePanel()->setUri(m_secondUri);
        window.setActivePanel(window.destPanel());
        window.destPanel()->focusLister();
        window.close();
    }

    QSettings saved;
    QVERIFY2(saved.contains(QStringLiteral("session/tabs")), qPrintable(saved.fileName()));

    MainWindow restored{QString()};
    auto *tabs = restored.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 2, 10000);
    QCOMPARE(tabs->currentIndex(), 1);
    QCOMPARE(restored.sourcePanel()->uri(), m_secondUri);
    QCOMPARE(restored.activePanel(), restored.destPanel());
    restored.close();
}

void TestWindowUi::sessionWithUnusableTabsIsSanitised()
{
    // A session written by a newer build, next to a tab whose folder is gone:
    // the unknown kind is skipped, the missing folder reopens at home, and the
    // current index that no longer exists falls back to the last tab.
    QJsonArray tabs;
    QJsonObject unknown;
    unknown.insert(QStringLiteral("source"), m_secondUri);
    unknown.insert(QStringLiteral("dest"), m_destUri);
    unknown.insert(QStringLiteral("kind"), QStringLiteral("browser"));
    tabs.append(unknown);
    QJsonObject missing;
    missing.insert(QStringLiteral("source"),
                   QStringLiteral("/listista-no-such-folder/anywhere"));
    missing.insert(QStringLiteral("dest"), m_destUri);
    tabs.append(missing);
    QJsonObject known;
    known.insert(QStringLiteral("source"), m_secondUri);
    known.insert(QStringLiteral("dest"), m_destUri);
    known.insert(QStringLiteral("active"), QStringLiteral("dest"));
    tabs.append(known);

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("tabs"), tabs);
    root.insert(QStringLiteral("current"), 9);

    QSettings settings;
    settings.setValue(QStringLiteral("session/tabs"),
                      QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
    settings.sync();

    MainWindow window{QString()};
    auto *tabWidget = window.findChild<QTabWidget *>();
    QVERIFY(tabWidget);
    QTRY_COMPARE_WITH_TIMEOUT(tabWidget->count(), 2, 10000);
    QCOMPARE(tabWidget->currentIndex(), 1);
    // The tab whose folder is gone reopened at home, not in an empty pane.
    QCOMPARE(window.sourcePanel()->uri(), m_secondUri);
    QCOMPARE(window.activePanel(), window.destPanel());
    window.close();
}

void TestWindowUi::damagedSessionFallsBackToTheOldLayout()
{
    QSettings settings;
    settings.setValue(QStringLiteral("session/tabs"), QStringLiteral("{\"tabs\":["));
    settings.sync();

    MainWindow window{QString()};
    auto *tabs = window.findChild<QTabWidget *>();
    QVERIFY(tabs);
    QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 1, 10000);
    QCOMPARE(window.sourcePanel()->uri(), m_sourceUri);
    QCOMPARE(window.destPanel()->uri(), m_destUri);
    window.close();
}

void TestWindowUi::hiddenPlacesSurviveARestart()
{
    QWidget *placesBox = nullptr;
    {
        MainWindow window{QString()};
        QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
        auto *places = window.findChild<QListWidget *>(QStringLiteral("places"));
        QVERIFY(places);
        placesBox = places->parentWidget();
        // Tvískipt starts without Places, and a toggle used to be forgotten.
        QVERIFY(placesBox->isHidden());

        CommandContext context;
        CommandRegistry::instance().run(QStringLiteral("view.togglePlaces"), context);
        QVERIFY(!placesBox->isHidden());
        window.close();
    }

    MainWindow restored{QString()};
    auto *places = restored.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QTRY_COMPARE_WITH_TIMEOUT(restored.sourcePanel()->model()->rowCount(), 1, 10000);
    QVERIFY(!places->parentWidget()->isHidden());
    restored.close();
}

void TestWindowUi::unreadableViewToggleKeepsTheWorkspaceDefault()
{
    QSettings settings;
    // A value that is not a bool must not hide the Places column: the
    // workspace's own layout decides instead.
    settings.setValue(QStringLiteral("view/places"), QStringLiteral("maybe"));
    settings.sync();

    MainWindow window{QString()};
    auto *places = window.findChild<QListWidget *>(QStringLiteral("places"));
    QVERIFY(places);
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    // Tvískipt hides Places by default, so the fallback keeps it hidden.
    QVERIFY(places->parentWidget()->isHidden());
    window.close();
}

void TestWindowUi::contextMenuFollowsThePaneState()
{
    MainWindow window{m_emptyUri};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 0, 10000);
    Panel *panel = window.sourcePanel();
    window.setActivePanel(panel);

    // An empty, unloaded or failed scan has nothing to act on, so the
    // commands that need a selection were offered as actions that silently
    // did nothing.
    QMenu *menu = window.createContextMenu(panel, true);
    QAction *rename = menuAction(menu, QStringLiteral("file.rename"), QStringLiteral("Rename"));
    QVERIFY(rename);
    QVERIFY2(!rename->isEnabled(), "Rename is offered enabled on an empty pane");
    QAction *hardlink = menuAction(menu, QStringLiteral("file.hardlink"),
                                   QStringLiteral("Create hard link"));
    QVERIFY(hardlink);
    QVERIFY2(!hardlink->isEnabled(), "Create hard link is offered enabled with no selected file");
    QAction *copy = menuAction(menu, QStringLiteral("file.copy"), QStringLiteral("Copy here"));
    QVERIFY(copy);
    QVERIFY2(!copy->isEnabled(), "Copy is offered enabled on an empty pane");
    QAction *exportList = menuAction(menu, QStringLiteral("file.exportList"),
                                     QStringLiteral("Export file list…"));
    QVERIFY(exportList);
    QVERIFY2(!exportList->isEnabled(), "no rows can be exported from an empty pane");
    // Paste writes into the folder itself, so it stays available.
    QAction *paste = menuAction(menu, QStringLiteral("file.clipboardPaste"),
                                QStringLiteral("Paste from clipboard"));
    QVERIFY(paste);
    QVERIFY(paste->isEnabled());
    delete menu;

    // A listing with nothing selected can still export all of it, but not a
    // command that acts on the selection.
    panel->setUri(m_sourceUri);
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->clearVisibleSelection();
    QMenu *listing = window.createContextMenu(panel, true);
    QVERIFY(!menuAction(listing, QStringLiteral("file.rename"), QStringLiteral("Rename"))
                 ->isEnabled());
    QVERIFY(menuAction(listing, QStringLiteral("file.exportList"),
                       QStringLiteral("Export file list…"))
                ->isEnabled());
    delete listing;

    panel->selectAllVisible();
    QMenu *selected = window.createContextMenu(panel, true);
    QVERIFY(menuAction(selected, QStringLiteral("file.rename"), QStringLiteral("Rename"))
                ->isEnabled());
    QVERIFY(menuAction(selected, QStringLiteral("file.copy"), QStringLiteral("Copy here"))
                ->isEnabled());
    QVERIFY(menuAction(selected, QStringLiteral("file.hardlink"),
                       QStringLiteral("Create hard link"))
                ->isEnabled());
    delete selected;
    window.close();
}

void TestWindowUi::menusMarkTogglesAsChecked()
{
    MainWindow window{QString()};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);

    // Tvískipt starts with the folder tree hidden, and the View menu had no
    // way to show that the command was a toggle.
    auto *tree = window.findChild<QDockWidget *>(QStringLiteral("folderTree"));
    QVERIFY(tree);
    QVERIFY(tree->isHidden());

    QMenu *view = menuFor(window, QStringLiteral("View"));
    QVERIFY(view);
    QMetaObject::invokeMethod(view, "aboutToShow", Qt::DirectConnection);
    QAction *toggleTree = menuAction(view, QStringLiteral("view.toggleFolderTree"),
                                     QStringLiteral("Show or hide folder tree"));
    QVERIFY(toggleTree);
    QVERIFY2(toggleTree->isCheckable(), "the folder tree command is not marked as a toggle");
    QVERIFY(!toggleTree->isChecked());

    CommandContext context;
    CommandRegistry::instance().run(QStringLiteral("view.toggleFolderTree"), context);
    QVERIFY(!tree->isHidden());
    // The menu bar is built once, so it has to refresh when it opens.
    QMetaObject::invokeMethod(view, "aboutToShow", Qt::DirectConnection);
    QVERIFY(menuAction(view, QStringLiteral("view.toggleFolderTree"),
                       QStringLiteral("Show or hide folder tree"))
                ->isChecked());

    // The same for the hidden-file toggle, in the folder context menu.
    QMenu *folder = window.createContextMenu(window.activePanel(), false);
    QAction *hidden = menuAction(folder, QStringLiteral("lister.toggleHidden"),
                                  QStringLiteral("Show or hide hidden entries"));
    QVERIFY(hidden);
    QVERIFY2(hidden->isCheckable(), "the hidden-file command is not marked as a toggle");
    QCOMPARE(hidden->isChecked(), window.activePanel()->model()->showHidden());
    delete folder;

    CommandRegistry::instance().run(QStringLiteral("lister.toggleHidden"), context);
    QMenu *again = window.createContextMenu(window.activePanel(), false);
    QCOMPARE(menuAction(again, QStringLiteral("lister.toggleHidden"),
                        QStringLiteral("Show or hide hidden entries"))
                 ->isChecked(),
             window.activePanel()->model()->showHidden());
    delete again;
    window.close();
}

void TestWindowUi::menuBarFollowsTheActivePane()
{
    MainWindow window{m_emptyUri};
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 0, 10000);

    // The menu bar is built once at startup. It kept the enablement it had
    // when built, so its Files menu offered Rename on an empty pane.
    QMenu *files = menuFor(window, QStringLiteral("Files"));
    QVERIFY(files);
    QMetaObject::invokeMethod(files, "aboutToShow", Qt::DirectConnection);
    QAction *rename = menuAction(files, QStringLiteral("file.rename"), QStringLiteral("Rename"));
    QVERIFY(rename);
    QVERIFY2(!rename->isEnabled(), "the Files menu offers Rename on an empty pane");

    window.activePanel()->setUri(m_sourceUri);
    QTRY_COMPARE_WITH_TIMEOUT(window.activePanel()->model()->rowCount(), 1, 10000);
    window.activePanel()->selectAllVisible();
    QMetaObject::invokeMethod(files, "aboutToShow", Qt::DirectConnection);
    QVERIFY(menuAction(files, QStringLiteral("file.rename"), QStringLiteral("Rename"))
                ->isEnabled());
    window.close();
}

void TestWindowUi::automaticRefreshKeepsTheSelectionAndCurrent()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(writeFile(folder.filePath(QStringLiteral("a.txt")), QByteArray("a")));
    QVERIFY(writeFile(folder.filePath(QStringLiteral("b.txt")), QByteArray("b")));
    QVERIFY(writeFile(folder.filePath(QStringLiteral("c.txt")), QByteArray("c")));

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 3, 10000);

    QItemSelectionModel *selection = panel->view()->selectionModel();
    QVERIFY(selection);
    const QModelIndex b = panel->model()->index(panel->model()->indexOf(QStringLiteral("b.txt")), 0);
    const QModelIndex c = panel->model()->index(panel->model()->indexOf(QStringLiteral("c.txt")), 0);
    selection->setCurrentIndex(b, QItemSelectionModel::NoUpdate);
    selection->select(b, QItemSelectionModel::Select);
    selection->select(c, QItemSelectionModel::Select);
    QCOMPARE(panel->currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel->selection(), (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.txt")}));

    // The folder watcher and the refresh after a completed operation both
    // call this. It resets the model, which used to drop the selection and
    // the current row.
    QSignalSpy reloaded(panel->model(), &DirModel::loaded);
    panel->model()->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(reloaded.count(), 1, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel->selection(), (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.txt")}));

    // The current file disappeared (it was trashed or moved): the vanished
    // names are skipped instead of pointing at another file, and the pane
    // keeps a current row.
    QVERIFY(QFile::remove(folder.filePath(QStringLiteral("b.txt"))));
    QSignalSpy shrunk(panel->model(), &DirModel::loaded);
    panel->model()->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(shrunk.count(), 1, 10000);
    QCOMPARE(panel->model()->rowCount(), 2);
    QCOMPARE(panel->selection(), QStringList{QStringLiteral("c.txt")});
    QCOMPARE(panel->currentName(), QStringLiteral("a.txt"));

    // An empty, unloaded pane reloads without a selection or a cursor and
    // without a stale by-name restore.
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    panel->setUri(QUrl::fromLocalFile(empty.path()).toString());
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 0, 10000);
    QSignalSpy emptied(panel->model(), &DirModel::loaded);
    panel->model()->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(emptied.count(), 1, 10000);
    QCOMPARE(panel->currentName(), QString());
    QVERIFY(panel->selection().isEmpty());
    window.close();
}

void TestWindowUi::hiddenToggleAndFilterKeepTheSelectionAndCurrent()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(writeFile(folder.filePath(QStringLiteral("a.txt")), QByteArray("a")));
    QVERIFY(writeFile(folder.filePath(QStringLiteral("b.txt")), QByteArray("b")));
    QVERIFY(writeFile(folder.filePath(QStringLiteral("c.txt")), QByteArray("c")));
    QVERIFY(writeFile(folder.filePath(QStringLiteral(".hidden.txt")), QByteArray("h")));
    QVERIFY(TestPlatform::markHidden(folder.filePath(QStringLiteral(".hidden.txt"))));

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 3, 10000);

    QItemSelectionModel *selection = panel->view()->selectionModel();
    QVERIFY(selection);
    const QModelIndex b = panel->model()->index(panel->model()->indexOf(QStringLiteral("b.txt")), 0);
    const QModelIndex c = panel->model()->index(panel->model()->indexOf(QStringLiteral("c.txt")), 0);
    selection->setCurrentIndex(b, QItemSelectionModel::NoUpdate);
    selection->select(b, QItemSelectionModel::Select);
    selection->select(c, QItemSelectionModel::Select);
    QCOMPARE(panel->currentName(), QStringLiteral("b.txt"));

    // The hidden-file toggle rescans the folder. The dotfile appears and
    // disappears, but b.txt and c.txt keep their selection and b.txt its
    // current row.
    panel->setShowHidden(true);
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 4, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel->selection(), (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.txt")}));

    panel->setShowHidden(false);
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 3, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel->selection(), (QStringList{QStringLiteral("b.txt"), QStringLiteral("c.txt")}));

    // A filter that hides b.txt: the name is dropped, not moved onto another
    // row, the current file falls back to the first row the way focusLister()
    // would, and the surviving selected name stays selected.
    panel->setFilter(QStringLiteral("c"));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("c.txt"));
    QCOMPARE(panel->selection(), QStringList{QStringLiteral("c.txt")});

    // Clearing the filter brings the rows back and keeps the place.
    panel->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 3, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("c.txt"));
    QCOMPARE(panel->selection(), QStringList{QStringLiteral("c.txt")});

    // A filter that hides the current file and the selected one: both are
    // dropped cleanly and the cursor lands on the first remaining row.
    panel->setFilter(QStringLiteral("a"));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    QCOMPARE(panel->currentName(), QStringLiteral("a.txt"));
    QVERIFY(panel->selection().isEmpty());

    panel->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 3, 10000);
    window.close();
}

void TestWindowUi::millerColumnsKeepTheirPlaceAcrossRescans()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString rootPath = folder.filePath(QStringLiteral("root"));
    QVERIFY(QDir().mkpath(rootPath + QStringLiteral("/sub1/sub2")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/root.txt"), QByteArray("r")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/.dot0.txt"), QByteArray("0")));
    QVERIFY(TestPlatform::markHidden(rootPath + QStringLiteral("/.dot0.txt")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/sub1/s1.txt"), QByteArray("1")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/sub1/.dot1.txt"), QByteArray("1")));
    QVERIFY(TestPlatform::markHidden(rootPath + QStringLiteral("/sub1/.dot1.txt")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/sub1/sub2/s2.txt"), QByteArray("2")));
    QVERIFY(writeFile(rootPath + QStringLiteral("/sub1/sub2/.dot2.txt"), QByteArray("2")));
    QVERIFY(TestPlatform::markHidden(rootPath + QStringLiteral("/sub1/sub2/.dot2.txt")));

    const QString rootUri = QUrl::fromLocalFile(rootPath).toString();
    const QString sub1Uri = rootUri + QStringLiteral("/sub1");
    const QString sub2Uri = sub1Uri + QStringLiteral("/sub2");

    MainWindow window{rootUri};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 10000);
    panel->setViewMode(FolderViews::Mode::Miller);
    MillerColumnsView *miller = panel->millerColumnsView();
    QVERIFY(miller);
    miller->restorePath({rootUri, sub1Uri, sub2Uri});
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(2) ? miller->columnModel(2)->rowCount() : -1, 1,
                              10000);

    const auto columnCurrent = [](MillerColumnsView *view, int index) {
        ListerView *column = view->columnView(index);
        return column && column->currentIndex().isValid()
                   ? column->currentIndex().data(Qt::DisplayRole).toString()
                   : QString();
    };
    const auto columnSelection = [](MillerColumnsView *view, int index) {
        QStringList names;
        ListerView *column = view->columnView(index);
        if (!column || !column->selectionModel())
            return names;
        for (const QModelIndex &selected : column->selectionModel()->selectedIndexes())
            names.append(selected.data(Qt::DisplayRole).toString());
        names.sort();
        return names;
    };
    const auto placeColumn = [](MillerColumnsView *view, int index, const QString &current,
                                const QStringList &selected) {
        ListerView *column = view->columnView(index);
        DirModel *model = view->columnModel(index);
        QVERIFY(column && model && column->selectionModel());
        QItemSelectionModel *selection = column->selectionModel();
        selection->clearSelection();
        for (const QString &name : selected) {
            const int row = model->indexOf(name);
            QVERIFY2(row >= 0, qPrintable(name));
            selection->select(model->index(row, 0), QItemSelectionModel::Select);
        }
        const int row = model->indexOf(current);
        QVERIFY2(row >= 0, qPrintable(current));
        selection->setCurrentIndex(model->index(row, 0), QItemSelectionModel::NoUpdate);
    };

    // With hidden files shown, every column has a dotfile that can vanish.
    panel->setShowHidden(true);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1)->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(2)->rowCount(), 2, 10000);
    placeColumn(miller, 0, QStringLiteral("sub1"),
                {QStringLiteral("sub1"), QStringLiteral("root.txt"),
                 QStringLiteral(".dot0.txt")});
    placeColumn(miller, 1, QStringLiteral("sub2"),
                {QStringLiteral("sub2"), QStringLiteral(".dot1.txt")});
    placeColumn(miller, 2, QStringLiteral(".dot2.txt"),
                {QStringLiteral("s2.txt"), QStringLiteral(".dot2.txt")});

    // Hiding the dotfiles must drop them from every column's selection, put
    // the vanished current entry on the first row, and keep the rest.
    panel->setShowHidden(false);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1)->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(2)->rowCount(), 1, 10000);
    QCOMPARE(columnCurrent(miller, 0), QStringLiteral("sub1"));
    QCOMPARE(columnSelection(miller, 0), (QStringList{QStringLiteral("root.txt"), QStringLiteral("sub1")}));
    QCOMPARE(columnCurrent(miller, 1), QStringLiteral("sub2"));
    QCOMPARE(columnSelection(miller, 1), QStringList{QStringLiteral("sub2")});
    QCOMPARE(columnCurrent(miller, 2), QStringLiteral("s2.txt"));
    QCOMPARE(columnSelection(miller, 2), QStringList{QStringLiteral("s2.txt")});

    // A filter that hides a selected name in one column and nothing in the
    // others drops only that name.
    panel->setFilter(QStringLiteral("s"));
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 1, 10000);
    QCOMPARE(columnCurrent(miller, 0), QStringLiteral("sub1"));
    QCOMPARE(columnSelection(miller, 0), QStringList{QStringLiteral("sub1")});
    QCOMPARE(columnCurrent(miller, 1), QStringLiteral("sub2"));
    QCOMPARE(columnSelection(miller, 1), QStringList{QStringLiteral("sub2")});
    QCOMPARE(columnCurrent(miller, 2), QStringLiteral("s2.txt"));
    QCOMPARE(columnSelection(miller, 2), QStringList{QStringLiteral("s2.txt")});

    panel->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 2, 10000);
    QCOMPARE(columnCurrent(miller, 0), QStringLiteral("sub1"));
    QCOMPARE(columnSelection(miller, 0), QStringList{QStringLiteral("sub1")});
    QCOMPARE(columnCurrent(miller, 2), QStringLiteral("s2.txt"));
    QCOMPARE(columnSelection(miller, 2), QStringList{QStringLiteral("s2.txt")});

    // A filter that hides a column's current file and its folder empties the
    // two columns below and leaves the cursor on the surviving row.
    panel->setFilter(QStringLiteral("root"));
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 1, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(1)->rowCount(), 0, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(2)->rowCount(), 0, 10000);
    QCOMPARE(columnCurrent(miller, 0), QStringLiteral("root.txt"));
    QVERIFY(columnSelection(miller, 0).isEmpty());
    QCOMPARE(columnCurrent(miller, 1), QString());
    QVERIFY(columnSelection(miller, 1).isEmpty());
    QCOMPARE(columnCurrent(miller, 2), QString());
    QVERIFY(columnSelection(miller, 2).isEmpty());

    panel->setFilter(QString());
    QTRY_COMPARE_WITH_TIMEOUT(miller->columnModel(0)->rowCount(), 2, 10000);
    QCOMPARE(columnCurrent(miller, 0), QStringLiteral("root.txt"));
    window.close();
}

void TestWindowUi::dropsBetweenPanesAndTooltips()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    QVERIFY(QDir().mkpath(left.filePath(QStringLiteral("folder"))));
    QVERIFY(writeFile(left.filePath(QStringLiteral("file.txt")), QByteArray("one")));
    QVERIFY(QDir().mkpath(right.filePath(QStringLiteral("target"))));

    const QString leftUri = QUrl::fromLocalFile(left.path()).toString();
    const QString rightUri = QUrl::fromLocalFile(right.path()).toString();

    MainWindow window{leftUri};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    dest->setUri(rightUri);
    window.resize(900, 600);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 1, 10000);
    QTRY_VERIFY(source->view()->viewport()->width() > 50);
    QTRY_VERIFY(dest->view()->viewport()->width() > 50);

    DirModel *sourceModel = source->model();
    DirModel *destModel = dest->model();

    // Each row's tooltip names the entry it stands for.
    const QModelIndex fileRow = sourceModel->index(sourceModel->indexOf(QStringLiteral("file.txt")), 0);
    QVERIFY(fileRow.isValid());
    const QString tooltip = sourceModel->data(fileRow, Qt::ToolTipRole).toString();
    QVERIFY(!tooltip.isEmpty());
    QVERIFY(tooltip.contains(QStringLiteral("file.txt")));
    QCOMPARE(tooltip, sourceModel->data(fileRow, DirModel::UriRole).toString());

    const auto dropOn = [](QWidget *viewport, const QMimeData *mime, Qt::DropAction action) {
        const QPoint pos = viewport->rect().center();
        QDragEnterEvent enter(pos, Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                              Qt::NoModifier);
        QApplication::sendEvent(viewport, &enter);
        QDropEvent drop(QPointF(pos), Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                        Qt::NoModifier);
        drop.setDropAction(action);
        QApplication::sendEvent(viewport, &drop);
        return drop.isAccepted();
    };

    // A drag from one pane dropped on the other pane's folder moves the file:
    // the destination lists it, the source no longer does, and the source
    // keeps no selection on the vanished row.
    source->view()->selectionModel()->select(fileRow, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(fileRow);
    std::unique_ptr<QMimeData> moveMime(sourceModel->mimeData({fileRow}));
    QVERIFY(dropOn(dest->view()->viewport(), moveMime.get(), Qt::MoveAction));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("file.txt"))), 15000);
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("file.txt"))));
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 1, 15000);
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 2, 15000);
    QVERIFY(source->selection().isEmpty());
    QCOMPARE(source->currentName(), QStringLiteral("folder"));

    // A copy leaves the source in place and puts the file in the other pane.
    QVERIFY(writeFile(left.filePath(QStringLiteral("copy.txt")), QByteArray("two")));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 2, 15000);
    const QModelIndex copyRow = sourceModel->index(sourceModel->indexOf(QStringLiteral("copy.txt")), 0);
    QVERIFY(copyRow.isValid());
    std::unique_ptr<QMimeData> copyMime(sourceModel->mimeData({copyRow}));
    QVERIFY(copyMime->hasFormat(QStringLiteral("application/x-lister-items")));
    QVERIFY(destModel->dropMimeData(copyMime.get(), Qt::CopyAction, -1, -1, QModelIndex()));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(right.filePath(QStringLiteral("copy.txt"))), 15000);
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("copy.txt"))));
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 3, 15000);

    // A drop back into the folder the entry lives in changes nothing.
    const QModelIndex folderRow = sourceModel->index(sourceModel->indexOf(QStringLiteral("folder")), 0);
    QVERIFY(folderRow.isValid());
    std::unique_ptr<QMimeData> folderMime(sourceModel->mimeData({folderRow}));
    QVERIFY(!dropOn(source->view()->viewport(), folderMime.get(), Qt::MoveAction));
    QVERIFY(QFileInfo(left.filePath(QStringLiteral("folder"))).isDir());
    QCOMPARE(sourceModel->rowCount(), 2);

    // A folder dropped on itself is not a transfer either.
    QVERIFY(!sourceModel->dropMimeData(folderMime.get(), Qt::MoveAction, -1, -1, folderRow));
    QVERIFY(QFileInfo(left.filePath(QStringLiteral("folder"))).isDir());
    QCOMPARE(sourceModel->rowCount(), 2);

    // An unknown mime type is not a transfer at all.
    QMimeData unknown;
    unknown.setText(QStringLiteral("not files"));
    QVERIFY(!dropOn(dest->view()->viewport(), &unknown, Qt::MoveAction));
    QCOMPARE(destModel->rowCount(), 3);

    // A file row is not a folder a drop can go into.
    const QModelIndex destFileRow = destModel->index(destModel->indexOf(QStringLiteral("file.txt")), 0);
    QVERIFY(destFileRow.isValid());
    QVERIFY(!destModel->dropMimeData(folderMime.get(), Qt::MoveAction, -1, -1, destFileRow));
    QVERIFY(QFileInfo(left.filePath(QStringLiteral("folder"))).isDir());
    QCOMPARE(destModel->rowCount(), 3);
    window.close();
}

void TestWindowUi::multiFileDropsAndStaleMime()
{
    QTemporaryDir left;
    QTemporaryDir right;
    QVERIFY(left.isValid() && right.isValid());
    QVERIFY(QDir().mkpath(left.filePath(QStringLiteral("keep"))));
    QVERIFY(writeFile(left.filePath(QStringLiteral("a.txt")), QByteArray("a")));
    QVERIFY(writeFile(left.filePath(QStringLiteral("b.txt")), QByteArray("b")));
    QVERIFY(QDir().mkpath(right.filePath(QStringLiteral("target"))));

    const QString leftUri = QUrl::fromLocalFile(left.path()).toString();
    const QString rightUri = QUrl::fromLocalFile(right.path()).toString();

    MainWindow window{leftUri};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    dest->setUri(rightUri);
    window.resize(900, 600);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 3, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 1, 10000);
    QTRY_VERIFY(source->view()->viewport()->width() > 50);
    QTRY_VERIFY(dest->view()->viewport()->width() > 50);

    DirModel *sourceModel = source->model();
    DirModel *destModel = dest->model();

    const auto rowOf = [](DirModel *model, const QString &name) {
        const int row = model->indexOf(name);
        return row >= 0 ? model->index(row, 0) : QModelIndex();
    };
    const auto dropOn = [](QWidget *viewport, const QMimeData *mime, Qt::DropAction action,
                           Qt::KeyboardModifiers modifiers) {
        const QPoint pos = viewport->rect().center();
        QDragEnterEvent enter(pos, Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                              modifiers);
        QApplication::sendEvent(viewport, &enter);
        QDropEvent drop(QPointF(pos), Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                        modifiers);
        drop.setDropAction(action);
        QApplication::sendEvent(viewport, &drop);
        return drop.isAccepted();
    };

    // A multi-file selection dragged to the other pane's folder moves every
    // file, and the source keeps no selection or current row on the vanished
    // entries.
    QItemSelectionModel *selection = source->view()->selectionModel();
    const QModelIndex aRow = rowOf(sourceModel, QStringLiteral("a.txt"));
    const QModelIndex bRow = rowOf(sourceModel, QStringLiteral("b.txt"));
    QVERIFY(aRow.isValid() && bRow.isValid());
    selection->select(aRow, QItemSelectionModel::Select);
    selection->select(bRow, QItemSelectionModel::Select);
    selection->setCurrentIndex(bRow, QItemSelectionModel::NoUpdate);
    QCOMPARE(source->selection(),
             (QStringList{QStringLiteral("a.txt"), QStringLiteral("b.txt")}));

    std::unique_ptr<QMimeData> manyMime(sourceModel->mimeData({aRow, bRow}));
    const QByteArray manyBytes = manyMime->data(QStringLiteral("application/x-lister-items"));
    QVERIFY(manyBytes.contains("a.txt"));
    QVERIFY(manyBytes.contains("b.txt"));
    QVERIFY(dropOn(dest->view()->viewport(), manyMime.get(), Qt::MoveAction, Qt::NoModifier));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("a.txt"))), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("b.txt"))), 15000);
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("a.txt"))));
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("b.txt"))));
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 1, 15000);
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 3, 15000);
    QVERIFY(source->selection().isEmpty());
    QCOMPARE(source->currentName(), QStringLiteral("keep"));

    // A real drop event with CopyAction copies: the file is in both panes.
    QVERIFY(writeFile(left.filePath(QStringLiteral("c.txt")), QByteArray("c")));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 2, 15000);
    const QModelIndex cRow = rowOf(sourceModel, QStringLiteral("c.txt"));
    QVERIFY(cRow.isValid());
    selection->select(cRow, QItemSelectionModel::ClearAndSelect);
    selection->setCurrentIndex(cRow, QItemSelectionModel::NoUpdate);
    std::unique_ptr<QMimeData> copyMime(sourceModel->mimeData({cRow}));
    QVERIFY(dropOn(dest->view()->viewport(), copyMime.get(), Qt::CopyAction, Qt::ControlModifier));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(right.filePath(QStringLiteral("c.txt"))), 15000);
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("c.txt"))));
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 4, 15000);
    QCOMPARE(source->currentName(), QStringLiteral("c.txt"));
    QCOMPARE(source->selection(), QStringList{QStringLiteral("c.txt")});

    // A plain CopyAction (a cross-device proposal) copies too, without a
    // keyboard modifier asking for it.
    QVERIFY(writeFile(left.filePath(QStringLiteral("g.txt")), QByteArray("g")));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 3, 15000);
    const QModelIndex gRow = rowOf(sourceModel, QStringLiteral("g.txt"));
    QVERIFY(gRow.isValid());
    selection->select(gRow, QItemSelectionModel::ClearAndSelect);
    selection->setCurrentIndex(gRow, QItemSelectionModel::NoUpdate);
    std::unique_ptr<QMimeData> plainCopy(sourceModel->mimeData({gRow}));
    QVERIFY(dropOn(dest->view()->viewport(), plainCopy.get(), Qt::CopyAction, Qt::NoModifier));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(right.filePath(QStringLiteral("g.txt"))), 15000);
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("g.txt"))));

    // A drag keeps its payload across a source-model reset: the drop still
    // moves the file the mime data names.
    QVERIFY(writeFile(left.filePath(QStringLiteral("d.txt")), QByteArray("d")));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 4, 15000);
    const QModelIndex dRow = rowOf(sourceModel, QStringLiteral("d.txt"));
    QVERIFY(dRow.isValid());
    std::unique_ptr<QMimeData> staleMime(sourceModel->mimeData({dRow}));
    const QByteArray handed = staleMime->data(QStringLiteral("application/x-lister-items"));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 4, 15000);
    QCOMPARE(staleMime->data(QStringLiteral("application/x-lister-items")), handed);
    QVERIFY(handed.contains("d.txt"));
    QVERIFY(dropOn(dest->view()->viewport(), staleMime.get(), Qt::MoveAction, Qt::NoModifier));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("d.txt"))), 15000);
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("d.txt"))));

    // An invalid item mixed into the payload is skipped; the valid one moves.
    QVERIFY(writeFile(left.filePath(QStringLiteral("e.txt")), QByteArray("e")));
    QVERIFY(writeFile(left.filePath(QStringLiteral("f.txt")), QByteArray("f")));
    sourceModel->refresh();
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 5, 15000);
    QMimeData mixed;
    mixed.setData(QStringLiteral("application/x-lister-items"),
                  QString(QStringLiteral("f|") + leftUri + QStringLiteral("/e.txt\n")
                          + QStringLiteral("d|") + rightUri)
                      .toUtf8());
    QVERIFY(dropOn(dest->view()->viewport(), &mixed, Qt::MoveAction, Qt::NoModifier));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("e.txt"))), 15000);
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("e.txt"))));
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("f.txt"))));
    QVERIFY(!QFile::exists(right.filePath(QStringLiteral("target/") + QStringLiteral("target"))));

    // A payload with nothing valid left changes nothing.
    const int beforeLeft = sourceModel->rowCount();
    const int beforeRight = destModel->rowCount();
    QMimeData nothing;
    nothing.setData(QStringLiteral("application/x-lister-items"),
                    (QStringLiteral("d|") + rightUri).toUtf8());
    QVERIFY(!dropOn(dest->view()->viewport(), &nothing, Qt::MoveAction, Qt::NoModifier));
    QCOMPARE(sourceModel->rowCount(), beforeLeft);
    QCOMPARE(destModel->rowCount(), beforeRight);
    window.close();
}

void TestWindowUi::crossFilesystemAndUnwritableDrops()
{
    QTemporaryDir left;
    QVERIFY(left.isValid());
   // /dev/shm is a tmpfs of its own here, so the two panes really are on
    // different filesystems. Skip, don't fake it, where that is not the case.
    QTemporaryDir right{QStringLiteral("/dev/shm/listista-XXXXXX")};
    if (!right.isValid())
        QSKIP("no second filesystem to drop onto");
    struct stat leftStat
    {
    };
    struct stat rightStat
    {
    };
    if (::stat(QFile::encodeName(left.path()).constData(), &leftStat) != 0
        || ::stat(QFile::encodeName(right.path()).constData(), &rightStat) != 0)
        QSKIP("cannot stat the two temporary directories");
    if (leftStat.st_dev == rightStat.st_dev)
        QSKIP("the temporary directories are on the same filesystem");

    QVERIFY(writeFile(left.filePath(QStringLiteral("moved.txt")), QByteArray("across")));
    QVERIFY(writeFile(left.filePath(QStringLiteral("copied.txt")), QByteArray("across-copy")));

    const QString leftUri = QUrl::fromLocalFile(left.path()).toString();
    const QString rightUri = QUrl::fromLocalFile(right.path()).toString();

    MainWindow window{leftUri};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    dest->setUri(rightUri);
    window.resize(900, 600);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 2, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(dest->model()->rowCount(), 0, 10000);
    QTRY_VERIFY(source->view()->viewport()->width() > 50);
    QTRY_VERIFY(dest->view()->viewport()->width() > 50);

    DirModel *sourceModel = source->model();
    DirModel *destModel = dest->model();
    const auto rowOf = [](DirModel *model, const QString &name) {
        const int row = model->indexOf(name);
        return row >= 0 ? model->index(row, 0) : QModelIndex();
    };
    const auto dropOn = [](QWidget *viewport, const QMimeData *mime, Qt::DropAction action) {
        const QPoint pos = viewport->rect().center();
        QDragEnterEvent enter(pos, Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                              Qt::NoModifier);
        QApplication::sendEvent(viewport, &enter);
        QDropEvent drop(QPointF(pos), Qt::MoveAction | Qt::CopyAction, mime, Qt::LeftButton,
                        Qt::NoModifier);
        drop.setDropAction(action);
        QApplication::sendEvent(viewport, &drop);
        return drop.isAccepted();
    };
    const auto contents = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    // A move across filesystems really moves: the rename fails and the
    // existing copy-verify-delete move path lands it, byte for byte.
    const QModelIndex movedRow = rowOf(sourceModel, QStringLiteral("moved.txt"));
    QVERIFY(movedRow.isValid());
    source->view()->selectionModel()->select(movedRow, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(movedRow);
    std::unique_ptr<QMimeData> movedMime(sourceModel->mimeData({movedRow}));
    QVERIFY(dropOn(dest->view()->viewport(), movedMime.get(), Qt::MoveAction));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(left.filePath(QStringLiteral("moved.txt"))), 20000);
    QVERIFY(QFile::exists(right.filePath(QStringLiteral("moved.txt"))));
    QCOMPARE(contents(right.filePath(QStringLiteral("moved.txt"))), QByteArray("across"));
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 1, 20000);
    QTRY_COMPARE_WITH_TIMEOUT(sourceModel->rowCount(), 1, 20000);
    QVERIFY(source->currentName() != QStringLiteral("moved.txt"));
    QVERIFY(!source->selection().contains(QStringLiteral("moved.txt")));

    // A copy across filesystems leaves the source and matches byte for byte.
    const QModelIndex copiedRow = rowOf(sourceModel, QStringLiteral("copied.txt"));
    QVERIFY(copiedRow.isValid());
    source->view()->selectionModel()->select(copiedRow, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(copiedRow);
    std::unique_ptr<QMimeData> copiedMime(sourceModel->mimeData({copiedRow}));
    QVERIFY(dropOn(dest->view()->viewport(), copiedMime.get(), Qt::CopyAction));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(right.filePath(QStringLiteral("copied.txt"))), 20000);
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("copied.txt"))));
    QCOMPARE(contents(right.filePath(QStringLiteral("copied.txt"))), QByteArray("across-copy"));
    QTRY_COMPARE_WITH_TIMEOUT(destModel->rowCount(), 2, 20000);

    // A destination that cannot be written refuses the drop with a visible
    // message, keeps the source file, and leaves both listings alone.
    if (QFileInfo(QStringLiteral("/sys")).isWritable())
        QSKIP("no unwritable folder to drop onto");
    dest->setUri(QStringLiteral("file:///sys"));
    QTRY_VERIFY_WITH_TIMEOUT(destModel->rowCount() > 0, 10000);
    const int destRowsBefore = destModel->rowCount();
    const int sourceRowsBefore = sourceModel->rowCount();
    const QModelIndex keptRow = rowOf(sourceModel, QStringLiteral("copied.txt"));
    QVERIFY(keptRow.isValid());
    source->view()->selectionModel()->select(keptRow, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(keptRow);
    window.statusBar()->clearMessage();
    std::unique_ptr<QMimeData> refusedMime(sourceModel->mimeData({keptRow}));
    QVERIFY(!dropOn(dest->view()->viewport(), refusedMime.get(), Qt::MoveAction));
    QVERIFY(QFile::exists(left.filePath(QStringLiteral("copied.txt"))));
    QCOMPARE(sourceModel->rowCount(), sourceRowsBefore);
    QCOMPARE(destModel->rowCount(), destRowsBefore);
    QVERIFY(!window.statusBar()->currentMessage().isEmpty());
    QCOMPARE(source->currentName(), QStringLiteral("copied.txt"));
    QCOMPARE(source->selection(), QStringList{QStringLiteral("copied.txt")});
    window.close();
}

void TestWindowUi::readOnlyCopyIsRefusedInTheStatusLine()
{
    // A real read-only folder, so this is not a mocked writability check.
    const QFileInfo readOnlyFolder(QStringLiteral("/sys"));
    if (!readOnlyFolder.isDir() || readOnlyFolder.isWritable())
        QSKIP("no unwritable folder to copy into");

    MainWindow window{m_sourceUri};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);

    const int row = source->model()->indexOf(QStringLiteral("a.txt"));
    QVERIFY(row >= 0);
    const QModelIndex index = source->model()->index(row, 0);
    source->view()->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(index);
    window.setActivePanel(source);

    dest->setUri(QStringLiteral("file:///sys"));
    QTRY_VERIFY_WITH_TIMEOUT(dest->model()->rowCount() > 0, 10000);
    const int destRowsBefore = dest->model()->rowCount();

    // F5 and "Copy here" used to open a modal box, which blocks the whole
    // window and cannot be covered by a headless run. They now refuse in the
    // status line with the very words a drop uses.
    window.statusBar()->clearMessage();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.copy"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(dest->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only copy was refused silently");
    QVERIFY(QFile::exists(m_sourceFolder.filePath(QStringLiteral("a.txt"))));
    QCOMPARE(source->model()->rowCount(), 1);
    QCOMPARE(dest->model()->rowCount(), destRowsBefore);
    window.close();
}

void TestWindowUi::readOnlyCommandsRefuseInTheStatusLine()
{
    // A real read-only folder, so this is not a mocked writability check.
    const QFileInfo readOnlyFolder(QStringLiteral("/sys"));
    if (!readOnlyFolder.isDir() || readOnlyFolder.isWritable())
        QSKIP("no unwritable folder to create, rename and compress in");

    MainWindow window{m_sourceUri};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 1, 10000);

    source->setUri(QStringLiteral("file:///sys"));
    dest->setUri(QStringLiteral("file:///sys"));
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(dest->model()->rowCount() > 0, 10000);
    window.setActivePanel(source);

    const int sourceRowsBefore = source->model()->rowCount();
    const int destRowsBefore = dest->model()->rowCount();
    CommandContext context;

    // New folder used to open a modal box, which blocks the whole window and
    // cannot be covered by a headless run. It now refuses in the status line
    // with the very words a drop uses.
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.mkdir"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(source->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only folder creation was refused silently");

    // New file refuses the same way, before it asks for a name.
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.newFile"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(source->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only new file was refused silently");

    // Rename refuses the same way, before it asks for a name.
    const QModelIndex row = source->model()->index(0, 0);
    QVERIFY(row.isValid());
    source->view()->selectionModel()->select(row, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(row);
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.rename"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(source->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only rename was refused silently");

    // Move to trash refuses with the same words, before it confirms or
    // starts a delete.
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.trash"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(source->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only move to trash was refused silently");

    // Compress picks whichever pane is writable; with both panes read-only it
    // must refuse instead of opening the archive-name dialog.
    window.statusBar()->clearMessage();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.compress"), context));
    QCOMPARE(window.statusBar()->currentMessage(), DirModel::refusalMessage(dest->uri()));
    QVERIFY2(!window.statusBar()->currentMessage().isEmpty(),
             "the read-only compress was refused silently");

    QCOMPARE(source->model()->rowCount(), sourceRowsBefore);
    QCOMPARE(dest->model()->rowCount(), destRowsBefore);
    window.close();
}

void TestWindowUi::rawNamedTextFileOpensEditsAndSavesInBuiltInEditor()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray rawName = QByteArrayLiteral("note-\xff.txt");
    const QByteArray rawPath = QFile::encodeName(folder.path()) + '/' + rawName;
    if (!createRawFile(rawPath, QByteArrayLiteral("hello raw")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    window.setActivePanel(source);

    int row = -1;
    for (int r = 0; r < source->model()->rowCount(); ++r) {
        const QVector<Entry> entries = source->model()->entriesForRows({r});
        if (!entries.isEmpty() && entries.first().rawName == rawName) {
            row = r;
            break;
        }
    }
    QVERIFY2(row >= 0, "the raw-named file is missing from the listing");
    const QModelIndex index = source->model()->index(row, 0);
    source->view()->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(index);
    source->view()->setFocus();

    bool sawEditor = false;
    bool wasEditable = false;
    bool pressedSave = false;
    QString openedText;
    int dialogsSeen = 0;
    QTimer driver;
    driver.setInterval(150);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        ++dialogsSeen;
        if (dialogsSeen > 1) {
            // A warning box or a reopened editor: close it so the run ends.
            dialog->reject();
            return;
        }
        auto *editor = dialog->findChild<QPlainTextEdit *>();
        if (!editor) {
            dialog->reject();
            return;
        }
        sawEditor = true;
        wasEditable = !editor->isReadOnly();
        openedText = editor->toPlainText();
        if (!wasEditable) {
            dialog->reject();
            return;
        }
        editor->setPlainText(openedText + QStringLiteral(" edited"));
        if (auto *buttons = dialog->findChild<QDialogButtonBox *>()) {
            if (QAbstractButton *save = buttons->button(QDialogButtonBox::Save)) {
                pressedSave = true;
                QTest::mouseClick(save, Qt::LeftButton);
            }
        }
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.edit"), context));
    driver.stop();
    window.close();

    QVERIFY2(sawEditor, "the built-in editor did not open for the raw-named text file");
    QVERIFY2(wasEditable, "the raw-named text file was opened read-only");
    QVERIFY2(pressedSave, "the Save button was not offered for the raw-named text file");
    QCOMPARE(openedText, QStringLiteral("hello raw"));
    QCOMPARE(readRawFile(rawPath), QByteArrayLiteral("hello raw edited"));
#endif
}

void TestWindowUi::rawNamedBinaryOpensExternally()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray rawName = QByteArrayLiteral("blob-\xff.bin");
    const QByteArray rawPath = QFile::encodeName(folder.path()) + '/' + rawName;
    const QByteArray content = QByteArrayLiteral("\x00\x01\x02\xff");
    if (!createRawFile(rawPath, content))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    window.setActivePanel(source);

    int row = -1;
    for (int r = 0; r < source->model()->rowCount(); ++r) {
        const QVector<Entry> entries = source->model()->entriesForRows({r});
        if (!entries.isEmpty() && entries.first().rawName == rawName) {
            row = r;
            break;
        }
    }
    QVERIFY2(row >= 0, "the raw-named binary is missing from the listing");
    const QModelIndex index = source->model()->index(row, 0);
    source->view()->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(index);
    source->view()->setFocus();

    UrlCatcher catcher;
    QDesktopServices::setUrlHandler(QStringLiteral("file"), &catcher, "handle");
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.view"), context));
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
    window.close();

    QCOMPARE(catcher.urls.size(), 1);
    QCOMPARE(catcher.urls.first(), RawName::fileUrl(rawPath));
    QCOMPARE(readRawFile(rawPath), content);
#endif
}

// Opens a real raw-named text file in the built-in editor, changes it on disk
// while the editor is open, and presses Save. The driver edits the editor,
// writes the external change, then answers the conflict prompt.
void TestWindowUi::rawNamedTextSaveConflictOverwrite()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray rawName = QByteArrayLiteral("conflict-\xff.txt");
    const QByteArray rawPath = QFile::encodeName(folder.path()) + '/' + rawName;
    const QByteArray original = QByteArrayLiteral("hello raw");
    if (!createRawFile(rawPath, original))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    struct stat initial;
    QVERIFY(::stat(rawPath.constData(), &initial) == 0);

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    window.setActivePanel(source);
    int row = -1;
    for (int r = 0; r < source->model()->rowCount(); ++r) {
        const QVector<Entry> entries = source->model()->entriesForRows({r});
        if (!entries.isEmpty() && entries.first().rawName == rawName) {
            row = r;
            break;
        }
    }
    QVERIFY2(row >= 0, "the raw-named file is missing from the listing");
    const QModelIndex index = source->model()->index(row, 0);
    source->view()->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(index);
    source->view()->setFocus();

    bool sawEditor = false;
    bool sawPrompt = false;
    bool pressedYes = false;
    int editorsSeen = 0;
    QTimer driver;
    driver.setInterval(100);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        if (auto *box = qobject_cast<QMessageBox *>(dialog)) {
            sawPrompt = true;
            if (QAbstractButton *yes = box->button(QMessageBox::Yes)) {
                pressedYes = true;
                QTest::mouseClick(yes, Qt::LeftButton);
            } else {
                box->accept();
            }
            return;
        }
        auto *editor = dialog->findChild<QPlainTextEdit *>();
        if (!editor) {
            dialog->reject();
            return;
        }
        if (editorsSeen == 0) {
            sawEditor = true;
            editorsSeen = 1;
            editor->setPlainText(QStringLiteral("hello raw edited"));
            // Same size and same second as the original, but a later
            // millisecond: only a sub-second check sees this change.
            createRawFile(rawPath, QByteArrayLiteral("EXTERNAL!"));
#if defined(Q_OS_MACOS)
            const struct timespec initialTime = initial.st_mtimespec;
#else
            const struct timespec initialTime = initial.st_mtim;
#endif
            struct timespec times[2];
            times[0].tv_sec = 0;
            times[0].tv_nsec = UTIME_OMIT;
            times[1].tv_sec = initialTime.tv_sec;
            times[1].tv_nsec = initialTime.tv_nsec + 5000000;
            if (times[1].tv_nsec >= 1000000000) {
                times[1].tv_sec += 1;
                times[1].tv_nsec -= 1000000000;
            }
            ::utimensat(AT_FDCWD, rawPath.constData(), times, 0);
            if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
                if (QAbstractButton *save = buttons->button(QDialogButtonBox::Save))
                    QTest::mouseClick(save, Qt::LeftButton);
        } else {
            dialog->reject();
        }
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.edit"), context));
    driver.stop();
    window.close();

    QVERIFY2(sawEditor, "the built-in editor did not open for the raw-named text file");
    QVERIFY2(sawPrompt, "the external change was not noticed");
    QVERIFY2(pressedYes, "the overwrite prompt had no Yes button");
    QCOMPARE(readRawFile(rawPath), QByteArrayLiteral("hello raw edited"));
    struct stat after;
    QVERIFY(::stat(rawPath.constData(), &after) == 0);
#endif
}

void TestWindowUi::rawNamedTextSaveConflictReload()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Only Unix names are byte strings.");
#else
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QByteArray rawName = QByteArrayLiteral("reload-\xff.txt");
    const QByteArray rawPath = QFile::encodeName(folder.path()) + '/' + rawName;
    const QByteArray external = QByteArrayLiteral("external change");
    if (!createRawFile(rawPath, QByteArrayLiteral("hello raw")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    window.resize(900, 600);
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(source->model()->rowCount() > 0, 10000);
    window.setActivePanel(source);
    int row = -1;
    for (int r = 0; r < source->model()->rowCount(); ++r) {
        const QVector<Entry> entries = source->model()->entriesForRows({r});
        if (!entries.isEmpty() && entries.first().rawName == rawName) {
            row = r;
            break;
        }
    }
    QVERIFY2(row >= 0, "the raw-named file is missing from the listing");
    const QModelIndex index = source->model()->index(row, 0);
    source->view()->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
    source->view()->setCurrentIndex(index);
    source->view()->setFocus();

    bool sawPrompt = false;
    bool pressedNo = false;
    bool sawReloaded = false;
    QString reloadedText;
    int editorsSeen = 0;
    QTimer driver;
    driver.setInterval(100);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        if (auto *box = qobject_cast<QMessageBox *>(dialog)) {
            sawPrompt = true;
            if (QAbstractButton *no = box->button(QMessageBox::No)) {
                pressedNo = true;
                QTest::mouseClick(no, Qt::LeftButton);
            } else {
                box->reject();
            }
            return;
        }
        auto *editor = dialog->findChild<QPlainTextEdit *>();
        if (!editor) {
            dialog->reject();
            return;
        }
        if (editorsSeen == 0) {
            editorsSeen = 1;
            editor->setPlainText(QStringLiteral("hello raw edited"));
            createRawFile(rawPath, external);
            if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
                if (QAbstractButton *save = buttons->button(QDialogButtonBox::Save))
                    QTest::mouseClick(save, Qt::LeftButton);
        } else {
            reloadedText = editor->toPlainText();
            sawReloaded = true;
            dialog->reject();
        }
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.edit"), context));
    driver.stop();
    window.close();

    QVERIFY2(sawPrompt, "the external change was not noticed");
    QVERIFY2(pressedNo, "the overwrite prompt had no No button");
    QVERIFY2(sawReloaded, "the editor did not reopen after declining to overwrite");
    QCOMPARE(reloadedText, QString::fromLatin1(external));
    QCOMPARE(readRawFile(rawPath), external);
    struct stat after;
    QVERIFY(::stat(rawPath.constData(), &after) == 0);
#endif
}

void TestWindowUi::remoteDeleteKeepsNewEntryAndShowsPerPathReceipt()
{
    auto backend = std::make_shared<MemoryRemoteBackend>(QStringLiteral("sftp"));
    Vfs::instance().addBackend(backend);
    const QString root = QStringLiteral("sftp://host/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString a = VfsUri::childUri(docs, QStringLiteral("a.txt"));
    const QString b = VfsUri::childUri(docs, QStringLiteral("b.txt"));
    const QString added = VfsUri::childUri(docs, QStringLiteral("added.txt"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addFile(a, "alpha");
    backend->addFile(b, "bravo");

    MainWindow window{root};
    window.resize(900, 600);
    window.show();
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    window.setActivePanel(panel);
    const QModelIndex row = panel->model()->index(0, 0);
    QVERIFY(row.isValid());
    panel->view()->selectionModel()->select(row, QItemSelectionModel::ClearAndSelect);
    panel->view()->setCurrentIndex(row);

    bool sawConfirm = false;
    bool sawReceipt = false;
    QString receipt;
    QTimer driver;
    driver.setInterval(50);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return;
        if (!sawConfirm) {
            QAbstractButton *yes = box->button(QMessageBox::Yes);
            if (!yes)
                return;
            sawConfirm = true;
            QTest::mouseClick(yes, Qt::LeftButton);
            // Added after the user confirmed, before the queued delete runs.
            backend->addFile(added, "late entry");
            return;
        }
        sawReceipt = true;
        receipt = box->text();
        if (QAbstractButton *ok = box->button(QMessageBox::Ok)) {
            QTest::mouseClick(ok, Qt::LeftButton);
        } else {
            box->accept();
        }
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.trash"), context));
    for (int i = 0; i < 120 && !sawReceipt; ++i)
        QTest::qWait(100);
    driver.stop();
    window.close();

    QVERIFY2(sawConfirm, "the remote delete confirmation did not open");
    QVERIFY2(sawReceipt, "the remote delete receipt did not open");
    const QStringList lines = receipt.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QCOMPARE(lines.size(), 3);
    const auto lineFor = [&lines](const QString &uri) {
        for (const QString &line : lines) {
            if (line.startsWith(uri + QStringLiteral(" \u2014 ")))
                return line;
        }
        return QString();
    };
    QVERIFY2(lineFor(docs).contains(QStringLiteral("kept, changed")), qPrintable(receipt));
    QVERIFY2(lineFor(docs).contains(QStringLiteral("new entry appeared")), qPrintable(receipt));
    QVERIFY2(lineFor(a).contains(QStringLiteral("deleted")), qPrintable(receipt));
    QVERIFY2(lineFor(b).contains(QStringLiteral("deleted")), qPrintable(receipt));
    QVERIFY2(!receipt.contains(added), qPrintable(receipt));
    QVERIFY(backend->containsFile(added));
    QCOMPARE(backend->fileData(added), QByteArray("late entry"));
    QVERIFY(!backend->containsFile(a));
    QVERIFY(!backend->containsFile(b));
    QVERIFY(backend->containsDir(docs));
}

void TestWindowUi::remoteDeleteWithoutAnAnswerShowsReceiptAndKeepsFiles()
{
    auto backend = std::make_shared<MemoryRemoteBackend>(QStringLiteral("sftp"));
    Vfs::instance().addBackend(backend);
    const QString root = QStringLiteral("sftp://host/root");
    const QString docs = VfsUri::childUri(root, QStringLiteral("docs"));
    const QString a = VfsUri::childUri(docs, QStringLiteral("a.txt"));
    backend->addDir(root);
    backend->addDir(docs);
    backend->addFile(a, "alpha");

    MainWindow window{root};
    window.resize(900, 600);
    window.show();
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    window.setActivePanel(panel);
    const QModelIndex row = panel->model()->index(0, 0);
    QVERIFY(row.isValid());
    panel->view()->selectionModel()->select(row, QItemSelectionModel::ClearAndSelect);
    panel->view()->setCurrentIndex(row);

    bool sawConfirm = false;
    bool sawReceipt = false;
    QString receipt;
    QTimer driver;
    driver.setInterval(50);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return;
        if (!sawConfirm) {
            if (!box->button(QMessageBox::Yes))
                return;
            sawConfirm = true;
            // Closing the question is a missing answer, not a Yes.
            box->reject();
            return;
        }
        sawReceipt = true;
        receipt = box->text();
        if (QAbstractButton *ok = box->button(QMessageBox::Ok)) {
            QTest::mouseClick(ok, Qt::LeftButton);
        } else {
            box->accept();
        }
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("file.trash"), context));
    for (int i = 0; i < 120 && !sawReceipt; ++i)
        QTest::qWait(100);
    driver.stop();
    window.close();

    QVERIFY2(sawConfirm, "the remote delete confirmation did not open");
    QVERIFY2(sawReceipt, "the no-answer receipt did not open");
    const QStringList lines = receipt.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QCOMPARE(lines.size(), 2);
    for (const QString &uri : {docs, a}) {
        bool found = false;
        for (const QString &line : lines) {
            if (line.startsWith(uri + QStringLiteral(" \u2014 not deleted, not confirmed")))
                found = true;
        }
        QVERIFY2(found, qPrintable(receipt));
    }
    QVERIFY(backend->containsFile(a));
    QVERIFY(backend->containsDir(docs));
}

void TestWindowUi::diskUsageDialogShowsRecursiveFolderSizesAndLargestItems()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());
    QVERIFY(dir.mkdir(QStringLiteral("sub")));
    QVERIFY(dir.mkdir(QStringLiteral("sub/deep")));
    const QByteArray data(1000, 'x');
    const auto write = [&data](const QString &path, int size) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        for (int done = 0; done < size; done += data.size()) {
            const int part = qMin(data.size(), size - done);
            if (file.write(data.constData(), part) != part)
                return false;
        }
        return true;
    };
    QVERIFY(write(dir.filePath(QStringLiteral("root.bin")), 1000));
    QVERIFY(write(dir.filePath(QStringLiteral("sub/a.bin")), 3000));
    QVERIFY(write(dir.filePath(QStringLiteral("sub/deep/b.bin")), 5000));

    MainWindow window{QUrl::fromLocalFile(folder.path()).toString()};
    QTRY_VERIFY_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount() > 0, 10000);

    bool sawDialog = false;
    bool folderRowHasSize = false;
    bool largestShowsFolder = false;
    QString summaryText;
    QTimer driver;
    driver.setInterval(20);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        if (sawDialog)
            return;
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || qobject_cast<QMessageBox *>(dialog))
            return;
        auto *tree = dialog->findChild<QTreeWidget *>();
        auto *list = dialog->findChild<QListWidget *>();
        if (!tree || !list)
            return; // the progress dialog has no result tables
        sawDialog = true;
        for (const QLabel *label : dialog->findChildren<QLabel *>()) {
            if (label->text().startsWith(QStringLiteral("Total:")))
                summaryText = label->text();
        }
        for (int row = 0; row < tree->topLevelItemCount(); ++row) {
            QTreeWidgetItem *item = tree->topLevelItem(row);
            if (item->text(0) == QStringLiteral("sub") && item->text(1).contains(QLatin1Char('K')))
                folderRowHasSize = true;
        }
        if (list->count() > 0 && list->item(0)->text().contains(QStringLiteral("sub/")))
            largestShowsFolder = true;
        // Set LISTISTA_SCREENSHOT_DIR to write the README capture into the docs.
        const QString docsDir = qEnvironmentVariable("LISTISTA_SCREENSHOT_DIR");
        if (!docsDir.isEmpty()) {
            QDir().mkpath(docsDir);
            dialog->grab().save(QDir(docsDir).filePath(QStringLiteral("disk-usage.png")));
        }
        dialog->reject();
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tools.diskUsage"), context));
    QTRY_VERIFY_WITH_TIMEOUT(sawDialog, 15000);
    driver.stop();
    window.close();

    QVERIFY2(sawDialog, "the disk usage result dialog did not open");
    QVERIFY2(summaryText.contains(QStringLiteral("8.8 K")), qPrintable(summaryText));
    QVERIFY2(folderRowHasSize, "the folder table did not show the recursive size of sub");
    QVERIFY2(largestShowsFolder, "the largest-items list did not show the folder first");
}

void TestWindowUi::findResultsListIsSortableMultiSelectAndSendsToShelf()
{
    QTemporaryDir searchFolder;
    QVERIFY(searchFolder.isValid());
    QDir dir(searchFolder.path());
    QVERIFY(dir.mkpath(QStringLiteral("sub")));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a.txt")), QByteArray(5, 'a')));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("b.txt")), QByteArray(50, 'b')));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("c.txt")), QByteArray(500, 'c')));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("sub/d.txt")), QByteArray(5000, 'd')));
    const auto setMtime = [](const QString &path, qint64 secs) {
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite))
            return false;
        return file.setFileTime(QDateTime::fromSecsSinceEpoch(secs),
                                QFileDevice::FileModificationTime);
    };
    QVERIFY(setMtime(dir.filePath(QStringLiteral("a.txt")), 1500));
    QVERIFY(setMtime(dir.filePath(QStringLiteral("b.txt")), 2500));
    QVERIFY(setMtime(dir.filePath(QStringLiteral("c.txt")), 3500));
    QVERIFY(setMtime(dir.filePath(QStringLiteral("sub/d.txt")), 4500));

    MainWindow window{QUrl::fromLocalFile(searchFolder.path()).toString()};
    QTRY_VERIFY_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount() >= 4, 10000);

    bool sawCriteria = false;
    bool globChosen = false;
    bool contentLockedOff = false;
    bool sawResults = false;
    bool sortable = false;
    bool multiSelect = false;
    bool namesSorted = false;
    bool sizesSorted = false;
    bool sizesDescSorted = false;
    bool modifiedSorted = false;
    bool modifiedDescSorted = false;
    bool selectionKeptAfterSort = false;
    QStringList copiedPaths;
    QStringList shelfNames;
    int shelfCountAfterFirst = 0;
    int shelfCountAfterSecond = 0;
    QString duplicateNote;
    bool emptyButtonsDisabled = false;
    bool emptyCopyLeftClipboard = false;

    const auto clickButton = [](QWidget *dialog, const QString &text) {
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        if (!buttons)
            return false;
        for (QAbstractButton *button : buttons->buttons()) {
            if (button->text() == text) {
                button->click();
                return true;
            }
        }
        return false;
    };
    const auto selectedNames = [](QTableWidget *table) {
        QStringList names;
        for (const QModelIndex &index : table->selectionModel()->selectedRows()) {
            if (const QTableWidgetItem *item = table->item(index.row(), 0))
                names.append(item->text());
        }
        names.sort();
        return names;
    };

    QTimer driver;
    driver.setInterval(20);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal || qobject_cast<QMessageBox *>(modal))
            return;
        if (!sawCriteria) {
            auto *nameEdit = modal->findChild<QLineEdit *>(QStringLiteral("findName"));
            auto *mode = modal->findChild<QComboBox *>(QStringLiteral("findMode"));
            if (!nameEdit || !mode)
                return;
            sawCriteria = true;
            nameEdit->setText(QStringLiteral("*.txt"));
            const int globIndex = mode->findText(QStringLiteral("Glob (* and ?)"));
            if (globIndex >= 0) {
                mode->setCurrentIndex(globIndex);
                globChosen = true;
            }
            if (auto *content = modal->findChild<QCheckBox *>(QStringLiteral("findContent")))
                contentLockedOff = !content->isEnabled() && !content->isChecked();
            auto *buttons = modal->findChild<QDialogButtonBox *>();
            if (buttons && buttons->button(QDialogButtonBox::Ok))
                buttons->button(QDialogButtonBox::Ok)->click();
            return;
        }
        auto *table = modal->findChild<QTableWidget *>(QStringLiteral("findResults"));
        if (!table || sawResults)
            return;
        sawResults = true;
        const auto rowOf = [table](const QString &name) {
            for (int row = 0; row < table->rowCount(); ++row) {
                if (table->item(row, 0) && table->item(row, 0)->text() == name)
                    return row;
            }
            return -1;
        };
        sortable = table->isSortingEnabled();
        multiSelect = table->selectionMode() == QAbstractItemView::ExtendedSelection;
        namesSorted = table->rowCount() == 4
            && table->item(0, 0)->text() == QStringLiteral("a.txt")
            && table->item(1, 0)->text() == QStringLiteral("b.txt")
            && table->item(2, 0)->text() == QStringLiteral("c.txt")
            && table->item(3, 0)->text() == QStringLiteral("d.txt");
        table->sortItems(2, Qt::AscendingOrder);
        sizesSorted = table->item(0, 0)->text() == QStringLiteral("a.txt")
            && table->item(3, 0)->text() == QStringLiteral("d.txt");
        table->sortItems(2, Qt::DescendingOrder);
        sizesDescSorted = table->item(0, 0)->text() == QStringLiteral("d.txt")
            && table->item(3, 0)->text() == QStringLiteral("a.txt");
        table->sortItems(0, Qt::AscendingOrder);
        table->sortItems(3, Qt::AscendingOrder);
        modifiedSorted = table->rowCount() == 4
            && table->item(0, 0)->text() == QStringLiteral("a.txt")
            && table->item(3, 0)->text() == QStringLiteral("d.txt");
        table->sortItems(3, Qt::DescendingOrder);
        modifiedDescSorted = table->item(0, 0)->text() == QStringLiteral("d.txt")
            && table->item(3, 0)->text() == QStringLiteral("a.txt");
        table->sortItems(0, Qt::AscendingOrder);

        // Select a.txt and c.txt, then re-sort. The selection must follow the
        // same files, not stay on the same row numbers.
        table->clearSelection();
        for (const QString &name : {QStringLiteral("a.txt"), QStringLiteral("c.txt")}) {
            table->selectionModel()->select(table->model()->index(rowOf(name), 0),
                                            QItemSelectionModel::Select
                                                | QItemSelectionModel::Rows);
        }
        table->sortItems(2, Qt::DescendingOrder);
        const bool keptBySizes = selectedNames(table) == QStringList{QStringLiteral("a.txt"),
                                                                     QStringLiteral("c.txt")};
        table->sortItems(0, Qt::AscendingOrder);
        selectionKeptAfterSort = keptBySizes
            && selectedNames(table) == QStringList{QStringLiteral("a.txt"),
                                                   QStringLiteral("c.txt")};

        clickButton(modal, QStringLiteral("Copy path"));
        copiedPaths = QApplication::clipboard()->text().split(QLatin1Char('\n'));
        clickButton(modal, QStringLiteral("Send to Shelf"));
        if (auto *shelf = window.findChild<QListWidget *>(QStringLiteral("shelfList"))) {
            shelfCountAfterFirst = shelf->count();
            for (int row = 0; row < shelf->count(); ++row)
                shelfNames.append(shelf->item(row)->text());
            shelfNames.sort();
        }
        clickButton(modal, QStringLiteral("Send to Shelf"));
        if (auto *shelf = window.findChild<QListWidget *>(QStringLiteral("shelfList")))
            shelfCountAfterSecond = shelf->count();
        if (auto *note = modal->findChild<QLabel *>(QStringLiteral("findNote")))
            duplicateNote = note->text();

        // An empty selection leaves every action disabled and Copy path does
        // not change the clipboard.
        const QString clipboardBefore = QApplication::clipboard()->text();
        table->clearSelection();
        bool allDisabled = true;
        if (auto *buttons = modal->findChild<QDialogButtonBox *>()) {
            for (const QString &label : {QStringLiteral("Open"),
                                         QStringLiteral("Show in folder"),
                                         QStringLiteral("Copy path"),
                                         QStringLiteral("Send to Shelf")}) {
                bool found = false;
                for (QAbstractButton *button : buttons->buttons()) {
                    if (button->text() != label)
                        continue;
                    found = true;
                    if (button->isEnabled())
                        allDisabled = false;
                    button->click();
                }
                if (!found)
                    allDisabled = false;
            }
        }
        emptyButtonsDisabled = allDisabled;
        emptyCopyLeftClipboard = QApplication::clipboard()->text() == clipboardBefore;
        modal->reject();
    });
    QTimer::singleShot(15000, [&]() {
        if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            modal->reject();
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tools.find"), context));
    driver.stop();
    QCoreApplication::processEvents();
    const int remainingTasks = window.findChildren<SearchTask *>().size();
    window.close();

    QVERIFY2(sawCriteria, "the Find criteria dialog did not open");
    QVERIFY2(globChosen, "the Match list did not offer Glob");
    QVERIFY2(contentLockedOff, "content search stayed on for a glob search");
    QVERIFY2(sawResults, "the Find results list did not open");
    QVERIFY2(sortable, "the Find results list is not sortable");
    QVERIFY2(multiSelect, "the Find results list does not allow multi-select");
    QVERIFY2(namesSorted, "the Find results list is not sorted by name at first");
    QVERIFY2(sizesSorted, "sorting by Size ascending put the wrong file first");
    QVERIFY2(sizesDescSorted, "sorting by Size descending put the wrong file first");
    QVERIFY2(modifiedSorted, "sorting by Modified ascending put the wrong file first");
    QVERIFY2(modifiedDescSorted, "sorting by Modified descending put the wrong file first");
    QVERIFY2(selectionKeptAfterSort, "the selection did not follow the same files after a re-sort");
    QCOMPARE(copiedPaths.size(), 2);
    QVERIFY(copiedPaths.contains(QDir::toNativeSeparators(dir.filePath(QStringLiteral("a.txt")))));
    QVERIFY(copiedPaths.contains(QDir::toNativeSeparators(dir.filePath(QStringLiteral("c.txt")))));
    QVERIFY(!copiedPaths.contains(QDir::toNativeSeparators(dir.filePath(QStringLiteral("b.txt")))));
    QCOMPARE(shelfCountAfterFirst, 2);
    QCOMPARE(shelfNames, (QStringList{QStringLiteral("a.txt"), QStringLiteral("c.txt")}));
    QCOMPARE(shelfCountAfterSecond, 2);
    QVERIFY2(duplicateNote.contains(QStringLiteral("already")), qPrintable(duplicateNote));
    QVERIFY2(emptyButtonsDisabled, "an action stayed enabled with an empty selection");
    QVERIFY2(emptyCopyLeftClipboard, "Copy path changed the clipboard with an empty selection");
    QVERIFY2(remainingTasks == 0, "the finished search task was not released");
}

void TestWindowUi::remoteFindResultsRedactCredentialsAndSortMissingLast()
{
    auto backend = std::make_shared<MemoryRemoteBackend>(QStringLiteral("sftp"));
    Vfs::instance().addBackend(backend);
    const QString root = QStringLiteral("sftp://user:secret@host/root");
    const QString small = VfsUri::childUri(root, QStringLiteral("small.txt"));
    const QString large = VfsUri::childUri(root, QStringLiteral("large.txt"));
    const QString folder = VfsUri::childUri(root, QStringLiteral("folder"));
    backend->addDir(root);
    backend->addDir(folder);
    backend->addFile(small, QByteArray(5, 's'), 3000);
    backend->addFile(large, QByteArray(500, 'l'), 1000);

    MainWindow window{root};
    QTRY_VERIFY_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount() >= 3, 10000);

    bool sawCriteria = false;
    bool sawResults = false;
    bool sizesRight = false;
    bool modifiedRight = false;
    bool missingSizeLast = false;
    bool missingDateLast = false;
    bool folderLeaksPassword = false;
    bool tooltipLeaksPassword = false;
    QStringList copiedPaths;
    int shelfCount = 0;
    bool shelfLeaksPassword = false;

    const auto clickButton = [](QWidget *dialog, const QString &text) {
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        if (!buttons)
            return false;
        for (QAbstractButton *button : buttons->buttons()) {
            if (button->text() == text) {
                button->click();
                return true;
            }
        }
        return false;
    };

    QTimer driver;
    driver.setInterval(20);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal || qobject_cast<QMessageBox *>(modal))
            return;
        if (!sawCriteria) {
            auto *nameEdit = modal->findChild<QLineEdit *>(QStringLiteral("findName"));
            auto *dirs = modal->findChild<QCheckBox *>(QStringLiteral("findDirs"));
            if (!nameEdit || !dirs)
                return;
            sawCriteria = true;
            nameEdit->setText(QString());
            dirs->setChecked(true);
            auto *buttons = modal->findChild<QDialogButtonBox *>();
            if (buttons && buttons->button(QDialogButtonBox::Ok))
                buttons->button(QDialogButtonBox::Ok)->click();
            return;
        }
        auto *table = modal->findChild<QTableWidget *>(QStringLiteral("findResults"));
        if (!table || sawResults)
            return;
        sawResults = true;
        const auto rowOf = [table](const QString &name) {
            for (int row = 0; row < table->rowCount(); ++row) {
                if (table->item(row, 0) && table->item(row, 0)->text() == name)
                    return row;
            }
            return -1;
        };
        const int smallRow = rowOf(QStringLiteral("small.txt"));
        const int largeRow = rowOf(QStringLiteral("large.txt"));
        const int folderRow = rowOf(QStringLiteral("folder"));
        sizesRight = table->rowCount() == 3 && smallRow >= 0 && largeRow >= 0
            && folderRow >= 0
            && table->item(smallRow, 2)->text() == QStringLiteral("5 B")
            && table->item(largeRow, 2)->text() == QStringLiteral("500 B")
            && table->item(folderRow, 2)->text().isEmpty();
        modifiedRight = !table->item(smallRow, 3)->text().isEmpty()
            && !table->item(largeRow, 3)->text().isEmpty()
            && table->item(folderRow, 3)->text().isEmpty();
        folderLeaksPassword = table->item(smallRow, 1)->text().contains(QStringLiteral("secret"));
        tooltipLeaksPassword = table->item(smallRow, 0)->toolTip().contains(QStringLiteral("secret"));

        table->sortItems(2, Qt::AscendingOrder);
        missingSizeLast = table->item(0, 0)->text() == QStringLiteral("small.txt")
            && table->item(1, 0)->text() == QStringLiteral("large.txt")
            && table->item(2, 0)->text() == QStringLiteral("folder");
        table->sortItems(3, Qt::AscendingOrder);
        missingDateLast = table->item(0, 0)->text() == QStringLiteral("large.txt")
            && table->item(1, 0)->text() == QStringLiteral("small.txt")
            && table->item(2, 0)->text() == QStringLiteral("folder");
        table->sortItems(0, Qt::AscendingOrder);

        table->clearSelection();
        table->selectionModel()->select(table->model()->index(rowOf(QStringLiteral("small.txt")), 0),
                                        QItemSelectionModel::ClearAndSelect
                                            | QItemSelectionModel::Rows);
        clickButton(modal, QStringLiteral("Copy path"));
        copiedPaths = QApplication::clipboard()->text().split(QLatin1Char('\n'));
        clickButton(modal, QStringLiteral("Send to Shelf"));
        if (auto *shelf = window.findChild<QListWidget *>(QStringLiteral("shelfList"))) {
            shelfCount = shelf->count();
            for (int row = 0; row < shelf->count(); ++row) {
                if (shelf->item(row)->toolTip().contains(QStringLiteral("secret")))
                    shelfLeaksPassword = true;
            }
        }
        modal->reject();
    });
    QTimer::singleShot(15000, [&]() {
        if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            modal->reject();
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tools.find"), context));
    driver.stop();
    QCoreApplication::processEvents();
    const int remainingTasks = window.findChildren<SearchTask *>().size();
    window.close();

    QVERIFY2(sawCriteria, "the Find criteria dialog did not open");
    QVERIFY2(sawResults, "the Find results list did not open");
    QVERIFY2(sizesRight, "remote result sizes were missing or wrong");
    QVERIFY2(modifiedRight, "remote result dates were missing or wrong");
    QVERIFY2(missingSizeLast, "a folder without a size was not sorted after known sizes");
    QVERIFY2(missingDateLast, "an entry without a date was not sorted after known dates");
    QVERIFY2(!folderLeaksPassword, "the Folder column showed the server password");
    QVERIFY2(!tooltipLeaksPassword, "the result tooltip showed the server password");
    QCOMPARE(copiedPaths.size(), 1);
    QVERIFY2(!copiedPaths.first().contains(QStringLiteral("secret")),
             qPrintable(copiedPaths.first()));
    QVERIFY2(copiedPaths.first().contains(QStringLiteral("sftp://user@host/root/small.txt")),
             qPrintable(copiedPaths.first()));
    QCOMPARE(shelfCount, 1);
    QVERIFY2(!shelfLeaksPassword, "the Shelf tooltip showed the server password");
    QVERIFY2(remainingTasks == 0, "the finished search task was not released");
}

void TestWindowUi::findResultsCancelShowsCancelledAndRerunHasFreshResults()
{
    auto backend = std::make_shared<MemoryRemoteBackend>(QStringLiteral("sftp"));
    Vfs::instance().addBackend(backend);
    const QString root = QStringLiteral("sftp://host/root");
    const QString one = VfsUri::childUri(root, QStringLiteral("one.txt"));
    backend->addDir(root);
    backend->addFile(one, QByteArray("x"));

    MainWindow window{root};
    QTRY_VERIFY_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount() >= 1, 10000);

    // Block the worker thread inside the listing so the search stays running
    // until the test clicks Cancel on the progress dialog.
    auto release = std::make_shared<std::atomic<bool>>(false);
    backend->beforeList = [release]() {
        for (int i = 0; i < 1000 && !release->load(); ++i)
            QThread::msleep(5);
    };

    bool sawCriteria = false;
    bool sawProgress = false;
    bool sawResults = false;
    QString cancelledSummary;
    int cancelledRows = -1;
    bool cancelledButtonsDisabled = false;

    const auto clickButton = [](QWidget *dialog, const QString &text) {
        auto *buttons = dialog->findChild<QDialogButtonBox *>();
        if (!buttons)
            return false;
        for (QAbstractButton *button : buttons->buttons()) {
            if (button->text() == text) {
                button->click();
                return true;
            }
        }
        return false;
    };

    QTimer driver;
    driver.setInterval(20);
    QObject::connect(&driver, &QTimer::timeout, [&]() {
        QWidget *active = QApplication::activeModalWidget();
        if (!active)
            return;
        if (auto *progress = qobject_cast<QProgressDialog *>(active)) {
            if (!sawProgress) {
                sawProgress = true;
                // Click the real Cancel button: QProgressDialog::cancel()
                // alone does not emit the canceled() signal the search listens
                // to, so calling the slot would not exercise the user path.
                QPushButton *cancelButton = progress->findChild<QPushButton *>();
                if (cancelButton)
                    cancelButton->click();
                else
                    progress->cancel();
                release->store(true);
            }
            return;
        }
        auto *modal = qobject_cast<QDialog *>(active);
        if (!modal || qobject_cast<QMessageBox *>(modal))
            return;
        if (!sawCriteria) {
            auto *nameEdit = modal->findChild<QLineEdit *>(QStringLiteral("findName"));
            if (!nameEdit)
                return;
            sawCriteria = true;
            nameEdit->setText(QStringLiteral("*.txt"));
            auto *buttons = modal->findChild<QDialogButtonBox *>();
            if (buttons && buttons->button(QDialogButtonBox::Ok))
                buttons->button(QDialogButtonBox::Ok)->click();
            return;
        }
        auto *table = modal->findChild<QTableWidget *>(QStringLiteral("findResults"));
        if (!table || sawResults)
            return;
        sawResults = true;
        cancelledRows = table->rowCount();
        for (const QLabel *label : modal->findChildren<QLabel *>()) {
            if (label->text().contains(QStringLiteral("cancelled")))
                cancelledSummary = label->text();
        }
        cancelledButtonsDisabled = true;
        if (auto *buttons = modal->findChild<QDialogButtonBox *>()) {
            for (const QString &label : {QStringLiteral("Open"),
                                         QStringLiteral("Show in folder"),
                                         QStringLiteral("Copy path"),
                                         QStringLiteral("Send to Shelf")}) {
                for (QAbstractButton *button : buttons->buttons()) {
                    if (button->text() == label && button->isEnabled())
                        cancelledButtonsDisabled = false;
                }
            }
        }
        modal->reject();
    });
    QTimer::singleShot(15000, [&]() {
        release->store(true);
        if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            modal->reject();
    });
    driver.start();
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tools.find"), context));
    driver.stop();
    QCoreApplication::processEvents();
    const int tasksAfterCancel = window.findChildren<SearchTask *>().size();
    QVERIFY2(sawCriteria, "the Find criteria dialog did not open");
    QVERIFY2(sawProgress, "the progress dialog never appeared for the blocked search");
    QVERIFY2(sawResults, "the cancelled search did not show its result window");
    QVERIFY2(cancelledSummary.contains(QStringLiteral("cancelled")),
             qPrintable(cancelledSummary));
    QCOMPARE(cancelledRows, 0);
    QVERIFY2(cancelledButtonsDisabled, "actions stayed enabled on an empty cancelled list");
    QVERIFY2(tasksAfterCancel == 0, "the cancelled search task was not released");

    // A second search on the same window starts fresh: the block is gone and
    // the previous cancelled result cannot leak into the new list.
    backend->beforeList = nullptr;
    bool rerunCriteria = false;
    bool rerunResults = false;
    int rerunRows = -1;
    QString rerunFirst;
    QTimer rerunDriver;
    rerunDriver.setInterval(20);
    QObject::connect(&rerunDriver, &QTimer::timeout, [&]() {
        auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!modal || qobject_cast<QMessageBox *>(modal))
            return;
        if (!rerunCriteria) {
            auto *nameEdit = modal->findChild<QLineEdit *>(QStringLiteral("findName"));
            if (!nameEdit)
                return;
            rerunCriteria = true;
            nameEdit->setText(QStringLiteral("one"));
            auto *buttons = modal->findChild<QDialogButtonBox *>();
            if (buttons && buttons->button(QDialogButtonBox::Ok))
                buttons->button(QDialogButtonBox::Ok)->click();
            return;
        }
        auto *table = modal->findChild<QTableWidget *>(QStringLiteral("findResults"));
        if (!table || rerunResults)
            return;
        rerunResults = true;
        rerunRows = table->rowCount();
        if (table->rowCount() > 0 && table->item(0, 0))
            rerunFirst = table->item(0, 0)->text();
        modal->reject();
    });
    QTimer::singleShot(15000, [&]() {
        if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            modal->reject();
    });
    rerunDriver.start();
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tools.find"), context));
    rerunDriver.stop();
    QCoreApplication::processEvents();
    const int tasksAfterRerun = window.findChildren<SearchTask *>().size();
    window.close();

    QVERIFY2(rerunCriteria, "the second Find criteria dialog did not open");
    QVERIFY2(rerunResults, "the second Find results list did not open");
    QCOMPARE(rerunRows, 1);
    QCOMPARE(rerunFirst, QStringLiteral("one.txt"));
    QVERIFY2(tasksAfterRerun == 0, "the second search task was not released");
}

void TestWindowUi::findResultsLargeTableStaysFast()
{
    constexpr int kRows = 20000;

    // 1. Worker-side scan and collection over a large synthetic VFS folder.
    auto backend = std::make_shared<MemoryRemoteBackend>(QStringLiteral("sftp"));
    Vfs::instance().addBackend(backend);
    const QString scanRoot = QStringLiteral("sftp://scanuser:scansecret@scanhost/root");
    backend->addDir(scanRoot);
    for (int i = 0; i < kRows; ++i) {
        const QString name = QStringLiteral("file_%1.txt").arg(i, 5, 10, QLatin1Char('0'));
        backend->addFile(VfsUri::childUri(scanRoot, name), QByteArray(1, 'x'), 1000 + i);
    }
    SearchScan::Query scanQuery;
    scanQuery.nameContains = QString();
    scanQuery.includeFolders = false;
    scanQuery.maximumResults = 0; // the benchmark itself sets the row count
    SearchScan::Result scanResult;
    QEventLoop scanLoop;
    QElapsedTimer scanTimer;
    SearchTask *scanTask = SearchTask::startVfs(scanRoot, scanQuery);
    QObject::connect(scanTask, &SearchTask::finished, &scanLoop,
                     [&](const SearchScan::Result &done) {
                         scanResult = done;
                         scanLoop.quit();
                     });
    scanTimer.start();
    scanLoop.exec();
    const double scanMs = scanTimer.nsecsElapsed() / 1e6;
    scanTask->deleteLater();
    QCoreApplication::processEvents();
    QCOMPARE(scanResult.matches.size(), kRows);

    // 2. A 20,000-row result with folders, normal files, missing sizes, missing
    // dates, missing both, and a remote address with a password in every row.
    const QString root = QStringLiteral("sftp://user:secret@host/root");
    SearchScan::Result result;
    result.matches.reserve(kRows);
    result.rawMatches.reserve(kRows);
    result.matchIsDir.reserve(kRows);
    result.matchSizes.reserve(kRows);
    result.matchModified.reserve(kRows);
    const QDateTime base = QDateTime::fromSecsSinceEpoch(1700000000);
    for (int i = 0; i < kRows; ++i) {
        const QString group = QStringLiteral("group_%1")
                                  .arg(i % 37, 2, 10, QLatin1Char('0'));
        const QString name = QStringLiteral("item_%1.dat")
                                 .arg(i, 5, 10, QLatin1Char('0'));
        result.matches.append(VfsUri::childUri(VfsUri::childUri(root, group), name));
        result.rawMatches.append(QByteArray());
        const int kind = i % 10;
        const bool isDir = kind == 0;
        result.matchIsDir.append(isDir);
        const qint64 size = kind == 0 || kind == 1 || kind == 3 || kind == 6
            ? -1 : qint64(i) * 13 + 7;
        result.matchSizes.append(size);
        const QDateTime modified = kind == 0 || kind == 1 || kind == 2 || kind == 6
            ? QDateTime() : base.addSecs(qint64(i) * 60);
        result.matchModified.append(modified);
    }

    QTableWidget table(0, 4);
    table.setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Folder"),
                                     QStringLiteral("Size"), QStringLiteral("Modified")});
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setSelectionMode(QAbstractItemView::ExtendedSelection);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);
    table.verticalHeader()->setVisible(false);
    table.horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table.horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table.setSortingEnabled(false);
    table.resize(820, 500);
    table.show();
    QCoreApplication::processEvents();

    QElapsedTimer timer;
    timer.start();
    FindResults::fillTable(&table, result, root, false);
    QCoreApplication::processEvents();
    const double fillMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(table.rowCount(), kRows);
    QVERIFY(!table.item(0, 1)->text().contains(QStringLiteral("secret")));
    QVERIFY(!table.item(0, 0)->toolTip().contains(QStringLiteral("secret")));

    timer.restart();
    FindResults::enableInitialSort(&table);
    QCoreApplication::processEvents();
    const double initialSortMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(table.item(0, 0)->text(), QStringLiteral("item_00000.dat"));
    QCOMPARE(table.item(kRows - 1, 0)->text(),
             QStringLiteral("item_%1.dat").arg(kRows - 1, 5, 10, QLatin1Char('0')));

    const auto timeSort = [&](int column, Qt::SortOrder order) {
        timer.restart();
        table.sortItems(column, order);
        QCoreApplication::processEvents();
        return timer.nsecsElapsed() / 1e6;
    };
    const double nameAsc = timeSort(0, Qt::AscendingOrder);
    const double nameDesc = timeSort(0, Qt::DescendingOrder);
    const double folderAsc = timeSort(1, Qt::AscendingOrder);
    const double folderDesc = timeSort(1, Qt::DescendingOrder);
    const double sizeAsc = timeSort(2, Qt::AscendingOrder);
    // Missing sizes sort last ascending and first descending.
    QVERIFY(table.item(kRows - 1, 2)->text().isEmpty());
    const double sizeDesc = timeSort(2, Qt::DescendingOrder);
    QVERIFY(table.item(0, 2)->text().isEmpty());
    const double modifiedAsc = timeSort(3, Qt::AscendingOrder);
    QVERIFY(table.item(kRows - 1, 3)->text().isEmpty());
    const double modifiedDesc = timeSort(3, Qt::DescendingOrder);
    QVERIFY(table.item(0, 3)->text().isEmpty());
    // Re-sort by Name again after the other sorts, as a user would.
    const double resortMs = timeSort(0, Qt::AscendingOrder);
    QCOMPARE(table.item(0, 0)->text(), QStringLiteral("item_00000.dat"));

    // 3. Select every row and run the large-selection actions.
    timer.restart();
    table.selectAll();
    QCoreApplication::processEvents();
    QList<int> rows;
    rows.reserve(kRows);
    for (const QModelIndex &index : table.selectionModel()->selectedRows())
        rows.append(index.row());
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    const double selectMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(rows.size(), kRows);

    timer.restart();
    const QStringList paths = FindResults::copyPaths(&table, rows);
    QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
    QCoreApplication::processEvents();
    const double copyMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(paths.size(), kRows);
    QVERIFY(!paths.first().contains(QStringLiteral("secret")));
    QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("sftp://user@host/root/")));

    timer.restart();
    Shelf::Store shelf;
    const int added = FindResults::addToShelf(&shelf, &table, rows);
    QCoreApplication::processEvents();
    const double shelfMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(added, kRows);
    QCOMPARE(shelf.count(), kRows);

    timer.restart();
    const int addedAgain = FindResults::addToShelf(&shelf, &table, rows);
    QCoreApplication::processEvents();
    const double shelfDuplicateMs = timer.nsecsElapsed() / 1e6;
    QCOMPARE(addedAgain, 0);
    QCOMPARE(shelf.count(), kRows);

    const double totalMs = scanMs + fillMs + initialSortMs + nameAsc + nameDesc + folderAsc
        + folderDesc + sizeAsc + sizeDesc + modifiedAsc + modifiedDesc + resortMs + selectMs
        + copyMs + shelfMs + shelfDuplicateMs;
    qInfo().noquote()
        << QStringLiteral("Find results benchmark rows=%1 scan_ms=%2 fill_ms=%3 "
                          "initial_sort_ms=%4 name_asc_ms=%5 name_desc_ms=%6 "
                          "folder_asc_ms=%7 folder_desc_ms=%8 size_asc_ms=%9 "
                          "size_desc_ms=%10 modified_asc_ms=%11 modified_desc_ms=%12 "
                          "resort_ms=%13 select_all_ms=%14 copy_paths_ms=%15 shelf_ms=%16 "
                          "shelf_duplicate_ms=%17 total_ms=%18")
               .arg(kRows)
               .arg(scanMs, 0, 'f', 1)
               .arg(fillMs, 0, 'f', 1)
               .arg(initialSortMs, 0, 'f', 1)
               .arg(nameAsc, 0, 'f', 1)
               .arg(nameDesc, 0, 'f', 1)
               .arg(folderAsc, 0, 'f', 1)
               .arg(folderDesc, 0, 'f', 1)
               .arg(sizeAsc, 0, 'f', 1)
               .arg(sizeDesc, 0, 'f', 1)
               .arg(modifiedAsc, 0, 'f', 1)
               .arg(modifiedDesc, 0, 'f', 1)
               .arg(resortMs, 0, 'f', 1)
               .arg(selectMs, 0, 'f', 1)
               .arg(copyMs, 0, 'f', 1)
               .arg(shelfMs, 0, 'f', 1)
               .arg(shelfDuplicateMs, 0, 'f', 1)
               .arg(totalMs, 0, 'f', 1);

    // Generous bounds for slow CI machines. The Shelf bounds are 100x the
    // measured linear cost and still fail the old per-row Shelf scan (about
    // 2.5 s each at 20,000 rows).
    QVERIFY2(scanMs < 15000.0, qPrintable(QStringLiteral("scan took %1 ms").arg(scanMs)));
    QVERIFY2(fillMs < 5000.0, qPrintable(QStringLiteral("fill took %1 ms").arg(fillMs)));
    QVERIFY2(initialSortMs < 5000.0,
             qPrintable(QStringLiteral("initial sort took %1 ms").arg(initialSortMs)));
    for (const double ms : {nameAsc, nameDesc, folderAsc, folderDesc, sizeAsc, sizeDesc,
                            modifiedAsc, modifiedDesc, resortMs}) {
        QVERIFY2(ms < 5000.0, qPrintable(QStringLiteral("a sort took %1 ms").arg(ms)));
    }
    QVERIFY2(selectMs < 2000.0,
             qPrintable(QStringLiteral("Select all took %1 ms").arg(selectMs)));
    QVERIFY2(copyMs < 2000.0, qPrintable(QStringLiteral("Copy path took %1 ms").arg(copyMs)));
    QVERIFY2(shelfMs < 2000.0, qPrintable(QStringLiteral("Send to Shelf took %1 ms").arg(shelfMs)));
    QVERIFY2(shelfDuplicateMs < 2000.0,
             qPrintable(QStringLiteral("repeat Send to Shelf took %1 ms").arg(shelfDuplicateMs)));
    QVERIFY2(totalMs < 30000.0, qPrintable(QStringLiteral("total took %1 ms").arg(totalMs)));

    table.hide();
}

void TestWindowUi::preferencesDialogTurnsFolderSizesOffAndOn()
{
    MainWindow window{m_sourceUri};
    window.resize(900, 600);
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(window.sourcePanel()->model()->rowCount(), 1, 10000);
    QVERIFY(window.sourcePanel()->model()->folderSizesEnabled());
    QVERIFY(window.destPanel()->model()->folderSizesEnabled());

    bool sawDialog = false;
    bool sawCheckbox = false;
    bool checkedByDefault = false;
    bool pressedOk = false;
    QTimer::singleShot(300, [&]() {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        sawDialog = true;
        auto *box = dialog->findChild<QCheckBox *>(QStringLiteral("folderSizes"));
        if (box) {
            sawCheckbox = true;
            checkedByDefault = box->isChecked();
            QTest::mouseClick(box, Qt::LeftButton, Qt::NoModifier,
                              QPoint(box->height() / 2, box->height() / 2));
        }
        if (auto *buttons = dialog->findChild<QDialogButtonBox *>()) {
            if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) {
                pressedOk = true;
                QTest::mouseClick(ok, Qt::LeftButton, Qt::NoModifier, ok->rect().center());
            }
        }
    });
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("app.preferences"), context));
    QVERIFY2(sawDialog, "the Preferences dialog never opened");
    QVERIFY2(sawCheckbox, "the folder sizes checkbox is missing");
    QVERIFY2(checkedByDefault, "folder sizes were not on by default");
    QVERIFY2(pressedOk, "the Preferences dialog had no OK button");
    {
        const QSettings saved;
        QVERIFY2(saved.contains(QStringLiteral("view/folderSizes")),
                 "the checkbox did not persist view/folderSizes");
        QCOMPARE(saved.value(QStringLiteral("view/folderSizes")).toBool(), false);
    }

    // The choice applies to the open window at once, and a new tab inherits it.
    QTRY_VERIFY_WITH_TIMEOUT(!window.sourcePanel()->model()->folderSizesEnabled(), 10000);
    QVERIFY(!window.destPanel()->model()->folderSizesEnabled());
    CommandContext tabContext;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("tab.new"), tabContext));
    QTRY_VERIFY_WITH_TIMEOUT(!window.activePanel()->model()->folderSizesEnabled(), 10000);
    QVERIFY(!window.sourcePanel()->model()->folderSizesEnabled());
    window.close();

    // A fresh launch reads the saved setting and shows the box unchecked.
    MainWindow relaunch{QString()};
    relaunch.resize(900, 600);
    relaunch.show();
    QTRY_COMPARE_WITH_TIMEOUT(relaunch.sourcePanel()->model()->rowCount(), 1, 10000);
    QVERIFY(!relaunch.sourcePanel()->model()->folderSizesEnabled());
    bool relaunchUnchecked = false;
    bool relaunchPressedOk = false;
    QTimer::singleShot(300, [&]() {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        auto *box = dialog->findChild<QCheckBox *>(QStringLiteral("folderSizes"));
        if (box) {
            relaunchUnchecked = !box->isChecked();
            QTest::mouseClick(box, Qt::LeftButton, Qt::NoModifier,
                              QPoint(box->height() / 2, box->height() / 2));
        }
        if (auto *buttons = dialog->findChild<QDialogButtonBox *>()) {
            if (QAbstractButton *ok = buttons->button(QDialogButtonBox::Ok)) {
                relaunchPressedOk = true;
                QTest::mouseClick(ok, Qt::LeftButton, Qt::NoModifier, ok->rect().center());
            }
        }
    });
    CommandContext relaunchContext;
    QVERIFY(CommandRegistry::instance().run(QStringLiteral("app.preferences"), relaunchContext));
    QVERIFY2(relaunchUnchecked, "the saved folder sizes choice was not shown as off");
    QVERIFY2(relaunchPressedOk, "the second Preferences dialog had no OK button");
    {
        const QSettings saved;
        QCOMPARE(saved.value(QStringLiteral("view/folderSizes")).toBool(), true);
    }
    QTRY_VERIFY_WITH_TIMEOUT(relaunch.sourcePanel()->model()->folderSizesEnabled(), 10000);
    relaunch.close();
}

QTEST_MAIN(TestWindowUi)
#include "test_windowui.moc"
