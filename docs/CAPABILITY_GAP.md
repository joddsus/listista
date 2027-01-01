# Capability Gap Audit: Qt Listista vs. Haiku Listi

Pinned reference: Listi `0.32.1` (`kambuziarendal/listi`, branch
`work/format-review-20261118`, commit `d383d23`). See `docs/PORTING.md`
for the full parity matrix and platform status.

## 1. Features Listi has that the Qt port lacks (or only partially has)

| Capability | Listi 0.32.1 | Qt Listista | Status |
|---|---|---|---|
| BFS attributes / Tracker metadata | yes | n/a (Haiku-only) | Non-goal for Qt |
| ARJ / CAB / LHA / RAR5 archive *writers* | yes | readable only | Blocked: libarchive has no writers |
| SMB against a real server | partial (untested) | code present, never run | Blocked: no libsmbclient / server in env |
| Archive in-place editing of split sets | yes | refused (read-only) | Intentional: prevents flattening parts |
| Properties on multiple files / recursive chmod | yes | multi-file editor with aggregate summary and recursive apply | Closed |
| Undo / redo of file operations | yes (implied) | undo reverses rename, mkdir, trash, copy, local move, uploads into an archive or server, moves out of one, and moves between two archives or servers (`edit.undo`, Ctrl+Z). Redo replays any of those undone operations (`edit.redo`, Ctrl+Shift+Z or Ctrl+Y), refusing rather than overwriting when a destination is taken or a source is gone | Closed, tested |
| Cross-location move works in both directions | yes | moving local entries into an archive/server removes the local source after verification, and moving archive/server entries to a local folder removes the original member only after the download matches the backend's listing (size, listed digest or a read-back hash). Moving between two archives/servers stages each entry locally, verifies it against its source listing, uploads it with a read-back check and only then removes the original | Closed, tested; a truncated download, a truncated upload, or a backend that refuses delete keeps both copies and reports it |
| Undo of a move between two archives/servers | yes (implied) | reads the destination copy back, checks the digest recorded at move time (SHA-256 for a file, a sorted manifest hash for a folder), uploads it back with read-back verification and removes the destination copy; refuses when the copy changed or the original name is taken | Closed, tested |
| Undo of a move out of an archive/server | yes (implied) | checks the local copy against its fingerprint, puts it back through the verified upload path and removes the local copy; refuses if the copy changed or the name is taken again | Closed, tested |
| Undo of an upload into an archive/server | yes (implied) | reads each uploaded copy back, checks the SHA-256 recorded at upload time, restores moved files and empty folders atomically, then removes the uploaded copy | Closed, tested |
| Undo of a permanent delete / emptied trash | yes (implied) | a local permanent delete and `Empty trash` move the entries into a per-session recovery bin under the data folder (a rename, or a verified copy across filesystems) and write a record beside each entry with its original path and shape, so Undo puts them back, Redo deletes them again, `Deleted files…` browses and restores them even after a restart, and `Empty deleted files` finally frees the space | Closed, tested; remote/archive permanent deletes stay permanent |
| Content (full-text) search | name/ext/size/date filters | optional search inside text files, on a worker thread (local files only, plain-text name mode) | Closed, tested (beyond Listi) |
| Search inside archives and remote folders | recursive search in the current folder | the same name/extension/size/date filters (plain text, glob whole-name or regex any-part, invalid pattern reported first) walk the archive or server through the VFS, on a worker thread with Cancel; results are a sortable multi-select table with Open, Show in folder, Copy path and Send to Shelf, worker-collected sizes/dates, unknown values last and redacted remote addresses | Closed, tested; content search stays local-only |
| Search, checksums and duplicate finding never block the window | file scans are short and UI-driven | `SearchScan`/`SearchTask`, `FileHash` jobs and `DuplicateFinder` run on `QtConcurrent` with progress, Cancel and partial results | Closed, tested |
| Remote/archive uploads are verified, not trusted | upload reports success after the server accepts bytes | every uploaded file is read back and compared (size and SHA-256); a local source is removed only after that check | Closed, tested |
| SSH key authentication for SFTP | yes | private key, optional passphrase, known_hosts verification | Closed |
| Live local folder refresh | yes (file monitoring) | debounced watcher on the open local folder | Closed for local folders; remote/archive refresh manually |
| Remember a folder's view | yes (Details, Icons, Large icons, Thumbnails or Miller columns; save it for the folder or return it to the default) | Details, Icons, Large icons, Thumbnails and Miller columns can each be remembered per folder (`view.rememberView`) and forgotten to follow the default (`view.forgetView`); the last chosen view becomes the default for unremembered folders, and the old global/per-folder icon flag is still read (as Thumbnails, the look it used to mean) | Closed, tested for all five views |
| Details / Icons / Large icons / Thumbnails display modes | yes | five panel modes: sortable details list, a 32 px icon grid, a 64 px large-icon grid, and a 128 px Thumbnails grid that decodes real previews for images; Miller columns is the fifth. Icons and Large icons use file-type icons and never read picture data | Closed, tested |
| Sort order (Name, Size, Modified, Type; either direction) | yes | both panels, all five views, from the View menu or palette; the choice survives a restart | Closed, tested (`tests/test_sortstate.cpp`, `tests/test_sorting.cpp`, `tests/test_sortcommands.cpp`). Type groups by the case-folded last suffix, with folders first and suffixless names before the rest; it is extension grouping, not a MIME lookup |
| Select files of same type (extension, compound suffixes) | yes (case-insensitive extension; folders and links excluded; compressed-TAR suffixes distinct) | yes (Selection menu and palette; works in every view including filtered Miller columns) | `TypeSelection` treats `.tar.gz` and friends as one type, keeps `.gz` separate, treats a leading dot as a hidden name, and excludes folders, symlinks and unreadable rows. The command compares the visible rows through `DirModel::entriesForRows()`, so a filtered list cannot select the wrong entries. Covered by `tests/test_typeselection.cpp` |
| All / None / Invert selection over the visible list | yes | Select all (Ctrl+A), Select none (Ctrl+Shift+A) and Invert selection (Ctrl+Shift+I) act on the active panel's visible list, including the rightmost Miller column; filtered and hidden entries never join | Closed, tested (`tests/test_selectionstate.cpp`, `tests/test_selectioncommands.cpp`) |
| Go to root, desktop and trash | yes (Go menu: Parent, Root, Home, Desktop, Disks, Trash) | yes for Root, Home, Desktop and Trash (`lister.root`, `lister.home`, `lister.desktop`, `lister.trash`); Disks maps to the Places volume list and the root | `GoLocations` resolves each target on demand and reports a missing desktop or trash instead of creating it; `MainWindow::goToTarget()` moves only the active panel, and a panel already at the destination is not reloaded or given a history entry. Covered by `tests/test_golocations.cpp` |
| Back / Forward / Up returns to the same file and selection | yes | every history entry stores the current name, the selected names and the open Miller columns; Back and Forward restore them after the folder loads, and Up selects the folder that was just left | Closed, tested (`tests/test_navigationhistory.cpp`) |
| Selection summary tells folders, links and unknown sizes apart | yes (selected file bytes; folder/link counts; unavailable sizes distinguished) | yes (active panel, all five views, Flat View and Miller columns; folder contents and link targets never counted, unreadable rows never counted as bytes) | `SelectionSummary` classifies the selected entries with the same rule as `DirModel::visibleCounts()`, counts bytes only for regular files with a reported size, and labels rows whose size the backend did not report instead of adding zero. `DirModel::entriesForRows()` and `Panel::selectedEntries()` feed both layouts. Covered by `tests/test_selectionsummary.cpp` |
| Same folder in other panel | yes (Go > Same folder in other panel) | yes (Windows menu and palette; the active panel keeps focus, and Flat View and Miller columns use the folder being read) | `panel.sameFolder` hands the active panel's URI to the other panel through `Panel::setUri()`, refusing a hidden other panel or one already showing that folder. Covered by `tests/test_samefolder.cpp` |
| Split listing summary: total, folders, files, symlinks and unreadable entries | yes | the active/focused panel footer starts with all five counts, from the visible model; hidden files, name filters, all five views, Flat View and Miller columns are honoured, and an entry that fails its stat is shown and counted as unreadable | Closed, tested (`tests/test_statuscounts.cpp`) |
| Icon-lookup device-open avoidance | Haiku-specific perf | n/a | Not applicable |
| Move onto itself is a no-op; no folder into itself | yes | preflight `TransferPlan` before every local job | Closed, tested |
| Symlinks/hard links never followed by delete, empty trash, shred | yes | link-safe removal and unlink-only shred | Closed, tested |
| Cross-volume move keeps source until a verified copy exists | yes | `TreeSnapshot` verification of names, types, links, contents and metadata | Closed, tested |
| Archive/remote download never truncates the target on failure | yes | staged sibling + `AtomicFile` atomic publish | Closed, tested |
| Archive edit preserves modes, symlinks and untouched members | yes | types, modes and links kept; result reopened and verified before replace | Closed, tested |
| Extraction goes to a new “... extracted” folder | yes (no silent merge) | yes: `file.extract` (“Extract to new folder”) creates `<archive name> extracted` in the destination and extracts there, choosing `... (2)` when that name exists | `uniqueChildFolder()` picks a free name, so a second extraction never replaces the first; the recognized archive suffix (compound included) is stripped for the base name; a selection without an archive is refused before any folder exists. Covered by `tests/test_archiveextract.cpp` |
| URIs from selected rows are byte-exact (trailing spaces etc.) | yes | no trimming in `VfsUri::parse`; only the address bar trims typed text | Closed, tested |

