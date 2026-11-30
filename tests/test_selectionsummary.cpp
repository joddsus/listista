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
#include "entry.h"
#include "listerview.h"
#include "mainwindow.h"
#include "millercolumnsview.h"
#include "panel.h"
#include "selectionsummary.h"
#include "vfs.h"
#include "vfs_local.h"

namespace {

Entry fileEntry(const QString &name, qint64 bytes)
{
    Entry entry;
    entry.name = name;
    entry.size = bytes;
    entry.hasSize = true;
    return entry;
}

Entry folderEntry(const QString &name)
{
    Entry entry;
    entry.name = name;
    entry.isDir = true;
    return entry;
}

Entry linkEntry(const QString &name, qint64 bytes)
{
    Entry entry = fileEntry(name, bytes);
    entry.isSymLink = true;
    return entry;
}

Entry unknownSizeFile(const QString &name)
{
    Entry entry;
    entry.name = name;
    return entry;
}

Entry unreadableEntry(const QString &name)
{
    Entry entry;
    entry.name = name;
    entry.unreadable = true;
    return entry;
}

bool writeFile(const QString &path, int bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const bool written = file.write(QByteArray(bytes, 'x')) == bytes;
    file.close();
    return written;
}

// A folder that really contains 500 bytes plus three rows of every kind the
// summary has to tell apart.
bool seedSource(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/alpha"))
        && writeFile(root + QStringLiteral("/alpha/big.txt"), 500)
        && writeFile(root + QStringLiteral("/alpha/a1.txt"), 10)
        && writeFile(root + QStringLiteral("/alpha/a2.txt"), 20)
        && writeFile(root + QStringLiteral("/file.txt"), 10)
        && QFile::link(root + QStringLiteral("/file.txt"), root + QStringLiteral("/link.txt"))
        && QFile::link(root + QStringLiteral("/missing.txt"), root + QStringLiteral("/broken.lnk"));
}

bool seedDest(const QString &root)
{
    return QDir().mkpath(root + QStringLiteral("/other"))
        && writeFile(root + QStringLiteral("/other/one.txt"), 10);
}

QString childUri(const QString &parent, const QString &name)
{
    return parent + QLatin1Char('/') + name;
}

void selectRows(ListerView *view, const QVector<int> &rows)
{
    QItemSelectionModel *selection = view->selectionModel();
    selection->clearSelection();
    for (int row : rows)
        selection->select(view->model()->index(row, 0), QItemSelectionModel::Select);
}

} // namespace

// The selection summary splits the selected rows into the kinds Listi names,
// and never turns a size the backend did not report into zero bytes.
class TestSelectionSummary : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void mixedSelectionIsSplitByKind();
    void foldersAndUnknownSizesAreNotBytes();
    void emptySelectionHasNoSegment();
    void unreadableRowsAreNeverCountedAsBytes();
    void singletonCountsAreWrittenOut();
    void footerDescribesTheSelectionKindByKind();
    void folderContentsAreNotCounted();
    void noSelectionHasNoSummary();
    void millerSummaryUsesTheSelectedColumn();

private:
    QTemporaryDir m_config;
    QTemporaryDir m_sourceFolder;
    QTemporaryDir m_destFolder;
    QString m_sourceUri;
    QString m_destUri;
};

void TestSelectionSummary::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_sourceFolder.isValid());
    QVERIFY(m_destFolder.isValid());
    QVERIFY(seedSource(m_sourceFolder.path()));
    QVERIFY(seedDest(m_destFolder.path()));

    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SelectionSummaryTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());

    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    m_sourceUri = QUrl::fromLocalFile(m_sourceFolder.path()).toString();
    m_destUri = QUrl::fromLocalFile(m_destFolder.path()).toString();
}

void TestSelectionSummary::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), false);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestSelectionSummary::mixedSelectionIsSplitByKind()
{
    const SelectionSummary summary = SelectionSummary::of(
        {folderEntry(QStringLiteral("alpha")), fileEntry(QStringLiteral("a.txt"), 1500),
         linkEntry(QStringLiteral("l"), 10), unreadableEntry(QStringLiteral("b"))});

    QCOMPARE(summary.total, 4);
    QCOMPARE(summary.folders, 1);
    QCOMPARE(summary.files, 1);
    QCOMPARE(summary.symlinks, 1);
    QCOMPARE(summary.unreadable, 1);
    QCOMPARE(summary.bytes, qint64(1500));
    QCOMPARE(summary.unknownSizes, 0);
    QCOMPARE(summary.describe(),
             QStringLiteral("4 selected  ·  1 folder  ·  1 file  ·  1 symlink  ·  "
                            "1 unreadable entry  ·  1.5 K"));
}

void TestSelectionSummary::foldersAndUnknownSizesAreNotBytes()
{
    const SelectionSummary summary = SelectionSummary::of(
        {folderEntry(QStringLiteral("alpha")), unknownSizeFile(QStringLiteral("a")),
         unknownSizeFile(QStringLiteral("b"))});

    QCOMPARE(summary.total, 3);
    QCOMPARE(summary.folders, 1);
    QCOMPARE(summary.files, 2);
    QCOMPARE(summary.bytes, qint64(0));
    QCOMPARE(summary.unknownSizes, 2);
    QCOMPARE(summary.describe(),
             QStringLiteral("3 selected  ·  1 folder  ·  2 files  ·  2 sizes unknown"));
    QVERIFY(!summary.describe().contains(QStringLiteral(" B")));
}

