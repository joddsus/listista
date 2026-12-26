#pragma once

#include <QByteArray>
#include <QString>

// Replace a file atomically with a fully written sibling.
//
// Publishing by renaming a staged file over the target means there is never a
// moment where the destination name is missing: either the old file is still
// there, or the new one has taken its place. A crash in between leaves one of
// the two complete versions, never a truncated file.
namespace AtomicFile {

// A unique hidden path next to `target`, so staging and publishing happen on
// the same filesystem (rename is only atomic within one). The name is shortened
// when the destination sits near the platform's path limit, so a destination
// whose own full path fits can always be staged: the caller must create it with
// QIODevice::NewOnly and ask again if the short name is taken.
QString stagingPath(const QString &target, const QString &tag = QStringLiteral("copy"));

// Moves `staged` onto `target`. It refuses a directory and, with
// `replaceExisting` false, refuses to replace an existing regular file or
// symlink: the rename itself is an exclusive operation, so a file that
// appeared at the target name while the copy ran is never overwritten.
// `replaceExisting` says the user approved replacing that exact file (for
// example a conflict answered "Replace"); only then is the old target swapped
// out. It defaults to true for the historical publish-replaces contract kept
// by existing callers and tests, so every production call states the choice.
// On failure the old target is left untouched and the staged sibling is
// removed. `alreadyFlushed` says the caller has fsynced the staged file itself,
// which a bulk copy does while the file is still open. `syncFolder` asks for
// the directory entry to be made durable here; a bulk job that publishes many
// files into one folder passes false and calls syncDirectory() once for the
// folder when the job is done.
bool publish(const QString &staged, const QString &target, QString *error = nullptr,
             bool alreadyFlushed = false, bool syncFolder = true,
             bool replaceExisting = true);

// Makes the directory entries of `path` durable, where the platform allows it.
// A bulk copy publishes many files into one folder, so it can call this once
// for that folder instead of once per file.
bool syncDirectory(const QString &path, QString *error = nullptr);

// Writes `data` to `target` through a staged sibling. Keeps the permissions of
// an existing target when there is one.
bool write(const QString &target, const QByteArray &data, QString *error = nullptr);

} // namespace AtomicFile