Notes:
- Per-panel shell (Listi's optional command field) is implemented in Listista
  as `view.toggleShell`: one command line and transcript per panel, following
  that panel's local folder. It deliberately has no pseudo-terminal, so
  full-screen terminal programs are outside its scope.
- Parity on the core workflow (two panels, copy/move/mkdir/rename/trash,
  archives browse/read/write, FTP/FTPS/SFTP, SMB code, search, compare,
  workspaces, Shelf, Miller columns, job reports, named layouts, external
  tools, clipboard-to-file, image drops, move recheck) is effectively
  complete; see `docs/PORTING.md`.
- SFTP key authentication is implemented in `SshAuth` and applied to every
  libcurl SFTP handle, including saved session URIs. The private key and
  known_hosts paths are remembered; a key passphrase is never written to disk.
- Multi-file properties and recursive permission changes are implemented in
  `PropertiesBatch`, with mixed permission bits shown as partially checked.
- Local panels watch their folder through `FolderWatcher`; bursts of changes
  are coalesced into one reload. Only the displayed folder is watched, and
  remote/archive locations continue to refresh on demand.
- The external file-operation safety audit is answered in
  `docs/SAFETY_FIXES.md`, with each finding, its fix and the regression test
  that proves it. The off-screen suite now has 59 tests.
- Search runs in `SearchTask` on a worker thread, so a huge tree no longer
  freezes the window; Cancel is polled for every entry and partial results,
  the 5000-match limit and unreadable folders are reported separately. The
  optional content search reads only text files below a size limit.
- Search also works inside archives and on FTP/FTPS/SFTP/SMB folders: the
  scan lists each folder through the VFS instead of `QDir`, still on a worker
  thread with per-entry cancellation. A folder that cannot be listed (bad
  archive, dropped connection, permissions) is reported while matches from the
  rest of the tree are kept, and a result navigates to its archive/remote
  parent. Content search is genuinely local-only: downloading every file to
  grep it is not a search, so the dialog disables that option and the scan
  records `contentSearchSkipped` rather than pretending it matched. Hidden
  files follow each backend's listing rules, and sizes/dates are whatever the
  backend reports.
- Uploads into archives, FTP/SFTP and SMB are verified by reading the file
  back and comparing SHA-256 and size. Moving a local file or folder there
  deletes the source only after that comparison; a source that already lives
  in an archive or on a server is kept deliberately and the completed job says
  so. A backend that truncates an upload now fails the job instead of losing
  data silently.
- Checksums and duplicate detection run through the same background task
  runner as copies, with progress and a working Cancel button (the duplicate
  scan polls cancellation while walking and hashing).
- Moves cross locations in both directions. `Move here` with a local target
  copies the archive/remote entry out first, then checks the copy against what
  the backend listed: the reported size, a listed SHA-256 when there is one, and
  otherwise a second read-back whose hash must match. Only a matching copy
  causes the original member to be removed. A truncated or mismatched download,
  a read-only archive format or a server that refuses deletes leaves both copies
  and the job reports that item as failed instead of a finished move. The reverse direction uses the verified upload
  path. Undo of a move out checks the local copy's fingerprint, uploads it back
  with read-back verification and removes the local copy; a changed copy or an
  occupied original name stops the undo with the local copy still in place.
  A move between two archives or servers is a real move too: the entry is
  staged in a private temporary folder, checked against what its source backend
  lists, uploaded with the same read-back check as any other upload, and only
  then removed from its source. A truncated download, a truncated upload or a
  backend that refuses the delete stops that item with both copies still in
  place, and the job says the item failed instead of pretending it moved. Only
  when every entry succeeded does the job offer Undo, which repeats the same
  verified transfer in the other direction after checking that the destination
  copy still matches the digest recorded when it was moved, so an edited copy or
  a re-taken original name stops the undo with nothing changed. Moving a folder
  this way also carries empty folders; the digest is a hash of the whole tree,
  so any added, removed or edited member is detected before the undo starts.
- Permanent deletes are recoverable within the session. A local delete that
  cannot go to the freedesktop trash (no trash in the container, a network
  home) now moves the entry into a private recovery bin instead of unlinking
  it: a rename when the bin is on the same filesystem, a verified copy when it
  is not. `Empty trash` uses the same path. The journal records the original
  path, the stored path and the entry's shape (names, types, sizes,
  timestamps, link text — no file contents are read, so deleting a large
  folder stays a rename), which is what Undo and Redo check. Undo restores
  deepest path first, refuses a copy whose shape changed or an original name
  that is occupied again, and treats an entry that is already back as done so a
  retried undo cannot get stuck. `file.emptyRecovery` ("Empty deleted files") is
  the only thing that really frees the space; it covers every session's bin,
  including ones left by earlier runs. The journal is session-only, so each
  stored entry also carries a small record beside it (original path, shape,
  whether it was copied) and `file.recoveryBin` ("Deleted files…", Files menu
  and palette) lists the bin straight from disk: a delete from yesterday can be
  restored without the journal, with the same shape check and the same honest
  refusals. Restoring or deleting a selection runs as a background task like
  every other file operation (a restore may be a cross-filesystem copy, and a
  purge walks the entry) with progress, cancel and a per-entry report of what
  was left in the bin and why; "Delete selected for good" purges one or a few
  entries without emptying the whole bin, after a confirmation. An entry whose
  record is missing or whose original name is taken is
  listed and explained instead of being guessed at; an entry already back is
  not listed, and restoring it again counts as success rather than a failure. A
  remote or archive entry has no local bin, so such a delete stays permanent and
  is not journaled. A network delete is no longer recursive from the job: the
  user approves a captured list, each path and folder child set is checked
  again before a non-recursive remove, a new entry after the confirmation
  stays, and the receipt gives one outcome per path also on stop, abort and a
  missing answer (`src/confirmeddelete.cpp`, `tests/test_confirmeddelete.cpp`,
  `tests/test_windowui.cpp`). Shredding also stays permanent by definition.
- Uploads are undoable. An upload records where each file and folder came
  from, where it went and the SHA-256 of every file. `edit.undo` reads the
  copies back on a worker thread, refuses the whole undo if a copy changed or
  an original name is taken again, restores moved files through a staged
  sibling and only then removes the uploaded copies. A copy whose source was
  deliberately kept is only removed after the same check. Restored files keep
  the permissions of the copy that came back; the original timestamp,
  ownership and any folder permission bits are not restored. A permanent
  delete has its own recovery path (see the note below), so it is undoable too
  while the recovery bin still holds the entry.
- Remaining "partial" items are either Haiku-specific, blocked by missing
  libraries/servers, or deliberate safety choices (split archives stay
  read-only).
- The recovery bin costs disk space until it is emptied, and a delete that
  crosses filesystems costs a full copy. Its shape check notices edits and
  replacements that change names, types, sizes, timestamps or link text; a
  rewrite that preserves every one of those values would not be detected.
  This is a deliberate trade: verifying contents instead would read every
  byte of every deleted file.

## 2. Security advantages already present in the Qt port

- `PathSafety` module: safe path components, relative-path containment,
  sanitisation, reserved Windows device names, control-char rejection.
- `PathSafety::staysWithin` / `safeJoin`: destination containment for
  untrusted remote and archive entry names (zip-slip / path-escape defense).
- Remote URI validation (`RemoteUri`): scheme/host/port/credential/path
  validation before building connection URIs; credentials redacted from
  bookmarks and saved session URIs.
- Settings safety (`SettingsSafety`): key/value validation, bounded value
  sizes, atomic writes, unreadable-file preservation, backup/restore.
