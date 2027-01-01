#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <QList>

#include "recoverybin.h"
#include "uploadrecord.h"

// Reversible operation journal for file-manager actions. Kept free of widgets
// so the stacking and validation rules can be tested without a GUI. The
// journal records enough information to reverse a completed operation; the
// actual file operations are performed by the caller.
namespace UndoStack {

enum class OpType
{
    Rename,   // source -> destination (single item)
    Mkdir,    // created directory at destination
    Trash,    // sources moved to trash (trashNames recorded)
    Copy,     // sources copied to destinations
    Move,     // sources moved to destinations
    Upload,   // files/folders uploaded into an archive or remote folder
    MoveOut,  // archive/remote entries downloaded and removed from their source
    RemoteMove, // entries moved from one archive/remote folder to another
    Delete,     // entries moved into the recovery bin (a permanent delete)
};

struct Entry
{
    OpType type = OpType::Rename;
    QStringList sources;      // original paths
    QStringList destinations; // resulting paths
    QStringList trashNames;   // trash entry names (Trash only)
    QStringList trashBases;   // trash folders for trashNames, parallel to them
    // Fingerprints of the destinations at the moment the job finished. Undo
    // refuses to delete or move back an entry that has changed since.
    QStringList fingerprints;
    // Uploaded files and folders, with the digest that proves the copy is the
    // one this program wrote. Used by OpType::Upload.
    QVector<UploadRecord::Item> uploads;
    QVector<UploadRecord::MoveOutItem> movesOut;
    QVector<UploadRecord::RemoteMoveItem> movesRemote;
    QVector<RecoveryBin::Item> removed;
    // Copy and Move entries whose names have no QString form. The paths are
    // absolute bytes, parallel to each other; a fingerprint is the verified
    // SHA-256 of a single-file destination, empty for a folder or a link.
    QVector<QByteArray> rawSources;
    QVector<QByteArray> rawDestinations;
    QVector<QByteArray> rawFingerprints;
    bool undoable = true;
};

class Stack
{
public:
    explicit Stack(int maxSize = 64);

    // A new operation: it becomes undoable and the redo branch is dropped,
    // because redoing something recorded before it would build on a tree that
    // no longer exists.
    void push(const Entry &entry);
    // Puts an entry back on the undo list without touching the redo branch.
    // Used after a redo succeeds and after an undo that could not be carried
    // out (so a failed undo does not silently forget the operation).
    void pushBack(const Entry &entry);

    bool canUndo() const;
    Entry pop();
    // The most recent entry without removing it.
    bool peek(Entry *entry) const;

    // Redo branch. Only an undone operation can be redone, and each one is
    // replayed at most once until it is undone again.
    void pushRedo(const Entry &entry);
    bool canRedo() const;
    bool peekRedo(Entry *entry) const;
    Entry popRedo();
    void clearRedo();
    int redoSize() const;

    void clear();
    int size() const;
    int maxSize() const;
    void setMaxSize(int size);

private:
    void trim(QList<Entry> *entries) const;

    QList<Entry> m_entries;
    QList<Entry> m_redo;
    int m_maxSize = 64;
};

} // namespace UndoStack