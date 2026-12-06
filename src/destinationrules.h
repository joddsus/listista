#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

// Pre-transfer destination rules: what a chosen destination filesystem will
// refuse (hard error) and what it would silently lose (warning). The caller
// names the filesystem; nothing is guessed from the path. Kept free of widgets
// so every rule can be tested directly. Reporting only; nothing here writes.
namespace Destination {

enum class Filesystem {
    None, // no checks: the caller did not declare a destination filesystem
    Fat32,
    ExFat,
    Ntfs,
    Ext4,
    HfsPlus,
    Apfs,
};

QString label(Filesystem filesystem);
// The maximum size of one file, or 0 when there is no practical limit.
qint64 maxFileSize(Filesystem filesystem);
bool caseInsensitive(Filesystem filesystem);
// The modification-time granularity of the destination filesystem in
// milliseconds. 1 means it keeps the times a copy can carry.
qint64 timestampGranularityMs(Filesystem filesystem);

enum class Severity {
    Error,   // the copy/move would be refused or would fail
    Warning, // the copy/move would succeed but lose information
};

struct Problem {
    Severity severity = Severity::Error;
    QString detail;
};

struct Context {
    Filesystem filesystem = Filesystem::None;
    // The folder the entry is going into. Used for the full path length.
    QString destinationPath;
    // Size of the source file, -1 when unknown (a folder, or not sized).
    qint64 fileSize = -1;
    // True when the source carries POSIX owner/permission bits would be lost.
    bool hasPermissions = true;
    // True when the source has a modification time finer than the target can
    // store.
    bool hasTimestamp = true;
    // Names already in the destination folder. A name that differs only by
    // case is a collision on a case-insensitive filesystem.
    QStringList siblings;
};

// Every problem with placing `name` in the destination. An Error means the
// entry must not be copied there; a Warning means it can be, with the loss
// described. `name` must be a single file name, not a path.
QVector<Problem> check(const Context &context, const QString &name);

bool hasError(const QVector<Problem> &problems);
bool hasWarning(const QVector<Problem> &problems);

} // namespace Destination
