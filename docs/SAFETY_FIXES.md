# File-operation safety: audit findings and fixes

This document answers the external audit of `main` at `e47e325` (27 November
2026). It lists each finding, what changed, and the regression test that proves
the new behaviour.

Verified on Linux (Ubuntu 24.04 amd64, Qt 6.4.2, libarchive 3.7.4) by building
`LISTISTA_BUILD_TESTS=ON` and running the off-screen CTest suite: **45/45
tests pass**. The GUI itself was not clicked through in this environment; the
unit tests call the same `FileOps`, archive and shred entry points that the Qt
commands use.

## Confirmed data-loss findings

### 1. Moving a file onto itself deleted the only copy

`Move here` in the folder a file already lives in copied the file onto itself
and then deleted the “source”, which was now the published copy.

- **Fix:** `TransferPlan` validates every job before the first write. An
  identity move is a no-op without an overwrite dialog; a folder cannot be
  moved or copied into itself or a subfolder; two selected items that would
  land on one destination are refused. `copyAllResult` and `copyUrisResult`
  share the check, so panel commands, paste and drag-and-drop all go through it.
- **Tests:** `TransferPlan` (same path, symlinked parent, folder into itself,
  duplicate names), `FileOps::moveToSameFolderKeepsFile`,
  `FileOps::moveFolderIntoItselfRejected`.

### 2. Symlinks and hard links could damage files outside the selection

Moving a folder symlink, emptying the trash, or securely deleting a link could
walk into or overwrite the real target.

- **Fix:** removal always classifies the entry with `lstat` semantics first
  (`TreeSnapshot::readLinkTarget`, `QFileInfo::isSymLink`) and removes the link
  itself. `removeTreeLocal` is the single removal path for moves, trash,
  restore and empty-trash. `FileShred::shredFile` removes a symlink instead of
  overwriting its target, and unlinks a file with more than one hard link
  instead of overwriting data shared with another name.
- **Tests:** `FileOps::moveSymlinkKeepsTargetContents`,
  `FileOps::emptyTrashKeepsSymlinkTarget`,
  `FileShred::shredsSymlinkNotItsTarget`,
  `FileShred::shredsFolderSymlinkNotItsTarget`,
  `FileShred::shredDoesNotOverwriteOtherHardLinks`.

### 3. A move could lose the last edit, empty files, links or metadata

The old move copied and then deleted the source after two `statPath` calls on
the same file, which compared nothing. Copying dropped `user.*` attributes,
timestamps and hard-link identity; directory moves always copy-and-delete, even
on one volume, and symlinks were stored with an absolute target.

- **Fix:** on one volume a move is a real `QFile::rename`, preserving
  everything. Cross-volume moves capture a `TreeSnapshot` of the source before
  copying, compare the destination against it (names, types, sizes, link
  targets and SHA-256 contents), compare the source again to catch edits made
  during the move, and only then remove the source. Metadata (permissions,
  access/modification times, `user.*` xattrs) is copied and verified. Relative
  symlink text is preserved exactly.
- **Tests:** `TreeSnapshot` (missing empty file, changed content, changed link
  target, missing link), `FileOps::movePreservesModeAndLinks`,
  `FileOps::moveKeepsSourceWhenItChangesDuringCopy`.

### 4. Failed extraction and archive self-collision destroyed files

Archive members were written straight to the final target, so a read error
truncated an existing file. A member named like the archive, copied into the
archive's folder with “Replace”, replaced the archive itself.

- **Fix:** archive, local, FTP/FTPS/SFTP and SMB fetches all write to a
  sibling and publish with `AtomicFile::publish`; a failure leaves the old
  target untouched. `copyUrisResult` refuses a job whose destination is a
  container archive being read, before anything is written.
- **Tests:** `TestArchive::failedExtractionKeepsExistingTarget`,
  `TestArchiveCopy::archiveMemberCannotReplaceOwnArchive`,
  `TestArchiveCopy::memberExtractsToAnotherFolder`, `AtomicFile` tests.

### 5. Editing a TAR destroyed modes and symlinks of untouched members

Only names, the folder flag, time and contents were stored, so a rewritten TAR
turned `0755` into `000` and a symlink into an empty file. The read loop also
accepted a truncated archive without checking for `ARCHIVE_EOF`.

- **Fix:** members keep file type, mode bits, symlink and hard-link targets,
  uid/gid and mtime. Short writes are errors. A read must reach `ARCHIVE_EOF`
  or the edit is refused. The rewritten archive is reopened and compared with
  what should be in it before it replaces the original, which is published
  atomically. Entry types Listista cannot write (devices, sockets, pipes) make
  the archive read-only with an explanation. Renaming onto an existing member
  is refused, and a file cannot replace a folder entry.
- **Tests:** `TestArchive::tarEditPreservesModeAndSymlink`,
  `TestArchive::renameEntry`, `TestArchive::unsafeEntryPathRejected`.

### 6. Delete could act on a neighbouring file with a trailing space

`VfsUri::parse` trimmed every URI, including URIs built from selected rows, so
`note.txt ` became `note.txt`. Clipboard paste also rebuilt local URIs through
percent-encoding.

- **Fix:** parsing no longer trims; only the address bar trims what the user
  types. Clipboard paste builds `file://` from the literal local path, and the
  cut marker lives in the clipboard data, not in a window flag.
