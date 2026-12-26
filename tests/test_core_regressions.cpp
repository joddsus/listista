#include <QtTest/QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <memory>

#include "command.h"
#include "dirmodel.h"
#include "fileops.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "vfs.h"
#include "vfs_archive.h"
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

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

int rowOf(Panel *panel, const QString &name)
{
    for (int row = 0; row < panel->model()->rowCount(); ++row) {
        if (panel->model()->index(row, 0).data(Qt::DisplayRole).toString() == name)
            return row;
    }
    return -1;
}

void selectRow(Panel *panel, int row)
{
    QVERIFY(row >= 0);
    panel->view()->selectionModel()->select(panel->model()->index(row, 0),
                                            QItemSelectionModel::ClearAndSelect);
    panel->view()->setCurrentIndex(panel->model()->index(row, 0));
}

void runCommand(const QString &id)
{
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(id, context));
}

// The rename command asks for the new name in a modal box. Answer it from
// inside the dialog's own event loop, like the preview-window suite does.
void answerNextRename(const QString &name)
{
    QTimer::singleShot(0, [name]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QInputDialog *>(widget)) {
                dialog->setTextValue(name);
                dialog->accept();
                return;
            }
        }
    });
}

} // namespace

// Regression cases for core file operations that the older suites did not
// drive through the real window: ordinary move undo, undo of a rename when the
// old name is occupied again, and trash metadata collisions.
class TestCoreRegressions : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void ordinaryMoveUndoPutsTheFileBack();
    void undoRenameRefusesOccupiedOriginalName();
    void trashNameDoesNotOverwriteOrphanInfo();

private:
    QString sourcePath() const { return QDir(m_root.path()).filePath(QStringLiteral("source")); }
    QString destPath() const { return QDir(m_root.path()).filePath(QStringLiteral("dest")); }

    QTemporaryDir m_config;
    QTemporaryDir m_root;
    QString m_sourceUri;
    QString m_destUri;
};

void TestCoreRegressions::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_root.isValid());
    qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("CoreRegressionsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());

    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("source")));
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("dest")));
    m_sourceUri = QUrl::fromLocalFile(sourcePath()).toString();
    m_destUri = QUrl::fromLocalFile(destPath()).toString();
}

void TestCoreRegressions::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), true);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestCoreRegressions::cleanup()
{
    QDir(QDir(m_config.path()).filePath(QStringLiteral("Trash"))).removeRecursively();
    QDir(QDir(m_config.path()).filePath(QStringLiteral("listista"))).removeRecursively();
    for (const QString &root : {sourcePath(), destPath()}) {
        const QStringList names
            = QDir(root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QString &name : names) {
            const QString path = QDir(root).filePath(name);
            if (QFileInfo(path).isDir() && !QFileInfo(path).isSymLink())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
        }
    }
}

void TestCoreRegressions::ordinaryMoveUndoPutsTheFileBack()
{
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("move-me.txt"));
    const QString destination = QDir(destPath()).filePath(QStringLiteral("move-me.txt"));
    const QByteArray payload("moved by the window, then restored by undo");
    QVERIFY(writeFile(source, payload));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    selectRow(panel, rowOf(panel, QStringLiteral("move-me.txt")));

    runCommand(QStringLiteral("file.move"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(destination), payload, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(source), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(source), payload, 5000);
    QVERIFY2(!QFileInfo::exists(destination),
             qPrintable(window.statusBar()->currentMessage()));
    window.close();
}

void TestCoreRegressions::undoRenameRefusesOccupiedOriginalName()
{
    const QString original = QDir(sourcePath()).filePath(QStringLiteral("old.txt"));
    const QString renamed = QDir(sourcePath()).filePath(QStringLiteral("new.txt"));
    QVERIFY(writeFile(original, "the original file"));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    selectRow(panel, rowOf(panel, QStringLiteral("old.txt")));

    answerNextRename(QStringLiteral("new.txt"));
    runCommand(QStringLiteral("file.rename"));
    QTRY_COMPARE_WITH_TIMEOUT(readFile(renamed), QByteArray("the original file"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(original), 5000);

    // Another file takes the old name before the user presses Undo. The undo
    // must refuse, not replace the file that is there now.
    QVERIFY(writeFile(original, "a newer file that took the old name"));

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("already exists")), 5000);
    QCOMPARE(readFile(original), QByteArray("a newer file that took the old name"));
    QCOMPARE(readFile(renamed), QByteArray("the original file"));
    window.close();
}

void TestCoreRegressions::trashNameDoesNotOverwriteOrphanInfo()
{
    const QString base = QDir(m_config.path()).filePath(QStringLiteral("Trash"));
    QVERIFY(QDir().mkpath(base + QStringLiteral("/files")));
    QVERIFY(QDir().mkpath(base + QStringLiteral("/info")));

    const QString orphanInfo = base + QStringLiteral("/info/same.txt.trashinfo");
    const QByteArray orphanRecord("a record that belongs to an older trash entry");
    QVERIFY(writeFile(orphanInfo, orphanRecord));

    const QString source = QDir(sourcePath()).filePath(QStringLiteral("same.txt"));
    QVERIFY(writeFile(source, "the file being trashed now"));

    const FileOps::TrashResult result = FileOps::moveToTrashDetailed({source});
    QVERIFY2(result.failed.isEmpty(), qPrintable(result.errors.join(QLatin1Char('\n'))));
    QCOMPARE(result.trashed.size(), 1);
    QCOMPARE(result.names.size(), 1);
    QVERIFY2(result.names.first() != QStringLiteral("same.txt"),
             "the existing trash record name was reused");

    // The old record, the new record and the stored file must all survive.
    QCOMPARE(readFile(orphanInfo), orphanRecord);
    const QString newInfo = base + QStringLiteral("/info/") + result.names.first()
        + QStringLiteral(".trashinfo");
    QVERIFY2(QFileInfo::exists(newInfo), qPrintable(newInfo));
    QVERIFY(QString::fromUtf8(readFile(newInfo)).contains(source));
    QCOMPARE(readFile(base + QStringLiteral("/files/") + result.names.first()),
             QByteArray("the file being trashed now"));
}

QTEST_MAIN(TestCoreRegressions)
#include "test_core_regressions.moc"
