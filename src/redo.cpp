#include "redo.h"
#include "noreplace.h"

#include "rawname.h"
#include "recoverybin.h"
#include "vfs.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSet>

namespace {

using Status = Redo::Status;

QString nameOf(const QString &uri)
{
    return vfsLeafName(uri);
}

// URIs can carry a server password; a message about one never should.
QString shown(const QString &uri)
{
    return VfsUri::redactCredentials(uri);
}

bool localExists(const QString &path)
{
    return QFileInfo::exists(path) || QFileInfo(path).isSymLink();
}

// Looks one entry up through its parent's listing. Local paths answer from the
// file system and everything else through its backend, so a redo never guesses
// about a member it cannot see.
bool lookUp(const QString &uri, bool *found, Entry *listed, QString *error)
{
    *found = false;
    if (Vfs::isLocal(uri)) {
        const QString path = Vfs::localPathOf(uri);
        if (!localExists(path))
            return true;
        *found = true;
        if (listed) {
            listed->name = QFileInfo(path).fileName();
            listed->isDir = QFileInfo(path).isDir();
        }
        return true;
    }

    // The lookup asks for the name and kind of one entry only; a large parent
    // folder must not stat every entry to find it.
    QVector<Entry> entries;
    QString listError;
    if (!Vfs::instance().listNames(VfsUri::parentUri(uri), true, &entries, &listError)) {
        if (error)
            *error = listError;
        return false;
    }
    const QString name = vfsLeafName(uri);
    for (const Entry &entry : entries) {
        if (entry.name != name)
            continue;
        *found = true;
        if (listed)
            *listed = entry;
        return true;
    }
    return true;
}

bool exists(const QString &uri, bool *found, QString *error)
{
    return lookUp(uri, found, nullptr, error);
}

// A redo never invents a new name: a taken destination stops it instead of
// producing the copy under a different name.
FileOps::Progress aborting(const FileOps::Progress &progress)
{
    FileOps::Progress copy = progress;
    copy.conflict = [](const QString &, const QString &) { return FileOps::ConflictAbort; };
    return copy;
}

Status stoppedAfter(int done, const QString &message, QString *error)
{
    if (error)
        *error = message;
    return done > 0 ? Status::Partial : Status::Refused;
}

Status redoRename(UndoStack::Entry *entry, QString *error, const FileOps::Progress &)
{
    // Both ends recorded as bytes: a rename whose old name has no QString form.
    if (!entry->rawSources.isEmpty() || !entry->rawDestinations.isEmpty()) {
        if (entry->rawSources.size() != 1 || entry->rawDestinations.size() != 1) {
            if (error)
                *error = QObject::tr("This rename cannot be repeated.");
            return Status::Refused;
        }
        QString renameError;
        if (!RawName::exists(entry->rawSources.first())) {
            if (error) {
                *error = QObject::tr("%1 is no longer there.")
                             .arg(RawName::display(entry->rawSources.first().mid(
                                 entry->rawSources.first().lastIndexOf('/') + 1)));
            }
            return Status::Refused;
        }
        if (!RawName::renameEntry(entry->rawSources.first(), entry->rawDestinations.first(),
                                  &renameError)) {
            if (error) {
                *error = renameError.isEmpty() ? QObject::tr("Could not rename it again.")
                                               : renameError;
            }
            return Status::Refused;
        }
        return Status::Done;
    }

    if (entry->sources.size() != 1 || entry->destinations.size() != 1) {
        if (error)
            *error = QObject::tr("This rename cannot be repeated.");
        return Status::Refused;
    }

    const QString source = entry->sources.first();
    const QString destination = entry->destinations.first();

    bool found = false;
    if (!exists(source, &found, error))
        return Status::Refused;
    if (!found) {
        if (error)
            *error = QObject::tr("%1 is no longer there.").arg(shown(source));
        return Status::Refused;
    }
    if (!exists(destination, &found, error))
        return Status::Refused;
    if (found) {
        if (error)
            *error = QObject::tr("%1 already exists; nothing was renamed.").arg(nameOf(destination));
        return Status::Refused;
    }

    if (Vfs::isLocal(source) && Vfs::isLocal(destination)) {
        if (!NoReplace::rename(Vfs::localPathOf(source), Vfs::localPathOf(destination))) {
            if (error)
                *error = QObject::tr("Could not rename %1.").arg(nameOf(source));
            return Status::Refused;
        }
        return Status::Done;
    }

    QString newUri;
    QString renameError;
    if (!Vfs::instance().rename(source, QFileInfo(destination).fileName(), &newUri,
                                &renameError)) {
        if (error) {
            *error = renameError.isEmpty() ? QObject::tr("Could not rename %1.").arg(nameOf(source))
                                           : renameError;
        }
        return Status::Refused;
    }
    return Status::Done;
}

Status redoMkdir(UndoStack::Entry *entry, QString *error, const FileOps::Progress &)
{
    if (entry->destinations.isEmpty()) {
        if (error)
            *error = QObject::tr("This folder cannot be created again.");
        return Status::Refused;
    }

    bool found = false;
    for (const QString &destination : entry->destinations) {
        if (!exists(destination, &found, error))
            return Status::Refused;
        if (found) {
            if (error)
                *error = QObject::tr("%1 already exists.").arg(nameOf(destination));
            return Status::Refused;
        }
    }

    int done = 0;
    for (const QString &destination : entry->destinations) {
        QString createError;
        bool created = false;
        if (Vfs::isLocal(destination))
            created = QDir().mkpath(Vfs::localPathOf(destination));
        else
            created = Vfs::instance().mkdir(VfsUri::parentUri(destination),
                                            nameOf(destination), &createError);
        if (!created) {
            return stoppedAfter(done,
                                createError.isEmpty()
                                    ? QObject::tr("Could not create %1.").arg(nameOf(destination))
                                    : createError,
                                error);
        }
        ++done;
    }
    return Status::Done;
}

Status redoTrash(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (entry->sources.isEmpty()) {
        if (error)
            *error = QObject::tr("This delete cannot be repeated.");
        return Status::Refused;
    }

    // Everything has to be there before the first file leaves its folder, so a
    // partly-missing selection does not trash half of it.
    QStringList paths;
    for (const QString &source : entry->sources) {
        if (!Vfs::isLocal(source)) {
            if (error)
                *error = QObject::tr("%1 is not a local file.").arg(shown(source));
            return Status::Refused;
        }
        const QString path = Vfs::localPathOf(source);
        if (!localExists(path)) {
            if (error)
                *error = QObject::tr("%1 is no longer there.").arg(shown(source));
            return Status::Refused;
        }
        paths.append(path);
    }

    const FileOps::TrashResult trashed = FileOps::moveToTrashDetailed(paths, progress);
    if (trashed.trashed.isEmpty()) {
        if (error) {
            *error = trashed.error.isEmpty() ? QObject::tr("Could not move anything to the trash.")
                                            : trashed.error;
        }
        return Status::Refused;
    }

    // The trash may have given the items new names; the journal has to record
    // those or a later undo would look for the wrong entries.
    entry->sources = trashed.trashed;
    entry->trashNames = trashed.names;
    entry->trashBases = trashed.bases;
    if (!trashed.failed.isEmpty()) {
        if (error)
            *error = trashed.errors.join(QLatin1Char('\n'));
        return Status::Partial;
    }
    return Status::Done;
}

Status redoDelete(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (entry->removed.isEmpty()) {
        if (error)
            *error = QObject::tr("This delete cannot be repeated.");
        return Status::Refused;
    }

    // The item has to be back where it was deleted from, and the redo has to use
    // the same recovery bin, so the entry keeps describing one operation.
    const QString bin = entry->removed.first().binRoot;
    QStringList paths;
    QVector<RecoveryBin::RawEntry> rawEntries;
    for (const RecoveryBin::Item &item : entry->removed) {
        if (item.binRoot != bin) {
            if (error) {
                *error = QObject::tr("The delete used more than one recovery folder, so it cannot "
                                     "be repeated automatically.");
            }
            return Status::Refused;
        }
        // An item whose own name has no QString form is repeated from its bytes;
        // its text path is the folder that holds it, and taking that would put
        // the whole folder into the bin.
        if (item.rawName.isEmpty())
            paths.append(item.originalPath);
        else
            rawEntries.append({item.originalPath, item.rawName, {}});
    }

    RecoveryBin::TakeResult taken;
    if (!paths.isEmpty())
        taken = RecoveryBin::take(paths, bin, progress);
    if (!rawEntries.isEmpty()) {
        const RecoveryBin::TakeResult rawTaken = RecoveryBin::takeRaw(rawEntries, bin, progress);
        taken.stored += rawTaken.stored;
        taken.failed += rawTaken.failed;
        taken.errors += rawTaken.errors;
        taken.cancelled = taken.cancelled || rawTaken.cancelled;
        if (!rawTaken.error.isEmpty())
            taken.error = taken.error.isEmpty() ? rawTaken.error
                                               : taken.error + QLatin1Char('\n') + rawTaken.error;
    }
    if (!taken.stored.isEmpty())
        entry->removed = taken.stored;
    if (taken.cancelled) {
        if (error)
            *error = QObject::tr("Redo cancelled.");
        return taken.stored.isEmpty() ? Status::Refused : Status::Partial;
    }
    if (!taken.failed.isEmpty()) {
        if (error) {
            *error = taken.error.isEmpty() ? QObject::tr("Could not delete the entries again.")
                                           : taken.error;
        }
        return taken.stored.isEmpty() ? Status::Refused : Status::Partial;
    }
    return Status::Done;
}

Status redoCopy(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress,
                bool moveFiles)
{
    // "New file" is recorded as a destination with no source: repeating it
    // means creating the same empty file again.
    if (entry->sources.isEmpty()) {
        if (entry->destinations.size() != 1) {
            if (error)
                *error = QObject::tr("This operation cannot be repeated.");
            return Status::Refused;
        }
        const QString destination = entry->destinations.first();
        if (!Vfs::isLocal(destination)) {
            if (error)
                *error = QObject::tr("Only a local file can be created again.");
            return Status::Refused;
        }
        const QString path = Vfs::localPathOf(destination);
        if (localExists(path)) {
            if (error)
                *error = QObject::tr("%1 already exists.").arg(nameOf(destination));
            return Status::Refused;
        }
        QString created;
        QString createError;
        if (!FileOps::createFile(QFileInfo(path).absolutePath(), QFileInfo(path).fileName(),
                                 &created, &createError)) {
            if (error) {
                *error = createError.isEmpty()
                    ? QObject::tr("Could not create %1.").arg(nameOf(destination))
                    : createError;
            }
            return Status::Refused;
        }
        return Status::Done;
    }

    if (entry->sources.size() != entry->destinations.size()) {
        if (error)
            *error = QObject::tr("This operation cannot be repeated.");
        return Status::Refused;
    }

    QVector<FileOps::CopyItem> items;
    QVector<QString> targetDirs;
    for (int i = 0; i < entry->sources.size(); ++i) {
        const QString source = entry->sources.at(i);
        const QString destination = entry->destinations.at(i);

        bool found = false;
        Entry listed;
        if (!lookUp(source, &found, &listed, error))
            return Status::Refused;
        if (!found) {
            if (error)
                *error = QObject::tr("%1 is no longer there.").arg(shown(source));
            return Status::Refused;
        }
        if (nameOf(source) != nameOf(destination)) {
            if (error) {
                *error = QObject::tr("%1 was saved under another name, so it cannot be repeated "
                                     "automatically.")
                             .arg(shown(source));
            }
            return Status::Refused;
        }
        if (!exists(destination, &found, error))
            return Status::Refused;
        if (found) {
            if (error)
                *error = QObject::tr("%1 already exists; nothing was %2.")
                             .arg(nameOf(destination), moveFiles ? QObject::tr("moved")
                                                                 : QObject::tr("copied"));
            return Status::Refused;
        }

        FileOps::CopyItem item;
        item.uri = source;
        item.isDir = listed.isDir;
        items.append(item);
        targetDirs.append(Vfs::isLocal(destination)
                              ? QFileInfo(Vfs::localPathOf(destination)).absolutePath()
                              : VfsUri::parentUri(destination));
    }

    const FileOps::Progress safe = aborting(progress);
    int done = 0;
    for (int i = 0; i < items.size(); ++i) {
        QString actionError;
        const FileOps::Result result = FileOps::copyUrisResult({items.at(i)}, targetDirs.at(i),
                                                               moveFiles, &actionError, safe);
        if (!result.failed.isEmpty() || result.cancelled) {
            return stoppedAfter(done,
                                actionError.isEmpty()
                                    ? QObject::tr("Could not %1 %2.")
                                          .arg(moveFiles ? QObject::tr("move")
                                                         : QObject::tr("copy"),
                                               nameOf(items.at(i).uri))
                                    : actionError,
                                error);
        }
        ++done;
    }
    return Status::Done;
}

Status redoUpload(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (entry->uploads.isEmpty()) {
        if (error)
            *error = QObject::tr("This upload cannot be repeated.");
        return Status::Refused;
    }

    // Only the top-level records matter: uploading a folder carries everything
    // inside it, and uploading a child separately would duplicate the work.
    QSet<QString> destinations;
    for (const UploadRecord::Item &item : entry->uploads)
        destinations.insert(item.destinationUri);
    QVector<UploadRecord::Item> top;
    for (const UploadRecord::Item &item : entry->uploads) {
        if (!destinations.contains(VfsUri::parentUri(item.destinationUri)))
            top.append(item);
    }
    if (top.isEmpty()) {
        if (error)
            *error = QObject::tr("This upload cannot be repeated.");
        return Status::Refused;
    }

    const QString targetRoot = VfsUri::parentUri(top.first().destinationUri);
    QVector<FileOps::CopyItem> items;
    for (const UploadRecord::Item &item : top) {
        if (item.sourcePath.isEmpty()) {
            if (error) {
                *error = QObject::tr("%1 came from inside an archive or a server, so there is no "
                                     "local original to upload again.")
                             .arg(nameOf(item.destinationUri));
            }
            return Status::Refused;
        }
        if (!localExists(item.sourcePath)) {
            if (error)
                *error = QObject::tr("%1 is no longer there.").arg(shown(item.sourcePath));
            return Status::Refused;
        }
        if (VfsUri::parentUri(item.destinationUri) != targetRoot) {
            if (error) {
                *error = QObject::tr("The upload had more than one destination, so it cannot be "
                                     "repeated automatically.");
            }
            return Status::Refused;
        }
        bool found = false;
        if (!exists(item.destinationUri, &found, error))
            return Status::Refused;
        if (found) {
            if (error)
                *error = QObject::tr("%1 already exists at the destination.").arg(nameOf(item.destinationUri));
            return Status::Refused;
        }

        FileOps::CopyItem copyItem;
        copyItem.uri = QStringLiteral("file://") + item.sourcePath;
        copyItem.isDir = item.isDir;
        items.append(copyItem);
    }

    QString uploadError;
    const FileOps::Result result
        = FileOps::uploadUrisResult(items, targetRoot, true, &uploadError, aborting(progress));
    if (!result.failed.isEmpty() || result.cancelled) {
        return stoppedAfter(result.itemsCopied,
                            uploadError.isEmpty() ? QObject::tr("Could not upload again.")
                                                  : uploadError,
                            error);
    }

    // Record what actually arrived this time, with its own digests, so the
    // journal still describes a verified copy.
    entry->uploads = result.uploads;
    return Status::Done;
}

Status redoMoveOut(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (entry->movesOut.isEmpty()) {
        if (error)
            *error = QObject::tr("This move cannot be repeated.");
        return Status::Refused;
    }

    struct Plan
    {
        FileOps::CopyItem item;
        QString targetDir;
    };
    QVector<Plan> plans;
    for (const UploadRecord::MoveOutItem &record : entry->movesOut) {
        if (QFileInfo(record.localPath).fileName() != record.sourceName) {
            if (error) {
                *error = QObject::tr("%1 was saved under another name, so it cannot be moved out "
                                     "automatically.")
                             .arg(record.sourceName);
            }
            return Status::Refused;
        }
        const QString uri = VfsUri::childUri(record.sourceParentUri, record.sourceName);
        bool found = false;
        if (!lookUp(uri, &found, nullptr, error))
            return Status::Refused;
        if (!found) {
            if (error)
                *error = QObject::tr("%1 is no longer at its original location.").arg(record.sourceName);
            return Status::Refused;
        }
        if (localExists(record.localPath)) {
            if (error)
                *error = QObject::tr("%1 already exists here.").arg(record.sourceName);
            return Status::Refused;
        }

        Plan plan;
        plan.item.uri = uri;
        plan.item.isDir = record.isDir;
        plan.targetDir = QFileInfo(record.localPath).absolutePath();
        plans.append(plan);
    }

    const FileOps::Progress safe = aborting(progress);
    QVector<UploadRecord::MoveOutItem> produced;
    for (const Plan &plan : plans) {
        QString moveError;
        const FileOps::Result result
            = FileOps::copyUrisResult({plan.item}, plan.targetDir, true, &moveError, safe);
        if (!result.failed.isEmpty() || result.cancelled || result.movesOut.size() != 1) {
            return stoppedAfter(produced.size(),
                                moveError.isEmpty()
                                    ? QObject::tr("Could not move %1 out again.")
                                          .arg(nameOf(plan.item.uri))
                                    : moveError,
                                error);
        }
        produced.append(result.movesOut.first());
    }

    entry->movesOut = produced;
    return Status::Done;
}

Status redoRemoteMove(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (entry->movesRemote.isEmpty()) {
        if (error)
            *error = QObject::tr("This move cannot be repeated.");
        return Status::Refused;
    }

    QString targetRoot;
    QVector<FileOps::CopyItem> items;
    for (const UploadRecord::RemoteMoveItem &record : entry->movesRemote) {
        if (nameOf(record.destinationUri) != record.sourceName) {
            if (error) {
                *error = QObject::tr("%1 was moved under another name, so it cannot be repeated "
                                     "automatically.")
                             .arg(record.sourceName);
            }
            return Status::Refused;
        }
        const QString parent = VfsUri::parentUri(record.destinationUri);
        if (targetRoot.isEmpty())
            targetRoot = parent;
        else if (targetRoot != parent) {
            if (error) {
                *error = QObject::tr("The move had more than one destination, so it cannot be "
                                     "repeated automatically.");
            }
            return Status::Refused;
        }

        const QString uri = VfsUri::childUri(record.sourceParentUri, record.sourceName);
        bool found = false;
        if (!lookUp(uri, &found, nullptr, error))
            return Status::Refused;
        if (!found) {
            if (error)
                *error = QObject::tr("%1 is no longer at its original location.").arg(record.sourceName);
            return Status::Refused;
        }
        if (!exists(record.destinationUri, &found, error))
            return Status::Refused;
        if (found) {
            if (error)
                *error = QObject::tr("%1 already exists at the destination.").arg(record.sourceName);
            return Status::Refused;
        }

        FileOps::CopyItem item;
        item.uri = uri;
        item.isDir = record.isDir;
        items.append(item);
    }

    QString moveError;
    const FileOps::Result result
        = FileOps::moveRemoteToRemoteResult(items, targetRoot, &moveError, aborting(progress));
    if (!result.failed.isEmpty() || result.cancelled) {
        return stoppedAfter(result.movesRemote.size(),
                            moveError.isEmpty() ? QObject::tr("Could not move again.") : moveError,
                            error);
    }

    entry->movesRemote = result.movesRemote;
    return Status::Done;
}

} // namespace