- Settings migration preserves an existing but unreadable settings file.
- Transactional copy: staged temp file, read-back SHA-256 verification before
  publishing, permission/timestamp restore.
- Move destination recheck (`MoveRecheck`): size + mtime + device + inode +
  SHA-256 before source removal.
- Secure deletion (`FileShred`): multi-pass overwrite + `fsync` before unlink.
- Archive entry path cleaning and split-archive detection; unwritable formats
  (ARJ/CAB/LHA/RAR5) rejected with a clear message instead of mislabelling.
- Checksums command (SHA-256 digests to clipboard) and duplicate finder.
- Mass rename blocks unsafe result names.
- Credential redaction in bookmarks/session restore.

## 3. Functions unique to the Qt port (beyond Listi)

- Command palette (`Ctrl+K`) and shortcut sheet (`Ctrl+Shift+K`).
- Rebindable keys via INI + Preferences dialog.
- Folder compare with optional SHA-256 and extension filter.
- Duplicate-file finder and unified text diff viewer.
- Secure delete command.
- Checksums-to-clipboard command.
- External tools editor and named workspace layouts.
- Session Shelf with whole-Shelf copy/move through the operation queue.
- Job reports with throttled Operations dock, per-job cancel, clear-finished,
  double-click to open.
- Miller columns as a full panel view mode (not a dock).
- Shelf accepts context-menu sends and drag-and-drop from Listista or external apps.
- Terminal launcher detects common terminal emulators and passes the active folder safely.
- Clipboard-to-file and image-drop conversion.
- Path-safety validation in New folder / Rename.
- Keep both conflict handling in copy/move (unique destination names).
- Off-screen testable pure modules (PathSafety, RemoteUri, SettingsSafety,
  ArchivePaths, MoveRecheck, FileHash, FileShred, RenameBatch, TextDiff, ...).

## 4. Current slice: extraction gets its own folder instead of merging (30 November 2026)

Listi's guide on archive extraction: *"Extraction proposes a new '... extracted'
folder rather than merging silently into an existing destination."* Listista's
`file.extract` unpacked every selected archive's members straight into the
destination folder, so a second extraction silently merged with the first and a
member could replace an unrelated file.

This beat the other open candidates. The archive format/level conveniences need
a larger dialog rework that the real window cannot drive yet; the search
creation-date and trash options live behind the same kind of dialog; the
selection family is closed by earlier slices; Miller all-column selection stays
ambiguous across folders; and ARJ/CAB/LHA/RAR5 writers plus SMB remain blocked
by missing libraries, with split-set editing and shredding deliberate refusals.
Extraction placement is a daily file operation on the existing transfer path.

### What it does

- `file.extract` is now "Extract to new folder" (the same command id, so the
  Files menu, context menu, shortcuts and palette keep it). For each selected
  archive it lists the members first, then creates `<archive name> extracted`
  in the destination and runs the existing verified transfer into that folder.
- `uniqueChildFolder()` picks `... (2)`, `... (3)` and so on when the name is
  taken, so a second extraction of the same archive never merges into or
  replaces the first result.
- The base name strips the recognized archive suffix, compound ones included
  (`photos.tar.gz` becomes `photos extracted`, not `photos.tar extracted`),
  using the same suffix rule as type selection.
- An empty archive still gets its own empty folder, and the archive file itself
  is left untouched.
- Refusals change nothing: a selection with no archive (nothing selected, or a
  plain file) only says "Select an archive first." and creates no folder, no
  job, no history entry and no setting; a destination that is not a local folder
  says "Choose a local folder to extract into." and stops. A folder is created
  only after the archive listed successfully, so an unreadable archive leaves
  the destination alone.

### Verified

- `tests/test_archiveextract.cpp` (4 cases, real `MainWindow`; its fixture ZIP
  is built through `ArchiveBackend`): extracting `sample.zip` produces
  `sample extracted/doc.txt` with the archive's contents, leaves `doc.txt` out
  of the source root, keeps the archive intact and shows the new folder in the
  panel; a second extraction produces `sample extracted (2)/doc.txt` and leaves
  the first result untouched; a selection with nothing selected and one with
  only a plain file are both refused with no folder, no queued job, no `loaded`
  signal and no history, settings or focus change; and the command is still
  registered under Files with its new title.
- The full off-screen suite is **60/60**, with no skips or disabled tests.

### Still unverified

- No person opened the Files menu or the palette; the command and its effects
  are asserted against the real window, but the menu popup was not opened.
- An archive that fails to list still shows the existing modal warning; that
  path is not exercised here because a modal box cannot be answered off-screen.
- The destination is still the writable panel, so extraction into a remote or
  archive destination stays refused as before.

## 4a. Previous slice: Go reaches the root, the desktop and the trash (30 November 2026)

Listi's guide gives the Go menu six places: *"Parent, Root, Home, Desktop, Disks
and Trash on the current volume."* Listista had Parent and Home as commands. The
other portable places were reachable only by mouse through the Places sidebar
(and the desktop not at all), so a keyboard or palette user had no way to jump
to the filesystem root, the desktop or the trash, and no command put the active
panel there.

This beat the other open candidates. The selection family is closed by the last
slice. Miller all-column selection stays ambiguous across several folders;
per-folder sort and a thumbnail-size preference are not Listi promises; the
archive conveniences need a larger format/level dialog rework; and ARJ/CAB/LHA/
RAR5 writers plus SMB remain blocked by missing libraries, with split-set
editing and shredding deliberate refusals. Go destinations are small, daily
navigation on existing code paths.

### What it does

- `src/golocations.h` resolves the three portable targets on demand and reports
  why one is unavailable instead of inventing a path.
  - root is `QDir::rootPath()`;
  - desktop is `QStandardPaths::DesktopLocation`, available only when the
    configured folder exists;
  - trash is the home trash Listista already uses
    (`GenericDataLocation/Trash/files`), available only when it exists. Opening
    a trash that was never used must not create it.
- `lister.root` ("Go to root"), `lister.desktop` ("Go to desktop") and
  `lister.trash` ("Go to trash") are in the Navigation category, so the Go menu,
  the command palette and Preferences pick them up from the existing registry.
  `MainWindow::goToTarget()` moves only the active panel through the real
  `Panel::setUri()` path, focuses its list and reports the destination.
- Refusals change nothing and say why: an unavailable desktop or trash leaves
  the panel, its listing, history, settings, focus and the filesystem alone; a
  panel already at the destination is not reloaded and does not gain a history
  entry that Back would undo.
- Listi's "Disks" is not a separate command here: the Places panel lists mounted
  volumes, and the root is the volume tree. That mapping is deliberate.
- No setting, persisted format or filesystem mutation changed.

### Verified

- `tests/test_golocations.cpp` (6 cases, real `MainWindow`; its own `main()`
  redirects HOME and the XDG folders to temporary directories before
  `QApplication` exists, so no real user folder is touched). It asserts that
  going to the root moves the active panel, leaves the other panel where it was,
  focuses the list and creates history; that a second Go to the root emits no
  `loaded`, adds no history, writes no settings, changes no root entries and
  keeps focus, with an "already at" message; that a missing desktop is refused
  without creating the folder, then opened and listed once it is created; that a
  missing trash is refused without creating `Trash/files`, then opened and
  listed; and that all three commands are in the Navigation category.
- The full off-screen suite is **59/59**, with no skips or disabled tests.

### Still unverified

- No person opened the Go menu or used the palette; the commands and their
  effects are asserted against the real window, but the popup was not opened.
- The trash target is the home trash, not a per-volume trash; mounted volumes
  keep their own trash folders, and Listi's "on the current volume" wording is
  only partly matched.
- The desktop test relies on the test process's redirected HOME and XDG config.
  A desktop configured through a desktop environment's own mechanism that does
  not write `user-dirs.dirs` is not covered.
- "Disks" is not a command. Volumes remain in the Places panel.

## 4b. Previous slice: Select files of same type understands compound suffixes (30 November 2026)

Listi's guide is precise about this command: *"replace the selection with visible
ordinary files sharing the clicked file's case-insensitive extension. Folders and
links are excluded; it is not MIME detection. Recognised compressed-TAR suffixes
remain distinct from a plain compressed stream."* Listista had the command and
its menu/palette registration, but the matching was wrong in three observable
ways. It compared `QFileInfo::suffix()`, so selecting `backup.tar.gz` swept in
every `.gz` file; only directories were excluded, so a symbolic link sharing an
extension joined the selection; and it read `DirModel::entry(row)` with a
*visible* row number, which is the wrong entry whenever a name filter makes the
visible rows differ from the model's internal order - with a filter active it
could select files that were not even shown.