- **Tests:** `VfsUri::trailingSpaceIsPartOfTheName`,
  `VfsUri::specialCharactersRoundTrip`, `VfsUri::unicodeRoundTrip`.

## Workflow findings from the interface review

| Finding | Fix | Test / verification |
|---|---|---|
| Sorting reordered rows without remapping the selection | Panel captures selected names and the current row, sorts, then reselects by name | `panel.cpp` sort handler; source inspection |
| Async folder change reused old row names | `DirModel::setUri` resets the model and clears rows before the scan starts | `dirmodel.cpp`; source inspection |
| Miller columns had a separate selection from the hidden view | `MillerColumnsView::selectedUris/currentName`, used by `Panel` for every command | `millercolumnsview.cpp`, `panel.cpp`; source inspection |
| Ctrl+X flag could turn an external copy into a move | Cut marker stored in the clipboard data and compared with the token this window wrote | `clipboardCopy`/`clipboardPaste`; source inspection |
| Undo entries were created before the job and could delete pre-existing data | Undo is written from the job outcome, only for destinations that did not exist, with a tree fingerprint checked again at undo time | `undoLast`, `runTransfer`; `TreeSnapshot::fingerprint` tested |
| Editor truncated the original before saving was confirmed, and a failed read opened an empty editor | Read failures keep the file closed; local saves go through `AtomicFile`; external changes are detected; upload failures keep the dialog and text open; read-only locations are shown as read-only | `AtomicFile` tests; source inspection |
| Trash failure mid-selection offered to delete the whole list; Restore used only the leaf name | `moveToTrashDetailed` reports per item and keeps undo for what succeeded; `restoreLocalPaths` matches the recorded original path | `FileOps::trashReportsPerItem`, `FileOps::restoreOnlyTheMatchingTrashEntry` |
| “Replace All” leaked from one job to the next | The conflict mode is a per-job object captured by that job's callback | `runTransfer`/`resolveConflict`; source inspection |
| A crash during replacement could leave the real name missing | Replacement uses one atomic rename of a fully written sibling; no backup name is exposed | `AtomicFile` tests |
| Search ran in the window thread, so a large tree froze the UI, and every stop looked the same | `SearchTask` runs `SearchScan` on a worker thread, polls Cancel for every entry, does not follow symlinked folders, and distinguishes limit, cancellation, completion and unreadable folders; content search is optional | `tests/test_searchscan.cpp`, `tests/test_searchtask.cpp` |
| Duplicate finding hashed on the UI thread | `tools.findDuplicates` runs in the background task runner with progress and cancellation, and reports failures | `tests/test_duplicatefinder.cpp`; `DuplicateFinder` cancel path |
| Remote/archive upload reported success without checking what arrived, and its loop could inject unsafe names | `FileOps::uploadUrisResult` validates names up front, asks the same conflict question, reads each uploaded file back and compares size and SHA-256, keeps the source unless that check passes, and reports skipped items and kept remote sources | `tests/test_upload.cpp` (including a backend that truncates every upload) |
| A file moved into an archive or server could not be brought back with Undo, even though the local source was gone | Uploads record source, destination and SHA-256; `edit.undo` runs on a worker, reads the copy back, verifies the digest, restores files and empty folders atomically, and only then removes the uploaded copies. A changed member, an unreachable server or an occupied original name stops the undo with the copies still in place | `tests/test_uploadundo.cpp` (move, copy, folder, changed member, missing member, occupied name, archive source) |
| An upload whose source lived inside an archive or on a server failed because its temporary file was deleted before the upload read it | The temporary file is kept until the upload finishes and removed explicitly afterwards | `tests/test_uploadundo.cpp` archive-source case |
| Moving an entry out of an archive or server only copied it and left the original behind | The local copy is completed first, then the original member is removed; a refused delete keeps both copies and reports it. Undo restores the member through the verified upload path and refuses a changed or renamed copy | `tests/test_moveout.cpp` (file, folder, refused delete, undo success and refusals) |
| Saving window geometry on exit rewrote the settings file from the strict reader, dropping unrelated keys it rejected (a Shelf collection with a space, an icon-view choice keyed by a URI) and still reported success | Session updates are merged into the file as QSettings sees it; preserved entries are written back unchanged, and only the new updates are validated. Missing or unreadable files are still refused | `tests/test_settingsafety.cpp` `updatePreservesKeysTheStrictReaderRejects` |
| Two layout names that differed only by a space vs underscore shared one settings key, so saving the second silently replaced the first | Keys are an injective Base64url encoding of the display name; the dialog lists stored display names, and saving a name migrates an older space-underscore entry instead of duplicating it | `tests/test_layoutstore.cpp` `keysAreUniqueForSimilarNames`; dialog listing source-reviewed |
| Text comparison forced Latin-1 files through UTF-8, turning different letters into the same replacement character and reporting "No differences"; two ~21 kB files could allocate a line matrix of tens of MiB on the UI thread | Invalid UTF-8 is detected before decoding and the user can choose Latin-1; the diff refuses inputs above a fixed two-million-cell work limit with a clear message before allocating, and the 4 MiB file-size check now runs before reading | `tests/test_textdiff.cpp` Latin-1 and work-limit cases; file-reading order source-reviewed |
| A permanent delete (when the trash is unavailable) and `Empty trash` destroyed data with no way back, and a store that ran out of trash space left the user choosing between "cannot delete" and "cannot undo" | A local delete now moves the entry into a per-session recovery bin (`RecoveryBin::take`): an atomic rename where possible, a verified copy across filesystems, with the original removed only after the copy matches. The journal records original path, stored path, bin folder and the entry's shape, so Undo restores deepest-first, Redo deletes again, and `file.emptyRecovery` is the only thing that frees the space for good. Preflight refusals leave everything untouched; a mid-way failure keeps what it could not take. Remote/archive deletes and shredding stay permanent and are documented as such. Because the undo journal is session-only, each stored entry also carries a small record beside it, and `Deleted files…` lists the bin from disk so an entry deleted before a restart can still be restored under the same shape check; an entry without a record is listed as unrestorable rather than guessed at. Restore and single-entry purge from that dialog run on the task worker with cancel and a per-entry report, and a purge record naming a path outside its own bin is refused rather than followed. One batch loop (`runEach`) backs both undo's restore and the dialog's restore/purge and owns the item accounting and per-entry problems, so the progress dialog and job report count each entry once, and a cancelled batch reports how many of the selection it actually handled | `tests/test_recoverybin.cpp` (32 cases, including listing after a restart, a missing record, a changed listed entry, an already-restored entry, a single purge with its record, an idempotent purge, a purge path outside its bin, one count per entry in restore and purge batches, the error prefix an undo report needs, a cancelled batch, and taking, restoring and purging with the bin on a different filesystem, which drives the copy-verify-delete branch) and two delete cases in `tests/test_redo.cpp`; the four commands source-reviewed |
| Repeating an undone operation could overwrite whatever now sits at the destination, or replay a stale record after the user edited the tree | `Redo::run` preflights every entry (source present, destination free, names unchanged), never invents a new name, replays transfers through the verified `FileOps` paths, refreshes the recorded digests and fingerprints, and reports a part-way stop as incomplete instead of recording a success. A refused undo also keeps its journal entry now | `tests/test_redo.cpp` (21 cases: every operation type, name collisions, missing source, missing local original, occupied destination, stale record); `tests/test_undostack.cpp` redo branch |
| A plain click changed the lister selection but not the active panel, so a toolbar command could act on the previously active side; switching tabs always activated the left panel | A mouse press or focus change inside a panel activates it, and each tab remembers the side that was active when it was last used | Source-reviewed only; no GUI test harness exists in this environment |
| A server password could be shared through an exported CSV, a saved Shelf collection, a saved workspace layout or the visible address | `Panel::displayFor` shows remote addresses through `VfsUri::redactCredentials`; CSV export, Shelf encoding and layout serialization strip the password while the in-session address keeps it for the connection. Existing saved values with credentials are still readable, and the next save writes them without the password | `tests/test_filelistexport.cpp`, `tests/test_shelf.cpp`, `tests/test_layoutstore.cpp`, `tests/test_vfsuri.cpp`; path-bar display source-reviewed |
| A recursive permission change copied the selected folder's whole mode onto every child (a 0600 private file inside a 0755 folder became 0775) | The dialog reports only the boxes the user actually changed; unchanged and partially checked boxes are left alone, so each child keeps its own bits. Children are still processed deepest-first | `tests/test_propertiesbatch.cpp` `appliesOnlyChangedFieldsRecursively` (0755 folder, 0600 private file, 0660 shared file) |
| A folder comparison that could not read a subtree returned no differences and the UI said the folders match; identical relative symlinks were reported as different | The walk checks readability per folder, records which side and path failed, marks the result incomplete and the UI says so instead of "match"; links are compared by the relative text they store, broken links included | `tests/test_foldercompare.cpp` relative-link, broken-link and unreadable-subtree cases (the unreadable case skips when run as root, which can read a mode-000 folder) |
| Opening two archive members with the same name handed both external programs the same local path, so the first showed the second's contents | Every opening gets its own temporary folder under `lister-open`, keeping the member name without sharing it | `tests/test_temporarycopy.cpp` (two archives, both `guide.txt`) |
| A `!` anywhere in a server path made the address parse as an archive (SFTP/FTP/SMB) | Only the `archive` scheme uses `!` as a member separator; network paths keep `!`, and an archive file whose own name contains `!` is split at the last `!/` | `tests/test_vfsuri.cpp` remote-`!` and archive-file-`!` cases |
| A queued remote delete ran `Vfs::remove(uri, true)` at execution time, so an entry added after the confirmation was deleted too, and a changed or unreadable entry could not be told apart from the approved one | `ConfirmedDelete::capture` records every approved path and the folder child sets through `Vfs::list`; `execute` re-reads each parent, checks type, size, date and child names, removes one path at a time with `recursive=false` deepest first, stops on a change, unclear identity or refusal, and returns a receipt with one row per path for success, stop, abort and no confirmation. `file.trash` shows the receipt in the warning box or in a `Delete receipt` box | `tests/test_confirmeddelete.cpp` (6 cases: new entry, changed size, unclear before and during, abort, no answer, SMB without size/date), `tests/test_windowui.cpp` `remoteDeleteKeepsNewEntryAndShowsPerPathReceipt` and `remoteDeleteWithoutAnAnswerShowsReceiptAndKeepsFiles` |
| The export dialog could export every visible file when the user had a selection but accepted the default | "Selected entries" is checked whenever the selection is non-empty; an empty selection checks "All visible" | Source-reviewed only; no GUI test harness exists in this environment |
| A move out of an archive or server deleted the original even when the download had been truncated | Before deleting, the copy is checked against the backend's listing: byte size when the backend reports one, a listed SHA-256 when available, otherwise a read-back whose hash must match. A mismatch fails that item, reports it and keeps both copies; a backend that reports no size falls back to the read-back check | `tests/test_moveout.cpp` truncating-download and wrong-digest cases |

