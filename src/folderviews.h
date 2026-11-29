#pragma once

#include <QString>

// Per-folder display modes: the Qt port of Listi's "Remember a folder's view".
//
// Listista used to keep one global icon/details choice and quietly pinned the
// two visible folders whenever it was toggled, while Miller columns were not
// remembered at all. Here a folder can carry its own mode, and every folder
// without a record follows one default. The module is widget-free so the rules
// can be tested without a window.
namespace FolderViews {

// The views a panel can have, matching Listi's five: Details is the sortable
// lister, Icons and Large icons are compact and large icon grids, Thumbnails
// draws real image previews, and Miller columns replaces the lister with the
// column browser. A folder can remember any of them.
enum class Mode { Details, Icons, LargeIcons, Thumbnails, Miller };

QString name(Mode mode);
bool fromName(const QString &text, Mode *mode);

// The mode a panel starts in and a location without its own record opens with.
Mode defaultMode();
void setDefaultMode(Mode mode);

// The mode remembered for one location, if the user asked for one. A record
// that no longer parses counts as absent rather than being trusted, and the
// icon/details keys older versions wrote are still honoured.
bool storedMode(const QString &uri, Mode *mode);

// Remember `uri` as opening in `mode`, replacing an earlier record, and forget
// it again so the location follows the default. `forget` reports whether a
// record was actually removed, so a command can say so honestly.
void remember(const QString &uri, Mode mode);
bool forget(const QString &uri);

// storedMode() when the location has one, otherwise defaultMode().
Mode modeFor(const QString &uri);

// The settings key a location's record lives under. Exposed because tests and
// the migration from the old per-folder icon flag both need the same key.
QString settingsKey(const QString &uri);

} // namespace FolderViews
