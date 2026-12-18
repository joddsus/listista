#include <QtTest/QtTest>

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QItemSelectionModel>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

#include "dirmodel.h"
#include "folderviews.h"
#include "listerview.h"
#include "panel.h"
#include "selectionstate.h"
#include "sortstate.h"
#include "vfs.h"
#include "vfs_local.h"

namespace {

// A listing with known names, sizes and modification times, so every sort key
// has an unambiguous expected order.
bool createListing(const QString &root)
{
    QDir dir(root);
    const struct FileSpec
    {
        const char *name;
        qint64 size;
        QDateTime modified;
    } files[] = {
        {"a.txt", 10, QDateTime(QDate(2020, 1, 3), QTime(12, 0))},
        {"b.txt", 30, QDateTime(QDate(2020, 1, 5), QTime(12, 0))},
        {"c.txt", 20, QDateTime(QDate(2020, 1, 2), QTime(12, 0))},
    };

    for (const FileSpec &spec : files) {
        const QString path = dir.filePath(QString::fromLatin1(spec.name));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        if (file.write(QByteArray(int(spec.size), 'x')) != spec.size)
            return false;
        file.close();
        // Read-write, because Windows can only set a file's time through a
        // handle that was opened with write access.
        if (!file.open(QIODevice::ReadWrite))
            return false;
        if (!file.setFileTime(spec.modified, QFileDevice::FileModificationTime))
            return false;
        file.close();
    }
    return true;
}

QStringList names(const DirModel &model)
{
    QStringList result;
    result.reserve(model.rowCount());
    for (int row = 0; row < model.rowCount(); ++row)
        result.append(model.entry(row).name);
    return result;
}

QString localUri(const QString &path)
{
    return QUrl::fromLocalFile(path).toString();
}

// A folder that lists from memory, so a large listing needs no files on disk.
class MemoryListingBackend : public VfsBackend
{
public:
    explicit MemoryListingBackend(int count) : m_count(count) {}

    QString scheme() const override { return QStringLiteral("memtest"); }

    bool list(const VfsUri &, bool, QVector<Entry> *entries, QString *error) override
    {
        Q_UNUSED(error)
        entries->clear();
        entries->reserve(m_count);
        for (int i = 0; i < m_count; ++i) {
            Entry entry;
            entry.name = QStringLiteral("file_%1.txt").arg(i, 5, 10, QLatin1Char('0'));
            entry.size = (qint64(i) * 37) % 1000;
            entry.hasSize = true;
            entries->append(entry);
        }
        return true;
    }

    bool fetch(const VfsUri &, const QString &, QString *error) override
    {
        if (error)
            *error = QStringLiteral("not a file");
        return false;
    }

private:
    int m_count;
};

} // namespace

// Sorting is one of the few controls a user reaches for in every folder, and it
// has to work where the column header does not exist: in the three grids. This
// suite drives the real model and a real panel, so a sort that only changes a
// member variable would fail here.
class TestSorting : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void modelSortsByEachKeyInEitherDirection();
    void identicalSortIsANoOpNotAToggle();
    void headerClickFlipsTheSameKeyAndKeepsTheDirection();
    void directoriesStayFirst();
    void panelKeepsTheSelectionAndCurrentFileAcrossASort();
    void gridModesSortToo();
    void filterResetsBeforeTheRowsChange();
    void sortsByTypeGroupAndKeepsFoldersFirst();
    void restoringALargeSelectionAcrossASortStaysFast();
    void restoringALargeSelectionAcrossAViewModeChangeStaysFast();

private:
    QTemporaryDir m_config;
};

void TestSorting::initTestCase()
{
    QVERIFY(m_config.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("SortingTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
}

void TestSorting::init()
{
    QSettings settings;
    settings.clear();
    settings.sync();
}

void TestSorting::modelSortsByEachKeyInEitherDirection()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);
    QCOMPARE(names(model), QStringList({"a.txt", "b.txt", "c.txt"}));

    model.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"b.txt", "c.txt", "a.txt"}));
    QCOMPARE(model.sortColumn(), int(DirModel::SizeColumn));
    QCOMPARE(model.sortOrder(), Qt::DescendingOrder);

    model.setSort(DirModel::DateColumn, Qt::AscendingOrder);
    QCOMPARE(names(model), QStringList({"c.txt", "a.txt", "b.txt"}));

    model.setSort(DirModel::NameColumn, Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"c.txt", "b.txt", "a.txt"}));
}

void TestSorting::identicalSortIsANoOpNotAToggle()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);

    QSignalSpy changed(&model, &DirModel::sortChanged);
    model.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    QCOMPARE(changed.count(), 1);

    // A menu command that asks for the order already in use must not flip it;
    // only a header click does that.
    model.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(model.sortOrder(), Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"b.txt", "c.txt", "a.txt"}));
}

