#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "command.h"
#include "dirmodel.h"
#include "listerview.h"
#include "mainwindow.h"
#include "panel.h"
#include "testplatform.h"
#include "vfs.h"
#include "vfs_local.h"

#include <memory>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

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

QLabel *previewOf(Panel *panel)
{
    return panel ? panel->findChild<QLabel *>(QStringLiteral("previewPane")) : nullptr;
}

void selectRow(Panel *panel, int row)
{
    panel->view()->selectionModel()->select(panel->model()->index(row, 0),
                                            QItemSelectionModel::ClearAndSelect);
}

int rowOf(Panel *panel, const QString &name)
{
    for (int row = 0; row < panel->model()->rowCount(); ++row) {
        if (panel->model()->index(row, 0).data(Qt::DisplayRole).toString() == name)
            return row;
    }
    return -1;
}

} // namespace

// The preview under each panel, in the real window and through the real
// selection, the way a cursor move drives it. ranger and lf show a preview in
// every view; this asserts that Listista does too, what it says, and that it
// stays cheap on a folder far larger than one screen.
class TestPreviewPane : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void folderPreviewShowsWhatTheFolderHolds();
    void folderPreviewListsNamesThatAreNotUtf8();
    void emptyFolderSaysItIsEmpty();
    void textFilePreviewShowsItsText();
    void binaryFilePreviewShowsItsType();
    void vanishedEntryIsReported();
    void namesWithSpacesAndUnicodeAreShown();
    void hugeFolderPreviewShowsATailAndStaysFast();
    void theToggleHidesAndShowsBothPanels();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_root;
    QString m_sourceUri;
    QString m_destUri;
};

void TestPreviewPane::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_root.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("PreviewPaneTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("source")));
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("dest")));
    m_sourceUri = QUrl::fromLocalFile(QDir(m_root.path()).filePath(QStringLiteral("source"))).toString();
    m_destUri = QUrl::fromLocalFile(QDir(m_root.path()).filePath(QStringLiteral("dest"))).toString();
}

void TestPreviewPane::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), true);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestPreviewPane::cleanup()
{
    // Every case starts from an empty source folder.
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    for (const QString &name : QDir(source).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                     | QDir::Hidden)) {
        const QString path = QDir(source).filePath(name);
        if (QFileInfo(path).isDir() && !QFileInfo(path).isSymLink())
            QDir(path).removeRecursively();
        else
            QFile::remove(path);
    }
}

void TestPreviewPane::folderPreviewShowsWhatTheFolderHolds()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(QDir(source).mkpath(QStringLiteral("sub")));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("inside.txt")), QByteArray("x")));
    QVERIFY(QDir(QDir(source).filePath(QStringLiteral("sub"))).mkpath(QStringLiteral("deeper")));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("sub/inner.txt")), QByteArray("y")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("sub")) >= 0, 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("sub")));
    QLabel *preview = previewOf(panel);
    QVERIFY(preview);
    QVERIFY2(preview->text().contains(QStringLiteral("sub")), qPrintable(preview->text()));
    QVERIFY2(preview->text().contains(QStringLiteral("inner.txt")), qPrintable(preview->text()));
    // A folder inside the previewed folder is marked as one, as in ranger.
    QVERIFY2(preview->text().contains(QStringLiteral("deeper/")), qPrintable(preview->text()));

    // The same for a file in the folder: the pane follows the cursor and shows
    // the file's text instead of the folder it was on.
    selectRow(panel, rowOf(panel, QStringLiteral("inside.txt")));
    QVERIFY2(preview->text().contains(QStringLiteral("x")), qPrintable(preview->text()));
    QVERIFY2(!preview->text().contains(QStringLiteral("deeper/")), qPrintable(preview->text()));
    window.close();
}

// The folder preview lists one folder through the shared raw reader, so a name
// that is not valid UTF-8 is shown with its escaped name beside an ordinary one.
void TestPreviewPane::folderPreviewListsNamesThatAreNotUtf8()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(QDir(source).mkpath(QStringLiteral("sub")));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("sub/inside.txt")), QByteArray("x")));
    const QByteArray raw
        = QFile::encodeName(QDir(source).filePath(QStringLiteral("sub")))
        + QByteArrayLiteral("/raw-\xff.txt");
    const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    ::close(fd);

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("sub")) >= 0, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("sub")));
    const QString text = previewOf(panel)->text();
    QVERIFY2(text.contains(QStringLiteral("inside.txt")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("raw-\\xFF.txt")), qPrintable(text));
    QVERIFY2(!text.contains(QString::fromUtf8("raw-\xff.txt")), qPrintable(text));
    window.close();

    ::unlink(raw.constData());
    QDir(QDir(source).filePath(QStringLiteral("sub"))).removeRecursively();
#endif
}

void TestPreviewPane::emptyFolderSaysItIsEmpty()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(QDir(source).mkpath(QStringLiteral("nothing")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("nothing")) >= 0, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("nothing")));
    QVERIFY2(previewOf(panel)->text().contains(QStringLiteral("Empty folder")),
             qPrintable(previewOf(panel)->text()));
    window.close();
}

void TestPreviewPane::textFilePreviewShowsItsText()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("notes.txt")),
                      QByteArray("first line\nsecond line\n")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("notes.txt")) >= 0, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("notes.txt")));
    QVERIFY2(previewOf(panel)->text().contains(QStringLiteral("second line")),
             qPrintable(previewOf(panel)->text()));
    window.close();
}