Copy and move titles now name the destination folder. Moving local files
into an archive or remote folder is a real move after verification, and a
source that already lives in an archive or on a server is kept, with a note
on the completed job.

## Not fixed in this change

- Crash recovery cannot remove leftover hidden `.listista-*` staging files
  after a hard power loss. They contain complete or partial new copies only;
  the published name always holds one complete version.
- No interactive GUI test was run. The dialog interactions listed above were
  reviewed in source, not clicked through.

## Reproduce

    cmake -S . -B build -DLISTISTA_BUILD_TESTS=ON
    cmake --build build --parallel
    QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure

On a headless runner also set `QT_PLUGIN_PATH` to the Qt platform-plugins
folder. The three widget tests used to abort there because they had no
platform of their own; each now runs on the offscreen platform, like the other
window suites.

## Follow-up: interactive UI hunt (5 December 2026)

Rechecked on the same tree: 61 test programs, 573 checks, no failures. The
new `tests/test_windowui.cpp` builds the real `MainWindow` and drives this
layer; the settings rules are covered by `tests/test_settingsafety.cpp`.

- **A settings file that is not valid INI was replaced.** `updateSettings`
  checked `QSettings::status()` before reading anything, but QSettings parses
  lazily: the status is NoError until `allKeys()` (or a write) has read the
  file. The file therefore looked like an empty configuration and the update
  wrote over it. The read now happens first. **Test:**
  `SettingsSafety::updateRefusesAFileThatIsNotIni` (it fails without the
  fix, by construction: it asserts the update is refused and the bytes are
  unchanged).