This beat the other open candidates. The listed remaining items are either not
Listi promises (per-folder sort, a thumbnail-size preference), ambiguous (Miller
all-column selection), blocked (ARJ/CAB/LHA/RAR5 writers, SMB without a library
and server) or deliberate refusals (split-set editing, shredding). The Go-menu
conveniences (Root, Desktop, Disks, Trash) are portable but smaller additions
than fixing a selection command that can target the wrong files.

### What it does

- `src/typeselection.h` is a widget-free rule set:
  `TypeSelection::suffixOf()` lowercases the name, returns one of the recognised
  compressed-TAR suffixes as a single type (`.tar.gz`, `.tar.bz2`, `.tar.xz`,
  `.tar.zst`, `.tar.lz`, `.tar.lzma`, `.tar.z`) before falling back to the last
  dot, and treats a leading dot as a hidden name rather than an extension.
  `isOrdinaryFile()` excludes folders, symlinks and unreadable rows;
  `matches()` combines the two rules.
- `selection.sameType` ("Select files of same type", Selection menu and palette)
  maps every visible row to its entry through `DirModel::entriesForRows()`, so
  the anchor and the compared rows are exactly what the filter and sort leave on
  screen. It replaces the selection with whole rows and reports the result, for
  example `Selected 2 files of type .tar.gz.`
- Refusals leave the selection, listing, history, settings, focus and files on
  disk untouched, and say why: no current row and nothing selected
  (`Select a file first.`), or an anchor that is a folder, symlink or unreadable
  entry (`... needs a regular file, not a folder, link or unreadable entry.`).
- No setting, persisted format or filesystem mutation changed. The command is
  still plain extension matching, not MIME detection.

### Verified

- `tests/test_typeselection.cpp` (7 cases: 2 pure, 5 real-window). The pure
  cases pin the suffix rule (case-insensitive compound TARs, `.gz` separate,
  hidden names and trailing dots extensionless) and that folders, links and
  unreadable rows never match. The real `MainWindow` cases seed `a.txt`,
  `B.TXT`, `c.tar.gz`, `d.tar.gz`, `e.gz`, `notes`, a folder named `folder.txt`
  and a symlink named `link.txt`; they assert that clicking `c.tar.gz` selects
  exactly the two TAR-GZ files and not `e.gz`, that `.txt` matches the upper-case
  file while the link and the look-alike folder stay out, that a filtered list
  whose only visible row is `d.tar.gz` selects only it (the visible-row
  regression), and that folder, link and no-current-row refusals change no
  selection, emit no `loaded`, add no history, write no settings, mutate no
  files and keep keyboard focus.
- The full off-screen suite is **58/58**, with no skips or disabled tests.

### Still unverified

- No person opened the Selection menu or right-clicked a file; the command,
  category and effects are asserted against the real window, but the popup was
  not opened.
- The compound list covers the compressed-TAR family Listi names. Other
  multi-part names (`report.en.html`, `data.csv.gz`) still match on their last
  suffix; that is extension matching, not MIME or full multi-suffix parsing.
- The extensionless case is covered in the pure rule test and by the command's
  empty-suffix branch, but no window test selects a group of extensionless
  files.

## 4c. Previous slice: the selection summary splits kinds and unknown sizes (30 November 2026)

Listi's guide promises a selection summary that keeps *"selected file bytes,
folder/link counts and unavailable sizes"* apart, and says folder contents and
link targets are not recursively included. Listista printed one segment,
`N selected · <bytes>`, built by adding `SizeBytesRole` over the selected rows.
That had three observable problems. Folders and links disappeared into a single
number, an entry whose backend never reported a size contributed zero bytes as
if it were empty, and an unreadable row - whose size is exactly the thing that
failed - still added whatever number happened to be there. Selecting a remote
folder with unreported sizes could therefore read "4 selected · 0 B" when the
truth was "one of these has no known size".

This beat the other open candidates. Miller all-column selection still has no
unambiguous meaning across several folders, per-folder sort is explicitly not a
Listi promise, and a thumbnail-size preference is not one either. ARJ/CAB/LHA/
RAR5 writers and SMB remain blocked by libraries and servers; split-set editing
and shredding remain deliberate refusals.

### What it does

- `src/selectionsummary.h` is a widget-free value type: `SelectionSummary::of()`
  classifies the selected entries and `describe()` renders the footer segment.
  Classification mirrors `DirModel::visibleCounts()` exactly - unreadable wins
  over the nominal kind, then symlink, folder, file - so the listing counts and
  the selection counts use one rule.
- Bytes are counted only for regular files whose backend set `Entry::hasSize`.
  A folder contributes no size of its own and its contents are never walked, a
  link contributes no target size, and an unreadable row never contributes
  bytes. A non-folder row without a reported size increments
  `unknownSizes` instead of adding zero.
- The segment omits empty facts rather than printing zeroes:
  `3 selected · 1 folder · 1 file · 1 unreadable entry · 10 B`,
  `2 selected · 2 files · 30 B`, or
  `3 selected · 1 folder · 2 files · 2 sizes unknown`. With nothing selected
  there is no segment at all.
- `DirModel::entriesForRows()` maps visible rows to their entries, and
  `Panel::selectedEntries()` is the single source for both flat views and Miller
  columns. In Miller it returns the deepest column that has a selection - the
  same column the selection commands act on - so an older selection in an
  ancestor column cannot leak into the summary. This replaced
  `MillerColumnsView::visibleSelectionBytes()`.
- No setting, persisted format or filesystem mutation changed. Nothing reads
  file contents to produce the summary.

### Verified

- `tests/test_selectionsummary.cpp` (9 cases: 5 pure, 4 real-window). The pure
  cases pin the classification and the exact text: mixed kinds with bytes, a
  folder plus two unknown-size files (no `0 B`), an empty selection with no
  segment, an unreadable row with a numeric size that must not be counted, and
  the singular "1 size unknown". The real `MainWindow` cases seed a folder, a
  file, a valid link, a dangling link and a 500-byte file inside the folder,
  then assert the footer text for a mixed selection, that selecting the folder
  neither counts its 500 bytes nor claims an unknown size, that clearing the
  selection removes the segment, and that a Miller column stack reports only
  the selected deep column (2 files, 30 B) while an ancestor row stays selected.
- The full off-screen suite is **57/57**, with no skips or disabled tests.

### Still unverified

- No person dragged across rows or read the footer; the selection and the
  footer text are driven through the real widgets and commands off-screen, but
  no interactive GUI session was run.
- Unknown sizes are produced by the pure cases. The local backend always
  reports a size for a non-folder, so no local fixture can create the condition;
  archive and remote listings set `Entry::hasSize` from what they were given,
  but no real server or archive with a missing size was exercised here.
- A folder contributes no bytes by design, so the summary never claims to know
  how large a folder is. Listi behaves the same way, but a person used to
  "size on disk" totals may expect otherwise.
- Link bytes are the link's own size, not its target's; the footer does not
  repeat that distinction.

## 4d. Previous slice: Same folder in other panel (30 November 2026)

Listi's workflow guide lists **Same folder in other panel** under "Get somewhere
quickly": the other side jumps to the folder the active side is showing. The Qt
port had no such command. `panel.next` only moved focus, and lining the two
panels up meant retyping the path in the other address bar. In a two-panel file
manager this is a daily move: it is how source and destination are lined up
before a copy, move or compare, and it has to work from whatever the active side
is showing, including a recursive flat list and a Miller column stack.

The other documented candidates were smaller or blocked. Miller all-column
selection changes what a selection means across several folders at once and
remains ambiguous; per-folder sort and a thumbnail-size preference are
refinements of working features. ARJ/CAB/LHA/RAR5 writers and SMB stay blocked
by libraries and servers; split-set editing and shredding stay deliberate
refusals.

### What it does

- `panel.sameFolder` ("Same folder in other panel", Windows menu and command
  palette) reads the active panel's own URI - not the highlighted row - and
  hands it to the other panel through `Panel::setUri()`. The other side loads
  the real folder with its own history, watcher and remembered view, exactly as
  if the address had been typed there.
- The active panel keeps focus and its selection. Copy, Move and the direct
  source-to-destination commands still have the folder the user was reading as
  their source; the panel that just moved is the destination.
- Flat View opens the folder the flat list starts from, not one of the deep rows
  it happens to contain. In Miller columns the panel's URI is the folder of the
  rightmost column, so the other side opens the folder being read and the column
  stack is left alone.