void TestPreviewPane::binaryFilePreviewShowsItsType()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QByteArray bytes;
    bytes.resize(512);
    for (int i = 0; i < bytes.size(); ++i)
        bytes[i] = char(i * 7 + 1);
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("blob.bin")), bytes));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("blob.bin")) >= 0, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("blob.bin")));
    const QString text = previewOf(panel)->text();
    QVERIFY2(text.contains(QStringLiteral("blob.bin")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("/")), qPrintable(text));
    window.close();
}

void TestPreviewPane::vanishedEntryIsReported()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("ghost.txt")), QByteArray("boo")));
    QVERIFY(writeFile(QDir(source).filePath(QStringLiteral("stay.txt")), QByteArray("here")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("ghost.txt")));
    QVERIFY(QFile::remove(QDir(source).filePath(QStringLiteral("ghost.txt"))));
    // The row is still on screen until the next load, and a cursor move asks
    // the pane again: it must say the entry is gone, not invent contents.
    selectRow(panel, rowOf(panel, QStringLiteral("stay.txt")));
    selectRow(panel, rowOf(panel, QStringLiteral("ghost.txt")));
    const QString text = previewOf(panel)->text();
    QVERIFY2(text.contains(QStringLiteral("gone")), qPrintable(text));
    window.close();
}

void TestPreviewPane::namesWithSpacesAndUnicodeAreShown()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    const QStringList names{QStringLiteral("a b.txt"), QStringLiteral("héllo.txt"),
                            QStringLiteral("文件.txt"), QStringLiteral("sp ace/")};
    for (const QString &name : names) {
        if (name.endsWith(QLatin1Char('/')))
            QVERIFY(QDir(source).mkpath(name.left(name.size() - 1)));
        else
            QVERIFY(writeFile(QDir(source).filePath(name), name.toUtf8()));
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 4, 5000);

    for (const QString &name : names) {
        const int row = rowOf(panel, name.endsWith(QLatin1Char('/')) ? name.left(name.size() - 1)
                                                                   : name);
        QVERIFY2(row >= 0, qPrintable(name));
        const QString shown = name.endsWith(QLatin1Char('/')) ? name.left(name.size() - 1) : name;
        selectRow(panel, row);
        QVERIFY2(previewOf(panel)->text().contains(shown), qPrintable(previewOf(panel)->text()));
    }
    window.close();
}

void TestPreviewPane::hugeFolderPreviewShowsATailAndStaysFast()
{
    const QString source = QDir(m_root.path()).filePath(QStringLiteral("source"));
    QVERIFY(QDir(source).mkpath(QStringLiteral("many")));
    const QString many = QDir(source).filePath(QStringLiteral("many"));
    const int count = 20000;
    for (int i = 0; i < count; ++i) {
        const QString name = QStringLiteral("%1.txt").arg(i, 5, 10, QLatin1Char('0'));
        if (!writeFile(QDir(many).filePath(name), QByteArray()))
            QFAIL("could not build the scratch folder");
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("many")) >= 0, 15000);

    QElapsedTimer clock;
    clock.start();
    selectRow(panel, rowOf(panel, QStringLiteral("many")));
    const QString text = previewOf(panel)->text();
    const qint64 elapsed = clock.elapsed();

    // The pane shows at most twenty names and never lists the whole folder.
    QVERIFY2(text.endsWith(QStringLiteral("\u2026")), qPrintable(text));
    const QStringList lines = text.split(QLatin1Char('\n'));
    QVERIFY2(lines.size() <= 22, qPrintable(QStringLiteral("%1 lines").arg(lines.size())));
    for (int i = 1; i < lines.size(); ++i) {
        QVERIFY2(lines.at(i).endsWith(QStringLiteral(".txt")) || lines.at(i) == QStringLiteral("\u2026"),
                 qPrintable(lines.at(i)));
    }
    // Shared Windows CI has measured 267 ms for this 20,000-file preview
    // while Linux and macOS take much less. A bound of 1000 ms still catches
    // reading the whole folder (seconds) instead of the head and tail.
    QVERIFY2(elapsed < 1000, qPrintable(QStringLiteral("took %1 ms").arg(elapsed)));
    window.close();
}

void TestPreviewPane::theToggleHidesAndShowsBothPanels()
{
    QVERIFY(writeFile(QDir(m_root.path()).filePath(QStringLiteral("source/a.txt")),
                      QByteArray("text")));

    MainWindow window{QString()};
    Panel *source = window.sourcePanel();
    Panel *dest = window.destPanel();
    QVERIFY(source && dest);
    QVERIFY(source->previewVisible());
    QVERIFY(dest->previewVisible());
    QVERIFY(!previewOf(source)->isHidden());

    CommandContext context;
    CommandRegistry::instance().run(QStringLiteral("view.preview"), context);
    QVERIFY(!source->previewVisible());
    QVERIFY(!dest->previewVisible());
    QVERIFY(previewOf(source)->isHidden());
    // The choice is remembered, so the next window opens the same way.
    QSettings saved;
    saved.sync();
    QCOMPARE(saved.value(QStringLiteral("view/preview")).toBool(), false);

    CommandRegistry::instance().run(QStringLiteral("view.preview"), context);
    QVERIFY(source->previewVisible());
    QVERIFY(!previewOf(source)->isHidden());
    window.close();
}

QTEST_MAIN(TestPreviewPane)
#include "test_previewpane.moc"