- **A first run saved nothing.** The atomic writer refused when the
  configuration folder did not exist yet, and the only thing that used to
  create that folder was a raw `QSettings::setValue` for the default button
  bank. Every window write now goes through `SettingsSafety`, so the folder
  is created by the writer itself. **Test:**
  `TestWindowUi::firstRunSavesTheSession` (a fresh config path: the file
  must exist with `startup/source` after one window is closed) and
  `SettingsSafety::updateCreatesAMissingDirectory`.
- **The window's own writes bypassed the validated writer.** The workspace,
  the button bank, the keymap from Preferences and the Shelf collections
  were written with raw `QSettings::setValue`, so an unreadable file was
  replaced and the strict key rule was skipped. They now use
  `SettingsSafety::updateSettings` and report a refusal.
- **A window-wide Tab shortcut ate Tab everywhere.** A `QShortcut` with
  `Qt::WindowShortcut` is handled before the focused widget, so Tab stopped
  moving focus in the path bar, the filter bar and every other text field
  (the handler returned without doing anything). The shortcut is gone; a file
  list routes Tab through `ListerView::keyPressEvent`. **Test:**
  `TestWindowUi::tabKeyIsNotStolenFromTextFields`.
- **Menu items never showed their key.** The generated menus put the key in
  a tooltip, which a menu never displays. The item text now carries it after
  a tab, exactly as the context menus already did. **Test:**
  `TestWindowUi::menuActionsNameTheirKey`.
- **Changing a key left the menus and the toolbar stale,** showing the old
  key until a restart; rebuilding the bank would also have added a second
  toolbar. Both are rebuilt now and the bank replaces itself.
- **Dropping a symlink to a folder copied the tree.** `dropMimeData` used
  `QFileInfo::isDir()`, which follows the link; the drop now keeps it a
  link. **Test:** `TestWindowUi::droppedFolderSymlinkStaysALink`.

### Second pass, same day

Rechecked on the same tree: 61 test programs, 579 checks, no failures.

- **A new tab hid the panel the user was working in.** `newTab()` set
  `tab.active = source`, and `switchTab()` then activated the left panel; in
  Einn and Askr only the active panel is visible. `Tab::active` now follows
  the side that was active. **Test:** `TestWindowUi::newTabKeepsTheActiveSide`
  (it fails against the previous code: the active panel came back as the
  source one).
- **A workspace value that is not a number opened Tvískipt.**
  `loadWorkspace()` accepted `workspace/current` through `toInt()` without
  checking `ok`, so `smidja` became workspace 0 and the readable
  `workspace/id` was never read. **Test:**
  `TestWindowUi::unreadableWorkspaceFallsBackToTheId` (fails before: the
  destination panel stayed visible).
- **Saving through a symlink destroyed the link.** `AtomicFile::write()`
  staged next to the link and `rename()`d over it, so editing a symlinked
  file left a regular file and the real file unchanged. It now resolves the
  link and publishes next to the file it names; a dangling link is refused
  and left alone. **Test:**
  `TestAtomicFile::writeThroughSymlinkKeepsTheLink` (fails before: the link
  was no longer a symlink).
