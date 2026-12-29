#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// Queued delete over a network location must work from the list the user
// approved, never from a recursive delete at execution time. capture() walks
// the selected entries through the VFS and records each path with what the
// server said about it; execute() checks every path again before removing it
// one by one, deepest first, with recursive=false. A path that changed or can
// no longer be verified stops the job and stays, and every approved path gets
// exactly one row in the receipt, also when the job stops, is aborted or the
// confirmation gets no answer.
namespace ConfirmedDelete {

enum class Outcome {
    Deleted,
    Failed,
    Changed,
    Unclear,
    NotAttempted,
    NotConfirmed,
};

struct Item
{
    QString uri;
    bool isDir = false;
    bool isSymLink = false;
    bool hasSize = false;
    qint64 size = 0;
    QDateTime modified;
    int depth = 0;
};

struct Snapshot
{
    // Approved entries in approval order: a folder before its children.
    QVector<Item> items;
    // Selected paths whose identity could not be verified. Nothing is deleted
    // while this list is not empty.
    QStringList unclear;

    bool isEmpty() const { return items.isEmpty() && unclear.isEmpty(); }
};

struct Row
{
    QString uri;
    Outcome outcome = Outcome::NotAttempted;
    QString detail;
};

struct Result
{
    QVector<Row> rows;
    bool cancelled = false;
    bool stopped = false;
    QString message;

    bool allDeleted() const;
};

// Lists the selected entries and all of their children on the server. A
// selected path whose identity cannot be read is added to `unclear` and its
// whole subtree is left out of `items`.
Snapshot capture(const QStringList &selectedUris);

// Re-checks and removes the approved entries. Nothing outside the snapshot is
// touched, also when a folder gained a new entry after approval.
Result execute(const Snapshot &snapshot,
               const std::function<bool()> &cancelled = std::function<bool()>());

// Receipt for an approval that got no Yes (the user said No, closed the
// question, or the question never got an answer). Nothing was deleted.
Result notConfirmed(const Snapshot &snapshot);

// Receipt for a selection that could not be verified before it was approved.
Result unverified(const Snapshot &snapshot);

QString outcomeLabel(Outcome outcome);

// One line per path in the same order as the rows: "<uri> — <outcome>: <detail>".
QString receiptText(const Result &result);

} // namespace ConfirmedDelete
