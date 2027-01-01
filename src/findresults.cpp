#include "findresults.h"

#include "format.h"
#include "shelf.h"
#include "vfs.h"

#include <QDateTime>
#include <QDir>
#include <QHeaderView>
#include <QLocale>
#include <QSet>
#include <QTableWidget>

#include <limits>

namespace {

// A table cell in the Find results list that sorts by the value stored under
// UserRole + 3: a number for Size, a date for Modified, text for Name/Folder.
// Unknown sizes are stored as the largest number and unknown dates as an
// invalid date, so both sort after known values in ascending order. Equal
// keys compare the tie text in UserRole + 4, which makes the order a total
// order and keeps repeated sorts stable.
class FindResultItem : public QTableWidgetItem
{
public:
    using QTableWidgetItem::QTableWidgetItem;

    bool operator<(const QTableWidgetItem &other) const override
    {
        const QVariant left = data(Qt::UserRole + 3);
        const QVariant right = other.data(Qt::UserRole + 3);
        if (left.typeId() == QMetaType::QDateTime
            && right.typeId() == QMetaType::QDateTime) {
            const QDateTime a = left.toDateTime();
            const QDateTime b = right.toDateTime();
            if (a.isValid() != b.isValid())
                return a.isValid();
            if (a != b)
                return a < b;
        } else if (left.typeId() == QMetaType::LongLong
                   && right.typeId() == QMetaType::LongLong) {
            const qint64 a = left.toLongLong();
            const qint64 b = right.toLongLong();
            if (a != b)
                return a < b;
        } else {
            const QString a = left.toString();
            const QString b = right.toString();
            const int folded = QString::compare(a, b, Qt::CaseInsensitive);
            if (folded != 0)
                return folded < 0;
            const int exact = QString::compare(a, b, Qt::CaseSensitive);
            if (exact != 0)
                return exact < 0;
        }
        const QString leftTie = data(Qt::UserRole + 4).toString();
        const QString rightTie = other.data(Qt::UserRole + 4).toString();
        const int foldedTie = QString::compare(leftTie, rightTie, Qt::CaseInsensitive);
        if (foldedTie != 0)
            return foldedTie < 0;
        return QString::compare(leftTie, rightTie, Qt::CaseSensitive) < 0;
    }
};

} // namespace