- **The editor rewrote every non-UTF-8 file.** `viewFiles` decoded with
  `QString::fromUtf8` and saved `toPlainText().toUtf8()`, so a Latin-1 file
  showed U+FFFD and Save rewrote it as UTF-8 even with no edit. It now reads
  and writes in the file's own encoding and refuses a save that would lose
  characters. **Test:** `TestTextDiff::latin1IsKeptForTheEditor` covers the
  new helpers; the dialog wiring is by inspection only (modal).
- **The editor rewrote every CRLF file with LF.** `QPlainTextEdit` holds
  only `\n`, so saving a file written on Windows changed every line even
  with no edit (checked against `QTextDocument`). The line ending is
  detected on read and put back on save; mixed endings are left alone.
  **Test:** `TestTextDiff::crlfIsKeptForTheEditor` (helpers); the dialog
  wiring is by inspection only (modal).
- **A tab tooltip and a Shelf tooltip showed a server password.** They now
  use `VfsUri::redactCredentials`, like the address bar, whose rule has its
  own test.
- **A local read-only file offered a Save** that replaced it through a
  rename; it is viewed now. The note no longer says the location is
  read-only when only the file is.
- **"Find files" turned a text size into a bound of zero:** "max size abc"
  became 0 bytes and searched empty files only. Every size and age field is
  validated before the search starts. Not testable off-screen (modal).
- **Saving a search bypassed the validated writer**; it now uses
  `SettingsSafety::updateSettings` like the other window writes.
- **The legacy keymap alias was resolved in the order `allKeys()` returned.**
  The INI backend lists keys sorted, which happened to put the new id first,
  so no wrong key was reproduced; the rule is now explicit (the current id
  wins) and covered by `TestWindowUi::legacyKeymapDoesNotOverrideTheNewId` as
  hardening.

## Follow-up: Linux bug hunt (5 December 2026)

Rechecked on the same tree: 60 test programs, 565 checks, no failures. Each
item below has a regression test that fails (or blocks forever) without the
fix.

- **A pipe, socket or device froze the window.** `QFile::open` on a pipe waits
  for a writer, so copying `/tmp`, reading checksums of a selection, the
  duplicate finder, compare, the preview, the editor or shredding could hang
  the whole application. Copy now recreates a pipe with its mode and
  timestamps and refuses a device or socket; every other reader checks
  `FileHash::isRegularFile` (which is `QFileInfo::isFile`, so a dangling
  symlink is still handled by its own path) or the same test before opening.
  **Tests:** `FileOps::copyRecreatesPipeWithoutOpeningIt`,
  `FileHash::pipeIsRefusedWithoutOpeningIt`,
  `FileShred::shredRefusesPipeWithoutOpeningIt`.
- **Empty trash left a dangling symlink behind.** `QDir::AllEntries` never
  lists an entry whose target stat fails, so the file stayed in `Trash/files`
  while its `.trashinfo` record was removed, and the folder never emptied.
  `QDir::System` is now included. **Test:**
  `FileOps::emptyTrashRemovesDanglingSymlink`.
- **Trashing replaced a dangling symlink that had the same name.**
  `QFileInfo::exists` follows the link, so a free name was seen and the
  rename replaced the link already in the trash. The same check is now used
  for the trash names, the restore candidates and restore-by-name.
  **Test:** `FileOps::trashKeepsDanglingEntryWithSameName`.
- **A merged folder replaced a dangling symlink without asking.** The nested
  conflict check used `exists` where `uniqueTarget` already used
  `exists || isSymLink`, so no dialog appeared and the copy took the link's
  name. **Test:** `FileOps::copyAsksBeforeReplacingDanglingSymlink`.
- **The filesystem root was refused as a destination base.**
  `PathSafety::staysWithin` compared against `base + "/"`, which is `//` for
  `/`, so nothing was ever contained in it. **Test:**
  `PathSafety::staysWithinRoot`.

## Follow-up: persisted state and the remaining window paths (5 December 2026)

Rechecked on the same tree: 62 test programs, 599 checks, no failures. The
session and view-toggle fixes were shown failing against the previous
`mainwindow.cpp` (`openTabsSurviveARestart`: saved settings had no
`session/tabs`; `sessionWithUnusableTabsIsSanitised`: one tab instead of two;
`hiddenPlacesSurviveARestart`: the Places column was hidden again); the new
pure APIs in `RenameBatch` and `SessionStore` could not compile before the
change, so their fail-before is the exact compiler error rather than a failing
run.

- **Only the active tab survived a restart.** `saveSession` wrote
  `startup/source` and `startup/dest`, so every other tab, its active side and
  the current tab were lost. `SessionStore` now stores every tab, and
  `restoreSession` rebuilds them; a missing or unreadable value still falls
  back to the old pair, an unknown tab kind is skipped and a missing folder
  reopens at home. **Tests:** `TestWindowUi::openTabsSurviveARestart`,
  `sessionWithUnusableTabsIsSanitised`, `TestSessionStore`.
