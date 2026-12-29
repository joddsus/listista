#include "confirmeddelete.h"

#include "entry.h"
#include "vfs.h"

#include <QHash>
#include <QSet>

#include <algorithm>

namespace {

using namespace ConfirmedDelete;

enum class Lookup {
    Found,
    Missing,
    Unclear,
};

// Reads one entry from a fresh listing of its parent folder. The entry's own
// metadata is the identity the user approved, so a failed listing or a row the
// server marks unreadable is "unclear" and never a reason to delete.
Lookup currentEntry(const QString &uri, Entry *out, QString *why)
{
    const VfsUri parsed = VfsUri::parse(uri);
    if (!parsed.isValid()) {
        *why = QStringLiteral("it is not a valid location");
        return Lookup::Unclear;
    }
    const QString parent = VfsUri::parentUri(uri);
    if (parent == uri) {
        *why = QStringLiteral("it has no parent folder to verify it from");
        return Lookup::Unclear;
    }

    QVector<Entry> entries;
    QString error;
    if (!Vfs::instance().list(parent, true, &entries, &error)) {
        *why = error.isEmpty() ? QStringLiteral("its folder could not be listed") : error;
        return Lookup::Unclear;
    }

    const QString leaf = vfsLeafName(uri);
    for (const Entry &entry : entries) {
        if (VfsUri::childUri(parent, entry.name) != uri && entry.name != leaf)
            continue;
        if (entry.unreadable) {
            *why = QStringLiteral("its details could not be read");
            return Lookup::Unclear;
        }
        if (!entry.rawName.isEmpty()) {
            *why = QStringLiteral("its name has no verified text form");
            return Lookup::Unclear;
        }
        *out = entry;
        return Lookup::Found;
    }
    *why = QStringLiteral("it is no longer in its folder");
    return Lookup::Missing;
}

bool nodeIsDir(const Entry &entry)
{
    return entry.isDir && !entry.isSymLink;
}

// Captures one entry and, for a folder, its whole subtree. Returns false when
// anything in the subtree cannot be verified; the caller then discards the
// partial list so a folder is never deleted with an unapproved child.
bool captureEntry(const QString &uri, const Entry &entry, int depth, QVector<Item> *out)
{
    if (entry.unreadable || !entry.rawName.isEmpty())
        return false;

    Item item;
    item.uri = uri;
    item.isDir = nodeIsDir(entry);
    item.isSymLink = entry.isSymLink;
    item.depth = depth;
    if (!item.isDir && !item.isSymLink) {
        item.hasSize = entry.hasSize;
        item.size = entry.size;
        item.modified = entry.modified;
    }

    QVector<Item> local;
    local.append(item);

    if (item.isDir) {
        QVector<Entry> children;
        QString error;
        if (!Vfs::instance().list(uri, true, &children, &error))
            return false;
        std::sort(children.begin(), children.end(),
                  [](const Entry &a, const Entry &b) { return a.name < b.name; });
        for (const Entry &child : children) {
            if (child.name.isEmpty() || child.name == QLatin1String(".")
                || child.name == QLatin1String(".."))
                continue;
            QVector<Item> sub;
            if (!captureEntry(VfsUri::childUri(uri, child.name), child, depth + 1, &sub))
                return false;
            local += sub;
        }
    }

    *out += local;
    return true;
}

// The approved child names of every approved folder. A folder whose current
// children differ from this set gained or lost an entry after approval.
QHash<QString, QSet<QString>> approvedChildren(const Snapshot &snapshot)
{
    QHash<QString, QSet<QString>> children;
    for (const Item &item : snapshot.items) {
        if (item.isDir)
            children.insert(item.uri, QSet<QString>());
    }
    for (const Item &item : snapshot.items) {
        const QString parent = VfsUri::parentUri(item.uri);
        if (children.contains(parent))
            children[parent].insert(vfsLeafName(item.uri));
    }
    return children;
}

bool verifyItem(const Item &item, const QHash<QString, QSet<QString>> &children,
                Outcome *outcome, QString *detail)
{
    Entry now;
    QString why;
    const Lookup lookup = currentEntry(item.uri, &now, &why);
    if (lookup == Lookup::Unclear) {
        *outcome = Outcome::Unclear;
        *detail = why;
        return false;
    }
    if (lookup == Lookup::Missing) {
        *outcome = Outcome::Changed;
        *detail = why;
        return false;
    }

    if (nodeIsDir(now) != item.isDir || now.isSymLink != item.isSymLink) {
        *outcome = Outcome::Changed;
        *detail = QStringLiteral("its type changed");
        return false;
    }

    if (item.isDir) {
        QVector<Entry> current;
        QString error;
        if (!Vfs::instance().list(item.uri, true, &current, &error)) {
            *outcome = Outcome::Unclear;
            *detail = error.isEmpty() ? QStringLiteral("its contents could not be listed") : error;
            return false;
        }
        QSet<QString> names;
        for (const Entry &entry : current) {
            if (!entry.name.isEmpty() && entry.name != QLatin1String(".")
                && entry.name != QLatin1String(".."))
                names.insert(entry.name);
        }
        const QSet<QString> approved = children.value(item.uri);
        // Approved children were removed before their folder, deepest first.
        // Anything else in the folder now is a new entry that stays and stops
        // the folder from being removed.
        for (const QString &name : names) {
            if (!approved.contains(name)) {
                *outcome = Outcome::Changed;
                *detail = QStringLiteral("a new entry appeared after the confirmation");
                return false;
            }
        }
        return true;
    }

    if (item.isSymLink)
        return true;

    if (item.hasSize) {
        if (!now.hasSize) {
            *outcome = Outcome::Unclear;
            *detail = QStringLiteral("its size was not reported this time");
            return false;
        }
        if (now.size != item.size) {
            *outcome = Outcome::Changed;
            *detail = QStringLiteral("its size changed");
            return false;
        }
    }
    if (item.modified.isValid()) {
        if (!now.modified.isValid()) {
            *outcome = Outcome::Unclear;
            *detail = QStringLiteral("its date was not reported this time");
            return false;
        }
        if (now.modified != item.modified) {
            *outcome = Outcome::Changed;
            *detail = QStringLiteral("its date changed");
            return false;
        }
    }
    return true;
}

} // namespace