namespace FindResults {

void fillTable(QTableWidget *table, const SearchScan::Result &result,
               const QString &root, bool localRoot)
{
    const int count = result.matches.size();
    table->setUpdatesEnabled(false);
    table->setRowCount(count);
    const QLocale locale;
    for (int i = 0; i < count; ++i) {
        const QString uri = result.matches.at(i);
        const QByteArray raw = i < result.rawMatches.size() ? result.rawMatches.at(i)
                                                          : QByteArray();
        const bool isDir = i < result.matchIsDir.size() && result.matchIsDir.at(i);
        const QString name = vfsLeafName(uri);

        QString folder;
        QString tooltip;
        if (localRoot) {
            const QString parent = VfsUri::parentUri(uri);
            const QString relative = QDir(root).relativeFilePath(parent);
            folder = relative == QLatin1String(".") ? QString()
                                                    : QDir::toNativeSeparators(relative);
            tooltip = QDir::toNativeSeparators(Vfs::localPathOf(uri));
        } else {
            // The address must not show a server password, just as the address
            // bar and the Shelf tooltip hide it. Redact once per row and take
            // the parent from the redacted address so a row parses once, not
            // twice, and never keeps a password in a display string.
            const QString redacted = VfsUri::redactCredentials(uri);
            folder = VfsUri::parentUri(redacted);
            tooltip = redacted;
        }

        const qint64 size = i < result.matchSizes.size() ? result.matchSizes.at(i) : -1;
        const QDateTime modified = i < result.matchModified.size()
            ? result.matchModified.at(i)
            : QDateTime();
        // Ties in any column compare this text, so equal keys keep one stable
        // order that does not depend on the sort algorithm.
        const QString tie = name + QLatin1Char('\n') + folder + QLatin1Char('\n') + uri;

        auto *nameItem = new FindResultItem(name);
        nameItem->setData(Qt::UserRole, uri);
        nameItem->setData(Qt::UserRole + 1, raw);
        nameItem->setData(Qt::UserRole + 2, isDir);
        nameItem->setData(Qt::UserRole + 3, name);
        nameItem->setData(Qt::UserRole + 4, tie);
        nameItem->setToolTip(tooltip);
        auto *folderItem = new FindResultItem(folder);
        folderItem->setData(Qt::UserRole + 3, folder);
        folderItem->setData(Qt::UserRole + 4, tie);
        folderItem->setToolTip(folder);
        auto *sizeItem = new FindResultItem(size < 0 ? QString() : humanSize(size));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sizeItem->setData(Qt::UserRole + 3,
                          size < 0 ? std::numeric_limits<qint64>::max() : size);
        sizeItem->setData(Qt::UserRole + 4, tie);
        auto *modifiedItem = new FindResultItem(modified.isValid()
            ? locale.toString(modified, QLocale::ShortFormat) : QString());
        modifiedItem->setData(Qt::UserRole + 3, modified);
        modifiedItem->setData(Qt::UserRole + 4, tie);
        table->setItem(i, 0, nameItem);
        table->setItem(i, 1, folderItem);
        table->setItem(i, 2, sizeItem);
        table->setItem(i, 3, modifiedItem);
    }
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table->setUpdatesEnabled(true);
}

void enableInitialSort(QTableWidget *table)
{
    // Set the indicator first: enabling sorting then sorts once, by Name
    // ascending. Calling sortByColumn afterwards would sort the whole table a
    // second time before it is even shown.
    table->horizontalHeader()->setSortIndicator(0, Qt::AscendingOrder);
    table->setSortingEnabled(true);
}

bool rowData(const QTableWidget *table, int row, QString *uri, QByteArray *raw, bool *isDir)
{
    const QTableWidgetItem *item = table->item(row, 0);
    if (!item)
        return false;
    *uri = item->data(Qt::UserRole).toString();
    *raw = item->data(Qt::UserRole + 1).toByteArray();
    *isDir = item->data(Qt::UserRole + 2).toBool();
    return !uri->isEmpty();
}

QStringList copyPaths(const QTableWidget *table, const QList<int> &rows)
{
    QStringList paths;
    for (int row : rows) {
        QString uri;
        QByteArray raw;
        bool isDir = false;
        if (!rowData(table, row, &uri, &raw, &isDir))
            continue;
        // Use the same rule as the panel's Copy path: a local path for a
        // local result, and a remote address without a password for a server
        // result.
        paths.append(Vfs::isLocal(uri)
            ? QDir::toNativeSeparators(Vfs::localPathOf(uri))
            : VfsUri::redactCredentials(uri));
    }
    return paths;
}

int addToShelf(Shelf::Store *shelf, const QTableWidget *table, const QList<int> &rows)
{
    if (!shelf)
        return 0;
    QSet<QString> known;
    const QList<Shelf::Entry> existing = shelf->entries();
    known.reserve(existing.size() + rows.size());
    for (const Shelf::Entry &entry : existing)
        known.insert(entry.uri);

    int added = 0;
    for (int row : rows) {
        QString uri;
        QByteArray raw;
        bool isDir = false;
        if (!rowData(table, row, &uri, &raw, &isDir))
            continue;
        if (known.contains(uri))
            continue;
        known.insert(uri);
        ++added;
        Shelf::Entry entry;
        entry.uri = uri;
        entry.name = vfsLeafName(uri);
        entry.isDir = isDir;
        shelf->add(entry);
    }
    return added;
}

} // namespace FindResults