- **A view toggle was forgotten at the next launch.** Hiding Places (or the
  folder tree, Shelf, Operations or shell dock) never reached QSettings, so
  the workspace's default came back. The toggles are now persisted when the
  user changes them and on a clean exit, and a value that is not a real bool
  keeps the workspace's own layout instead of hiding everything.
  **Test:** `TestWindowUi::hiddenPlacesSurviveARestart` (plus
  `unreadableViewToggleKeepsTheWorkspaceDefault`).
- **A batch rename could stop half way.** The loop renamed files one by one
  and only counted the failures, so an unsafe name, a duplicate target or an
  existing file left the folder partly renamed. `RenameBatch::check` refuses
  the whole batch first (with the reason) and orders the renames so a target
  is never occupied; `RenameBatch::run` puts the earlier renames back when
  one fails. **Tests:** `TestRenameBatch::existingTargetRefused`,
  `duplicateTargetsRefused`, `swappedNamesRefused`,
  `renamesRunAfterTheirTargetsMove`, `failedRenameUndoesTheEarlierOnes`.

- **Filtering reset the model after changing its rows.** `DirModel::setFilter`
  rebuilt `m_visible` and only then called `beginResetModel`, so a view that
  reads the row count while the model announces the reset sees the filtered
  rows under the old model (and Qt's own reset bookkeeping is out of order).
  The reset now comes first. **Test:**
  `TestSorting::filterResetsBeforeTheRowsChange` (fails before: row count 1
  at the reset instead of 3).

## Context-menu state and the model/view signal paths (5 December 2026)

Rechecked on the same tree: 62 test programs, 603 checks, no failures. The
three fixes below were shown failing against the previous `mainwindow.cpp`:
`contextMenuFollowsThePaneState` (`'!rename->isEnabled()' returned FALSE.
(Rename is offered enabled on an empty pane)`), `menusMarkTogglesAsChecked`
(`'toggleTree->isCheckable()' returned FALSE. (the folder tree command is
not marked as a toggle)`) and `menuBarFollowsTheActivePane`
(`'!rename->isEnabled()' returned FALSE. (the Files menu offers Rename on
an empty pane)`); 14 passed and 3 failed there.

- **A context menu offered commands that silently did nothing on an empty
  pane.** `createContextMenu` added every file command enabled, while each
  handler returns early when `selectedUris()` is empty. The requirement is
  now derived from the same `fileContextMenu()` list that builds the menu:
  a command needs a selection unless it is "Open in new tab", "Paste from
  clipboard" or "Save clipboard to file", and "Export file list" needs rows
  rather than a selection. **Test:**
  `TestWindowUi::contextMenuFollowsThePaneState`.
- **Toggles had no state in the menus.** Hiding the folder tree, Places,
  the Shelf or the hidden-file mode was a plain action, so a menu could not
  show whether it was on. The six toggle commands are now checkable and
  checked from the pane or dock they control. **Test:**
  `TestWindowUi::menusMarkTogglesAsChecked`.
- **The menu bar never updated.** It is built once at startup, so a command
  stayed enabled on an empty pane and a toggle kept its build-time check.
  Each generated menu now refreshes from the active pane on `aboutToShow`,
  like the context menus that are built per open. **Test:**
  `TestWindowUi::menuBarFollowsTheActivePane`.

Cleared as non-issues, with the code reason:
- There is no proxy model in `src`: `grep -rn
  "QSortFilterProxyModel\|QIdentityProxyModel"` finds nothing, and
  `Panel::selection()`/`selectedUris()`/`SelectionState` all map rows
  through the same `DirModel`, so a source-index/proxy-index mismatch
  cannot occur.
- The context-menu command context is read from `m_source`/`m_dest` and
  `activePanel()`, not from the `panel` argument, but `wirePanel` calls
  `setActivePanel(panel)` before `showContextMenu`, so the menu and the
  command always name the same pane.
- Sorting is not a stale-selection source: `Panel::setSort` captures the
  selected names and the current name before `DirModel::setSort` resets the
  model and restores both by name afterwards
  (`TestSorting::panelKeepsTheSelectionAndCurrentFileAcrossASort`).
- `ListerView::restoreSelection` and `Panel::restorePendingState` both skip
  rows that no longer exist (`indexOf(name) < 0`), so a reset cannot leave
  a cursor on another file.

## Automatic reloads keep the selection and current row (5 December 2026)

Rechecked on the same tree: 62 test programs, 604 checks, no failures.
Against the previous `panel.cpp`/`dirmodel.*` the new test failed with
`Actual (panel->currentName()): ""` and `Expected
(QStringLiteral("b.txt")): "b.txt"` at `test_windowui.cpp(597)`, with 17
passed and 1 failed; restored, 18 passed.

- **A reload from the folder watcher or an operation dropped the
  selection and the current row.** `DirModel::refresh()` reset the model,
  and Qt invalidates every index with it, so the pane came back empty
  while sorting and navigation already kept their place by name.
  `refresh()` now emits `aboutToReload()`; `Panel` captures the selected
  names, the current name and (in Miller mode) the open columns into the
  same `m_pendingState` a navigation uses, and `restorePendingState()`
  puts them back on the next `loaded`. **Test:**
  `TestWindowUi::automaticRefreshKeepsTheSelectionAndCurrent`.
- **A vanished current file left no cursor, and a vanished selected name
  could have named another row.** The restore already skips names whose
  `indexOf` is negative; it now also sets the current row to the first
  entry when the remembered current file is gone, and an empty pane
  restores nothing. The same test covers the deleted-file case
  (`b.txt` removed: selection becomes `c.txt`, current becomes `a.txt`).

## Every rescan, not only refresh(), keeps the place (5 December 2026)

Same tree: 62 test programs, 605 checks, no failures. Against the previous
commit the new test failed with `Actual (panel->currentName()): ""` and
`Expected (QStringLiteral("b.txt")): "b.txt"` at `test_windowui.cpp(653)`,
17 passed and 2 failed before the fix; restored, 19 passed.

- **The hidden-file toggle, the filter and the sort still dropped the
  selection and current row.** Only `DirModel::refresh()` announced a
  reload, and a rescan already in flight could consume the captured state
  for a new one. `aboutToReload()` is now emitted at the reset itself:
  `applyScan()` emits it only when the scan is for the folder the rows
  already show (`m_loadedUri`), `applyFailure()` does the same, and
  `setFilter()`/`setSort()` emit before their synchronous reset.
  `setSort()` also emits `loaded()` so the by-name restore runs on the new
  order. A load of a different folder stays silent, leaving the
  navigation's remembered state to restore. **Tests:**
  `TestWindowUi::hiddenToggleAndFilterKeepTheSelectionAndCurrent` covers
  the dotfile appearing and disappearing, a filter hiding a selected name
  and the current file (dropped, cursor on the first row), clearing the
  filter, and a filter hiding both.

## Every Miller column keeps its place (5 December 2026)

Same tree: 62 test programs, 606 checks, no failures. With only the
per-column capture/restore stripped from `millercolumnsview.cpp`
(accessors kept so the binary links), the new test failed with
`Actual (columnCurrent(miller, 0)): ""` and
`Expected (QStringLiteral("sub1")): "sub1"` at `test_windowui.cpp(769)`,
2 passed and 1 failed; restored, 20 passed in that binary.

- **A Miller rescan dropped every column's selection and current row.**
  `setShowHidden()`, `setFilter()` and `setSort()` hand the change to each
  column's `DirModel`, whose reset invalidated the view's indexes, so only
  the rightmost column came back (through `Panel`).
  `MillerColumnsView` now captures each column's current name and selected
  names on that column model's `aboutToReload` and restores them on its
  `loaded`, through the single `restorePlace()` helper that
  `restoreSelection()` also uses. `restorePlace()` skips names that are
  gone, puts a vanished current entry on the first row, and does nothing
  for an empty column. **Test:**
  `TestWindowUi::millerColumnsKeepTheirPlaceAcrossRescans` opens three
  columns, hides the dotfiles (dropped from the selection, the vanished
  current falls on `s2.txt`), filters by `s`, clears the filter, and
  filters by `root` (columns 1 and 2 empty, column 0's cursor on
  `root.txt`).

## Drops between panes and row tooltips (5 December 2026)

Same tree: 62 test programs, 607 checks, no failures. With `dirmodel.cpp`
and `listerview.cpp` at the previous commit the new test failed twice:
`'!tooltip.isEmpty()' returned FALSE` at `test_windowui.cpp(849)` and,
with only the drop validation stripped, `'!dropOn(source->view()->viewport(),
folderMime.get(), Qt::MoveAction)' returned FALSE. (empty)` at
`test_windowui.cpp(896)`; restored, 21 passed in that binary.

- **Rows had no tooltip.** `DirModel::data()` answered no
  `Qt::ToolTipRole`, so the view had nothing to show and a row's tooltip
  could only fall back to the model's display text. It now returns the
  entry's credential-redacted URI.
- **Drops were accepted with no validation and copied by default.** A drop
  on a file row was treated as a drop on the pane's folder, a drop back
  into the source folder still emitted a transfer (a move would delete the
  source), and `ListerView` forced `Qt::CopyAction` so dragging between
  panes copied instead of moved. `dropMimeData()` now refuses a non-folder
  parent, a non-folder or unwritable local target, a folder dropped into
  itself, and a *move* whose target is the entry's own folder; invalid
  items of a mixed selection are dropped and the drop is refused when none
  remain. `ListerView` proposes `Qt::MoveAction`, so Ctrl/Shift still
  asks for a copy. **Test:**
  `TestWindowUi::dropsBetweenPanesAndTooltips` synthesises
  `QDragEnterEvent`/`QDropEvent` on the real list viewports and asserts
  the file system and both listings, the invalid drops and the tooltip.

## Multi-file, copy and stale-payload drops verified (5 December 2026)

Same tree: 62 test programs, 608 checks, no failures. No production
code changed in this pass: `TestWindowUi::multiFileDropsAndStaleMime`
passed against the previous commit, so the item loop, the invalid-item
filter and the `Qt::MoveAction`/`Qt::CopyAction` handling added there
already cover the remaining hard cases. The test now locks them in:

- a two-file selection moved with a real `QDropEvent` (`MoveAction`);
- a copy through a real `Qt::CopyAction` event, both with Ctrl and
  without a modifier, leaving the sources in place;
- a payload captured before a source-model reset, dropped afterwards;
- an invalid item mixed into a payload is skipped and a payload with no
  valid item changes nothing.

The only failure seen while writing it was the test's own row-count
expectation (`'dRow.isValid()' returned FALSE`), fixed in the test.

## Cross-filesystem and unwritable drops (5 December 2026)

Same tree: 62 test programs, 609 checks, no failures. With
`dirmodel.h`, `dirmodel.cpp` and `mainwindow.cpp` at the previous
commit the new test failed with
`'!window.statusBar()->currentMessage().isEmpty()' returned FALSE. ()`
at `test_windowui.cpp(1177)`; restored, it passes.

- **An unwritable destination was refused silently.** `dropMimeData()`
  returned false for a target that cannot be written, so the drop looked
  like a no-op. It now emits `dropRefused(reason)` and the window shows
  it in the status line. The source file, both listings and the source
  selection are left as they were. **Test:**
  `TestWindowUi::crossFilesystemAndUnwritableDrops` drops onto `/sys`.
- **Cross-filesystem moves and copies already worked.**
  `FileOps::moveLocalEntry()` tries `QFile::rename()` first and falls
  back to the copy-verify-delete path on `EXDEV`, and
  `copyRecursivelyImpl()` writes the copy; the new test proves both by
  moving and copying between `/tmp` and a `/dev/shm` tmpfs (different
  `st_dev`) with real drop events and compares the bytes. No production
  change was needed for this half.

## A read-only copy refuses in the status line (5 December 2026)

Same tree: 62 test programs, 610 checks, no failures. With only
`src/mainwindow.cpp` at the previous commit the new test failed with
`Actual   (window.statusBar()->currentMessage()) : "Copying 1 item to /sys"`
against `Expected (DirModel::refusalMessage(dest->uri())) :
"Cannot write to file:///sys."` at `test_windowui.cpp(1215)`; restored, it
passes.

- **F5 and "Copy here" answered a read-only destination with a modal
  box.** `runTransfer()` used `QMessageBox::information`, which blocks the
  whole window and cannot be dismissed from a queued job. It now refuses in
  the status line with `DirModel::refusalMessage()`, the very words a drop
  gets, so the drop and the key press read alike.
- **The local check now matches the drop's.** `Vfs::writable()` asks the
  backend, and `LocalBackend::writable()` is always true, so a read-only
  local folder was never refused: the copy was attempted and failed.
  `runTransfer()` now uses `QFileInfo::isWritable()` for a local
  destination, the same test `dropMimeData()` makes. **Test:**
  `TestWindowUi::readOnlyCopyIsRefusedInTheStatusLine` selects a file,
  copies into `/sys` and compares the status line with the drop's message,
  then checks the source file and both listings are untouched.

## A read-only New folder, Rename and Compress refuse in the status line (5 December 2026)

Same tree: 62 test programs, 611 checks, no failures. With only
`src/mainwindow.cpp` at the previous commit the new test never reached its
first command assertion: the old modal box blocked the headless run until
`timeout` killed it after 20 s (no PASS line, SIGTERM at
`readOnlyCommandsRefuseInTheStatusLine`); restored, it passes in 45 ms.

- **New folder, Rename and Compress answered a read-only folder with a
  modal box.** All three used `QMessageBox::information` with "This location
  is read-only.", which blocks the whole window and cannot be covered by a
  headless run. They now refuse in the status line with
  `DirModel::refusalMessage()`, the very words a drop and F5 already use.
- **One shared writability check.** `Vfs::writable()` asks the backend, and
  `LocalBackend::writable()` is always true, so every command that asked it
  treated `/sys` as writable and went on to build a path the filesystem then
  refused. New `Vfs::writableLocation()` checks a local folder with
  `QFileInfo::isWritable()` and asks the backend for an archive or a server;
  `DirModel::dropMimeData()`, `MainWindow::runTransfer()` and the three
  commands now all use it, so the drop, F5 and the menu commands can never
  drift apart. **Test:**
  `TestWindowUi::readOnlyCommandsRefuseInTheStatusLine` points both panes at
  `/sys`, runs `file.mkdir`, `file.rename` and `file.compress`, and compares
  each status line with the drop's message while both listings stay put.

## No command reports read-only with a modal box (5 December 2026)

Same tree: 62 test programs, 611 checks, no failures. With only the New file
and Move to trash blocks in `src/mainwindow.cpp` reverted to the old modal
path, the test passed the folder-creation assertions and then hung at the New
file command until `timeout` killed it after 20 s (SIGTERM, no PASS line;
`-v2` showed the last check at the `file.mkdir` refusal on line 1255);
restored, it passes in 48 ms.

- **New file and Move to trash still answered a read-only folder with a
  modal box.** Both used `QMessageBox::information` with "This location is
  read-only." and `Vfs::instance().writable()`, which answers true for every
  local path. They now use `Vfs::writableLocation()` and report
  `DirModel::refusalMessage()` in the status line, like New folder, Rename,
  Compress, F5 and a drop.
- **The rest of the cleanup.** "Save clipboard to file", "Convert image…",
  "Extract to new folder" and the panel footer's read-only marker used the
  same backend-only check, so they treated `/sys` as writable; they now share
  `Vfs::writableLocation()` too. A search for
  `QMessageBox…Read-only` finds no match left in `src/`. **Test:**
  `TestWindowUi::readOnlyCommandsRefuseInTheStatusLine` now also runs
  `file.newFile` and `file.trash` against `/sys` and compares their status
  messages with a drop's.