void TestSelectionSummary::emptySelectionHasNoSegment()
{
    const SelectionSummary summary = SelectionSummary::of({});
    QVERIFY(summary.isEmpty());
    QVERIFY(summary.describe().isEmpty());
}

void TestSelectionSummary::unreadableRowsAreNeverCountedAsBytes()
{
    Entry vanished = unreadableEntry(QStringLiteral("gone.txt"));
    vanished.size = 5000;
    vanished.hasSize = true;

    const SelectionSummary summary = SelectionSummary::of({vanished});
    QCOMPARE(summary.unreadable, 1);
    QCOMPARE(summary.bytes, qint64(0));
    QCOMPARE(summary.unknownSizes, 0);
    QCOMPARE(summary.describe(), QStringLiteral("1 selected  ·  1 unreadable entry"));
}

void TestSelectionSummary::singletonCountsAreWrittenOut()
{
    const SelectionSummary summary = SelectionSummary::of({unknownSizeFile(QStringLiteral("a"))});
    QCOMPARE(summary.describe(),
             QStringLiteral("1 selected  ·  1 file  ·  1 size unknown"));
}

void TestSelectionSummary::footerDescribesTheSelectionKindByKind()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);

    const int folderRow = source->model()->indexOf(QStringLiteral("alpha"));
    const int fileRow = source->model()->indexOf(QStringLiteral("file.txt"));
    const int brokenRow = source->model()->indexOf(QStringLiteral("broken.lnk"));
    QVERIFY(folderRow >= 0 && fileRow >= 0 && brokenRow >= 0);
    selectRows(source->view(), {folderRow, fileRow, brokenRow});

    QTRY_VERIFY_WITH_TIMEOUT(
        source->statusText().contains(QStringLiteral(
            "3 selected  ·  1 folder  ·  1 file  ·  1 unreadable entry  ·  10 B")),
        5000);
    window.close();
}

void TestSelectionSummary::folderContentsAreNotCounted()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);

    const int folderRow = source->model()->indexOf(QStringLiteral("alpha"));
    QVERIFY(folderRow >= 0);
    selectRows(source->view(), {folderRow});

    QTRY_VERIFY_WITH_TIMEOUT(
        source->statusText().contains(QStringLiteral("1 selected  ·  1 folder")), 5000);
    // alpha holds 500 bytes; selecting it must not walk them.
    QVERIFY(!source->statusText().contains(QStringLiteral("500 B")));
    QVERIFY(!source->statusText().contains(QStringLiteral("0 B")));
    QVERIFY(!source->statusText().contains(QStringLiteral("size unknown")));
    window.close();
}

void TestSelectionSummary::noSelectionHasNoSummary()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);

    const int fileRow = source->model()->indexOf(QStringLiteral("file.txt"));
    QVERIFY(fileRow >= 0);
    selectRows(source->view(), {fileRow});
    QTRY_VERIFY_WITH_TIMEOUT(source->statusText().contains(QStringLiteral("selected")), 5000);

    selectRows(source->view(), {});
    QTRY_VERIFY_WITH_TIMEOUT(!source->statusText().contains(QStringLiteral("selected")), 5000);
    window.close();
}

void TestSelectionSummary::millerSummaryUsesTheSelectedColumn()
{
    MainWindow window{QString()};
    window.show();
    Panel *source = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source->model()->rowCount(), 4, 10000);

    source->setViewMode(FolderViews::Mode::Miller);
    auto *miller = source->findChild<MillerColumnsView *>();
    QVERIFY(miller);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 4, 10000);

    ListerView *rootColumn = miller->visibleListView();
    QVERIFY(rootColumn);
    auto *rootModel = qobject_cast<DirModel *>(rootColumn->model());
    QVERIFY(rootModel);
    const int alphaRow = rootModel->indexOf(QStringLiteral("alpha"));
    QVERIFY(alphaRow >= 0);

    // Leave a selection behind in the ancestor column; the summary must follow
    // the column the selection commands act on, not mix the two lists.
    const int fileRow = rootModel->indexOf(QStringLiteral("file.txt"));
    QVERIFY(fileRow >= 0);
    selectRows(rootColumn, {fileRow});

    const QModelIndex alphaIndex = rootModel->index(alphaRow, 0);
    rootColumn->selectionModel()->setCurrentIndex(alphaIndex, QItemSelectionModel::NoUpdate);
    QVERIFY(QMetaObject::invokeMethod(rootColumn, "itemActivated", Qt::DirectConnection,
                                      Q_ARG(QModelIndex, alphaIndex)));
    const QString alpha = childUri(m_sourceUri, QStringLiteral("alpha"));
    QTRY_COMPARE_WITH_TIMEOUT(source->uri(), alpha, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(miller->visibleRowCount(), 3, 10000);

    ListerView *alphaColumn = miller->visibleListView();
    QVERIFY(alphaColumn && alphaColumn != rootColumn);
    auto *alphaModel = qobject_cast<DirModel *>(alphaColumn->model());
    QVERIFY(alphaModel);
    const int a1Row = alphaModel->indexOf(QStringLiteral("a1.txt"));
    const int a2Row = alphaModel->indexOf(QStringLiteral("a2.txt"));
    QVERIFY(a1Row >= 0 && a2Row >= 0);
    selectRows(alphaColumn, {a1Row, a2Row});

    QTRY_VERIFY_WITH_TIMEOUT(
        source->statusText().contains(QStringLiteral("2 selected  ·  2 files  ·  30 B")), 5000);
    QVERIFY(!source->statusText().contains(QStringLiteral("10 B")));
    window.close();
}

QTEST_MAIN(TestSelectionSummary)
#include "test_selectionsummary.moc"