- Refusals leave both panels untouched and say why:
  - a single-panel workspace (Einn, Askr) hides the other panel, so there is no
    visible side to open the folder on;
  - an empty active URI has nothing to open;
  - when the other panel already shows that folder, the command neither reloads
    its listing nor adds a history entry that Back would only undo.
- No setting, persisted format or filesystem mutation was added. This is a
  navigation command only.

### Verified

- `tests/test_samefolder.cpp` (5 real-window cases): the other panel really
  lists the active folder while focus and the active state stay on the source; a
  Miller column stack opens its rightmost folder and keeps its columns; Flat
  View opens the scan root rather than a nested row; an already-matching other
  panel emits no `loaded` signal and adds no history; and a single-panel
  workspace leaves the other panel untouched with a "hidden" message. The
  command is also checked to exist in the `Windows` category.
- The full off-screen suite is **56/56**, with no skips or disabled tests.

### Still unverified

- No person clicked the Windows menu or the palette entry; the command, its
  category and its effect are asserted against the real window, but the popup
  was not opened.
- The other panel is not focused after the jump. That is deliberate, so the next
  copy uses the folder the user was reading, but a person may expect the
  destination to take focus.
- Remote and archive locations are passed through unchanged; only local folders
  were exercised here. An unreachable server still reports its own connection
  error in that panel.

## 4e. Previous slice: the listing summary is split into row kinds (29 November 2026)

The audit had listed the status summary as the remaining everyday gap, and the
source confirmed it was still a single number. `Panel::updateStatus()` built the
footer with `tr("%1 items").arg(count)`, where `count` came from
`visibleRowCount()`. `Entry`, the one row value produced by every backend, held
only `isDir`; there was no way for the footer to tell a folder from a file, a
symlink from an unreadable entry. This was not a formatting omission that could
be fixed in the label alone: the classification did not exist in the model.

That beat the other open candidates. Miller all-column selection is a niche
command whose effect across several folders is ambiguous, while the summary is
read in every folder and every view. It also exposed a real listing bug: plain
`QDir::AllEntries` silently drops a dangling symlink, so an entry that cannot
be stat'ed was not even visible, let alone counted. The archive writers and SMB
remain blocked by libraries; split-set editing and shredding remain deliberate
refusals.

### What it does

- `Entry` carries `isSymLink` and `unreadable`. They are backend facts, not
  guesses from a name: the local backend sets `unreadable` from the real
  `QFileInfo::exists()` stat, the FTP/SFTP listing sets a link from its `l`
  type, SMB sets it from `SmbcLinkType`, and archive entries set it from
  libarchive's `AE_IFLNK`/symlink field. `isDir` still describes how a row opens,
  so a link to a folder remains navigable without being labelled a folder.
- The local scan and Flat View now include `QDir::System`, which is how Qt
  surfaces entries whose target stat fails. A dangling link or an entry that
  vanished between readdir and stat stays in the list and is counted as
  unreadable; it does not abort the scan or hide its neighbours.
- `DirModel::visibleCounts()` walks the same `m_visible` rows the view paints
  and returns total, folders, files, symlinks and unreadable. The kinds are
  exclusive and add up to the total; an unreadable row wins over its nominal
  kind. Because it reads the visible index, the existing hidden-file scan and
  name filter are honoured without a second counting path.
- `format.h` gained `folderCount`, `fileCount`, `symlinkCount` and
  `unreadableCount` beside the existing `itemCount`; the panel reuses
  `itemCount` for the total and `humanSize` for selected bytes. The footer now
  starts with five segments, for example
  `4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry`.
- The existing `DirModel::loaded`, selection-changed, sort, Miller
  `visibleListingLoaded` and `Panel::setActive` paths refresh the footer.
  View-mode changes also force a refresh, and the rightmost Miller column now
  emits its load signal even when the filtered result is empty. While a column
  is being built its model reports an empty load; the browser ignores that
  startup signal and only announces a settled listing, because otherwise a
  pending history restore rebuilt the stack from inside its own rebuild and
  kept creating `DirModel` worker threads. `tests/test_navigationhistory.cpp`
  exercises that restore path.
- The name filter and hidden-files choice are handed to every Miller column,
  not only the hidden flat model. Before this, Ctrl+F in Miller changed nothing
  in the visible columns and the footer described an unrelated list. A new
  column inherits both settings, so opening a folder keeps the same view.
- No settings or persisted format changed. No filesystem mutation was added or
  modified.

### Verified

- `tests/test_statuscounts.cpp` builds the real `MainWindow` off-screen with a
  seeded folder containing `folder/`, `file.txt`, a working `link.txt`, a
  dangling `broken.lnk`, and `.hidden.txt`. With hidden files off it asserts
  the visible footer is exactly
  `4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry`; the
  second panel asserts `3 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  0
  unreadable entries`. It also tests a real refresh, a filter change, the
  View-menu hidden toggle, all three icon grids, Flat View, Miller columns,
  filter and hidden changes inside Miller, and switching the active panel.
- The dangling link assertion is the regression test for the `QDir::System`
  bug: without the fix the folder had three rows and no unreadable entry.
- The full off-screen suite is **55/55**, with no skips or disabled tests.
- The built binary was started with `QT_QPA_PLATFORM=offscreen`, an isolated
  `XDG_CONFIG_HOME`, the same seeded folder shape, and `--screenshot`; the
  captured footer was checked after the real folder scan. It read
  `4 items  ·  1 folder  ·  1 file  ·  1 symlink  ·  1 unreadable entry` with
  hidden files off and `5 items  ·  1 folder  ·  2 files  ·  1 symlink  ·  1
  unreadable entry` with them on.

### Still unverified

- No person clicked the toolbar or menu: the real widgets, commands and footer
  text are asserted off-screen, but no interactive GUI session was run.
- A dangling symlink is shown and counted as unreadable rather than as a
  symlink, because its target metadata is the thing that failed. A valid
  symlink remains in the symlink count even when it points at a folder.
- Archive members and remote listings can only report what their backend knows.
  libarchive either lists a whole archive or fails it; it does not expose a
  per-member stat error, so an archive entry is never invented as unreadable.
- Miller selection commands still act on the rightmost column only, not on
  every open column at once.

## 4f. Previous slice: the cursor and selection survive Back, Forward and Up (29 November 2026)

The audit left navigation restoration, the unsplit status summary and
all-column Miller selection as candidates. Reading the source changed the
first one from "navigation history is missing" to a narrower, real gap:
`lister.historyBack`, `lister.historyForward` and `lister.parent` already
existed, but `Panel::goBack()` and `goForward()` only called `m_model->setUri()`
on the target, and `lister.parent` only called `setUri(VfsUri::parentUri(...))`.
No current row or selected name was stored anywhere, so every trip out of a
folder and back dropped the user at the top of the listing with nothing
selected. That is a daily action, and the loss changes the target of every
following copy, move, rename, trash or properties command. The status summary
is only text, and Miller all-column selection is a niche command whose action
on several folders at once is ambiguous, so cursor restoration beat both. The
archive writers and SMB are still blocked by libraries; split-set editing and
shredding remain deliberate refusals.

### What it does

- `Panel` history entries now carry a `ListingState`: the current file's name,
the selected names, and the open Miller column URIs. The state is captured
before leaving a folder, so it describes the folder being left rather than the
target. `setUri()`, `goBack()`, `goForward()` and the new `Panel::goUp()` all
use that capture.
- Restoration waits for the destination's real `DirModel::loaded(count > 0)`
signal instead of the empty signal that starts a scan. It refuses a result for
a different URI, then selects the saved names with `NoUpdate` and sets the
current row with `EnsureVisible`, so a multi-selection stays a multi-selection
and the saved row is scrolled into view. A file that disappeared meanwhile is
simply not restored; nothing else in the folder is selected by accident.
- Back and Forward copy the target history entry, navigate with it as the
pending restore, and no longer record a second history entry for the jump. The
same change updates the Miller root and folder watcher on history navigation,
which previously kept watching the folder that was left.
- Up computes the parent, leaves the child folder current and selected, and
focuses the visible lister. In Miller columns it also collapses the open column
stack to the parent, so Up does not leave deeper columns pointing at a folder
the panel has left.
- Miller columns expose `openUris()`, `restorePath()` and `restoreSelection()`.
A history jump rebuilds the remembered root-plus-column path, then restores the
rightmost column's cursor and selection and gives that column keyboard focus.
The flat views restore their single list directly.
- Navigation history remains session-only, exactly like the existing Back and
Forward commands; no new setting was invented for it.

### Verified