namespace ConfirmedDelete {

bool Result::allDeleted() const
{
    if (rows.isEmpty())
        return false;
    for (const Row &row : rows) {
        if (row.outcome != Outcome::Deleted)
            return false;
    }
    return true;
}

Snapshot capture(const QStringList &selectedUris)
{
    Snapshot snapshot;
    QStringList seen;
    for (const QString &uri : selectedUris) {
        if (uri.isEmpty() || seen.contains(uri))
            continue;
        seen.append(uri);

        Entry entry;
        QString why;
        if (currentEntry(uri, &entry, &why) != Lookup::Found) {
            snapshot.unclear.append(uri);
            continue;
        }
        QVector<Item> local;
        if (!captureEntry(uri, entry, 0, &local)) {
            snapshot.unclear.append(uri);
            continue;
        }
        snapshot.items += local;
    }
    return snapshot;
}

Result execute(const Snapshot &snapshot, const std::function<bool()> &cancelled)
{
    if (!snapshot.unclear.isEmpty())
        return unverified(snapshot);

    Result result;
    for (const Item &item : snapshot.items) {
        Row row;
        row.uri = item.uri;
        result.rows.append(row);
    }

    const QHash<QString, QSet<QString>> children = approvedChildren(snapshot);

    QVector<int> order;
    order.reserve(snapshot.items.size());
    for (int i = 0; i < snapshot.items.size(); ++i)
        order.append(i);
    std::stable_sort(order.begin(), order.end(), [&snapshot](int a, int b) {
        if (snapshot.items.at(a).depth != snapshot.items.at(b).depth)
            return snapshot.items.at(a).depth > snapshot.items.at(b).depth;
        return a < b;
    });

    QVector<bool> handled(snapshot.items.size(), false);
    bool stopped = false;
    bool wasCancelled = false;
    QString stopReason;

    for (int index : order) {
        if (stopped || wasCancelled)
            break;
        if (cancelled && cancelled()) {
            wasCancelled = true;
            break;
        }

        const Item &item = snapshot.items.at(index);
        Row &row = result.rows[index];
        handled[index] = true;

        Outcome outcome = Outcome::Deleted;
        QString detail;
        if (!verifyItem(item, children, &outcome, &detail)) {
            row.outcome = outcome;
            row.detail = detail;
            stopped = true;
            stopReason = detail;
            continue;
        }

        QString removeError;
        if (!Vfs::instance().remove(item.uri, false, &removeError)) {
            row.outcome = Outcome::Failed;
            row.detail = removeError.isEmpty()
                ? QStringLiteral("the server did not confirm the delete")
                : removeError;
            stopped = true;
            stopReason = row.detail;
            continue;
        }
        row.outcome = Outcome::Deleted;
    }

    for (int i = 0; i < result.rows.size(); ++i) {
        if (handled.at(i))
            continue;
        Row &row = result.rows[i];
        row.outcome = Outcome::NotAttempted;
        if (wasCancelled)
            row.detail = QStringLiteral("cancelled");
        else if (stopped)
            row.detail = QStringLiteral("stopped: ") + stopReason;
        else
            row.detail = QStringLiteral("not attempted");
    }

    result.cancelled = wasCancelled;
    result.stopped = stopped;
    if (stopped)
        result.message = stopReason;
    return result;
}

Result notConfirmed(const Snapshot &snapshot)
{
    Result result;
    for (const Item &item : snapshot.items) {
        Row row;
        row.uri = item.uri;
        row.outcome = Outcome::NotConfirmed;
        row.detail = QStringLiteral("not confirmed");
        result.rows.append(row);
    }
    for (const QString &uri : snapshot.unclear) {
        Row row;
        row.uri = uri;
        row.outcome = Outcome::Unclear;
        row.detail = QStringLiteral("identity could not be verified");
        result.rows.append(row);
    }
    result.message = QStringLiteral("Deletion was not confirmed; nothing was deleted.");
    return result;
}

Result unverified(const Snapshot &snapshot)
{
    Result result;
    for (const QString &uri : snapshot.unclear) {
        Row row;
        row.uri = uri;
        row.outcome = Outcome::Unclear;
        row.detail = QStringLiteral("identity could not be verified");
        result.rows.append(row);
    }
    for (const Item &item : snapshot.items) {
        Row row;
        row.uri = item.uri;
        row.outcome = Outcome::NotAttempted;
        row.detail = QStringLiteral("the selection could not be verified");
        result.rows.append(row);
    }
    result.stopped = true;
    result.message = QStringLiteral("Nothing was deleted because the selection could not be verified.");
    return result;
}

QString outcomeLabel(Outcome outcome)
{
    switch (outcome) {
    case Outcome::Deleted:
        return QStringLiteral("deleted");
    case Outcome::Failed:
        return QStringLiteral("failed");
    case Outcome::Changed:
        return QStringLiteral("kept, changed");
    case Outcome::Unclear:
        return QStringLiteral("kept, identity unclear");
    case Outcome::NotAttempted:
        return QStringLiteral("not attempted");
    case Outcome::NotConfirmed:
        return QStringLiteral("not deleted, not confirmed");
    }
    return QStringLiteral("unknown");
}

QString receiptText(const Result &result)
{
    QStringList lines;
    for (const Row &row : result.rows) {
        QString line = row.uri + QStringLiteral(" — ") + outcomeLabel(row.outcome);
        if (!row.detail.isEmpty())
            line += QStringLiteral(": ") + row.detail;
        lines.append(line);
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace ConfirmedDelete
