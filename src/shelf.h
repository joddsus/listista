#pragma once

#include <QString>
#include <QList>

class QMimeData;

// Collects entries (local or remote URIs) into a session Shelf. Kept free of
// widgets so collection rules can be tested directly.
namespace Shelf {

struct Entry
{
    QString uri;
    QString name;
    bool isDir = false;
};

class Store
{
public:
    void add(const Entry &entry);
    void addUnique(const Entry &entry);
    void removeAt(int index);
    void clear();

    int count() const;
    Entry at(int index) const;
    QList<Entry> entries() const;

    bool contains(const QString &uri) const;
    int indexOf(const QString &uri) const;

private:
    QList<Entry> m_entries;
};

// Convert a drag payload from a Listista lister or another application into
// Shelf entries. Malformed lines and empty URLs are ignored.
QList<Entry> entriesFromMimeData(const QMimeData *data);

// Parse a drag payload and add its entries to `store`, skipping duplicates.
// Returns the number of entries actually added. Kept free of widgets so the
// Shelf drop path can be exercised without a real drag-and-drop.
int addFromMimeData(Store &store, const QMimeData *data);

// Serialise a list of entries so a Shelf can be saved and restored by name.
// Each line is "uri\tname\t1/0"; malformed lines are ignored on decode.
QStringList encodeEntries(const QList<Entry> &entries);
QList<Entry> decodeEntries(const QStringList &lines);

} // namespace Shelf