- `tests/test_navigationhistory.cpp` (4 real-window cases): Back restores the
current row, a two-file selection and lister focus; Forward restores them again;
Up returns to the parent with the child folder current and selected; two panels
keep independent history and rows while commands follow the active panel; and
Miller columns restore a two-column path, the deep selection and focus, then
collapse on Up. The test drives the same command ids and real widgets as the
menus.
- The full off-screen suite passed at that point (**54/54**; **55/55** after
  the split-summary slice), with no skips or disabled tests.
- The built binary was started with `QT_QPA_PLATFORM=offscreen`, an isolated
`XDG_CONFIG_HOME`, a folder `/tmp/listista-nav-demo/root/alpha`, and
`--screenshot` with `LISTER_SCREENSHOT_COMMAND=lister.parent`. The captured
frame showed the parent folder with the `alpha` row highlighted and exited 0.

### Still unverified

- No person clicked the toolbar, menu or shortcuts: the commands, history
entries and restoration are asserted against the real window, but the popup
and toolbar buttons were not clicked.
- History is not saved across a restart. A fresh process starts a fresh history,
so there is nothing to restore until the user navigates during that session.
- Miller selection commands still act on the rightmost column only, not on every
open column at once.

## 4g. Previous slice: All, None and Invert on the visible list (29 November 2026)

The remaining candidates in the audit were quick filtering, navigation history
with cursor restoration, the hidden-files toggle and multi-file selection
commands. Reading the source changed the list: `view.filter` (Ctrl+F) already
filters the current folder live, `lister.historyBack` / `lister.historyForward`
and `lister.parent` already navigate, and `lister.toggleHidden` already shows
or hides dotfiles, so none of those was an open gap. Listi's guide explicitly
promises All, None and Invert over the visible list, and Listista had only
clicking, Space, same type and select-by-pattern. A user could not clear a
large selection in one action or turn it inside out, and therefore could not
say "everything except these" for copy, move, trash, properties or compress.
That changes what every selection-based command can do, in every folder, every
day. Cursor restoration after Back/Forward was the runner-up, but at that point
it changed one navigation detail rather than what a selection can express. The
archive writers and SMB are still blocked by
libraries; split-set editing and shredding remain deliberate refusals.

### What it does

- `src/selectionstate.h` / `src/selectionstate.cpp` (widget-free):
  `SelectionState::allRows(model)`, `invertedRows(model, selection)`,
  `selectedRows(selection)` and `apply(selection, rows)`. Rows are the unit,
  so a name appears once even if a model ever selects several cells per row.
  `apply` replaces the selection with whole-row ranges, clears without moving
  the cursor, and keeps the current row when it is still valid.
- `Panel` exposes the list the user is actually looking at:
  `visibleListView()`, `visibleListModel()`, `visibleRowCount()`,
  `visibleSelectionCount()`, plus `selectAllVisible()`,
  `clearVisibleSelection()` and `invertVisibleSelection()`. In the four flat
  views this is the lister; in Miller columns it is the rightmost column.
  Name filtering therefore decides what All/None/Invert can touch, and hidden
  entries never silently join either.
- `selection.all` ("Select all"), `selection.none` ("Select none") and
  `selection.invert` ("Invert selection") are in the Selection category, so
  they appear in the Selection menu and command palette and are rebindable in
  Preferences. Defaults are Ctrl+A, Ctrl+Shift+A and Ctrl+Shift+I. Ctrl+A is
  routed by the focused lister instead of being a window-wide shortcut, so a
  text field (path bar, filter, rename) still selects its own text.
- The existing toggle, same-type and select-by-pattern commands now use the
  same visible column as the new commands. Before this, they read the hidden
  flat lister while Miller was showing, so in Miller they saw the wrong list
  or none at all. The toggle command also moves the cursor with `NoUpdate`;
  `setCurrentIndex()` selected only the new row and discarded the rest of a
  multi-selection.
- Miller columns' separate directory models now follow the panel's
  hidden-files setting. They used to default to showing dotfiles even when the
  flat lister hid them, so the two views of the same folder disagreed.
- The status line and selection summary use the visible rows in both layouts.
  In Miller they describe the rightmost column (the one the commands act on),
  including its item count and selected sizes, instead of reporting the
  hidden flat model.

### Verified

- `tests/test_selectionstate.cpp` (4 cases): All is the visible row count,
  Invert is its complement, duplicate and out-of-range rows are ignored, and
  both extremes (nothing selected, everything selected) are handled.
- `tests/test_selectioncommands.cpp` (7 cases) against the real `MainWindow`
  off-screen: All/None/Invert change the selected names and the visible
  selection count; a filtered-out entry is not selected and does not come back
  when the filter is cleared; one selected row is one name; all three commands
  work in Miller columns and act on the rightmost column; same-type and toggle
  use that same column; Ctrl+A goes to the focused lister; and all three
  actions are in the Selection menu with the Selection category.
- The full off-screen suite was **53/53** at that point, with no skips or disabled tests.
- The built binary was started with `QT_QPA_PLATFORM=offscreen`, an isolated
  `XDG_CONFIG_HOME` seeded with `view/showHidden=false`, a folder of four
  visible files plus one dotfile, and `--screenshot` with
  `LISTER_SCREENSHOT_COMMAND=selection.all` (a hook that runs a palette
  command against the real window only in screenshot mode). It selected all
  four visible rows, left the dotfile out, left the other panel untouched and
  exited 0.

### Still unverified

- No person clicked the Selection menu or pressed the keys: the actions,
  category, command ids, shortcut routing and effects are asserted against the
  real window, but the popup itself was not opened.
- Miller commands act on the rightmost column only, not on every open column
  at once. That matches the panel's current-folder role but is narrower than
  "select everything visible in all columns".

## 4h. Previous slice: sorting from the menu, in every view, and remembered (29 November 2026)

Listi sorts a pane by Name, Size or Modified, in either direction. Listista
could only sort by clicking the Details column header: a user in the Icon,
Large-icons, Thumbnails or Miller view had no sort control at all, the status
line never said how the folder was ordered, and the next start went back to
Name ascending because nothing remembered the choice. Sorting is a daily,
every-folder action, so it was the highest-value open row at that point. SMB
and the archive writers are still blocked by libraries, and split sets and
shredding remain deliberate refusals.

### What it does

- `src/sortstate.h` / `src/sortstate.cpp` (widget-free): `SortState::Column`
  (Name, Size, Date), `State`, `load()`, names for settings, `describe()` and
  `indicator()`. The column numbers are pinned to `DirModel::Column` by
  `static_assert`s so the two enums cannot drift. Settings parsing tolerates
  `size`, `Size`, `ascending`, `asc`, `0`/`1` and hyphen/underscore spellings;
  an unknown column or direction falls back to Name ascending instead of
  failing, so a hand-edited configuration still starts.
- `DirModel::setSort()` now means exactly "sort this way": it returns early
  when nothing changes and no longer flips the direction as a side effect.
  `setSortColumn()` keeps the header's old click semantics (same column flips,
  a new column keeps the current direction), and the header is connected to
  it. Reordering emits a model reset, so the view repaints the new order and
  no stale row index can select a different file afterwards.
- `Panel::setSort()` / `setSortColumn()` sort the panel's model and every
  Miller column model; columns opened later inherit the sort. In the flat
  lister (details and the grids) the selected names and the current file are
  captured before the sort and restored after it without collapsing a
  multi-selection, and the status line gains a short
  indicator such as `size ↓` because the grids have no header to show it.
- UI: `view.sortName` ("Sort by name"), `view.sortSize` ("Sort by size"),
  `view.sortModified` ("Sort by modified"), `view.sortAscending` ("Sort
  ascending") and `view.sortDescending` ("Sort descending") apply to both
  visible panels. The three key commands always sort ascending; the two
  direction commands keep whichever key a panel already uses, so the pair can
  express all six combinations. All five are in the View menu (generated from
  the command registry) and the command palette, and are rebindable in
  Preferences. No default shortcut was taken, since every obvious key already
  means something in the lister.
- The choice is global and survives a restart: `saveSession()` writes
  `view/sortColumn` and `view/sortOrder`, and `restoreSession()` applies them
  before the folders are opened, so the first listing is already sorted. A new
  tab inherits the panels' current sort, and the details header still works as
  before for people who use it.

### Verified

- `tests/test_sortstate.cpp` (6 cases): defaults, settings round trip, unknown
  values falling back, tolerant names and legacy numbers, direction names, and
  the labels/indicator text.
- `tests/test_sorting.cpp` (6 cases) against the real `DirModel` and `Panel`
  off-screen: each key in both directions, an identical sort being a no-op
  rather than a toggle, a header click flipping the key and a new column
  keeping the direction, folders staying first, the selection and current file
  surviving a sort, and the same sorting in a grid. This test caught two real
  bugs: reordering never reset the model (the view kept the old order and
  stale row indexes), and restoring the selection with `setCurrentIndex()`
  collapsed a multi-selection to one row.
- `tests/test_sortcommands.cpp` (4 cases) inside the real `MainWindow`: a
  saved size-descending choice is applied to both panels at startup, every
  command sorts both panels including in Thumbnails/Icons and in Miller's own
  column models, all five actions are present in the View menu with the View
  category, and a sort chosen through the commands is written to settings and
  reapplied after the window is closed and reopened.
- The then-current full off-screen suite was 51/51, and the built binary was started with
  `QT_QPA_PLATFORM=offscreen`, an isolated `XDG_CONFIG_HOME` seeded with
  `view/sortColumn=1`, `view/sortOrder=descending`, two folders and
  `--screenshot`; it rendered a frame and exited 0.

### Still unverified

- No person clicked the menu: the actions, category, command ids and their
  effect are asserted in `test_sortcommands.cpp` against the real window, but
  the popup itself was not opened.
- The sort is one global choice, not remembered per folder as the display mode
  is. A per-folder order would be a sensible later slice.
- Date sorting uses the modification time the backend reports; archive members
  without a date sort as the oldest.

## 4i. Previous slice: icon, large-icon and thumbnail displays (29 November 2026)

Listi offers five display modes — Details, Icons, Large icons, Thumbnails and
Miller columns — and Listista only had three (Details, one fixed 96 px
thumbnail grid, and Miller). That is the last visible difference in the main
window: a folder of photographs could not be browsed at a larger size, and the
one grid always decoded every image even when a plain icon listing would have
been faster. Both are things a person notices every time they open a folder, so
this was the highest-value open gap; SMB and the archive writers remain blocked
by missing libraries, and split sets and shredding are deliberate refusals.

### What it does

- `src/listergrid.h` / `src/listergrid.cpp` (widget-free): the geometry of the
  three grids. `Style` is `Icons`, `LargeIcons` or `Thumbnails`, the picture is
  32, 64 or 128 px, `cellSize()` gives the cell the delegate paints and the view
  lays out (so the two cannot drift), and `showsThumbnails()` says which style
  pays for decoding pictures. Nothing here needs a window, so the sizes are
  unit-tested without one.
- `FolderViews::Mode` grew from three modes to Listi's five: `Details`,
  `Icons`, `LargeIcons`, `Thumbnails`, `Miller`. Settings store the names
  `details`, `icons`, `large-icons`, `thumbnails` and `miller`; parsing tolerates
  spaces, hyphens and underscores, so a hand-edited `large icons` still works.
  The old `ui/iconView` boolean and `view/iconView/<uri>` flags meant the 96 px
  thumbnail grid, so they now read as `Thumbnails` and an existing
  configuration keeps the look it had.
- `ListerDelegate` paints from a grid style instead of an icon-view boolean:
  Icons and Large icons draw the file-type icon at their size and never read
  picture data, Thumbnails decodes image previews. The thumbnail cache is keyed
  by file *and* requested size, and local pictures are decoded at twice the cell
  size so a high-density screen stays sharp. A system without shared MIME data
  no longer loses every preview: when the database returns no type at all, the
  delegate asks the image readers to sniff the header once.
- `ListerView::folderViewMode()` / `setFolderViewMode()` apply the mode: list
  for Details, icon grid with that mode's cell and icon size for the three
  grids. Changing size keeps the current file and the selection, so a command
  that follows still has the right target. Miller columns are the panel's body,
  not the lister, and the lister ignores that mode rather than pretending.
- UI: `view.icons` (“Icon view”, still `Ctrl+I`), `view.largeIcons` (“Large
  icons view”) and `view.thumbnails` (“Thumbnails view”) join `view.details` and
  `view.millerColumns`; each is a choice that also sets the default, and all
  five are in the View menu (generated from the command registry) and the
  command palette. `view.rememberView` / `view.forgetView` now store and drop any
  of the five modes without further change, and the panel hides its column header
  in every grid.
- Tests: `tests/test_listergrid.cpp` (5 cases) checks the pixel sizes, that the
  three cells are genuinely different and fit picture plus label, that a taller
  font only adds height, that only Thumbnails decodes previews, and that each
  grid name survives a `FolderViews` round trip.
  `tests/test_listerrender.cpp` (6 cases, off-screen `QApplication`) paints the
  real delegate into a pixmap: the size hint equals the laid-out cell in all
  three styles, the Thumbnails cell contains the decoded red test image while
  the icon grids contain none of it, Details keeps the row height, every style
  paints its name, and `setFolderViewMode` reaches the widget (grid size, icon
  size, mode read-back, selection kept across a size change). The MIME fallback
  above was found by that test in this sandbox, which has no shared MIME data.
  `tests/test_folderviews.cpp` gained the two size names and the tolerant
  spellings, and its legacy expectations now read as Thumbnails.

### Still unverified

- The window was not clicked through: the menu entries are registered in the
  command registry and the app was started off-screen in each of the five modes
  with an isolated configuration, but no person looked at the painted result.
  Rendering is covered by the delegate test above, not by a screenshot.
- Large-icon and thumbnail pictures are only as sharp as the platform icon
  theme: a theme that ships a single 32 px file icon will be scaled up for the
  64 and 128 px cells. Listi draws Haiku's vector icons, so its large icons can
  look crisper.
- There is one size per grid: a slider or preference for thumbnail pixels is
  not implemented.
- A remembered URI is stored verbatim, so renaming the folder on disk leaves
  the record behind under the old path; the renamed folder follows the default.

## 4j. Previous slice: remembering a folder's view (29 November 2026)

Listi lets a folder keep its own display mode: “choose Details, Icons, Large
icons, Thumbnails or Miller columns, save that display mode for the folder, or
return it to the default”. Listista had only half of that. `Panel::setUri` read
a `view/iconView/<uri>` boolean, but the window overwrote it at startup from the
global `ui/iconView`, so a remembered view never survived a restart; toggling
Icon view quietly pinned both visible folders as a side effect; and Miller
columns were never remembered at all. A folder's view is something a user sets
up once and expects to find again, so this was the highest-value open gap; the
remaining ones are blocked by the environment (archive writers, SMB) or
deliberate refusals (split sets, shredding).

### What it does

- `src/folderviews.h` / `src/folderviews.cpp` (widget-free, QSettings-backed):
  `Mode` (Details, Icons and Miller at that point), `name()`/`fromName()`,
  `defaultMode()`/
  `setDefaultMode()`, `storedMode()`, `remember()`, `forget()` and `modeFor()`.
  Records live under `view/mode/default` and one `view/mode/<uri>` per folder,
  with the URI percent-encoded so an archive member or a folder name containing
  a slash or space stays one settings group. Locations are canonicalised, so a
  typed `/tmp/x`, `file:///tmp/x` and `file:///tmp/x/` are one record. An
  unparsable value counts as absent, the old `ui/iconView` and
  `view/iconView/<uri>` flags are read as a fallback, and `remember()`/
  `forget()` clear the old flag so it cannot resurface after a forget.
- `Panel::viewMode()`/`setViewMode()` expose the panel's views as one value;
  `setUri()` applies a remembered mode on a real navigation but not while
descending inside Miller columns, where the column browser is the point.
- UI: `view.details` (“Details view”), `view.icons` (“Icon view”) and
  `view.millerColumns` (“Miller columns view”) are now choices rather than
toggles, and each also becomes the default for folders nobody has remembered
  (the old `ui/iconView` write did that too, but it also pinned the visible
  folders). `view.rememberView` (“Remember this folder's view”) stores the
  current mode for each visible folder and says how many it stored;
  `view.forgetView` (“Forget this folder's view”) removes the active folder's
  record, applies the default at once, and says honestly when the folder had no
  record. All five are in the View menu (generated from the command registry)
  and in the command palette.
- Startup applies the default before `restoreSession()`, so a folder with a
  remembered mode opens that way and everything else gets the default. A new
  tab inherits the current tab's modes and still yields to the new folder's own
  record.
- Tests: `tests/test_folderviews.cpp` (13 cases) with an isolated QSettings
  file: name round trip and rejection, default fallback, a stored mode
  overriding the default, forget restoring it, an unreadable record ignored,
  both legacy keys honoured and replaced, typed path vs file URI vs trailing
  slash naming one folder, an empty location never stored, an archive URI
  staying one settings group, and a fresh read seeing the same default.

### Still unverified

- The GUI was not clicked through: the five commands and the startup/tab
  ordering are source-reviewed, while `FolderViews`, the panel's mode switch and the
  delegate's grids are unit-tested directly.
- A remembered URI is stored verbatim, so renaming the folder on disk leaves
  the record behind under the old path; the renamed folder follows the default.

## 4k. Previous slice: undo of a permanent delete (28 November 2026)

After redo, the largest remaining gap that a user would hit *daily* is the one
irreversible command left: **permanent delete**. Every other destructive path
has a journal (rename, new folder, trash, copy, move, uploads, move-out,
cross-server moves), but a delete that cannot use the freedesktop trash — a
container without one, a network home, a full trash — was unlinked for good,
and `Empty trash` was equally final. The alternatives that remain are
achievable-but-smaller or blocked: ARJ/CAB/LHA/RAR5 writers need libarchive
writes, SMB needs a library and a server that are not in this environment,
split-archive editing and shredding are deliberate refusals (a rewrite cannot
be undone), and working sets conflict with the tabbed design. Permanent delete
is therefore the highest-impact candidate that can actually be built here, and
it reuses the journal and redo machinery that already exists.

### What it does

- `src/recoverybin.h` / `src/recoverybin.cpp` (widget-free): `take()` moves local
  entries into `…/listista/recovery/session-<pid>-<time>`. A same-filesystem
  rename is atomic and free; across filesystems the entry is copied, compared
  with `TreeSnapshot` and only then removed, and a failed removal restores the
  original instead of leaving a half state. Everything is preflighted first
  (path present and readable, not inside the bin, bin creatable), so a refusal
  changes nothing.
- Nested selections (a folder and something inside it) are stored once; two
  files with the same name get distinct stored names.
- `UndoStack::OpType::Delete` records each entry's original path, stored path,
  bin folder and shape. `applyUndo` restores deepest path first and is
  idempotent per entry; `Redo::run` re-takes the entries into the same bin with
  refreshed records. Undo and the `Deleted files…` dialog share one batch loop
  (`RecoveryBin::restoreEach`/`purgeEach` over one internal `runEach`), which
  sorts a restore deepest-first, counts each finished entry exactly once and
  collects one path and one message per entry it had to leave behind.
- UI: the permanent-delete confirmation in `file.trash`, `file.emptyTrash` and
  the new `file.emptyRecovery` ("Empty deleted files", Files menu, palette and
  shortcut sheet) are the three entry points. Undo/Redo for a delete run on the
  same worker as the other transfers. `Empty trash` also removes the matching
  `.trashinfo` records, so the trash listing stays truthful.
- Tests: `tests/test_recoverybin.cpp` (32 cases: file, tree with empty folder
  and link, duplicate names, nested selection, missing path, bin inside the
  bin, bin that is a file, a mid-way failure, restore, idempotent restore,
  changed copy, occupied original, vanished item, recreated parent, listing with
  its original location, listing an entry with a missing record, refusing a
  listed entry that changed, not listing an entry that is already back, purging
  one entry and its record, an idempotent single purge, a purge record pointing
  outside its bin, one count per entry for a restore batch and for a purge
  batch, a cancelled batch that stops after the entries it handled, the error
  prefix the undo report relies on, purge, and taking, restoring and purging
  across two filesystems, which drives the copy-verify-delete branch)
  and two delete cases in `tests/test_redo.cpp`. The listing is read from disk
  exactly as a fresh process would, so the restart path is the tested path.

### Still unverified

- No live FTP/SFTP/SMB server exists here, so remote/archive deletes are only
  covered by their existing permanent path; they are not journaled and the docs
  say so.
- The GUI was not clicked through: the three commands, the Undo/Redo wiring and
  the worker branches are source-reviewed, while the module under them is driven
  directly by the tests.
- The cross-filesystem branch is now covered by the three `…AcrossFilesystems`
  cases in `tests/test_recoverybin.cpp`, which put the bin on a different
  writable filesystem (`/dev/shm` here) and skip only on a machine with one
  filesystem. A crash between the copy and the removal is still unverified:
  the code turns a failed removal back into the original copy, but nothing
  simulates a process dying in between.

## 4l. Earlier slice: redo (28 November 2026)

After the move between two archives/servers landed, the largest remaining gap
that a user would hit *daily* is **redo**. The table above labelled undo/redo
as closed, but only undo existed: `Ctrl+Z` worked and `Ctrl+Shift+Z` did
nothing. Redo is muscle memory in every file manager, it is what makes an
accidental undo safe to try, and the journal already held everything needed to
replay an operation. Closing it also removes an overstated parity claim.

The other open items stay open for reasons outside this slice: archive writers
for ARJ/CAB/LHA/RAR5 are blocked by libarchive, SMB needs a library and a
server that are not available here, split-archive editing and permanent-delete
undo remain deliberate refusals, and working sets are outside the tabbed scope.

### What redo does

- `src/redo.h` / `src/redo.cpp` (widget-free, like the undo path it mirrors).
  `Redo::run()` replays the journal entry: rename, new folder, trash, copy,
  move, upload, move-out and moves between two archives/servers. "New file" is
  replayed as creating the same empty file again.
- Preflight comes first for every type: every source must still exist, every
  destination must be free, and the names must be the ones the operation used.
  A refusal changes nothing and says why, and the entry stays on the redo branch
  so it can be retried after the obstacle is removed.
- Moves, uploads and archive/server transfers are replayed through the same
  verified `FileOps` entry points as the first run (read-back checks, digests,
  fingerprint refresh), and the refreshed records replace the old ones so a
  later undo still verifies against what actually arrived.
- A failure part-way is reported as partial: nothing is recorded as a
  completed operation, and the entry is dropped rather than replayed onto a
  half-changed tree.
- `UndoStack` grows a redo branch: `push` (a new operation) clears it,
  `pushRedo` records an undone operation, `pushBack` restores an entry after a
  redo or a refused undo, and the branch is bounded by the same size limit.
- UI: `edit.redo` in the Edit menu, command palette and shortcut sheet with
  `Ctrl+Shift+Z` and `Ctrl+Y`. Undo now records what it reversed, transfers run
  redo on the same worker as undo, and a refused undo no longer loses its
  journal entry.
- Tests: `tests/test_redo.cpp` (21 cases) drives every operation type through
  `Redo::run` against real folders, real archives and in-memory servers, with
  success plus refusals (name taken, source gone, missing local original,
  backend refusing, stale-record case) and a partial/refused case that proves
  no success record is written. `tests/test_undostack.cpp` covers the redo
  branch itself (LIFO order, cleared by a new operation, size limit, clear).

### Still unverified

- No live FTP/SFTP/SMB server exists in this environment, so the archive/server
  replays are tested against in-memory backends and real archives only.
- The GUI was not clicked through; the tests call the same `Redo`, `FileOps` and
  `UndoStack` entry points the commands use. The menu item, shortcuts and the
  worker-thread branch were source-reviewed, not driven by a UI test harness.
- Redo is session-only, like undo: the journal is not persisted across restarts.

## 4m. Earlier still: undo

**Undo of file operations** was the single highest-impact missing capability at
that point: it is a standard expectation for a file manager, Listi exposes
reversible file operations, and the Qt port had no undo at all. Implementing it
removed the "no undo" gap and made destructive mistakes recoverable. Redo
followed in the slice above.

Scope of this slice (reversible operations):
- Rename: undo reverts the new name to the original.
- New folder: undo removes the created (empty) folder.
- Trash: undo restores the trashed items via the existing trash-restore path.
- Copy: undo deletes the produced destination.
- Move: undo moves the destination back to the original source.

Not yet reversible in this slice: permanent delete and multi-step compound
operations; these are recorded as "not undoable" and skipped by the stack.

## 5. Implementation of the undo slice

- New module `src/undostack.h` / `src/undostack.cpp`: an `UndoStack` with
  `push`, `pop`, `canUndo`, `clear`, `size`, `maxSize`, and an `UndoEntry`
  describing operation type + source/destination paths. Pure, widget-free,
  unit-testable.
- `MainWindow` holds an `UndoStack` member; rename/mkdir/trash/copy/move
  commands push an entry on success.
- `edit.undo` command (`Ctrl+Z`) pops the last entry and performs the reverse
  file operation, reporting failures via status bar.
- Covered by `tests/test_undostack.cpp` (24 tests total pass).
- Documented in `README.md` and `docs/PORTING.md`.
- Built and smoke-tested off-screen; commit `d39af04`.