void TestSorting::headerClickFlipsTheSameKeyAndKeepsTheDirection()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);

    model.setSortColumn(DirModel::SizeColumn);
    QCOMPARE(model.sortOrder(), Qt::AscendingOrder);
    QCOMPARE(names(model), QStringList({"a.txt", "c.txt", "b.txt"}));

    model.setSortColumn(DirModel::SizeColumn);
    QCOMPARE(model.sortOrder(), Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"b.txt", "c.txt", "a.txt"}));

    // A new key keeps the direction already chosen, the way the header did
    // before the menu commands existed.
    model.setSortColumn(DirModel::DateColumn);
    QCOMPARE(model.sortColumn(), int(DirModel::DateColumn));
    QCOMPARE(model.sortOrder(), Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"b.txt", "a.txt", "c.txt"}));
}

void TestSorting::directoriesStayFirst()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(QDir(folder.path()).mkdir(QStringLiteral("zdir")));
    QVERIFY(QDir(folder.path()).mkdir(QStringLiteral("adir")));
    QVERIFY(createListing(folder.path()));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 5, 10000);
    QCOMPARE(names(model), QStringList({"adir", "zdir", "a.txt", "b.txt", "c.txt"}));

    model.setSort(DirModel::NameColumn, Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({"zdir", "adir", "c.txt", "b.txt", "a.txt"}));
}

void TestSorting::panelKeepsTheSelectionAndCurrentFileAcrossASort()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    Panel panel;
    panel.resize(640, 400);
    panel.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(panel.model()->rowCount(), 3, 10000);

    QItemSelectionModel *selection = panel.view()->selectionModel();
    QVERIFY(selection);
    selection->setCurrentIndex(panel.model()->index(1, 0),
                               QItemSelectionModel::NoUpdate);                 // b.txt
    selection->select(panel.model()->index(0, 0), QItemSelectionModel::Select); // a.txt
    selection->select(panel.model()->index(2, 0), QItemSelectionModel::Select); // c.txt
    QCOMPARE(panel.currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel.selection().size(), 2);

    panel.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    QStringList selected = panel.selection();
    selected.sort();
    QCOMPARE(selected, QStringList({"a.txt", "c.txt"}));
    QCOMPARE(panel.currentName(), QStringLiteral("b.txt"));
    QCOMPARE(panel.sortColumn(), int(DirModel::SizeColumn));
    QCOMPARE(panel.sortOrder(), Qt::DescendingOrder);
    QCOMPARE(panel.model()->entry(0).name, QStringLiteral("b.txt"));
}

void TestSorting::gridModesSortToo()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    Panel panel;
    panel.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(panel.model()->rowCount(), 3, 10000);

    panel.setViewMode(FolderViews::Mode::Icons);
    QCOMPARE(panel.viewMode(), FolderViews::Mode::Icons);

    // There is no column header in a grid, so the only way to reach this is the
    // menu/palette command path that calls Panel::setSort.
    panel.setSort(DirModel::SizeColumn, Qt::AscendingOrder);
    QCOMPARE(panel.model()->entry(0).name, QStringLiteral("a.txt"));
    QCOMPARE(panel.model()->entry(1).name, QStringLiteral("c.txt"));
    QCOMPARE(panel.model()->entry(2).name, QStringLiteral("b.txt"));

    panel.setSortColumn(DirModel::SizeColumn);
    QCOMPARE(panel.model()->entry(0).name, QStringLiteral("b.txt"));
    QCOMPARE(panel.model()->entry(2).name, QStringLiteral("a.txt"));
    QCOMPARE(panel.viewMode(), FolderViews::Mode::Icons);
}

void TestSorting::filterResetsBeforeTheRowsChange()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QVERIFY(createListing(folder.path()));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 3, 10000);

    // Filtering used to rebuild the visible rows first and only then reset
    // the model, so a view that reads the row count while the model is being
    // reset saw the new rows under the old model. The reset has to come
    // first, while the rows are still the ones the view is drawing.
    int rowsWhenReset = -1;
    connect(&model, &QAbstractItemModel::modelAboutToBeReset, this,
            [&model, &rowsWhenReset]() { rowsWhenReset = model.rowCount(); });
    model.setFilter(QStringLiteral("a"));
    QCOMPARE(rowsWhenReset, 3);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(names(model), QStringList({QStringLiteral("a.txt")}));
}

void TestSorting::sortsByTypeGroupAndKeepsFoldersFirst()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QDir dir(folder.path());
    for (const char *name : {"b.jig", "a.txt", "c.txt", "noext", "d.TXT", "e.tar.gz"}) {
        QFile file(dir.filePath(QString::fromLatin1(name)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    }
    QVERIFY(dir.mkdir(QStringLiteral("folder")));

    DirModel model;
    model.setUri(localUri(folder.path()));
    QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 7, 10000);

    // Folders first, then the extensionless name, then each group by its
    // case-folded last suffix: .gz, .jig, .txt. Descending reverses the groups
    // but keeps every group in name order, the way the other managers do.
    model.setSort(SortState::TypeColumn, Qt::AscendingOrder);
    QCOMPARE(names(model), QStringList({QStringLiteral("folder"), QStringLiteral("noext"),
                                        QStringLiteral("e.tar.gz"), QStringLiteral("b.jig"),
                                        QStringLiteral("a.txt"), QStringLiteral("c.txt"),
                                        QStringLiteral("d.TXT")}));
    model.setSort(SortState::TypeColumn, Qt::DescendingOrder);
    QCOMPARE(names(model), QStringList({QStringLiteral("folder"), QStringLiteral("a.txt"),
                                        QStringLiteral("c.txt"), QStringLiteral("d.TXT"),
                                        QStringLiteral("b.jig"), QStringLiteral("e.tar.gz"),
                                        QStringLiteral("noext")}));
}

// Sorting keeps the selected files selected by name. Looking each selected
// name up with a walk of the listing made a sort of a large selection
// quadratic: selecting 20,000 rows and sorting them walked the listing
// hundreds of millions of times. The restored selection must be right and the
// sort must not spend seconds on the lookup.
void TestSorting::restoringALargeSelectionAcrossASortStaysFast()
{
    const int count = 20000;
    Vfs::instance().addBackend(std::make_shared<MemoryListingBackend>(count));

    Panel panel;
    panel.resize(640, 400);
    panel.setUri(QStringLiteral("memtest://testhost/big"));
    QTRY_VERIFY_WITH_TIMEOUT(panel.model()->rowCount() == count, 15000);
    panel.selectAllVisible();
    QCOMPARE(panel.selection().size(), count);
    QVERIFY(panel.model()->entry(0).name < panel.model()->entry(count - 1).name);

    QElapsedTimer clock;
    clock.start();
    panel.setSort(DirModel::SizeColumn, Qt::DescendingOrder);
    const qint64 elapsed = clock.elapsed();
    qInfo("large selection sort: %d selected rows restored in %lld ms", count, elapsed);

    QCOMPARE(panel.model()->rowCount(), count);
    QCOMPARE(panel.selection().size(), count);
    // Largest size first: entry i has size (i * 37) % 1000, and 999 belongs to
    // the entry where (i * 37) % 1000 is largest; the last row must be 0.
    QCOMPARE(panel.model()->entry(0).size, qint64(999));
    QCOMPARE(panel.model()->entry(count - 1).size, qint64(0));
    QVERIFY2(elapsed < 1000,
             qPrintable(QStringLiteral("sorting with %1 selected rows took %2 ms")
                            .arg(count)
                            .arg(elapsed)));
    // The same restored selection is still there after a second sort.
    clock.restart();
    panel.setSort(DirModel::NameColumn, Qt::AscendingOrder);
    const qint64 secondMs = clock.elapsed();
    QCOMPARE(panel.selection().size(), count);
    QCOMPARE(panel.model()->entry(0).name, QStringLiteral("file_00000.txt"));
    QVERIFY2(secondMs < 1000,
             qPrintable(QStringLiteral("the second sort took %1 ms").arg(secondMs)));
}

// Changing the view mode resets the list widget, so the selection and current
// row are put back afterwards. Restoring one row at a time walked the whole
// selection for each row and signalled the panel's status and preview update
// once per row, which made a view change with a large selection crawl.
void TestSorting::restoringALargeSelectionAcrossAViewModeChangeStaysFast()
{
    const int count = 20000;
    Vfs::instance().addBackend(std::make_shared<MemoryListingBackend>(count));

    Panel panel;
    panel.resize(640, 400);
    panel.setUri(QStringLiteral("memtest://testhost/view"));
    QTRY_VERIFY_WITH_TIMEOUT(panel.model()->rowCount() == count, 15000);
    panel.selectAllVisible();
    QCOMPARE(panel.selection().size(), count);
    panel.selectName(QStringLiteral("file_10000.txt"));
    QCOMPARE(panel.currentName(), QStringLiteral("file_10000.txt"));
    panel.selectAllVisible();
    QCOMPARE(panel.selection().size(), count);

    QElapsedTimer clock;
    clock.start();
    panel.setViewMode(FolderViews::Mode::Icons);
    const qint64 elapsed = clock.elapsed();
    qInfo("view mode change with %d selected rows: %lld ms", count, elapsed);

    QCOMPARE(int(panel.viewMode()), int(FolderViews::Mode::Icons));
    QCOMPARE(panel.model()->rowCount(), count);
    QCOMPARE(panel.selection().size(), count);
    QCOMPARE(panel.currentName(), QStringLiteral("file_10000.txt"));
    QVERIFY2(elapsed < 1000,
             qPrintable(QStringLiteral("switching to icons with %1 selected rows took %2 ms")
                            .arg(count)
                            .arg(elapsed)));

    clock.restart();
    panel.setViewMode(FolderViews::Mode::Details);
    const qint64 secondMs = clock.elapsed();
    QCOMPARE(int(panel.viewMode()), int(FolderViews::Mode::Details));
    QCOMPARE(panel.selection().size(), count);
    QVERIFY2(secondMs < 1000,
             qPrintable(QStringLiteral("switching back to details took %1 ms").arg(secondMs)));
}

QTEST_MAIN(TestSorting)
#include "test_sorting.moc"
