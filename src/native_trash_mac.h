#pragma once

#include <QString>

// The system Trash on macOS, through the call Finder uses. Kept in a small
// Objective-C++ file because NSFileManager is the only platform API that moves
// an item to the Trash and says where it landed.
namespace NativeTrashMac {

// Moves `path` to the Trash of its volume. On success `storedPath` is the URL
// the system returned for the item in the Trash. On failure the item stays
// where it was and `error` says why.
bool moveToTrash(const QString &path, QString *storedPath, QString *error);

} // namespace NativeTrashMac
