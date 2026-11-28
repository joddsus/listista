#pragma once

#include <QString>

#include "fileops.h"
#include "undostack.h"

// Repeats a file operation that was undone. The journal entry already says what
// the operation did, so redoing it means applying that description again, with
// the same rules the first run followed: nothing changes until the preflight
// passes, every changed destination is verified, and a failure part-way is
// reported instead of being recorded as a finished operation.
//
// Kept free of widgets so the whole path can be driven from tests, exactly like
// the undo path it mirrors.
namespace Redo {

enum class Status
{
    Done,    // the operation was applied again in full
    Refused, // nothing changed (preflight said no, or the action failed cleanly)
    Partial, // something changed, but not everything: do not record a success
};

// Applies `entry` again. `entry` is updated in place with what the new run
// actually produced (new trash names, new move-out fingerprints, new
// destination URIs), so the caller can put it back on the undo list.
Status run(UndoStack::Entry *entry, QString *error,
           const FileOps::Progress &progress = FileOps::Progress());

} // namespace Redo