namespace Redo {

Status run(UndoStack::Entry *entry, QString *error, const FileOps::Progress &progress)
{
    if (!entry) {
        if (error)
            *error = QObject::tr("Nothing to redo.");
        return Status::Refused;
    }

    // A copy or move of a name with no QString form is recorded only by its
    // bytes. Rebuilding it from the empty text paths would repeat nothing, so
    // say why instead of reporting a job that did not happen. A rename is not
    // in this group: both of its ends are bytes, and redoRename repeats it.
    if (!entry->rawDestinations.isEmpty() && entry->type != UndoStack::OpType::Rename) {
        const QByteArray &first = entry->rawSources.isEmpty() ? entry->rawDestinations.first()
                                                             : entry->rawSources.first();
        if (error) {
            *error = RawName::unsupported(
                RawName::display(first.mid(first.lastIndexOf('/') + 1)),
                QObject::tr("redo"));
        }
        return Status::Refused;
    }

    switch (entry->type) {
    case UndoStack::OpType::Rename:
        return redoRename(entry, error, progress);
    case UndoStack::OpType::Mkdir:
        return redoMkdir(entry, error, progress);
    case UndoStack::OpType::Trash:
        return redoTrash(entry, error, progress);
    case UndoStack::OpType::Copy:
        return redoCopy(entry, error, progress, false);
    case UndoStack::OpType::Move:
        return redoCopy(entry, error, progress, true);
    case UndoStack::OpType::Upload:
        return redoUpload(entry, error, progress);
    case UndoStack::OpType::MoveOut:
        return redoMoveOut(entry, error, progress);
    case UndoStack::OpType::RemoteMove:
        return redoRemoteMove(entry, error, progress);
    case UndoStack::OpType::Delete:
        return redoDelete(entry, error, progress);
    }

    if (error)
        *error = QObject::tr("This operation cannot be repeated.");
    return Status::Refused;
}

} // namespace Redo
