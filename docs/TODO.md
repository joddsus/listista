# Listista TODO

Last updated: 2027-01-02.

## OpenBSD build and kqueue watch (2 January 2027)

- Build: `.github/workflows/build.yml` now has an `openbsd` job. It boots an
  OpenBSD 8.0 virtual machine, installs `cmake`, `ninja`, `qt6-qtbase`,
  `libarchive`, `curl` and `python%3` with `pkg_add`, configures, builds, runs
  all 79 CTest programs, records `bench_listing`, makes the `.tar.gz` package
  and uploads it as `listista-openbsd`.
- OpenBSD behaviour: `QtTreeWatch` now watches files in each watched folder on
  OpenBSD as it already did on FreeBSD, because kqueue reports an in-place
  write on the file vnode, not on the folder. OpenBSD uses the freedesktop
  home and per-volume trash like FreeBSD.
- Bug fix: `noteMissingXattrSupport()` tested the C++ constant
  `kXattrsSupported` in a preprocessor `#if`, where it read as 0, so Linux and
  FreeBSD also added the "Extended attributes are not copied" note. The check
  is now a compile-time `if constexpr`, so only a Unix platform without the
  user-attribute API adds the note (OpenBSD and NetBSD).
- Sparse-copy fix: OpenBSD has no `SEEK_DATA`/`SEEK_HOLE`, so the sparse copy
  loops in `FileOps::copyFileData` (`src/fileops.cpp`) and `RawName`'s byte
  copy (`src/rawname.h`) failed or copied holes as data. On Unix without those
  calls, the loops now read the file and leave every all-zero chunk as a hole;
  the `SEEK_*` path stays where the platform has it. The existing cases
  `TestFileOps::copySparseFileStaysSparse`,
  `TestCoreRegressions::sparseCopyKeepsHolesAtStartMiddleAndEnd`,
  `rawCopyEntryKeepsSparseFileSparse` and
  `localVfsCopiesKeepSparseFilesSparse` now pass on OpenBSD.
- Watcher-limit fix: kqueue folder and file watches share the process's
  descriptors, and a default OpenBSD login has a soft limit of 512. A recursive
  watch of `/` could ask for more than that and exhaust the table, which broke
  later file opens and settings writes. `QtTreeWatch` in
  `src/folderwatcher.cpp` now caps the combined folder and file watches at
  `min(kMaxFolders + kMaxFiles, max(8, RLIMIT_NOFILE / 2))` and stops adding
  file watches when one fails, so the app keeps at least half its descriptors.
  The OpenBSD job keeps the default descriptor limit, so the test run checks
  this real login condition; `TestFolderWatcher` (16 cases), `GoLocations` and
  the burst tests pass there.
- Test fix: the read-only source mode check in
  `TestFileOps::copyUnderRawNamedFolderKeepsXattrsAndHardLinks` now runs on
  every platform, so OpenBSD, which has no user-attribute API, still checks
  mode preservation on a raw-named copy.
- Verification: CI run `53273615096` on `1c1a9640` passed on Linux, Windows,
  macOS, FreeBSD and OpenBSD with all 79 test programs; `bench_listing` and
  the `listista-openbsd` package ran on OpenBSD.
- Docs: README, PORTING, ROADMAP, STABILIZATION, COMPETITION, BENCHMARKS and
  this log mark OpenBSD as built and tested in CI; NetBSD stays untested.

## Native Windows and macOS trash (1 January 2027)

- Windows: `FileOps::trashBases()` now returns every existing
  `$Recycle.Bin/<sid>` for the current user across all logical drives, using
  `GetLogicalDrives` plus `QStorageInfo`. `FileOps::emptyTrash()`, Places
  Trash and `file.emptyTrash` visit those real Recycle Bin bases instead of a
  freedesktop-layout folder, and remove each `$R…` payload with its `$I…`
  record. `file.restore` and `restoreLocalPaths` scan the same bases; a
  selection with both `$R…` and `$I…` restores the pair once. The Trash view
  skips `$I…` records and shows hidden `$R…` payloads even with hidden files
  off.
- macOS: `FileOps::trashBases()` now returns `~/.Trash` plus every mounted
  volume's `.Trashes/<uid>` (from `QStorageInfo` and `/Volumes`).
  `FileOps::emptyTrash()`, `file.emptyTrash` and restore cover all of them,
  removing each entry's `native-trash` sidecar record as the entry leaves the
  trash. Restore still puts the item at its recorded original path and never
  overwrites.
- Shared code: `TrashFormat` and `trashEntryNamesFor`, `trashEntryPathFor`,
  `trashRecordPathFor`, `removeTrashEntryRecordFor`, `emptyTrashBasesFor`,
  `macTrashBasesForVolumes` and `recycleBinBasesForVolumes` expose the
  multi-bin rules on every platform. `GoLocations::trash()` and Places use
  `FileOps::trashFolderPath()`, so Windows offers Trash in Places.
- Tests: Linux fake layouts in
  `TestFileOps::macTrashBasesCoverHomeAndMountedVolumes`,
  `TestFileOps::emptyTrashEmptiesFakeMacVolumeBins`,
  `TestFileOps::recycleBinBasesCoverEveryDrive` and
  `TestFileOps::emptyTrashEmptiesFakeRecycleBins` exercise home plus multiple
  volume bins, sidecar cleanup, per-drive `$I`/`$R` pairs and orphan records.
  Platform-guarded Windows/macOS cases:
  `TestFileOps::nativeTrashListingAndRestoreUseRealLocations`,
  `TestFileOps::emptyTrashEmptiesNativeTrash` and
  `TestPreviewWindow::emptyingTheNativeTrashThroughTheCommand`.
- Remaining platform limits: Windows reads the current user's disk layout
  directly rather than the shell virtual Recycle Bin (other users' SIDs are
  not enumerated, items keep `$R…` stored names), and macOS Places Trash opens
  `~/.Trash` while per-volume bins are covered by listing helpers, Empty trash
  and Restore.

## Empty trash on every volume and WebDAV (1 January 2027)

- Bug fix: `Empty trash` on Linux and FreeBSD visited only the home trash.
  Items deleted on another filesystem go to a per-volume trash such as
  `/dev/shm/.Trash-<uid>`, so they stayed behind while the command reported
  the trash empty. `file.emptyTrash` and `FileOps::emptyTrash` now visit the
  home trash and every per-volume trash that exists for the user.
  `FileOps::trashBases()` discovers them from `QStorageInfo` and, on Linux,
  `/proc/mounts` (containers can omit `/dev/shm` from `QStorageInfo`), and
  `FileOps::removeTrashInfoInBase` removes records from the matching base.
  A raw name in a per-volume trash now has its relative `Path=` resolved
  before the recovery bin takes it, so Undo puts the exact bytes back into the
  folder on that volume (`FileOps::resolveTrashRecordedPath`).
- Tests: `TestFileOps::emptyTrashEmptiesVolumeTrashBases` (home plus a real
  `/dev/shm` trash) and `TestPreviewWindow::emptyingTheTrashEmptiesVolumeTrash`
  (drives `file.trash`, `file.emptyTrash` and `edit.undo` for a raw name).
- Capability: WebDAV and WebDAVS (`webdav://`, `webdavs://`) are now offered
  in Connect to server and accepted by `RemoteUri`. `CurlBackend` implements
  PROPFIND listing with size/date/collection metadata and hidden filtering,
  GET and head reads, PUT with no overwrite unless replace is requested,
  MKCOL, MOVE with `Overwrite: F`, DELETE and recursive delete, with Basic or
  Digest authentication through libcurl. Plain `webdav` was verified
  end-to-end against the new local `tests/webdav_test_server.py` in
  `tests/test_webdav.cpp` (listing, metadata, hidden filter, exact fetch,
  head, overwrite refusal, upload, mkdir, rename, delete, recursive delete,
  auth failure, missing item and unsafe names). `webdavs` uses the same code
  over HTTPS; no TLS test server exists in this environment.
- Closed by the next pass above: Windows now drives the real Recycle Bin on
  every drive and offers Trash in Places, and macOS covers every mounted
  volume's `.Trashes/<uid>` as well as `~/.Trash`.

## Native trash and per-volume trash (1 January 2027)

- Windows Delete uses `IFileOperation` with `FOFX_RECYCLEONDELETE` and a
  progress sink that aborts unless the shell reports a real recycle
  (`TSF_DELETE_RECYCLE_IF_POSSIBLE`). It records the `$R` path and exposes the
  matching `$I` record. Restore reads `$I` format 1 and 2 (UTF-16LE original
  path), moves `$R` back to the next free name and never overwrites.
- macOS Delete uses `NSFileManager trashItemAtURL:resultingItemURL:error:`
  through `src/native_trash_mac.mm`. A sidecar record under
  `$XDG_DATA_HOME/listista/native-trash` (or `~/.local/share`) keeps the
  stored and original UTF-8 paths for Restore. If the record cannot be
  written the item is put back and the delete is reported as failed.
- Linux and FreeBSD keep the home trash on the home filesystem. An item on
  another filesystem now goes to `$topdir/.Trash/$uid` (only a real directory
  with the sticky bit) or `$topdir/.Trash-$uid`, created mode 0700 and owned by
  the user. The record's `Path=` is relative to `$topdir`. If no volume trash
  can be created the existing verified copy into the home trash is used.
- `TrashResult` now carries `bases` parallel to `names`. `FileOps::TrashRef`,
  `restoreTrash`, `trashBaseForPath` and `trashBaseForFolder` carry the base
  through Undo, Redo, Restore and Empty trash. `restoreFromTrash(names)` stays
  as a wrapper. `RawName::trash` and `RawName::restoreFromTrash` take an
  optional volume root and read/write relative records.
- Restore uses one helper that never replaces an existing entry: rename first,
  then a verified copy and remove across filesystems. At this point macOS
  Empty trash and Places Trash used `~/.Trash` only and Windows still had no
  native Empty trash; the first section above replaces that.
- Tests: `test_fileops` covers exact bytes, no overwrite and a real
  `/dev/shm` per-volume trash with relative records and restore; `test_rawname`
  covers relative raw-name records; `test_redo` checks `trashBases`; freedesktop
  layout cases skip on macOS/Windows. Native Windows and macOS cases are
  built and run by CI; this Linux work machine has neither compiler.

## Find results large-list timing (1 January 2027)

A timing guard now runs as part of the normal WindowUi test on every platform:
`TestWindowUi::findResultsLargeTableStaysFast`. It uses offscreen Qt, a
20,000-row synthetic VFS result with folders, regular files, missing sizes,
missing dates, missing both, and a password in every remote address, plus a
worker scan of 20,000 synthetic VFS files through `SearchTask::startVfs`.

Measured on the Linux work machine (AMD Ryzen 7 3800X, four shared vCPUs,
Ubuntu 24.04, GCC 13.3.0, Qt 6.12.1, Release): 20,000-row scan 86 ms, table
fill 116 ms, initial sort 60 ms, each column sort 44-175 ms, re-sort 100 ms,
select all 15 ms, Copy path 23 ms, Send to Shelf 13 ms, repeat Send to Shelf
9 ms; total 1.14 s (repeated runs 1.1-1.4 s).

The first measurements exposed two real defects, both fixed in product code:

- Send to Shelf asked `Shelf::Store::contains` and then `addUnique` for every
  selected row, and each call scanned the whole Shelf. At 20,000 rows one
  large send took about 2.47 s and a repeat send about 2.55 s. The action now
  collects the existing URIs in a set once and adds each new row once; the
  same sends take about 13 ms and 9 ms.
- The table sorted twice before it was shown: `setSortingEnabled(true)` sorted
  once and `sortByColumn(0, AscendingOrder)` sorted again. The header sort
  indicator is now set first and sorting is enabled once; initial sort fell
  from about 154 ms to 51-85 ms across runs.

`FindResults::fillTable`, `enableInitialSort`, `copyPaths` and `addToShelf`
moved to `src/findresults.*` so the dialog and the timing test run the same
code. Remote rows now redact the address once per row instead of twice, and
the row count is set once before items go in. Both changes were within run
noise at 20,000 rows, so no speedup is claimed for them. The full numbers and
bounds are in `docs/BENCHMARKS.md`; the guard fails if the Shelf actions fall
back to a per-row scan (2 s bound each) or any phase grows past its generous
bound.

## Preview timing bound on shared Windows CI (1 January 2027)

Two unrelated 20,000-folder preview tests had a 250 ms bound. On a shared
Windows runner they measured 252 ms and 267 ms and failed the build, while
the same tests passed on Linux and macOS. The bounds are now 1000 ms, which
still fails if the preview reads the whole folder instead of the head and
tail (that takes seconds).

## Find results stabilization (1 January 2027)

Stabilization pass over the new Find results list, match modes and Shelf
integration. Defects found and fixed:

- An unclosed glob character class (for example `[` or `a[`) made
  `wildcardToRegularExpression` return an invalid expression. Validation only
  checked regular expressions, so the glob matched nothing with no message.
  `compileNamePattern` now builds the glob and regex rule in one place and
  `validateNamePattern` reports a bad glob or regex before the scan starts.
- Sorting unknown values was inconsistent: a folder or unknown size was stored
  as -1 and sorted before a 0-byte file in ascending order, while an unknown
  date sorted after known dates. Unknown sizes now use the largest key and
  unknown dates keep the invalid date, so both sort after known values in
  ascending order. Equal keys compare a stored tie text (name, folder, URI),
  which makes the order a total order and keeps repeated sorts stable.
- Folder rows, remote results and raw-named results had blank or stale Size and
  Modified cells because the dialog used `QFileInfo` on the UI thread and
  skipped folders. `SearchScan::Result` now carries `matchSizes` and
  `matchModified` filled on the worker thread (folder size -1, real folder
  modification date, backend metadata for VFS, `statPath` for raw names). The
  table uses these values, so large result sets do no file I/O while filling.
  Fill also disables updates, sizes the two auto-width columns once and uses
  the native sort only after all rows are in.
- A remote Find result leaked a server password in the Folder column, the
  name tooltip and **Copy path**, and a redacted unreadable-folder summary
  message. All now use `VfsUri::redactCredentials` like the address bar and
  the Shelf tooltip.
- Sending the same selection to the Shelf again left the count right but gave
  an unclear message; it now says the entries are already in the Shelf. Empty
  selection is guarded in Copy path and Send to Shelf too.
- Each Find leaked its `SearchTask` and `QFutureWatcher` until the window
  closed. The task is released with `deleteLater()` after the scan finishes.
- Tests: `tests/test_searchscan.cpp`
  (`invalidPatternsAreReportedBeforeAScan` for bad glob and regex,
  `globAndRegexMatchNames` case folding including a non-ASCII letter, metadata
  checks for folders, raw names and VFS), `tests/test_searchtask.cpp`
  (`pathologicalRegexFinishesCancelsAndReturnsTheThread` checks bounded time,
  cancel, invalid expression and no busy worker thread),
  `tests/test_windowui.cpp`
  (`findResultsListIsSortableMultiSelectAndSendsToShelf` checks
  Name/Size/Modified sorting both directions, selection following files after
  a re-sort, Copy path and Shelf getting only selected rows, duplicate Shelf
  sends, disabled actions and clipboard on an empty selection, and task
  release; `remoteFindResultsRedactCredentialsAndSortMissingLast` checks VFS
  metadata, missing values last, and no password in Folder, tooltip, Copy path
  or Shelf tooltip; `findResultsCancelShowsCancelledAndRerunHasFreshResults`
  blocks a VFS listing, clicks Cancel on the progress dialog, checks the
  cancelled summary and empty disabled results, then runs a fresh search).
- Docs: README, COMPETITION, PORTING and CAPABILITY_GAP describe the glob
  whole-name rule, regex any-part rule, invalid pattern reporting, blank
  folder size, unknown values sorted last and password redaction.

## Find results list, glob and regex (1 January 2027)

- Find results: the Find results dialog is a sortable table with Name, Folder,
  Size and Modified columns (numeric Size and date Modified sort by value),
  multi-select rows, and Open, Show in folder, Copy path and Send to Shelf.
  Rows keep the exact path bytes, so a name that is not valid UTF-8 opens and
  reveals correctly. Show in folder moves the active panel and selects the
  first selected result; Send to Shelf adds each selected result to the
  session Shelf and shows the dock.
- Search modes: `SearchScan::Query::nameMatch` adds plain text, glob (`*`,
  `?`, `[..]`, whole-name, case-insensitive) and regular expression (any
  part, case-insensitive) matching for local and VFS scans. An invalid
  pattern is reported in the criteria dialog before the scan starts
  (`SearchScan::validateNamePattern`). Saved searches store the mode.
  Content search stays tied to the plain-text mode and is locked off in the
  glob and regex modes. `Result::matchIsDir` records the kind of each match,
  and `matchSizes`/`matchModified` carry its metadata.
- Tests: `tests/test_searchscan.cpp` (`globAndRegexMatchNames`,
  `invalidPatternsAreReportedBeforeAScan`, VFS glob and folder kind) and
  `tests/test_windowui.cpp`
  (`findResultsListIsSortableMultiSelectAndSendsToShelf`, which drives the
  real Find dialogs, sorts the table, multi-selects, copies paths and sends
  to the Shelf).
- Docs: `README.md`, `docs/COMPETITION.md`, `docs/PORTING.md`,
  `docs/CAPABILITY_GAP.md` and `docs/BENCHMARKS.md` now describe the modes and
  the results actions; the earlier glob/regex claim was corrected by making
  it real.

## Folder sizes, disk usage and docs screenshots (30-31 December 2026)

- Product: folder rows in the main Size column show their recursive size.
  `DirWorker::measureFolderSizes` runs `DiskUsage::scan` on the directory
  worker after the listing, sends sizes in batches keyed by URI and token,
  stops on a token change, skips symlinks, unreadable and raw-named entries,
  includes hidden files, and re-sorts once at the end when the panel is sorted
  by Size. `Entry::folderSize`/`hasFolderSize` are separate from the backend
  size so move/delete checks and selection summary are unchanged.
- Setting and cap: Preferences has a folder-sizes checkbox
  (`view/folderSizes`, on by default). Turning it off skips the size pass and
  clears shown sizes. The pass stops after 1000 folders or 200000 entries per
  listing (`DirWorker::kDefaultMaxFolders`, `kDefaultMaxEntries`); rows past
  the limit keep an empty Size cell and the listing stays complete. The
  scanner now takes `Callbacks::maxEntries` and reports `Result::truncated`
  and `entriesVisited`.
- Disk usage dialog: **Tools > Disk usage…** measures a tree on a worker task
  with cancel and shows the recursive size of each subfolder plus the largest
  files and folders.
- Bug fix: Miller columns were 200-260 px wide while the details layout
  reserves 226 px for the icon gutter, size and date, so names elided to two
  letters. Columns are now 320-400 px wide.
- Docs and screenshots: `README.md`, `docs/ROADMAP.md`, `docs/COMPETITION.md`,
  `docs/BENCHMARKS.md` and `docs/PORTING.md` describe the feature, the setting
  and the cap. New off-screen captures live in `docs/screenshots/`
  (`main-window.png`, `icons.png`, `miller-columns.png`, `preferences.png`,
  `disk-usage.png`) and are reproducible with `--screenshot` and
  `LISTISTA_SCREENSHOT_DIR` as described in the README.
- Tests: `tests/test_foldersizes.cpp` (recursive sizes, Size sort and
  re-sort, navigation cancellation, event-loop responsiveness, worker token
  stop, setting off/on, folder and entry caps), `tests/test_diskusage.cpp`
  (`entryBudgetStopsTheWalkAndMarksTruncation`),
  `tests/test_listingedge.cpp` and
  `tests/test_windowui.cpp` (`preferencesDialogTurnsFolderSizesOffAndOn`).
- Verification: local focused suites passed; CI run `52824399198` on
  `6f580a59` completed successfully on Linux, macOS, Windows and FreeBSD
  with all 78 test programs.

## Competitive re-survey and hard links (29 December 2026)

Re-checked the file-manager field (Dolphin, Nautilus, Thunar, Nemo, PCManFM-Qt,
Double Commander, Midnight Commander, Krusader, ranger, lf, Yazi, Files) against
the current tree, and re-measured the existing benchmarks.

- Docs: `docs/COMPETITION.md` now lists PCManFM-Qt, Midnight Commander, ranger
  and lf, records the 29 December measurements (`find`, `cp`, `rsync` only in
  this environment; `fd`/`lf`/`ranger`/`pyte` unavailable), and explains why
  each remaining gap was skipped (indexed search, destructive directory sync,
  WebDAV, ACLs, video/document thumbnails, plugins, packaging). The earlier
  claim that transfer queue and pause/resume were missing was corrected: queue
  (`MainWindow::startTask`/`startNextTask`), cancel-queued (`cancelJob`) and
  pause/resume (`FileTask`, `OperationDialog`, `FileOps::waitIfPaused`) are in
  the tree; the paused-download path has a regression test in
  `tests/test_previewwindow.cpp`. `docs/BENCHMARKS.md` capability table and
  closing notes match.
- Product: new `file.hardlink` ("Create hard link") for the selected regular
  local file, default name `<name>.hardlink`, with `FileOps::createHardLink`.
  `file.symlink` now uses `FileOps::createSymbolicLink`; both validate the
  name, refuse an occupied target (including a dangling symlink), never
  replace an existing entry, and report the failure in a warning instead of
  ignoring it. Hard links refuse directories, symlinks and cross-filesystem
  attempts. Duplicate, Create link and Create hard link were added to the file
  context menu and share the selection requirement.
- Tests: `TestCoreRegressions::createHardLinkSharesTheFile`,
  `createHardLinkRefusesUnsafeTargets`, `createHardLinkCommandUsesSelectedFile`,
  and hard-link state assertions in
  `TestWindowUi::contextMenuFollowsThePaneState`. Focused run:
  `WindowUi` and `CoreRegressions` both passed (8.84 s total).
- Verification after the full rebuild (all targets, `-j4`, exit 0): three
  consecutive full `ctest --test-dir build -j4 --output-on-failure --timeout 120`
  runs each passed 76/76 with zero failures (40.33 s, 31.69 s, and the third
  run completed with exit 0). Final push CI result is recorded on the commit
  in GitHub Actions.

## Confirmed remote delete (P0 B5, 28 December 2026)

Started from the B5 item: bind queued SFTP/SMB folder deletion to the list the
user approved, with a local test double first.

`file.trash` in `src/mainwindow.cpp` no longer calls `Vfs::remove(uri, true)`
from the job. The non-local branch now goes through the new module
`src/confirmeddelete.h/.cpp`:

- **Approval list:** `ConfirmedDelete::capture` lists each selected path and
  every child on the server (through `Vfs::list`). A path whose parent listing
  fails, or whose row is unreadable or has no verified name, goes to
  `Snapshot::unclear`; nothing is deleted while that list is not empty, and the
  UI shows a warning with those paths. The confirmation names the number of
  approved entries and says new entries stay.
- **Queued execution:** `ConfirmedDelete::execute` runs on the task worker
  from the captured snapshot, deepest first. Before each path it reads a fresh
  parent listing and checks type, link kind, reported size and date (when the
  backend reports them), and for a folder the current child names: an approved
  child may be gone because it was already deleted, but any new name is a
  change. Every removal is `recursive=false`, so a new entry can never be
  swept into a folder delete. Missing, changed or unreadable entries and a
  refused delete stop the job and leave that path and the rest unhandled.
- **Receipt:** `Result` has one row per approved path with an outcome
  (`deleted`, `failed`, `kept, changed`, `kept, identity unclear`,
  `not attempted`, `not deleted, not confirmed`). `receiptText` writes exactly
  one line per path. A stopped or failed job puts that text in the task error
  (the warning box); success and cancel show it in a `Delete receipt` box; a
  No or a closed question (`notConfirmed`) shows it with nothing deleted.

Tests:

- `tests/test_confirmeddelete.cpp` (local `MemoryRemoteBackend` in
  `tests/memoryremote.h`, schemes `sftp` and `smb`):
  `newEntryAfterConfirmationStaysAndStopsTheFolder`,
  `changedFileIdentityKeepsTheFile`,
  `unclearIdentityStopsBeforeAndDuringTheDelete`,
  `abortGivesEveryPathAnOutcomeAndKeepsTheRest`,
  `noAnswerGivesEveryPathAnOutcomeAndDeletesNothing`,
  `smbFolderWithoutMetadataIsDeletedFromTheApprovedList` (SMB lists no size or
  date; identity is path, type and the approved child set, and every remove is
  non-recursive and deepest first).
- `tests/test_windowui.cpp` through the real window and `file.trash` on an
  `sftp://` pane: `remoteDeleteKeepsNewEntryAndShowsPerPathReceipt` (an entry
  added after Yes before the queued job runs stays; the receipt has three
  lines and no line for the new entry) and
  `remoteDeleteWithoutAnAnswerShowsReceiptAndKeepsFiles` (closing the question
  gives a `not deleted, not confirmed` line for each approved path and keeps
  every file).

Docs: `docs/PORTING.md` item 20, `docs/CAPABILITY_GAP.md` remote-delete note
and `docs/SAFETY_FIXES.md` now name this flow. The command is `file.trash`
(`MainWindow` `Files` command), which calls `ConfirmedDelete::capture`,
`ConfirmedDelete::execute`, `ConfirmedDelete::notConfirmed` and
`ConfirmedDelete::unverified`.

Local: full build succeeded; `test_confirmeddelete` 8 passed, 0 failed, 0
skipped; `test_windowui` new cases 4 passed (2 tests plus init/cleanup), 0
failed, 0 skipped. Full `ctest --test-dir build -j4 --output-on-failure` 76/76
passed in 33.24 s on a second run.

The first parallel run had `SelectionCommands::millerSelectionDrivesCompressExportAndTransferPreview`
fail once (`archiveNames` had 1 entry instead of 2). Root cause: compressing
to an archive uploads each selected member as its own verified atomic rewrite
of the archive, so the archive file exists and is non-empty after the first
member while the second is still being written. The test waited only for
"file exists and size > 0" and then listed the archive during the job. The
product path is correct (each rewrite is verified and published atomically;
the task is still shown as running). The test now waits for the task's
`Done` status before listing the archive, and keeps the same two-member
assertion. Checked with 5 consecutive full `ctest --test-dir build -j4` runs:
76/76 passed each time (33.29 s, 35.21 s, 32.68 s, 34.74 s, 38.85 s) and 5
consecutive `test_selectioncommands` runs, 13 passed each time.

## Move job identity checks (P0 B4, 28 December 2026)

Started from the B4 item: verify F3 with a test of the move job itself, and
separate direct rename, volume change, merge and raw names.

`FileOps::moveLocalEntry` (`FileOps::copyAllResult`, `FileOps::copyUrisResult`)
has four routes with different checks before the source is removed:

- **Same volume, new destination:** `NoReplace::rename` publishes the source
  under the destination name in one operation. No bytes are copied and no
  recheck is needed. A file or folder keeps its device and inode.
- **Cross-volume:** the source tree is captured with `TreeSnapshot::capture`
  before the copy. After publishing, `TreeSnapshot::missing` requires each
  source item to be at the destination with matching bytes (SHA-256 for files,
  link target for links), `metadataDifferences` requires preserved
  permissions/timestamps/user xattrs, and `TreeSnapshot::compare` requires the
  source tree to be unchanged before `removeTreeLocal`.
- **Merge (destination folder existed):** the same `TreeSnapshot` and
  metadata checks run; destination-only files are ignored and stay in place.
- **Raw names (not valid UTF-8):** `RawName::moveEntry` hashes the entry's type
  and exact bytes with `detail::treeFingerprint` before `copyEntry`, then
  re-checks that the published destination equals that fingerprint and that
  the source is still unchanged before `removeTree`. This covers files, links
  and folders.

While testing this, `RawName::copyDirectoryBytes` was found to recurse into
itself for every child as if it were a folder, so a raw-named folder containing
a regular file failed to move ("Could not read child.txt"). It now dispatches
folders to `copyDirectoryBytes`, links to `copyLinkBytes` and other entries to
`copyFileBytes`.

`MoveRecheck` is not called by `FileOps::copyAll` or `FileOps::copyUris` (or any
other production code). It is a standalone stat+digest helper with its own
`MoveRecheck` test; the move routes above already perform the needed
checks, so `MoveRecheck` is not needed and was left unchanged.

New tests in `tests/test_core_regressions.cpp`, all through the real move
entry points:

- `moveSameVolumeIsADirectRename`: file and folder direct rename via
  `FileOps::copyAllResult`; no copy steps (`progress.step` stays 0), one
  `itemDone`, source gone, payload intact, and on Unix the destination keeps
  the source device and inode.
- `moveAcrossFilesystemsKeepsOriginalOnLateChange`: copies from a `/dev/shm`
  folder to a folder on another filesystem, skips when no second filesystem is
  available. (1) A `progress.itemDone` hook replaces the published destination
  with same-size bytes; the job reports "did not deliver everything" and the
  source stays with its original bytes. (2) The hook changes the source with
  same-size bytes and restores its mtime; the job reports "changed while it
  was being moved", the source stays, and the destination keeps the verified
  bytes.
- `moveMergeKeepsExistingFilesAndDetectsLateDestinationChange`: a merge move
  (`ConflictReplace`) keeps the destination's own file and removes the source;
  if the merged destination changes after publishing, the source folder stays
  and the report names the missing delivery.
- `rawMoveKeepsOriginalWhenSourceOrDestinationChanges` (Unix, skipped when the
  filesystem refuses a non-UTF-8 name): raw-named file with destination changed
  after publish, raw-named file with source changed after publish, and a
  raw-named folder whose child changes after publish. In each case
  `RawName::moveEntry` refuses and the source stays.

Docs: `docs/PORTING.md` row 9 now names the four routes and corrects the old
claim that `MoveRecheck` was wired into `FileOps::copyAll`/`copyUris`.

Local: full build succeeded; full `ctest --test-dir build -j4 --output-on-failure`
75/75 passed in 30.85 s. `test_core_regressions` 4 new tests passed (6 passed
including init/cleanup, 0 skipped; `moveAcrossFilesystemsKeepsOriginalOnLateChange`
ran on this Linux machine's `/dev/shm`). CI run #188 on `ba96ebcd` (the previous
B2 wait fix):
Linux, FreeBSD and Windows CTest all passed. The Windows diagnostic loop (a
direct run without the offscreen platform) still failed
`millerSelectionDrivesCompressExportAndTransferPreview`: on the native Windows
save dialog `selectFile()` has no effect and `selectedFiles()` stays empty, so
the export check's driver gave up after 40 tries and no file was written.
`tests/test_selectioncommands.cpp` now has its own `main()` that sets
`Qt::AA_DontUseNativeDialogs` before creating `QApplication`, so the test uses
Qt's widget save dialog on every platform. That fix must be rechecked by a
later Windows CI run.

## Miller selection in Shelf, copy, move, compress, export and preview (28 December 2026)

Started from the P0 B2 item: a window test for Miller → Shelf, copy and move,
and the other selection commands, before trusting their choice of rows.

Five commands read the hidden single-column view's selection even in Miller
mode: `file.collectToShelf`, `file.copy` / `file.move` (`copyToOtherPanel`),
`file.compress`, `file.exportList` and `file.checkDestination` /
`file.dryRunTransfer` (`previewTransfer`). They now use the active panel's
`selectedUris()` and `selectedEntries()` (the deepest selected Miller column),
in the same paired order as `clipboardCopy` and `viewFiles`. Export's selected
rows are built from those entries; "All visible entries" uses
`visibleListModel()` / `visibleListView()`, the rightmost Miller column. With
an empty selection, copy, move and transfer preview refuse with the status-line
message the window already uses, compress says "Select something first.",
Shelf adds nothing and export falls back to the visible listing instead of a
stale selection.

The new tests found one more selection bug: `MillerColumnsView::clearVisibleSelection()`
cleared only the rightmost column, so after "Select none" the selected parent
folder in an earlier column became the "deepest selected column" and copy or
move acted on it. It now clears every column.

Tests in `tests/test_selectioncommands.cpp`, all through `CommandRegistry::run`
and the real `MainWindow`:

- `millerSelectionDrivesShelfCopyAndEmptySelection`: A is selected in details,
  switch to Miller, select B and C in `sub`; Shelf holds exactly B and C's URIs
  and a second send adds no duplicate; copy puts only B and C into the other
  panel; Select none then copy does nothing and does not touch A (also checked
  for compress, transfer preview and Shelf).
- `millerSelectionDrivesMoveAfterClearingIt`: Select none then move moves
  nothing; selecting B and C then moves exactly those two files and leaves A
  and D in place.
- `millerSelectionDrivesCompressExportAndTransferPreview`: compress creates
  `bundle.zip` containing only `b.txt` and `c.log`; export's default selected
  CSV has only those rows with their full `sub` paths; the dry-run transfer
  preview names two items to create and neither A nor D. The test registers
  `ArchiveBackend` beside `LocalBackend`.
- `millerSelectionFollowsFilterAndRescan`: filter `b` hides `c.log`, Select
  all and copy takes only `b.txt`; after clearing the filter, scanning another
  folder and scanning the source again, selecting B and C copies both to a
  fresh destination.

The export check now waits until the save dialog's own `selectedFiles()`
reports the exact target path before it accepts the dialog. Accepting on the
first visible tick returned no file in the Windows diagnostic run even though
the CTest run passed.

Local: full build, `ctest --test-dir build -j4 --output-on-failure` 75/75
passed, including `SelectionCommands` (13 passed) and `SftpHostKey` (4 passed,
0 skipped with `python3`). CI run #187 on `87402147`: Linux, FreeBSD and Windows
all passed 75/75 CTest, `SelectionCommands` and `SftpHostKey` included.

## FreeBSD folder rename and recovery bin (28 December 2026)

Started from CI run #184 on FreeBSD: `FileOps::renameAcceptsAPathWithATrailingSlash`
returned "Could not rename dir", `RecoveryBin` failed three folder cases with
"Could not move tree: Operation not permitted" (`takesAFolderWithAnEmptyFolderAndALink`,
`takesAFolderOnlyOnceWhenAChildIsAlsoSelected`, `restorePutsAFolderBack`), and
`PreviewWindow` hit the 120 s CTest timeout.

All three have one cause. `NoReplace::renameRaw` falls back to `linkat` plus
`unlink` when the kernel has no exclusive rename (FreeBSD 14 has no
`renameat2`) or the filesystem refuses the flag. A directory has no hard link,
so the fallback failed with `EPERM` for every folder rename. That broke folder
renames and the recovery bin's folder moves. `PreviewWindow` then hung in
`emptyingDeletedFilesKeepsTheWindowAnswering`, because emptying the trash could
not move the 600 folders into the recovery bin, so the test waited for the full
120 s timeout.

The fallback now checks the target once with `lstat` for a directory, refuses an
existing entry with `EEXIST`, and otherwise calls `rename(2)`. Files keep the
hard-link fallback. The existing `FileOps`, `RecoveryBin` and `PreviewWindow`
tests cover this on FreeBSD; the FreeBSD CI job is the proof. CI run #186 on
`bab61f97`: FreeBSD 75/75 passed, including `FileOps` (0.45 s), `RecoveryBin`
(0.02 s), `PreviewWindow` (9.05 s, previously the 120 s timeout) and
`CoreRegressions`; Linux also 75/75.

## Windows undo, rename error mapping and trash record check (28 December 2026)

Started from CI run #184 on Windows, where `CoreRegressions` failed on
`ordinaryMoveUndoPutsTheFileBack`, `undoRenameRefusesOccupiedOriginalName` and
`trashNameDoesNotOverwriteOrphanInfo`, and `PreviewWindow` failed on
`renamingAnOrdinaryNameIsUndoneToo`.

- `RawName::renameEntry` under `#else // Q_OS_UNIX` was a stub that always
  failed with "Names that are not valid UTF-8 can only be handled on Unix."
  `MainWindow::applyUndo` calls it for ordinary rename and move undo on every
  platform, so undo of an ordinary rename or move always failed on Windows.
  The Windows branch now renames with `NoReplace::rename` on the encoded bytes.
- `NoReplace::rename` on Windows returned raw `GetLastError()` values while
  callers compare with `EEXIST`, `ENOTEMPTY` and `EXDEV`. The Windows branch
  now maps Win32 codes to errno values and retries briefly on a sharing
  violation or access denied, as `AtomicFile::publish` already did for
  replace. `AtomicFile::publish` Windows branch uses the same errno values.
- `trashNameDoesNotOverwriteOrphanInfo` compared the raw source path with the
  `.trashinfo` record, whose `Path=` is percent-encoded (a Windows drive colon
  is `%3A`). The test now parses the `Path=` line and decodes it before the
  comparison, so both the old record and the new record's stored path are
  checked.
- `tests/test_sftp.cpp` now also looks for `python` when `python3` is missing,
  so the SFTP host-key tests can run on a machine that only has `python`.

The new tests `moveKeepsOriginalWhenCopyStops` and
`rawMoveWriteFailureKeepsOriginalAndEarlierTarget` are Unix-only, like the
`RawName` byte paths they exercise. `SftpHostKey` still skips if Python or
paramiko is missing; the skip message says which one.

CI run #186 on `bab61f97`: Windows 75/75 passed. `CoreRegressions` passed
`ordinaryMoveUndoPutsTheFileBack`, `undoRenameRefusesOccupiedOriginalName` and
`trashNameDoesNotOverwriteOrphanInfo` (8 Unix-only skips), and `PreviewWindow`
passed `renamingAnOrdinaryNameIsUndoneToo`. `SftpHostKey` passed in CTest as a
skip because the Windows runner has no `python3` or `python` on PATH; Linux
ran it in 0.86 s and locally all 4 passed, 0 skipped. macOS was cancelled again
by the workflow, not by a test failure.

## Sparse copy read from the hole (28 December 2026)

Started from `a5b1fe9d`, whose Linux and FreeBSD jobs failed in
`CoreRegressions` on `copySparseFileStaysSparse` ("sparse.bin changed while it
was being copied"), `rawCopyEntryKeepsSparseFileSparse` and
`localVfsCopiesKeepSparseFilesSparse` (wrong content).

Both sparse copy loops (`FileOps::copyFileData` and `RawName`'s byte copy)
used `lseek(..., SEEK_HOLE)` to find the end of a data extent. That call leaves
the descriptor's offset at the hole, and the following `read()` started there
instead of at `written`, so the start of the file was filled with zeros from
the hole and the tail was never read. Both loops now seek back to `written`
after `SEEK_HOLE`, as they already did in the `SEEK_DATA` branch, and the
comment that claimed the seeks do not move the offset is corrected.

Both loops also check the copied length against the size they started with
(`FileOps::copyFileData`: `written == expected`; `RawName::copyFileBytes`:
`written == expected`) before verification or publishing. `RawName::moveEntry`
checks the published file's size against the source before it removes the
original, so a short copy can never delete the source.

Tests: the existing `copySparseFileStaysSparse`,
`rawCopyEntryKeepsSparseFileSparse`, `localVfsCopiesKeepSparseFilesSparse`,
`copySparseFtruncateFailureLeavesNoPartialFile` and
`rawCopyEntryWriteFailureRemovesStagedFile`; new
`sparseCopyKeepsHolesAtStartMiddleAndEnd` (hole first, middle and last plus a
normal dense file, through FileOps, RawName and local VFS fetch, compared by
size and full content with the original read back independently),
`moveKeepsOriginalWhenCopyStops` (short read and abort on move, with an
earlier target under replace) and
`rawMoveWriteFailureKeepsOriginalAndEarlierTarget` (file-size limit on move).
The local `/dev/shm` answers `EINVAL` to `SEEK_DATA`, so the local run takes
the all-zero-chunk path; the CI Linux/FreeBSD run proves the hole-reporting
path.

## Windows build fix for the raw-name text editor (28 December 2026)

Started from `2f14a092`, where the Windows job had failed in Build since
`ffbfe0ef`. `modifiedMsOf` and `readRawFileText` lived in `src/mainwindow.cpp`
inside `#if defined(Q_OS_UNIX)`, but three call sites (the open/read, the
writable check and the same-second conflict check for a raw-named text file)
were not guarded, so MinGW/UCRT64 reported them as undeclared. A raw name cannot
exist on Windows today, but the compiler still checks the code.

Both helpers, the writable check and a new `statRawFile` now live in the
header-only `src/rawtext.h` (`namespace RawText`). The Unix bodies are the same
POSIX calls as before, including sub-second `st_mtim`/`st_mtimespec`; other
platforms use `QFile` and `QFileInfo`, so the same helpers compile and are
tested on Windows, Linux, macOS and FreeBSD. The call sites in
`src/mainwindow.cpp` call `RawText::` and the unguarded POSIX includes moved
into the header.

Held by `rawTextReadRoundTripsOnEveryPlatform` and
`rawTextSameSecondMillisecondEditOnEveryPlatform` in
`tests/test_core_regressions.cpp`, with no `Q_OS_UNIX` guard. The second case
sets two modification times in the same second that differ only in
milliseconds and checks that `statRawFile` and `readRawFileText` see the
change; it skips only on a filesystem that does not keep sub-second times.

## The copy at the path limit, and hard links (14 December 2026)

Started from `c59c86e6`, with the two defects the sweep above left open. Each
one has a regression case that fails on `c59c86e6` with the new test file on
top, and passes on this head.

### Fixed: a legal destination near `PATH_MAX` failed

The staged sibling was always `.listista-copy-<uuid>`: about fifty bytes added
to the destination's folder. A destination whose own full path fit the limit
therefore failed with "Could not write <target>" because the private name did
not fit, and nothing was published (a clean failure, not data loss).

`AtomicFile::stagingPath` now sizes its name to the room that is left: the path
limit on Unix (`PATH_MAX`, never shorter than two bytes, never longer than
`NAME_MAX`) and `NAME_MAX` on Windows. When the full name does not fit, it keeps
a leading dot and as much of the random part as fits. A short name is not as
unique as a UUID, so `copyFileData` opens the staged file with
`QIODevice::NewOnly` and asks for another name when that one is taken; a real
open failure is still reported. This covers every staged copy: a single file, a
file inside a copied folder, and the overwrite/replace route, which all go
through the same function, and `AtomicFile::write` for saved files.

Held by `copyAtThePathLimitSucceeds`, which builds a folder 45 bytes below the
limit (`/d` per level, ~1,340 levels on Linux), asserts that the destination
itself fits while the old fifty-byte name did not, then copies a single file
and a folder into it and reads both back. On `c59c86e6` it fails with
"Could not write"; here it passes.

### Fixed: hard-linked source files became separate copies

A tree that held one file under two names was copied as two independent files,
so the destination used twice the space and edits stopped being shared. The
job now keeps `(device, inode)` of each source file it copies, taken with one
`fstat` on the descriptor the copy already has (`GetFileInformationByHandle` on
Windows, only when the file has more than one name). The second name for the
same inode is not read again: a hard link to the first destination is staged in
the same private way and published by the same rename, so replacing an existing
destination works the same. The link joins two names on the destination, so a
destination on a different filesystem than the source keeps the pair as well.
If the link cannot be made (a mount point inside the destination tree, or a
filesystem without links), the copy falls back to the full verified byte copy,
which gives two identical files. The linked name is counted in the progress and
in the folder-sync bound like any other published name. The copy phase of a
move across filesystems uses the same job, so a moved tree keeps its links there
too; the undo, restore and trash routes pass no job and are unchanged.

Held by two cases:

- `copyKeepsHardLinkedFilesLinked` copies a tree with one file under three names
  (two in one folder, one in a subfolder) into a fresh destination, checks that
  all three names hold the bytes and share one device and inode, runs the same
  copy again so every existing name is replaced, and checks the same. On
  `c59c86e6` it fails with "/two.txt is a separate copy, not a hard link".
- `copyHardLinkedFilesToAnotherFilesystem` copies the pair into `/dev/shm`,
  when that is a different filesystem from the test folder, and checks that the
  two destination names are still one file there: the link joins two names on
  the destination, not the source, so a destination on another filesystem than
  the source keeps the pair.

### Verification on the pushed head

```
cd /tmp/b3 && ctest -j4
# 100% tests passed out of 73
./tests/test_fileops
# Totals: 73 passed, 0 failed, 1 skipped
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/crashcopy.py --files 5000 \
    --binary /tmp/b3/tests/copy_job
# PASS
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista /tmp/b3/tests/copy_job
# PASS: every copy matched its source byte for byte, link for link
```

The skipped case is the read-only-folder refusal, which cannot be seen by a
user who can write to a read-only folder; on FreeBSD the permission cases skip
because CI runs as root.

### Limits that remain

- The destination's own full path must still fit the platform limit: the fix
  makes the private name fit the room that is left, it does not lift the limit.
  A destination with two bytes of room is copied to a name too short to be
  private, which is why the staged file is created exclusively and re-chosen.
- Hard links are kept for names that are part of the same job. A name whose
  other names are outside the copied set is copied as an ordinary file, and a
  tree whose destination spans more than one filesystem (a mount point inside
  it) gives full copies on the other filesystem. Windows keeps links on NTFS and
  ReFS; a FAT or exFAT destination gets full copies.
- A sparse file is copied sparse both by `FileOps::copyFileData` and by
  `RawName::copyEntry` (holes are found with `SEEK_DATA`/`SEEK_HOLE`, or all-zero
  chunks are left as holes where a filesystem cannot report holes), a copy job
  checks the destination volume's free space before it starts and refuses the
  job when the source blocks do not fit (`RawName::copyEntry` makes the same
  check), a name that is not valid UTF-8 still cannot pass through
  `FileOps::copyAllResult` (the window's `RawName` route handles those), ENOSPC
  after the check is still simulated with `RLIMIT_FSIZE`, and keep both no
  longer falls back to the original name after 9,998 taken candidates; it keeps
  searching, and a job fails with an error if no free name exists.
- DuplicateFinder screens same-sized files with a 64 KiB prefix hash before it
  hashes a file fully; files no larger than the prefix are hashed once.

## Stabilisation on main, and a defect in the copy (14 December 2026)

Started from `62bf46f4`. The first part was the repository itself, then the
operations a user performs were run against this tree rather than read about.

### The repository is one branch

Every other branch holds only commits that are already in `main`:
`git rev-list --count origin/main..<branch>` is 0 for all four branches that
were on `origin` (`fix/fileop-p0` and three `freebuff/*`), for the listista
branches checked out in this worktree, and for `freebuff-base`. There were no
open pull requests, no tags on `origin` and no stashes. The five stale branches
on `origin` were deleted, so `main` is the only branch there. The other local
branches belong to other chats on this shared machine and were left alone.

The tags in this clone (`v0.38.2-1` and the rest) are not stranded listista
work: they belong to the upstream Haiku project `kambuziarendal/listi`, which
this clone also fetches, and they are still on that remote. They were not
merged.

### What was run

32 new cases in `tests/test_fileops.cpp`, each driving the real
`FileOps::copyAllResult` on a real tree:

- overwrite and conflict: replace over a short, a longer and an empty file, a
  hard link, a live symlink, a pipe and a 5 MiB file; keep both with the next
  name taken and on a hidden file; skip; abort mid-job; both directions of a
  file-versus-folder name clash; a move that replaces; a move that merges into
  an existing folder; a move onto a folder that must keep its source;
- permissions: a read-only destination folder, a folder without search
  permission, an unreadable source file and folder, a read-only destination
  file, a moved mode on overwrite;
- shapes: an empty file and an empty folder, a dangling symlink, a socket, a
  pipe in both directions, a symlinked destination folder, a link into the
  source, a copy into its own folder through a link, a 254-byte name, 300- and
  1,000-level trees;
- cancellation: a bulk copy stopped by the user, and a large copy stopped while
  its read-back runs on the second core;
- the large-file verify path: replacing an existing destination, cancelling it,
  and a write that stops part way through it.

### Found and fixed: an unreadable folder was copied as an empty one

`QDir(source).entryInfoList()` returns an empty list for a folder with no
entries **and** for a folder this process may not read. The copy took the empty
list as "nothing to copy": it created the destination folder and reported the
source as copied. A user copying a folder they cannot read (mode `000`, a
root-owned backup folder, a folder on a volume with a permission fault) was
told the copy succeeded and got an empty folder. Nothing was written, but the
missing files were not reported as missing either.

Reproduced on `62bf46f4` by `copyUnreadableSourceFolderReportsAndLeavesNothing`
and `copyUnreadableSubfolderFailsTheParent`; both failed there. When the
listing comes back empty and `QDir::isReadable()` says the folder cannot be
read, the item now fails with "Could not read the folder <name>", and the
destination folder this job created for it is removed again, so a refused
folder leaves nothing behind. Both cases pass now, and a readable empty folder
still copies as before (`copyEmptyFolderCreatesIt`).

### What matched and needed no change

Every other case above passed on the first run. In particular: a file cannot
take a folder's name and a folder cannot take a file's, in both copy and move,
and the entry that was there keeps its bytes; a hard link is not written
through when its other name is replaced; replacing a symlink replaces the link,
not its target; an empty file truncates an existing destination; keep both
picks the next free name and keeps a hidden file hidden; skip counts the item
and writes nothing; abort stops the job after the copies before it; a move
merges into an existing folder and removes the source only after every file
arrived; a socket is refused and publishes nothing; a pipe replaces a file and
a file replaces a pipe; the copy into a 1,000-level tree is exact; a 254-byte
name copies; cancellation of a bulk copy and of a large copy leaves no staged
file and no published half; and the large-file second-core verify survives a
replaced destination, a cancel and a write that stops at 1 MiB.

### Verification on the pushed head

```
cd /tmp/b3 && ctest -j4
# 100% tests passed out of 73
./tests/test_fileops
# Totals: 70 passed, 0 failed, 1 skipped
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/crashcopy.py --files 5000 \
    --binary /tmp/b3/tests/copy_job
# PASS: every file reported complete has its name, its size and its exact
# contents after SIGKILL (10%, 50%, 90%, after JOB-OK, and three kills inside
# the 64 MiB write)
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista /tmp/b3/tests/copy_job
# PASS: every copy matched its source byte for byte, link for link
```

The one skipped case is the read-only-folder refusal, which cannot be seen by a
user who can write to a read-only folder. The pre-fix run is the pre-fix
commit's `src/` with this test file on top: both unreadable-folder cases fail
there and pass here.

### Still open

- **ENOSPC is still simulated**, not produced: this host has no root, so a
  volume cannot be mounted full. A file-size limit (`RLIMIT_FSIZE`) makes the
  write stop in the same branch, and `copyLargeFileWhoseWriteFailsKeepsTheDestination`
  now covers that branch for a file above the second-core threshold.
- A sparse file is copied sparse by `FileOps::copyFileData` and
  `RawName::copyEntry`, and both refuse before writing when the destination
  volume has less free space than the source blocks need (a test can pass the
  number in `Progress::availableBytes`). A name that is not valid UTF-8 still
  cannot pass through `FileOps::copyAllResult`; the window copies those through
  `RawName`.
- Keep both no longer falls back to the original name after 9,998 taken
  candidates; it keeps searching, and a job fails if no free name exists.

The two defects this pass opened with — a destination near `PATH_MAX` failing on
its staged name, and hard-linked files becoming separate copies — are fixed
above, each with a case that failed on `c59c86e6`.

## The copy against the conditions users hit (13 December 2026)

A run of the real copy job against the conditions the suite did not cover (a
volume that fills up, a destination removed or made read-only mid-job, links,
pipes, an unreadable and an empty source, newline and quote names, a 120-level
tree, two jobs into one destination) found three reporting and durability
defects. Each was reproduced against `main` before the fix:

- `Result.itemsCopied` counted one copied file as two whenever the caller asked
  for `itemDone`, and one per file inside a copied folder: a two-file copy
  reported four and a folder of two reported three. It now counts each
  completed source once, with or without callbacks; `itemDone` only reports
  progress. Held by `copyCountsEachSourceOnce`.
- A pipe called `itemDone` itself and the caller called it again, so one pipe
  advanced the progress count twice. The caller reports it now, and the pipe
  test asserts one completion.
- A symlink or pipe name was published by rename but never added to the
  `DirectorySyncBatch`, so the 32-name/100 ms bound did not cover those entries:
  a job of links left every name unsynced until the end. Both now add their
  name, and a symlink announces it before it is copied. Held by
  `copySyncsNamesOfPipes`, which needs four folder syncs for 100 pipes.

What was checked and matched the documented behaviour, with no code change: a
real 1 MiB tmpfs that runs out of space mid-file fails the item, exits
non-zero, removes the staged file and keeps an existing destination; so does a
destination deleted mid-copy (64 MiB into a removed folder: one clean error, no
crash) and one made read-only mid-job (300 of 2,000 copied, the rest failed, no
staged litter, every visible file complete). An unreadable source fails without
touching an existing destination. Empty files, newline, tab, quote and
trailing-space names, and a 120-level tree copy exactly. Two processes into one
destination end with every file complete, no staged files and the documented
keep-both duplicates. New tests hold the unreadable source
(`copyUnreadableSourceKeepsTheDestination`), the failed write
(`copyWhenTheWriteFailsKeepsTheDestination`, a file-size limit stands in for a
full disk), the awkward names (`copyKeepsAwkwardNames`) and the deep tree
(`copyDeepTree`).

Two limits are unchanged and are not defects in the copy: a hard link is
copied as its own file (a move renames and keeps the link), and a sparse source
is now copied sparse through `FileOps::copyFileData` and `RawName::copyEntry`.
A name that is not valid UTF-8 cannot be expressed through
`FileOps::copyAllResult`; the window copies those through
`startRawTransfer`/`RawName`, which is a separate route and not covered here.

## A copy's cost, measured and cut (12 December 2026)

The last measurement said a copy of 5,000 small files was 1.5× `cp -a` and
blamed "hashing, fsync and readback" without measuring that split. It is
measured now: `FileOps::CopyTiming` (`src/fileops.h`) times every phase of the
real path, `tests/bench_workload` opts in and prints one line per phase, and
`tools/bench.py` turns them into the table in `docs/BENCHMARKS.md`. The split
found three things that were not the guarantee: a per-file identity check
(`samePath`, canonical paths) that ran before the cheap existence test and cost
23% of the job, a folder fsync after every file, and a per-file flush from the
buffered writer.

What changed, all in `src/fileops.cpp` unless noted:

- ask `entryExists` (one `lstat`, one call instead of `exists()` plus
  `isSymLink()`) before `TransferPlan::samePath`, not after;
- sync the destination folder once per job (`DirectorySyncBatch`, flushed on
  every way out of the job) instead of once per file;
- write unbuffered and retry a short write, so there is no per-file flush;
- carry metadata through the descriptor the copy still has open, with one
  `futimens` for both times instead of two `setFileTime` calls;
- take the size from the caller's `QFileInfo`, so the last read reaches the end
  and no read follows it, and a source that ends early fails the item instead
  of publishing a short copy;
- read the staged file back with `pread` at an offset (one syscall, not `seek`
  plus `read`) and exactly the bytes written;
- skip the special-file `lstat` when the caller already knows the source is a
  regular file;
- `AtomicFile::publish` gained `syncFolder` and `AtomicFile::syncDirectory`
  (`src/atomicfile.h`) so the job can batch that flush.

Paired against the previous commit on the same tree, seven rounds: **1,583 →
840 ms** for 5,000 × 1 KiB, against `cp -a` 914 ms and `rsync -a` 960 ms in the
same window; two other windows gave 1.4× and 1.7×. The single 64 MiB file went
195 → 173 ms, and its phase table shows 118 of those 173 ms are the two SHA-256
passes, with the rest faster than `cp -a`. That part is irreducible without
dropping verification or hashing on a second core; a later change put the
read-back hash on a second core for files of 4 MiB and over, and it returned
27–31% of the 256 MiB row (`docs/BENCHMARKS.md`).

The integrity guarantee is unchanged: hash while writing, fsync, read back,
hash again, compare, then publish. (The read-back on a second core runs while
the file is still being written, so it now comes before the fsync; the fsync
still comes before the name is published.)

That change first synced the destination folder only when the job ended, which
left the names of a whole job exposed to a power loss. A later commit bounds
that: the job counts the published names no folder sync covers yet and syncs
their folders after at most 32 names or 100 ms, and always at the end, so a
power loss can lose at most 32 directory entries and never their data. It costs
3.0 ms of folder syncs for a 5,000-file job (200 syncs at 15 µs), which two
copy-only interleaved comparisons of the two builds (`tools/compare_copy.py`)
cannot tell from zero: +17 and −38 ms, while the row the change does not touch
moved by +10 and +2 ms. Two cases in `tests/test_fileops.cpp` hold the bound.
`tools/crashcopy.py` with `tests/copy_job` kills a real 5,000-file copy at 10%,
50%, 90% and after success, and three times inside the write of a 64 MiB file:
no reported file was missing, truncated or different, and the 64 MiB name was
absent at all three mid-write kills (a kill after `JOB-OK` left it complete).
That test cannot show a power loss (SIGKILL leaves the page cache), which is
why the bound is enforced and measured rather than argued.
Details and per-phase numbers: `docs/BENCHMARKS.md`.

## Search no longer stats a tree to look at its names (12 December 2026)

A reproducible benchmark now answers "how fast is Listista against the field"
for the three heavy paths: `tools/bench.py` builds a fresh tree (20,000 files in
one folder, 20,000 in 200 folders, 5,000 copy files, four 16 MiB files), runs
`tests/bench_workload` for Listista's own enumeration, search and copy calls,
and runs `find`, `fd`, `cp`, `rsync`, `lf` and `ranger` on the same tree, with a
warm-up round and medians over paired rounds. The numbers, the capability table
and the limits are in `docs/BENCHMARKS.md`.

The measurement found one defect: a recursive name search over 20,000 files took
159-206 ms against 15-33 ms for `find -name`, because `SearchScan::run` built a
`QFileInfo` (one stat) for every entry and sorted every folder even when the
query only needed the name. It now reads the folder with `readdir` and takes the
kind from `d_type`, stats a link only to learn whether it points at a folder,
and reads size and date only when the query filters on them. Paired before/after
on the same tree: **159 → 10 ms** (seven pairs, median), while the unchanged
enumeration row moved 143 → 133 ms and shows the sandbox's noise. Search is now
about 2.5× faster than `find` and `fd` on the same tree.

Checked: `tests/test_searchscan.cpp` (16 cases, including a new dangling-link
case for the `d_type` branch) and `tests/test_searchtask.cpp`; the full release
and ASan/UBSan suites. Copy stays slower than `cp -a` (1.5×) and `rsync -a`
(2.2×) because it hashes, fsyncs and reads back every file; that is the price of
the guarantee in `docs/SAFETY_FIXES.md`, not a defect, and it is recorded rather
than removed.

## Remote branch audit: no branch was lost (10 December 2026)

The previous report said "the remote holds only 6 branches and the `listi/*`
branches by other authors are gone". The first half is true and the second half
was wrong: those branches were never in this repository. Here is the check, and
the evidence that nothing was merged, archived or deleted.

**Two remotes, two inventories.** `origin` is `joddsus/listista`, the repository
this project pushes to. `listi` is `kambuziarendal/listi`, the upstream
repository whose branches other authors (Kambuzi EDB, Koding) own. The earlier
"107 unmerged branches by other authors" is the branch count of the second one;
it was never a set of branches in `listista`.

| remote | branches before the campaign | branches now | removed |
| --- | ---: | ---: | ---: |
| `origin` — joddsus/listista | 6 | 6 | 0 |
| `listi` — kambuziarendal/listi | 107 | **109** | 0 |

The full inventory, every ref with its commit, is in
[`docs/branches-2026-12-10.txt`](branches-2026-12-10.txt). `origin` holds
`main`, `fix/fileop-p0` and four `freebuff/...` branches from other sessions.
The upstream grew by two branches; none went away. It is an active repository:
while this record was being verified it reached 111 refs, still by its own owner
and still with no deletion, so the 109 in the table and in the inventory file is
a dated snapshot, not a count that has to stay still.

**What the host records.** Both checks agree with `git ls-remote` on the same
day: the GitHub branches API returns 6 refs for `listista` and 109 for `listi`,
with the same names and commits.

- `GET /repos/joddsus/listista/activity` — 600 ref updates (six pages), from
  2026-11-30 to 2026-12-10. The only refs it names are `refs/heads/main`
  (450 updates), `refs/heads/freebuff/c3f8301d2c981b939a6aa3da-listista` (144)
  and `refs/heads/freebuff/38a1f76cc4137ced9b9f95e7` (6). **Zero deletions**: no
  entry has a zero `after`. The campaign ran 4–10 December, so every ref change
  it could have made is inside this window.
- `GET /repos/kambuziarendal/listi/activity` — 100 ref updates, all by
  `kambuziarendal`, zero deletions.
- `GET /repos/joddsus/listista/events` — 86 events (pushes to `main` and to the
  `freebuff/c3f830...` branch, one branch creation); no `DeleteEvent`.

**What the local repository shows.** `.git/logs` is empty, `.git/packed-refs`
does not exist, and `git for-each-ref` has no `refs/remotes/*` at all: this
worktree was imported on 7 December 09:04 without remote-tracking refs, so
there is no local copy of a deleted branch to recover from and nothing local
that contradicts the host's record. `git fsck --unreachable --no-reflogs` lists
only objects from this chat's own history (the 7 December import and its
resets), not the tips of foreign branches.

**What this campaign pushed.** Only ever `HEAD:main` on `origin`. There is no
command in this campaign that mentions another remote, another ref or a delete,
and the host's activity for the campaign window shows only `main` moving
forward. Nothing was merged either: `main` has exactly one merge commit
(`7c43dd91`, 5 December, an earlier session merging `main` into its own
`freebuff/f18bebeb...` branch), and no commit from a foreign branch is in its
history.

**Conclusion.** No other-author branch existed on `listista`'s remote and none
is missing, so there is nothing to restore. The 107 upstream branches are all
still there, two more than before. No branch was merged, archived or deleted,
and no pull request was opened for any of them.

To repeat the check:

```sh
git ls-remote --heads origin | wc -l          # 6
git ls-remote --heads listi  | wc -l          # 109
curl -s -H "Authorization: Bearer $GITHUB_TOKEN" \
  'https://api.github.com/repos/joddsus/listista/activity?per_page=100&page=6'
# no entry with an all-zero "after" field
```

## Measured against ranger and lf, and the type sort (10 December 2026)

A same-machine comparison with two open-source file managers that install without
root, and the one slow path it found in Listista. The point was to stop guessing
about speed: every number below comes from the same scratch trees, in the same
window, on the same machine.

### What was compared

- **Listista**, through its own code: `tests/bench_paths` (Release build) drives
  the real `LocalBackend::list`, the real `DirModel` worker with its provisional
  rows and full load, `setSort`/`setFilter`, and `FileOps` copy, rename and
  delete. No shell command stands in for Listista's own work.
- **lf r32**, the static Go binary, driven in a 120×40 pseudo-terminal through
  `tools/bench_competitors.py tui`: time to the first painted frame, then time
  until `G` puts the last name of the folder on screen. `lf` paints only after
  it has read and sorted the whole folder, so its two numbers nearly coincide.
- **ranger 1.9.4** (pip, Python 3.12.3), the same way.
- File-operation throughput of both was measured through the engine each really
  uses: `ranger` through `shutil.copy2`/`os.rename`/`os.unlink`, `lf` through
  GNU coreutils 9.4 `cp -a`/`mv`/`rm -rf`.

Environment: Linux 4.19.0-gvisor x86_64, four vCPUs, 2 GiB tmpfs at `/dev/shm`
where every tree lives; load average 0.00 for the reported window. The sandbox
is shared, and process spawn time swings several-fold between identical runs, so
every value is a median of three rounds and is read with its range in mind.

Trees, built once and shared by all three tools:

```sh
python3 tools/bench_tree.py /dev/shm/bench 100000
# large: 100,000 files file_000000.dat …
# deep:  20 levels of "deep folder NN", 319-character path, 200 files
# ops:   50 folders × 100 files × 1 KiB (5,000 files, 5 MB)
```

Commands (all from the repository root):

```sh
LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/bench_paths /dev/shm/bench 3
BENCH_COUNT=100000 /tmp/venv/bin/python tools/bench_competitors.py tui /dev/shm/bench lf 3
BENCH_COUNT=100000 /tmp/venv/bin/python tools/bench_competitors.py tui /dev/shm/bench ranger 3
BENCH_FOLDER='deep/deep folder 00/…/deep folder 19' BENCH_COUNT=200 \
  BENCH_NAME='file_%03d.dat' /tmp/venv/bin/python tools/bench_competitors.py tui /dev/shm/bench lf 3
/tmp/venv/bin/python tools/bench_competitors.py ops /dev/shm/bench ranger 3
/tmp/venv/bin/python tools/bench_competitors.py ops /dev/shm/bench lf 3
```

### Listing a 100,000-entry folder (ms)

| | Listista | lf r32 | ranger 1.9.4 |
| --- | ---: | ---: | ---: |
| first row / first frame | **71** (warm 21) | 700 | 4772 |
| all rows on screen | **672** (warm 619) | 710 | 4807 |
| backend `list` alone | 472 | — | — |

Ranges in the same window: lf 689–704, ranger 4536–8360. Listista's numbers are
the listing layer, as the comparison asked; lf's and ranger's include their own
process start, which on this sandbox is tens to hundreds of milliseconds. Even
with that advantage in their favour, Listista's first row is about ten times
earlier than lf's because it paints provisional rows before the full load, and
its full load is at least as fast as lf's and several times faster than
ranger's. The backend alone — raw `readdir` plus one `lstat` per entry — is
472 ms, so the model adds under 20 %.

### Sorting and filtering the same 100,000 rows (ms)

| sort / filter | before | after |
| --- | ---: | ---: |
| name (already in name order) | 0 | 0 |
| size | 134 | 134 |
| modified | 78 | 78 |
| type | 330 | **197** |
| quick filter, 10,000 matches | 7 | 7 |
| clear the filter | 0 | 0 |

`lf` and `ranger` sort inside their single load, so they have no separate number
to compare; both sort by name at startup only.

### Deep-path navigation, 319-character path (ms)

| Listista | lf | ranger |
| ---: | ---: | ---: |
| **5** | 190–269 | 497–795 |

Listista's figure is the model loading that folder; the other two include their
process start. Neither terminal tool can enter a path longer than `PATH_MAX`;
Listista cannot either on Unix, and it is documented under the deep-path
sections below rather than fixed here.

### 5,000 × 1 KiB files: copy, rename, delete (ms)

| | Listista | lf's engine (`cp -a` / `rm -rf`) | ranger's engine (`shutil` / `os`) |
| --- | ---: | ---: | ---: |
| copy | 999 | 944–986 | 622–655 |
| rename | 86 | not comparable | 43–63 |
| delete | 83 | 84–104 | 71–91 |

Copy is at parity with `cp -a` even though Listista verifies every file with
SHA-256 and fsyncs the staged copy before publishing it; ranger's `shutil`
copy2 does neither, which is why it wins. That verification is a safety feature,
not a defect, so it stays.

### The gap closed: a large selection froze the transfer path (11 December 2026)

The comparison above measures copying one folder. Copying a **selection** of
many entries — drag five thousand files, or preview that transfer — is the same
user action ranger and lf do, and it was the largest remaining gap: it did not
finish. `TransferPlan::validate` compared every destination with every source
through `samePath`, which asks the filesystem about symlinked parents, canonical
paths and inodes, so a selection of N entries cost O(N²) path checks. The
transfer preview and the real copy both run it before writing anything, so the
window sat on a frozen dialog.

Measured, same machine and trees as above:

| workload | before | after |
| --- | ---: | ---: |
| plan 3,000 items into a folder of 3,000 (`test_transferpreflight`, `planOfManyItemsIntoLargeFolderStaysFast`) | **278,582 ms** | **~260 ms** (whole test file 1,029 ms) |
| `bench_paths` plan-5000 | did not finish in 295 s | **523 ms** (3 rounds) |
| `bench_paths` copy-items-5000 (the real copy of that selection) | did not finish in 295 s | **1,044 ms** (3 rounds) |
| ranger's engine, same 5,000 files | 363–369 ms | 363–369 ms |

Two fixes, both in the file-operation path:

1. `TransferPlan::validate` indexes the sources by their normalised path (and
   their canonical path) once, then looks each destination up. A hit is still
   confirmed with the full `samePath` comparison, so hard links and symlinked
   parents are still refused as before; a miss costs nothing.
2. The destination-name check read the whole destination folder **once per
   item** through `QDir::entryList`. A 5,000-item preview into a folder of
   5,000 entries therefore did 25 million entry reads. `Destination::SiblingNames`
   now holds the folder's names once per job, adds the names the job itself
   creates as it goes, and answers the "differs only by case" question with a
   hash lookup instead of a scan (`src/destinationrules.cpp`).

Both fixes keep the guards they serve: a self-copy, a folder copied into
itself, two items that would land on one name, and a case-only collision on
FAT/exFAT are still refused, and the tests assert each one.

Also in this change, the copy itself got cheaper without losing its check:
`FileHash` of the source is now computed **while** the bytes are copied instead
of re-reading the source, the staged file is verified and flushed through the
same open descriptor instead of being reopened, and `AtomicFile::publish` no
longer opens and fsyncs the file it was told is already flushed. Copy of the
5,000 × 1 KiB tree measured 1,335 ms → 1,111 ms (median, five alternating
rounds per binary); in a later one-round window it was 842 ms → 850 ms, which
is inside the noise. It is not at parity with ranger's `shutil` copy, which
does no read-back verification and no fsync; closing that needs a product
decision about dropping those checks.

Reproduce (the numbers above came from these commands, from the repository
root):

```sh
cmake --build /tmp/b3 --target bench_paths test_transferpreflight --parallel 4
LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/bench_paths /dev/shm/bench 3
QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/test_transferpreflight
/tmp/venv/bin/python tools/bench_competitors.py ops /dev/shm/bench ranger 3
```

The before column is the same command on `40072a00` (the commit before this
change); the 3,000-item row is the new test itself failing its 10 s cap with
`took 278582 ms`.

### The preview pane in every workspace (11 December 2026)

ranger and lf show a preview under the cursor in every view, and for a folder
they show what it holds. Listista had the widget but showed it only in the
Smiðja workspace, and it never showed a folder's contents: in the default
two-panel window a user had no preview at all. That was the next remaining gap
against the chosen competitors, and it is closed.

What the pane does now, in every workspace:

| selection | the pane shows |
| --- | --- |
| a text file | the first 2 KB of it |
| an image | a scaled preview |
| any other file | its name and MIME type |
| a folder | up to 20 of its entries, folders marked with `/`, and `…` when there are more |
| an entry deleted under the cursor | "This entry is gone" |
| a file that cannot be read | "Cannot be read" |
| a pipe, socket or device | "Not a regular file" (it is named, not opened) |

It is on by default, as in ranger and lf, and remembered across runs
(`view/preview` in the settings file). **View → Show or hide the preview**
turns it off and on in every tab.

The folder preview is bounded on purpose: it reads at most 200 names and shows
20, so pointing at a folder of 100,000 entries costs the same as pointing at an
empty one. The test that holds this builds 20,000 entries, moves the cursor onto
the folder, and asserts the pane shows at most 22 lines, ends with `…`, and
answers in under 250 ms; it takes about 1 ms here.

`tests/bench_paths` links neither `panel.cpp` nor `mainwindow.cpp`, so this
change cannot move the listing, sort, filter or copy numbers it reports. It was
rerun on the same trees anyway, and the numbers below are from that run. This
window was slower for every tool than the one recorded above (backend `list`
741 ms against 472 ms, copy 1,503 ms against 889 ms), which is the sandbox's
drift, not a change: compare rows within a run, not across runs.

```
LISTISTA backend-cold ms=741.0 rows=100000 ok=1
LISTISTA backend-warm ms=754.0 rows=100000 rounds=3
LISTISTA model-cold-first-row ms=104.0 rows=100000
LISTISTA model-cold-full ms=1163.0 rows=100000
LISTISTA model-warm-first-row ms=32.0 rounds=2
LISTISTA model-warm-full ms=1151.0 rows=100000
LISTISTA sorted-model-load ms=1083.0 rows=100000
LISTISTA sort-name ms=0.0 rows=100000
LISTISTA sort-size ms=293.0 rows=100000
LISTISTA sort-date ms=202.0 rows=100000
LISTISTA sort-type ms=405.0 rows=100000
LISTISTA filter-apply ms=9.0 rows=10000
LISTISTA filter-clear ms=0.0 rows=100000
LISTISTA deep-open ms=6.0 rows=200 path-length=319
LISTISTA copy-5000 ms=1503.0 rounds=3
LISTISTA copy-items-5000 ms=2007.0 items=5000 rounds=3
LISTISTA plan-5000 ms=905.0 items=5000 rounds=3
```

Tests (`tests/test_previewpane.cpp`, target `PreviewPane`; 10 cases):

- `folderPreviewShowsWhatTheFolderHolds` — a folder's entries, folders with `/`,
  and the pane follows the cursor from the folder to a file inside it.
- `emptyFolderSaysItIsEmpty`.
- `textFilePreviewShowsItsText`.
- `binaryFilePreviewShowsItsType`.
- `vanishedEntryIsReported` — the file is deleted while its row is on screen;
  the pane says the entry is gone and invents nothing.
- `namesWithSpacesAndUnicodeAreShown` — `a b.txt`, `héllo.txt`, `文件.txt`,
  `sp ace/`.
- `hugeFolderPreviewShowsATailAndStaysFast` — 20,000 entries, bounded output,
  under 250 ms.
- `theToggleHidesAndShowsBothPanels` — the `view.preview` command hides and
  shows the pane in both panels.

Reproduce:

```sh
cmake --build /tmp/b3 --target test_previewpane --parallel 4
QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/test_previewpane
LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/bench_paths /dev/shm/bench 3
```

### The preview pane, driven through the real window (11 December 2026)

The previous change proved the pane with `tests/test_previewpane.cpp`, which
builds a `Panel` on its own. That is not the shipping window: the panel is
created, wired and shown by `MainWindow`. `tests/test_previewwindow.cpp`
(target `PreviewWindow`) now drives the real `MainWindow` offscreen, with a real
folder, through the same commands the menus and keys run, and one case grabs the
window and looks at the pane's pixels.

Four defects came out of it, all fixed in the app:

| what the window did | what the pane did | cause and fix |
| --- | --- | --- |
| opened a folder (`lister.open`) or went back | kept showing the entry from the folder it had left | the pane refreshed only on a selection signal, which a reload does not always send; `Panel` now refreshes it on `DirModel::loaded`, `loadFailed` and `uriChanged` |
| renamed the entry under the cursor | went blank while the cursor still sat on the renamed row | the pane read the selection only; a rename leaves the row current and unselected, so it now falls back to the row under the cursor (`Panel::cursorUri`, which does not fall back to the folder itself) |
| **View → Show or hide the preview**, then a new window | the preview came back on | `restoreViewToggles` never read `view/preview` (the earlier edit did not land); it does now |
| the same, inside one process | the setting was written to the file but the window read the old cached value | `SettingsSafety` writes the file itself, so `MainWindow::persistViewToggle` now also updates the `QSettings` cache |

Tests, and what each one proves:

- `selectingAnotherEntryRefreshesThePane` — two files, the cursor moves between
  them, and the second text replaces the first (the first must not remain).
- `navigatingIntoAndBackRefreshesThePane` — `lister.open` into a folder, the
  parent's entry disappears from the pane, the folder's own file shows its text,
  and `lister.historyBack` stops showing it.
- `renamingTheSelectedEntryRefreshesThePane` — a `.bin` file renamed through
  `FileOps::rename` plus the refresh and `selectName` the rename command runs;
  the pane names the new file and not the old one.
- `deletingTheSelectedEntryLeavesNoStalePreview` — the entry vanishes while its
  row is on screen; the pane says "This entry is gone", not the deleted text,
  and the window survives the reload (row count checked).
- `aFolderDeletedWhilePreviewedStopsShowingItsContents` — a previewed folder is
  removed under the cursor, then the model reloads; the old contents never
  reappear and the row goes away.
- `theToggleHidesThePaneAndSurvivesAReconstructedWindow` — the `view.preview`
  command hides it, a new `MainWindow` starts with it hidden, and the command
  brings it back.
- `thePanePaintsInTheWindowAndDoesNotEatTheListing` — the window is shown at
  900×600, the pane is over 30 px tall and at most 140 px, shorter than the
  listing, and an offscreen `window.grab()` of the pane's rectangle has more
  than 50 pixels that differ from its background, so it really paints its text.
- `largeFolderUnicodeNamesAndEmptyFolder` — `a b.txt`, `héllo 文件`, an empty
  folder, and a 20,000-entry folder through the window: at most 22 lines, ends
  with `…`, under 250 ms.

The read bound (200 names read, 20 shown) and the staged-copy, verify, fsync,
`samePath` and case-collision guarantees are unchanged.

`bench_paths` was rerun unchanged; it links neither `panel.cpp` nor
`mainwindow.cpp`, so these fixes cannot move its numbers. Same trees, same
harness (`tests/bench_paths`, `tools/bench_tree.py`), ranger 1.9.4 and lf r32:

```
LISTISTA backend-warm ms=460.0 rows=100000 rounds=3
LISTISTA model-warm-first-row ms=24.0 rounds=2
LISTISTA model-warm-full ms=715.5 rounds=2
LISTISTA sort-size ms=132.0 rows=100000
LISTISTA sort-date ms=87.0 rows=100000
LISTISTA sort-type ms=202.0 rows=100000
LISTISTA filter-apply ms=8.0 rows=10000
LISTISTA deep-open ms=6.0 rows=200 path-length=319
LISTISTA copy-5000 ms=930.0 rounds=3
LISTISTA copy-items-5000 ms=1371.0 items=5000 rounds=3
LISTISTA plan-5000 ms=576.0 items=5000 rounds=3
LISTISTA rename-5000 ms=119.0 rounds=3
LISTISTA delete-5000 ms=104.0 rounds=3
```

Reproduce:

```sh
cmake --build /tmp/b3 --target test_previewwindow --parallel 4
QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/test_previewwindow
LD_LIBRARY_PATH=$HOME/qt-env/lib /tmp/b3/tests/bench_paths /dev/shm/bench 3
```

Not covered: a permission-denied file or folder preview. The suites run as
root, where every entry is readable, so that branch can only be checked by
reading it; the "gone" branch covers the unreadable-by-absence case. Nobody has
looked at the pane on a real screen: every run here is offscreen.

### Capability gaps the comparison looked for

Everything the two terminal managers offer in these paths already has a
counterpart in Listista, so no missing basic was found: size/modified/type sort
with a direction toggle, hidden toggle, quick filter, type-ahead, bookmarks,
tabs, two panes, history, free space in the status bar (`panel.cpp` prints
"%1 free"), folder properties, batch rename, undo, and a transfer task list.
What the comparison did expose is a slow path: **sorting 100,000 names by type
took 330 ms, 2.5–4× the cost of sorting by size or date**, because the
comparator built two temporary strings out of the names for every comparison —
about 3.4 million allocations for one folder. That is a genuine defect in the
sorting path, and it is fixed. Chasing the same measurement into the CI runs
turned up a second one: entering a folder started a whole-tree watch on the UI
thread, which froze the window in proportion to the tree (see below).

Not gaps, checked and left alone:

- **Recursive preview pane**: ranger, lf and Dolphin have one, Thunar does not.
  It was the one item in this list that ranger and lf both have and Listista did
  not use in a normal view, and it is now closed — see "The preview pane in
  every workspace" below.
- **A transfer queue with pause/resume**: ranger and lf have no queue at all, so
  this is not a gap against them either; Listista already has cancel, a task
  list and undo.
- **Names that are not valid UTF-8**: ranger (Python, `surrogateescape`) can
  operate on them. Listista now lists them as separate rows, renames them and
  deletes them, all by their bytes; copy, open and the trash still need the
  byte-preserving path layer whose cost is written down below. lf's behaviour
  with such names was not measured.

### The fix and its before/after

`SortState::compareTypes` now compares the suffix after the last dot in place
instead of calling `typeKey()` twice per comparison. A standalone A/B on the
same 100,000 names, alternating old and new comparator in one process so noise
hits both equally (`typeprobe`, scratch, not checked in):

```
TYPE 100000 names old-median=129 ms new-median=36 ms new-faster-in=7/7
```

That is 3.6× on the comparison itself, 7 of 7 rounds. In the loaded model the
type sort fell from 330 to 197 ms in the reported window; the in-situ number
carries the model's row rebuild and the sandbox's noise, which is why the
isolated A/B is the evidence. The comparison is unchanged in meaning:
`TestSortState::typeComparisonMatchesItsKeyDefinition` checks every ordered pair
of a name set against `typeKey()` itself, which is exactly the old definition.

### The navigation freeze the same measurement exposed

While waiting for the 100,000-entry numbers, the Linux CI job timed out in
`GoLocations` after 120 s — a test that had passed in 100.5 s on the run
before, so it was sitting exactly on the budget. Six windows, two panels each,
and every navigation to `/` started `FolderWatcher::setFolder()`, which walked
the whole tree below the folder and registered one inotify watch per folder
before it returned, on the thread that paints the window. A 1,024-folder cap
did not help: the walk was the cost, and it ran synchronously.

Measured on a scratch tree, `FolderWatcher::setFolder()`:

| tree | before | after |
| --- | ---: | ---: |
| 1,200 folders | 35–44 ms | **0 ms** (`< 1 ms`) |
| 2,000 folders | 119 ms (of a 160 ms walk) | **< 1 ms** |

For a user that was a frozen window every time they entered a folder with a
large subtree; on the CI runner's overlay filesystem it was seconds per
navigation, which is what pushed the test over its budget. After the change the
same `GoLocations` test on the same Linux runner takes **1.36 s**, against
100.5 s in the run before and the 120 s timeout in the run at that head. Both tree watchers
(inotify on Linux, Qt's watcher on macOS and FreeBSD) now register the watched
folder itself and then walk the tree in 8 ms slices on the event loop, capped
as before, so the window paints between slices and the folders nearest the top
are watched first. `FolderWatcher`'s behaviour is unchanged: a change below the
watched folder is still reported, only a few milliseconds later for a very
large tree.

The regression test,
`TestFolderWatcher::watchingABigTreeDoesNotWalkItBeforeReturning`, builds 200
folders with 25 below each (5,200 folders), times one recursive walk of that
tree as the reference, and requires the *extra* time `setFolder()` spends on
that tree — measured against a one-folder tree, so each platform's fixed watch
cost cancels out — to be less than half the walk. Both sides are the fastest of
three rounds, which keeps a slow CI moment from deciding the result: on the old
code it fails with `setFolder added 400.8 ms for the tree, the walk takes 541.8
ms`, and on the new code the tree adds 0.07 ms. It then makes a folder in the
watched folder and waits for the change, so that a watcher left broken by the
slices is still caught; the watch on a folder deeper in a tree stays covered by
`reportsAChangeInASubfolderOfAnOrdinaryFolder`, which does not depend on the
1,024-folder cap every platform enforces. macOS is exempt from the timing check
only (FSEvents' fixed 60–80 ms setup swamps a walk that adds about 15 ms
there).

### Measured, then discarded as artifacts

- **`lf` rename 32–69 s**: the driver spawned one `mv` per file. lf has no bulk
  rename, so that number measured a shell loop, not lf. Removed from the table.
- **`fstatat` listing**: replacing the per-entry path build with `fstatat` on
  the folder descriptor was implemented and measured over five alternating
  rounds; backend warm changed by +2.3 % with overlapping ranges (546–1302 vs
  706–1302), i.e. nothing. Reverted, so the listing code keeps the simpler path.
- **"Copy is 3× slower than `cp`"**: true in one noisy window, false in the
  coherent one (999 vs 944–986 ms). Reported as parity, with the verification
  cost named.
- **Empty-folder startup baseline**: 2.2–4.5 s for lf and 15–20 s for ranger on
  a one-file folder in this sandbox, which is spawn noise, not startup. Dropped;
  the TUI numbers above are read with their ranges instead.

The benchmark is checked in (`tests/bench_paths.cpp`, `tools/bench_tree.py`,
`tools/bench_competitors.py`); `bench_paths` is built by CI but not run there,
and the 100,000-entry tree is not created in CI.

## A watched folder reports every change on every platform (10 December 2026)

- [x] **FreeBSD reports a file written in place.** kqueue raises
  `EVFILT_VNODE NOTE_WRITE` on the vnode of the file that was written, so
  Qt's folder watch cannot see it. The watcher now also asks Qt for each
  regular file directly in a watched folder (`QFileSystemWatcher::addPath` on
  the file, `fileChanged`), capped at 512 files with the oldest watch evicted
  first. A symbolic link is skipped, because opening it would watch the file it
  names, and a FIFO would block the open.
- [x] **Windows uses the tree watcher for every folder.** A short folder has no
  reason to keep Qt's watcher, which reports only its own entries: the handle
  form is opened for every watched folder now, and `WinPath::extended()` turns
  a short path into `\\?\C:\...` without changing what it names, so the deep
  behaviour, the trailing-dot and trailing-space behaviour and the two symlink
  skips are untouched.
- [x] **The deep-subfolder case covers the whole set**: a file created three
  folders down, written in place, renamed and deleted, plus a subfolder
  renamed there, on all four platforms.
- [x] **The cost is still bounded.** Windows: one handle and one 64 KiB buffer
  per watched folder. Linux: one inotify watch per folder. macOS: one FSEvents
  stream per folder. FreeBSD: one descriptor per folder plus one per watched
  file, capped at 1024 folders and 512 files. A change costs one event read and
  one listing of the folder that changed; the app reloads at most once per
  250 ms.

## A watched folder reports its whole tree on every platform (10 December 2026)

- [x] **Linux watches the tree itself.** Qt's Linux watcher asks a single
  folder for its entry changes, so nothing below it was ever reported and a
  file written in place was not reported either. `FolderWatcher` now keeps one
  inotify watch per folder in the tree, on one descriptor, with a mask that
  includes `IN_MODIFY` and `IN_CLOSE_WRITE`. A folder made or moved in is
  watched the moment it appears; a folder moved out is dropped. Overflow
  (`IN_Q_OVERFLOW`) re-reads the tree and reports, so a burst cannot end the
  watch.
- [x] **macOS and FreeBSD watch the tree through Qt.** One watched folder per
  folder in the tree, added when the watch starts and when a folder appears.
  (FreeBSD's lack of a content-write report was closed in the next pass by
  watching the files too.)
- [x] **A renamed or deleted watched folder is named, not silent** on every
  platform: the inotify and kqueue backends both report it, and a one-second
  check of the path is the backstop. `watchLost` is sent, and asking for the
  same path again starts a fresh watch.
- [x] **The cost is bounded and named.** One watch per folder: a few hundred
  bytes of kernel memory on Linux, one descriptor on kqueue, one stream on
  FSEvents. A change costs one event read plus one directory listing of the
  folder that changed, and the app reloads once per 250 ms at most. The tree is
  capped (4096 folders on Linux, 1024 on macOS and FreeBSD), so a huge tree
  keeps the folders nearest the top instead of opening a descriptor for every
  folder in it.
- [x] **Covered by `test_folderwatcher`** (14 cases, 0 skips on Linux): the
  subfolder cases, the burst, the rename and delete of the watched folder and
  the re-watch now run on every platform.
- [x] **A short Windows folder reports its whole tree too** (closed in the
  next pass: the handle watcher is used for every watched folder).

## The deep-path code hardened (10 December 2026)

- [x] **A change below a watched deep folder is reported.** The Windows handle
  read now asks for the whole tree (`ReadDirectoryChangesW(..., TRUE, ...)`),
  so a subfolder made or renamed after watching started is seen, not only the
  folder's own entries.
- [x] **A burst does not end the watch.** A read of zero records means the
  notification buffer overflowed; the watcher reloads the view, doubles the
  buffer (up to 1 MiB) and arms the next read, so a copy of hundreds of files
  costs one reload instead of the watch.
- [x] **A renamed or deleted deep folder is named, not silent.**
  `ReadDirectoryChangesW` reports a folder's contents, not its own name, so the
  path is checked on every notification and once a second. When it is gone the
  handle is closed and `FolderWatcher` sends `folderChanged` and then the new
  `watchLost(folder)`; asking for the same path again starts a fresh watch.
- [x] **No handle is left open.** Stopping cancels the pending read and waits for
  it before the buffer and the handle are freed, so the folder can be deleted
  or made again at once.
- [x] **A failed publish leaves nothing behind.** `AtomicFile::publish()` removes
  its staged copy on every failure, and its last-resort rename moves the old
  target aside instead of deleting it, putting it back if the move fails.
- [x] **A drive-relative path is resolved before it is prefixed.**
  `WinPath::extended("C:folder")` used Qt's idea of an absolute path, which
  treats `C:folder` as one and left it unresolved, so the prefixed form was
  `\\?\C:folder` and no Win32 call could read it. The system is now asked
  (`GetFullPathNameW`), which also gives `C:` its real meaning, that drive's
  current folder. CI caught this in the first Windows run of the new case.
- [x] **The helper is a no-op where it should be.** `WinPath::needsExtended()`
  no longer calls a long relative path deep, since such a path cannot carry the
  `\\?\` prefix. The new cases cover UNC, drive, drive-relative, already
  extended and device forms.
- [x] **Covered by `test_folderwatcher`** (11 cases) and `test_atomicfile`
  (10 cases); the deep ones build a tree past MAX_PATH and assert on observed
  signals and on-disk state.

## Deep Windows paths for every operation (10 December 2026)

- [x] **Operations reach a folder deeper than MAX_PATH.** Qt's file engine
  already builds the extended-length form for its own opens, stats, renames and
  deletes, and the new test proves it for create, copy in, rename, copy, move
  and recursive delete. The gaps were the calls this program makes itself: the
  names pass (fixed earlier today) and the folder watcher.
- [x] **The watcher follows a deep folder.** Qt's Windows watcher calls
  `FindFirstChangeNotification` with the plain path, which stops at MAX_PATH,
  so a deep folder reported nothing at all. `FolderWatcher` now opens the
  folder with `CreateFileW("\\\\?\\...")` and asks
  `ReadDirectoryChangesW` to signal an event; the event loop waits on it
  through `QWinEventNotifier`. Ordinary folders keep Qt's watcher.
- [x] **The helper handles every shape.** `WinPath::extended()` leaves a
  device path and an already extended path alone, turns `\\server\share` into
  `\\?\UNC\server\share`, resolves a drive-relative `C:folder` against that
  drive before prefixing, and leaves a relative path as it is.
- [x] **A staged file is published on a deep path.** `AtomicFile::publish()`
  renamed the staged copy with `MoveFileExW` on the plain path, which fails
  with ERROR_PATH_NOT_FOUND past MAX_PATH, so a copy into a deep folder gave up
  after writing the data. It now renames through `WinPath::extended()`.
- [x] **Errors are reported.** The deep-path test also renames onto a taken
  name and deletes a missing entry, and checks that each call fails with a
  message instead of failing quietly.
- [x] **Covered by `test_listingedge`** (20 cases):
  `deepPathOperationsTakeEffect` builds a tree past MAX_PATH and runs create,
  copy in, rename, copy, move, recursive delete and a watcher event, checking
  the disk after each step. It runs on Linux, macOS, FreeBSD and Windows.

## Windows names pass hardened (10 December 2026)

- [x] **The names of a big folder are right on Windows too.** The pass read a
  short path only, so a folder deeper than MAX_PATH showed no first rows, and
  an entry whose name ends in a dot or a space could come back different from
  the finished listing. `src/winpath.h` builds the extended-length form
  (`\\?\C:\...`, `\\?\UNC\server\share\...`) that Qt's own listing already
  uses, and the pass calls `FindFirstFileExW` with `FindExInfoBasic` and
  `FIND_FIRST_EX_LARGE_FETCH`, the flags Qt uses. Each name still comes from the
  directory read itself: there is no stat per entry.
- [x] **A folder that cannot be opened says so on Windows.** Qt returns an
  empty listing, and no error, for a folder it cannot open. When the listing is
  empty, `LocalBackend::list()` asks the directory itself, so an unreadable
  folder gives the same "cannot be read" message as on Unix and a truly empty
  folder still lists as empty. The check runs only for an empty listing, so an
  ordinary folder pays nothing and a big one is never read twice.
- [x] **Covered by `test_listingedge`** (19 cases): a name ending in a dot and
  one ending in a space, non-BMP names (including one far into a long name), a
  folder deeper than MAX_PATH, hidden versus system attributes, and an
  unreadable folder. On Windows the read right is denied with `icacls`, so
  those cases run there instead of being skipped. Each checks that the first
  rows hold exactly the names of the finished listing: same set, same size, no
  name twice.

## Fast first rows in a very large folder (9 December 2026)

- [x] **A folder of 100,000 or 500,000 entries paints rows at once.** The wait
  was the metadata pass: `QDir::entryInfoList()` stats every entry, so nothing
  appeared until all of them were ready. `DirWorker` now reads the names of a
  local folder with one directory read (POSIX `opendir`/`readdir`, Windows
  `FindFirstFileW`), sends them to
  the model as provisional rows when there are 2,000 or more, and the full
  listing replaces them. Provisional rows carry no size and their kind is not
  yet known; the panel footer says "Listing N names…" instead of counting them
  as files, and the settled listing has exactly the old order, sizes, kinds,
  filtering and type sort. Remote and archive folders are unchanged.

- [x] **Measured.** Release build, tmpfs folders, three runs. First frame
  (process start to the first row on screen, temporary paint timer in both
  builds): 100,000 entries 1999 (1725-2408) → 110 (105-114); 500,000 entries
  7921 (7677-9368) → 362 (358-419). With the shipped binary,
  `LISTISTA_LOG_LOAD_MS=1 listista --path <folder> --screenshot out.png`
  reports first rows in 51, 52 and 57 ms at 100,000 entries and 252, 273 and
  289 ms at 500,000. The settled listing is unchanged at both sizes within
  the run-to-run spread (at 500,000 the extra readdir pass costs less than the
  spread here).

- [x] **Hardened while touching it.** `navigateInto()` asks the filesystem
  whether a local entry is a folder instead of trusting a row whose kind is not
  known yet, so opening a folder during the provisional moment still enters it.
  `LocalBackend::list()` now reports a folder it cannot read instead of
  returning it as a successful, empty listing: a share that drops out shows the
  error and clears the rows. A navigation during a provisional load drops the
  old names; a reload after a delete leaves no stale row. Covered by
  `test_listingedge` (15 cases): provisional names before the full listing
  with no size claimed, no provisional pass for a small folder, switching
  folder mid-load, refresh after delete, a symlink loop (listed as rows, never
  walked), a 180-character name, a folder made unreadable mid-load, a 20,000-row
  folder, Unicode names, a missing folder and links.

- [x] **Windows has the same pass (10 December 2026).** Windows sent no
  provisional rows, so a folder of 100,000 entries there waited for the whole
  metadata scan. `readLocalNames()` now also reads the directory with one
  `FindFirstFileW` enumeration, which returns each name from the directory
  read itself, and filters hidden entries by the hidden attribute, the way
  `QDir::Hidden` does on Windows. The provisional test case no longer skips on
  Windows. No Windows timings were taken, so none are claimed.


## Sort by type and a faster first listing (9 December 2026)

- [x] **Sort by type.** Thunar, Dolphin and Nautilus all offer "Sort by Type";
  Listista offered name, size and modified only. `view.sortType` ("Sort by
  type", View menu and palette) groups rows by the case-folded last suffix,
  with folders first and suffixless names (including hidden names such as
  `.bashrc`) before the rest; equal types keep name order in both directions.
  The choice is saved as `type` in `view/sortColumn`, and hand-written names
  `type`, `kind`, `extension` and `ext` are accepted. No MIME lookup is done.
  Covered by `test_sortstate::typeSortIsNamedSavedAndCompared`,
  `test_sorting::sortsByTypeGroupAndKeepsFoldersFirst` and
  `test_sortcommands::sortByTypeIsACommand`.

- [x] **A panel no longer lists its folder twice.** `Panel::navigateTo()` fed
  the Miller column stack on every navigation, even when the panel was showing
  the details list or a grid, so the same folder was scanned by a hidden model
  as well. On a tmpfs folder (Release build, one scan per folder, best of
  three): 20,000 entries went from 469-538 ms to 271-286 ms, and 100,000 from
  2052-2528 ms to 1221-1388 ms. The stack is now fed by `setMillerView()`, and
  a panel already in Miller view still follows every navigation.

- [x] **`--path` opened the home folder instead of the folder named on the
  command line.** A plain path was not a URI, so the "is this usable" check in
  `restoreSession()` rejected it and fell back to home. A plain path is now
  turned into a `file://` URI before the check.

- [x] **`LISTER_SCREENSHOT_DELAY` was never read.** The delay test read the
  variable only after an `ok` flag that was false on entry, so every capture
  waited 200 ms and a slow folder was photographed before it had loaded. The
  variable is now read first and still has a 100 ms floor.

- [x] **Listing edge cases are covered.** The new `ListingEdge` suite lists a
  20,000-row folder (every row present once, numeric order, type sort and
  filter on the same rows), Unicode and awkward names (a non-Latin script,
  an emoji, a combining mark, brackets, an apostrophe, spaces inside the name),
  filters on a non-Latin name, a missing folder (an error, not an empty folder), an unreadable folder
  (an error; skipped where root ignores the mode) and links to a file, a folder
  and a missing target (counted as 1 folder, 1 file, 1 symlink, 1 unreadable).
  Names that Windows forbids (tabs, quotes, a trailing space) are left out, and
  the link case skips where QFile::link writes a shortcut instead of a symbolic
  link; macOS stores names decomposed, so that comparison normalises both
  sides.
  `test_fileops` also covers a source that vanished before the copy (reported,
  target untouched), a read-only destination (reported, nothing left behind)
  and a Unicode name copied byte for byte.


## FreeBSD verification (8 December 2026)

- [x] **The BSD edition is measured, not promised.** A new job in
  `.github/workflows/build.yml` boots a FreeBSD 14.5 virtual machine, installs
  Qt 6, libarchive and libcurl from packages, configures, builds, runs the
  whole CTest suite and produces the `.tar.gz`. The other three jobs stay as
  they were.

- [x] **A BSD copy keeps `user.*` extended attributes.** `src/fileops.cpp`
  had attribute support only for Linux (`llistxattr` and friends) and macOS,
  so on FreeBSD every copy and move dropped them without a word. It now uses
  the FreeBSD `extattr_*` API, whose user namespace is where the `user.*`
  names live; the stored name keeps the `user.` prefix so the metadata
  comparison compares the same names on every platform. Covered by
  `test_fileops::copyKeepsUserExtendedAttributes`, which writes an attribute,
  copies the file and reads the attribute back from the copy. The FreeBSD CI
  job lists that case and shows it passing; on a filesystem with no user
  attributes it skips with that reason.

- [x] The first FreeBSD run built everything and ran all 69 programs, then
  failed two settings-safety cases for a test-environment reason: the CI VM
  runs as root, and root writes a mode-000 file whatever the mode says. Both
  cases now ask the object itself whether the restriction took effect and skip
  with that reason when it did not, the same way the folder-compare and window
  suites already handle a privileged user. The Linux job, which runs as an
  ordinary user, still proves both refusals.

- [x] A Unix system with no user-attribute API (OpenBSD, NetBSD) cannot keep
  them or even tell whether there were any, so a local copy job now adds one
  note saying that, instead of reporting metadata as if it matched.

## Recently modified (8 December 2026)

- [x] **Recently modified** closes the first item of Listi's December 6
  delivery order (upstream `e2b1d47`, `44a1b82`). Go ▸ “Recently modified…”
  (`Ctrl+Shift+O`, also a Places sidebar row) lists the regular files under the
  home folder modified in the last N days, newest first, with folder, size and
  age; Enter opens a file and “Show in folder” selects it in the active panel.
  The list is generated from modification times on demand — nothing records
  which files were opened — and the application's own configuration, data and
  cache trees are never entered. The walk is bounded three ways (time budget,
  row limit and cancellation), stale scans are cancelled so a slow answer
  cannot replace a newer query, and `RecentFiles::summary` names every bound
  that shortened the list instead of presenting an incomplete scan as the
  newest files. Covered by `tests/test_recentfiles.cpp` (newest-first order and
  cutoff, a read-but-old file staying out, hidden entries and unfollowed links,
  excluded trees, the row limit, unreadable folders, cancellation, the time
  budget, tie-breaking by path, and the summary text).

- [x] The Places sidebar rebuilt its click handler on every rebuild, so after a
  bookmark change one click ran the old handlers too. It now disconnects the
  previous handler before connecting the new one.

## Stabilisation and competitive pass (7 December 2026)

- [x] The Windows CI job never ran its tests. A leftover "Diagnose one failing
  test" step ran `test_atomicfile.exe` under the shell's `set -e`, so the first
  failing assertion ended the step and the whole job, and the `Test` step was
  skipped on every run. The diagnostic is now non-fatal
  (`continue-on-error` plus `|| true`) and records the output; the real test
  step always runs, so the next run reports the truth instead of dying in the
  diagnostic.

- [x] Two Windows-inapplicable assertions made `test_atomicfile` fail there:
  group/other permission bits do not exist on Windows, and `QFile::link()`
  makes a `.lnk` shortcut rather than a filesystem link. Both are now reasons
  to skip on Windows, with the reason in the test.

- [x] The macOS run failed the `ext4` half of `TransferPreflight`'s
  case-collision test: APFS ignores case, so `report.txt` and `Report.txt` are
  one file and a case-sensitive destination cannot be simulated on that
  volume. The test now asks the destination filesystem itself and skips that
  half with an explanation, instead of asserting something the disk cannot do.

- [x] Sort names the way every other file manager does: a run of digits is a
  number, so `file2` comes before `file10` and `photo 9` before `photo 10`.
  `SortState::compareNames` is a total order (numbers by value, then the
  shorter spelling, letters case-insensitively, raw byte order as the final
  tie-break) with a fast path for names that contain no digit, so a folder of
  20,000 digit-free names sorts in the same time as before plus the scan that
  chooses the path. Covered by `tests/test_namesort.cpp`.

- [x] A file whose name contains a newline no longer breaks drag and drop.
  The private payload is one `f|uri` / `d|uri` line per item, so a name like
  `notes\nd|file:///etc` used to arrive as *two* items and the second one was
  whatever its name said. The payload now escapes backslash, newline and
  carriage return (`src/dragpayload.h`), and the lister, the Shelf and the
  window's drop handler all decode through it. Old payloads still parse.
  Covered by `tests/test_dragpayload.cpp`.

- [x] A thumbnail grid no longer sniffs every file's header on every repaint.
  The image-or-not decision was a fresh `QMimeDatabase` per row per paint
  (620 ms for 1,000 rows × 5 repaints in a micro-benchmark); it is now cached
  per file version and the database is shared (108 ms), see
  `docs/COMPETITION.md`.

- [x] A remote or archive thumbnail arriving repainted its row by walking the
  whole listing. The model now keeps a URI→row index built on demand, so the
  work is one lookup per arrived picture instead of one scan.

- [x] The listing was sorted and then rebuilt twice on every load and every
  sort change (`sortEntries` rebuilt the visible rows and the caller rebuilt
  them again). Sorting and rebuilding are now separate steps with one caller
  each.

- [x] Wrote `docs/COMPETITION.md`: what Total Commander, Double Commander,
  Dolphin, Nautilus, Thunar, Nemo, Krusader, fman, Yazi and Files offer in
  2026, what Listista already matches, the gaps that matter next (transfer
  queue with pause/resume, indexed content search, ACL editing, hardlinks,
  WebDAV, one-click sync), and the measured performance numbers above.

## Planned parity work closed

- [x] Interoperable checksum manifests (2026-12-05). Listi's roadmap plans
  "additional interoperable checksum formats". `Create checksum file…` now
  writes a CRC-32 SFV manifest or a GNU SHA-256 manifest for the selected
  local regular files, and `Verify checksum file…` checks a selected
  `.sfv`/`.sha256` manifest in its own folder. SFV and GNU/BSD SHA-256 lines
  are parsed; a name that is absolute or contains a path separator is refused
  rather than followed; reading never writes or repairs. `ChecksumManifest` has
  no widgets and is covered by `tests/test_checksummanifest.cpp` (known CRC-32
  vectors, SFV/SHA-256 round trip, tampered and missing entries, hostile
  names, comments, folders/links and cancellation).

- [x] Destination-filesystem preflight (2026-12-05). `Check destination…`
  reports per-file hard errors vs. metadata-loss warnings for FAT32, exFAT,
  NTFS, ext4, HFS+ and APFS: size limits, name/path lengths, forbidden
  characters, reserved device names, trailing dot/space, case-insensitive
  sibling collisions and lost owner/permissions or coarser timestamps. The
  filesystem is chosen in the dialog, never guessed; `Destination` is
  widget-free and covered by `tests/test_destinationrules.cpp`.

- [x] Global dry run (2026-12-05). `Dry run transfer…` asks the declared
  destination filesystem and conflict policy, then runs the same
  `FileOps::copyUrisResult` planning/conflict path with `Progress::planned`
  set, so nothing is written, removed or journaled. It reports what would be
  created, overwritten, kept as new copies, skipped or rejected.
  `tests/test_transferpreflight.cpp` checksums the destination before and
  after (byte-for-byte unchanged), then performs the real job and checks the
  plan's names and actions match what was actually created.

- [x] `ConflictAbort` shared `ConflictKeepBothAll`'s number (2026-12-05): the
  `ConflictKeep = ConflictKeepBoth` alias made the following enumerator 5,
  so "keep both" also aborted. `ConflictAbort` is now explicitly 6.

- [x] Refuse a folder copied into itself (2026-12-05), ported from upstream
  `product/5684-through-6092` commit `8135827`. `Dry run transfer…` names the
  refused item; the real job refuses the batch up front; and the recursive
  copy guards itself as a last line of defence. Siblings sharing only a name
  prefix are not refused. Covered by `tests/test_transferpreflight.cpp`.

## Requested fixes

- [x] Add **Send to Shelf** to the file context menu.
- [x] Accept files dragged from a lister or another application onto the Shelf.
- [x] Hide the Places column by default in the Tvískipt workspace.
- [x] Make **Open terminal here** find an installed terminal and pass the
  active folder using that terminal's supported working-directory option.
- [x] Make Miller columns a real panel view instead of a small dock: the active
  pane switches between Details and a full-width column browser, with the path
  bar, filter and status line kept in place.

## Interactive UI bug hunt (5 December 2026)

- [x] Stop a window-wide `Tab` shortcut from swallowing Tab in every path
  bar, filter bar and text field. A file list already routes Tab through the
  command registry in its key handler, so switching panes still works.
- [x] Show each command's key in the menu item itself (`title` + tab + key,
  as the context menus already did) and in the Help menu; a tooltip on a menu
  item is never visible.
- [x] Rebuild the menu bar and the button bank after the Preferences dialog
  changes a key, and make the bank replace itself instead of adding a second
  toolbar with the old tooltips.
- [x] Fix `SettingsSafety::updateSettings` replacing a settings file that is
  not valid INI: QSettings reads lazily, so the parse error only appears
  after `allKeys()`, and checking first treated the file as empty.
- [x] Create the missing configuration folder in the atomic writer. On a first
  run nothing was ever saved: the old raw button-bank write created the
  folder as a side effect, so routing the window's writes through the
  validated writer silently turned first-run saving off.
- [x] Route the window's own settings writes (workspace, button bank,
  keymap, Shelf collections) through `SettingsSafety::updateSettings`, so an
  unreadable file is not replaced and unrelated keys survive.
- [x] Keep a dropped symlink to a folder a link: `DirModel::dropMimeData`
  used `QFileInfo::isDir()`, which follows the link, so dropping one copied
  the whole tree instead of the link.
- [x] Refuse an F5/"Copy here" into a read-only folder in the status line
  with the drop's message, instead of blocking the window with a modal box,
  and check a local destination the way a drop does.
- [x] Refuse **New folder**, **Rename** and **Compress to archive** in a
  read-only folder in the status line with the drop's message too; one shared
  `Vfs::writableLocation()` now checks a local folder the way a drop does.
- [x] Finish the read-only refusal cleanup: **New file**, **Move to trash**,
  **Save clipboard to file**, **Convert image** and **Extract to new folder**
  use the shared `Vfs::writableLocation()` check and report
  `DirModel::refusalMessage()` in the status line, so no command opens a
  modal box to say a location is read-only. The panel footer's "read-only"
  marker uses the same check.
- [x] Rename the hidden-files command to "Show or hide hidden entries": the
  View menu item said "Show hidden" while it was hiding them.

## Keysets (5 December 2026)

- [x] Route every key away from the function keys by default, and keep the
  Commander keyset (F3 view, F4 edit, F5 copy, F6 move, F7 new folder, F8
  delete) as an opt-in in Preferences (`keys/commander`). The preset is added
  next to the plain combos, so both keysets work and a key the person rebinds
  wins over it. `TestWindowUi::commanderFunctionKeysAreOptIn` fails without
  the fix.
- [x] Prove the Preferences checkbox instead of trusting it:
  `TestWindowUi::preferencesDialogShowsAndPersistsTheCommanderKeyset` opens
  the real modal dialog on a single-shot timer, checks that the wrapped label
  names F3–F8 and says they are added to the normal shortcuts and off by
  default, grabs the dialog (now saved as `docs/screenshots/preferences.png`
  with `LISTISTA_SCREENSHOT_DIR`), presses the
  checkbox and OK, then relaunches twice to see F3–F8 arrive and leave while
  `Alt+C` and `Ctrl+Shift+N` stay. The Key column no longer cuts off “Press
  shortcut”. It fails on the old one-line checkbox (no explanation to find).

## Interactive UI bug hunt, second pass (5 December 2026)

- [x] A new tab no longer forces the left panel active: Einn and Askr show
  only the active panel, so opening a tab while the right side was active hid
  the folder the user was working in. `Tab::active` follows the active side.
  `TestWindowUi::newTabKeepsTheActiveSide` fails without the fix.
- [x] A `workspace/current` that is not a number falls back to
  `workspace/id` instead of opening Tvískipt.
  `TestWindowUi::unreadableWorkspaceFallsBackToTheId` fails without it.
- [x] Saving through a symlink writes the file the link names instead of
  replacing the link with a regular file (the editor and dot-file
  configurations). A dangling link is refused and kept.
  `TestAtomicFile::writeThroughSymlinkKeepsTheLink` fails without it.
- [x] The editor reads and writes a file in its own encoding: a Latin-1 file
  is no longer shown as U+FFFD and rewritten as UTF-8, and text the encoding
  cannot hold is refused instead of being stored as `?`
  (`TextDiff::detectEncoding`/`encodeText`,
  `TestTextDiff::latin1IsKeptForTheEditor`). The Save wiring itself is by
  inspection only, because the editor is a modal dialog.
- [x] A tab tooltip and a Shelf tooltip redact a server password, as the
  address bar and saved Shelf collections already did.
- [x] The editor keeps a file's line endings: the editor only holds `\n`, so
  saving a CRLF file used to rewrite every line. `TextDiff::usesCrLf` and
  `withLineEndings` put the CRLF pairs back, and mixed line endings are left
  alone (`TestTextDiff::crlfIsKeptForTheEditor`; Qt was checked to normalise
  `\r\n` to `\n` in `QTextDocument`).
- [x] The editor views a local file the user cannot write, instead of
  offering a Save that replaces it through a rename.
- [x] "Find files" refuses a size or age field that is not a number: "max
  size abc" used to become a bound of zero and searched empty files only.
- [x] Saving a search goes through `SettingsSafety::updateSettings`, like
  every other write the window makes.
- [x] The keymap's legacy alias no longer depends on the order of
  `QSettings::allKeys()`: the current id wins explicitly. The INI backend
  happens to list the old id after the new one, so the old code was only
  accidentally right and this is hardening, not a reproduced defect;
  `TestWindowUi::legacyKeymapDoesNotOverrideTheNewId` covers the rule.

## Bug hunt on Linux (5 December 2026)

- [x] Run the three window tests that have no `QT_QPA_PLATFORM` setting
  (ClipboardToFile, ImageDrop, CommandRegistry) on the offscreen platform, so
  the documented `ctest` run passes on a headless machine instead of aborting
  while loading the `xcb` plugin.
- [x] Empty the trash down to nothing: a dangling symlink is an entry, so
  `file.emptyTrash` lists it with `QDir::System` instead of leaving it there
  beside a removed `.trashinfo` record.
- [x] Never replace a trashed entry that shares a name: a dangling symlink
  still owns its name in `Trash/files`, so a new item gets `name.2.suffix`
  instead of a rename quietly replacing the link.
- [x] Restore a dangling symlink by its trash name, and pick a free name when
  the original path is taken by a dangling link, instead of failing or
  replacing it.
- [x] Ask before a copy replaces a dangling symlink inside a folder that is
  being merged, the same way it asks at the top level.
- [x] Never open a pipe, socket or device: copy, checksums, duplicate finder,
  compare, preview, the editor and shredding each check that the entry is a
  regular file. Copying a pipe recreates it with mode and timestamps, the
  others report it. Opening one used to block the whole window for ever.
- [x] Treat the filesystem root as contained in itself: `PathSafety::staysWithin`
  compared against `//`, so every path below `/` was refused.

## File-operation safety audit (27 November 2026)

- [x] Refuse moves onto themselves, folders into themselves and two sources
  with one destination (`TransferPlan`).
- [x] Never follow a symlink when moving, deleting, emptying the trash or
  shredding; shred a hard-linked file by unlinking it.
- [x] Preserve modes, timestamps, `user.*` xattrs and relative link text; use a
  real rename on one volume and a verified tree copy across volumes.
- [x] Stage archive, local and network downloads and publish atomically; block
  a member from replacing the archive it is read from.
- [x] Keep archive member types, modes and symlinks; verify the rewritten
  archive before replacing the original; refuse an edit that cannot preserve
  an entry.
- [x] Stop trimming URIs from selected rows (trailing-space file names).
- [x] Remap selection after sorting; clear rows immediately on folder change;
  use the Miller column selection for commands.
- [x] Tie cut/paste to the actual clipboard data; write undo only from a
  successful outcome and fingerprint the destination.
- [x] Keep the editor open on read/save/upload failure and detect external
  changes; atomic local saves.
- [x] Report trash failures per file and restore by recorded original path.
- [x] Per-job conflict mode; atomic replacement without a missing-name window;
  cancellable search with truthful result status; remote upload conflicts.
- [x] Document all of it in `docs/SAFETY_FIXES.md`; 36 off-screen tests passed at that point (55 now).

## Continues

- [x] Add **Flat View** for local panels: recursive listing with relative paths,
  hidden-file handling and a tested `FlatScan` module. Toggle with `view.flat`.
- [x] Add **Recent folders…** per panel, derived from that panel's navigation
  history, with tested ordering/deduplication (`RecentFolders`).
- [x] Sort by name, size or modified in either direction from the View menu and
  palette in all five views, keep the selection and current file across a
  sort, and restore the last choice at startup (`SortState`;
  `tests/test_sortstate.cpp`, `tests/test_sorting.cpp`,
  `tests/test_sortcommands.cpp`).
- [x] Add Select all / Select none / Invert selection (`selection.all`,
  `selection.none`, `selection.invert`) on the active panel's visible rows,
  including Miller's rightmost column, and make the older toggle/same-type/
  pattern commands use that same column. Covered by
  `tests/test_selectionstate.cpp` and `tests/test_selectioncommands.cpp`.
- [x] Make Back, Forward and Up restore the cursor and selection, and make Up
  leave the folder just left current and selected. Each panel's history keeps
  its own state; Miller columns remember and rebuild the whole open column
  stack and give its rightmost column focus after a jump. Covered by
  `tests/test_navigationhistory.cpp`.
- [x] Split the panel footer into Listi-style counts for total entries,
  folders, files, symlinks and unreadable entries. The counts follow the
  visible rows, so hidden files, the name filter, all five views, Flat View,
  Miller columns and the active panel all agree. A dangling symlink is now
  listed and counted as unreadable instead of being dropped by the scan.
  Covered by `tests/test_statuscounts.cpp`.
- [x] Extract an archive into its own **“... extracted” folder** instead of
  merging it into the destination. `file.extract` ("Extract to new folder")
  creates `<archive name> extracted`, stripping compound suffixes, and picks
  `... (2)` when that name is taken so a repeat extraction never replaces the
  first. A selection with no archive is refused before any folder is created.
  Covered by `tests/test_archiveextract.cpp`.
- [x] Add the rest of Listi's Go menu: **Go to root**, **Go to desktop** and
  **Go to trash** (`lister.root`, `lister.desktop`, `lister.trash`) in the
  Navigation category. Each destination is resolved on demand, a missing
  desktop or unused trash is refused without creating it, a panel already at
  the destination is neither reloaded nor given a history entry, and only the
  active panel moves. Covered by `tests/test_golocations.cpp`.
- [x] Make **Select files of same type** match Listi: case-insensitive
  extensions, recognised compound suffixes (`archive.tar.gz` is one type,
  `file.gz` another), folders, symlinks and unreadable entries excluded, and the
  comparison done over the visible rows so a name filter cannot select hidden
  entries. Folder, link and no-current-row cases only explain the refusal.
  Covered by `tests/test_typeselection.cpp`.
- [x] Split the selection summary the way Listi does: selected folders, files,
  symlinks and unreadable entries are named, bytes count only regular files
  whose backend reported a size, and rows without a size are reported as
  "size unknown" instead of zero. Folder contents and link targets are never
  walked, Miller reports its deepest selected column, and an empty selection
  adds no segment. Covered by `tests/test_selectionsummary.cpp`.
- [x] Add **Same folder in other panel** (`panel.sameFolder`): the other panel
  opens the folder the active panel is showing, while focus and selection stay
  on the source. Flat View opens the scan root and Miller columns open the
  rightmost folder; a single-panel workspace or an other panel already showing
  that folder is refused without a reload or a history entry. Covered by
  `tests/test_samefolder.cpp`.
- [x] Add a per-panel shell dock: `view.toggleShell` keeps one command line and
  transcript per panel, follows the panel's local folder, and floats as a dock.
  `ShellSession` tracks a literal `cd` and passes a `cd` that needs shell
  expansion (variables, globs, `~user`) to the shell; `ShellWidget` adds the
  transcript, history and Stop. Tested in `tests/test_shellsession.cpp`.
  Divergence: it is a command field rather than a PTY terminal, so full-screen
  programs are not supported.
- [x] Add SFTP key authentication: private key, optional passphrase and
  known_hosts are set in Connect to server, validated by `SshAuth`, persisted
  as paths, and applied to every SFTP handle. Passphrases stay in memory.
- [x] Make Properties work on a whole selection with recursive permissions,
  mixed bits as partially checked, and an aggregate summary
  (`PropertiesBatch`, `tests/test_propertiesbatch.cpp`).
- [x] Refresh local folders automatically when they change on disk, with a
  debounced watcher (`FolderWatcher`, `tests/test_folderwatcher.cpp`).
- [x] Offer Listi's five views and remember a folder's view: Details, a 32 px
  Icons grid, a 64 px Large-icons grid, a 128 px Thumbnails grid (real image
  previews; the icon grids never decode pictures) and Miller columns. The grid
  geometry is shared by the delegate and the view (`src/listergrid.cpp`), each
  view can be chosen from the View menu and palette and becomes the default,
  and any of them can be saved per folder (`view.rememberView`), forgotten
  (`view.forgetView`) and restored on navigation and after a restart. The old
  `ui/iconView` / `view/iconView/<uri>` flags are read as Thumbnails
  (`src/folderviews.cpp`; tests: `test_folderviews`, `test_listergrid`,
  `test_listerrender`).
- [x] Run search on a worker thread with a working Cancel and optional
  content search (`SearchScan`, `SearchTask`, `tests/test_searchscan.cpp`,
  `tests/test_searchtask.cpp`); checksums and the duplicate finder use the
  same background task runner.
- [x] Verify remote/archive uploads by reading each file back and comparing
  size and SHA-256 before removing a local source (`FileOps::uploadUrisResult`,
  `tests/test_upload.cpp`), and say clearly when a source inside an archive or
  on a server is kept.
- [x] Make settings updates preserve unrelated keys (Shelf collections, URI
  icon-view choices) instead of dropping everything the strict reader rejects,
  and give layout names collision-free keys with their display name stored
  separately (`tests/test_settingsafety.cpp`, `tests/test_layoutstore.cpp`).
- [x] Detect non-UTF-8 text before comparing it, offer Latin-1, bound the diff
  matrix before allocation and check file size before reading
  (`TextDiff::decodeText`, `TextDiff::compare`, `tests/test_textdiff.cpp`).
- [x] Activate a panel on a plain click or focus change and remember the active
  side per tab, so toolbar commands no longer use the previous panel.
- [x] Keep credentials out of shared text: the address bar, CSV export, saved
  Shelf collections and saved layouts now redact a server password, while the
  active session keeps it for the connection (`VfsUri::redactCredentials`).
- [x] Apply only the permission boxes the user actually changed, so a recursive
  change no longer copies the selected folder's mode onto private children
  (`PropertiesBatch::changesFromStates`, `tests/test_propertiesbatch.cpp`).
- [x] Report an unreadable subtree in folder comparison as incomplete instead of
  matching, and compare symlinks by their relative target text
  (`tests/test_foldercompare.cpp`).
- [x] Give every external "Open" its own temporary folder, so two archive
  members with the same name no longer overwrite each other
  (`TemporaryCopy`, `tests/test_temporarycopy.cpp`).
- [x] Keep `!` in remote paths and only treat it as an archive separator for
  the archive scheme (`tests/test_vfsuri.cpp`).
- [x] Start the export dialog on "Selected entries" when a selection exists.
- [x] Make cross-location moves two-way: moving archive/remote entries to a
  local folder now removes the original after the copy lands, reports a
  refused delete without losing either copy, verifies the download against the
  backend's listed size and digest (or a read-back hash) before deleting the
  original, and supports undo by uploading
  the copy back with read-back verification after a fingerprint check
  (`FileOps::undoMovesOutResult`, `tests/test_moveout.cpp`). Remote-to-remote
  moves still keep the source and are presented as copies.
- [x] Make a permanent delete recoverable: a local delete that cannot use the
  trash, and `Empty trash`, move entries into a session recovery bin
  (`RecoveryBin::take`, a rename or a verified copy); Undo restores them
  deepest-first after a shape check, Redo deletes them again, and
  `file.emptyRecovery` ("Empty deleted files") frees the space. Preflight
  refusals leave everything untouched, a mid-way failure keeps the entries it
  could not take, and remote/archive deletes plus shredding stay permanent by
  design (`tests/test_recoverybin.cpp`, `tests/test_redo.cpp`). Each stored
  entry keeps a sidecar record (original path, shape), so `file.recoveryBin`
  ("Deleted files…") lists the bin from disk and restores entries deleted
  before a restart, with the same shape checks and refusals; an entry without a
  record is shown as unrestorable and an already-restored entry counts as
  success. Restoring and purging a selection run as background tasks with
  progress and cancel, and "Delete selected for good" purges single entries
  without emptying the bin (`RecoveryBin::purgeEntry`).
- [x] Add redo: every undone operation can be repeated from its journal entry
  (`edit.redo`, Ctrl+Shift+Z or Ctrl+Y). Redo preflights sources and free
  destinations, reuses the verified transfer paths for archives and servers,
  refreshes the recorded digests/fingerprints, restores the journal entry after
  a refused undo, and never records a run that stopped part-way
  (`src/redo.cpp`, `tests/test_redo.cpp`, redo branch in
  `tests/test_undostack.cpp`).
- [x] Make a move between two archives or servers a real move: stage each
  entry locally, verify it against its source listing, upload it with a
  read-back check, remove the original only after that, and support undo by
  repeating the verified transfer in reverse after a digest check
  (`FileOps::moveRemoteToRemoteResult`, `FileOps::undoRemoteMovesResult`,
  `tests/test_remotemove.cpp`). A refused delete keeps both copies and reports
  the item as failed; folders are covered, including empty ones.
- [x] Search inside archives and remote folders: `SearchScan::runVfs` walks
  the VFS with the existing filters, `SearchTask::startVfs` keeps it off the UI
  thread with Cancel, results navigate back to their parent, unreadable
  locations are reported, and the local-only content search is disabled and
  reported instead of silently ignored (`tests/test_searchscan.cpp`).
- [x] Make uploads undoable: record source, destination and SHA-256 for every
  uploaded file and folder, then restore moved files and empty folders after
  reading the copies back and verifying them, removing the uploaded copies
  last. A changed copy or an occupied original name stops the undo with the
  copies intact (`FileOps::undoUploadsResult`, `tests/test_uploadundo.cpp`).
- [x] Fix uploading from an archive or server, whose temporary file was
  removed before the upload read it (found by the undo work).
- [x] Keep real directory entries in rewritten archives, including empty
  folders, and make zip directory entries readable back as folders.
- [ ] Keep comparing against upstream `kambuziarendal/listi` and close the
  remaining portable gaps. Working sets (reopening a set of top-level windows)
  remain outside the current scope because Listista has tabs, not multiple
  windows. The remaining documented gaps are blocked by the environment (SMB
  has no libsmbclient/server) or deliberate (split archives stay read-only).
- [x] Re-checked upstream on 2026-11-25: release HEAD is still `6195186…`
  (`v0.38.0-23`). `haiku-native` only merged that release; no new functions to
  port.
- [ ] Verify the new panel-level Miller view interactively on a desktop build;
  the current check is an off-screen build plus unit tests.
- [x] Make the build and the packages portable: the extended-attribute copy
  uses the Linux `l*` functions on Linux, `XATTR_NOFOLLOW` on macOS and an
  empty list on Windows; CPack chooses DEB and TGZ on Linux, TGZ on macOS and
  the BSDs and ZIP on Windows; the Windows target is a windowed executable
  and the `.desktop` entry is only installed on Unix desktops. Rebuilt from
  source against Qt 6.4.2 on Ubuntu 24.04 amd64 with GCC 13 on 4 December
  2026: all 60 test programs (558 checks) pass, the binary starts off-screen
  with `--screenshot`, and `--target package` writes both the `.deb`   and the `.tar.gz`.
- [x] Run the per-panel shell dock's command with `cmd.exe` (`COMSPEC`) and
  `/C` on Windows instead of `sh -c`, which does not exist there.
- [~] Verify the macOS and Windows builds. Every source and test file now
  compiles for arm64-apple-macos and x86_64-windows-gnu (MinGW-w64) on a
  Linux machine via `tools/check-cross-compile.sh`; a real macOS/Windows
  configure, build and CTest run (and the FreeBSD build) still need those
  machines or the `.github/workflows/build.yml` job. One real bug found and
  fixed in the process: `moverecheck.cpp` read `st.st_mtim`, which macOS
  spells `st_mtimespec`; the millisecond timestamp now comes from QFileInfo.
  FreeBSD, OpenBSD and NetBSD remain unverified.
- [x] Add a test seam for the Shelf drop path: `Shelf::addFromMimeData(Store &,
  const QMimeData *)` encapsulates parse + dedup + add and returns the number
  added, so the drop path can be exercised without a real drag. Covered by
  `tests/test_shelf.cpp::addFromMimeDataAddsAndSkipsDuplicates`.
- [ ] Decide whether a freedesktop trash still makes sense on macOS and Windows.
  The Places sidebar only offers Trash when `~/.local/share/Trash/files` exists,
  and a delete without a usable trash goes to the recovery bin, so nothing is
  lost; but creating a freedesktop trash on a Mac or a PC is not native either.

## Persisted state and the last mainwindow.cpp paths (5 December 2026)

- [x] Every open tab is saved: folder pair, active side and current tab, and
  they are restored on the next launch. A missing, truncated or unknown value
  falls back to the older one-pair layout, an unknown tab kind is skipped and a
  folder that no longer exists reopens at home.
  `SessionStore` and `TestWindowUi::openTabsSurviveARestart` /
  `sessionWithUnusableTabsIsSanitised` (both fail without the fix),
  `TestSessionStore`.
- [x] The view toggles (Places, folder tree, Shelf, Operations, shell dock)
  round-trip through QSettings, and a missing, empty or invalid value keeps
  the workspace's own layout instead of hiding every pane.
  `TestWindowUi::hiddenPlacesSurviveARestart` fails without the fix;
  `unreadableViewToggleKeepsTheWorkspaceDefault` and
  `TestSessionStore::toggleUsesOnlyRealBooleans` cover the fallback.
- [x] Batch rename is checked against the whole folder before anything is
  renamed: an unsafe or duplicate name, an existing target, or a swap refuses
  the batch with its reason, and a rename that fails at runtime puts back the
  ones that already ran. `RenameBatch::check` / `run` and
  `TestRenameBatch::existingTargetRefused` / `duplicateTargetsRefused` /
  `swappedNamesRefused` / `renamesRunAfterTheirTargetsMove` /
  `failedRenameUndoesTheEarlierOnes`. These tests are new API, so the
  fail-before is a compile error rather than a failing run.

- [x] Filtering a listing reset the model after the rows had already
  changed, so a view that read the row count during the reset saw the new
  rows under the old model. `DirModel::setFilter` now resets before it
  rebuilds the visible rows. `TestSorting::filterResetsBeforeTheRowsChange`
  fails without the fix (row count 1 instead of 3 at the reset).

- [x] Context-menu and menu-bar actions reflect the pane they act on:
  commands that need a selection are greyed out on an empty, unloaded or
  failed-to-scan pane, "Export file list" needs rows rather than a
  selection, "Paste from clipboard" stays available in an empty folder,
  and the six pane toggles are checkable with their current state shown.
  The menu bar is built once, so it refreshes on `aboutToShow`.
  `TestWindowUi::contextMenuFollowsThePaneState`,
  `menusMarkTogglesAsChecked`, `menuBarFollowsTheActivePane` (all three
  fail without the fix).

- [x] An automatic reload keeps the user's place: `DirModel` announces
  `aboutToReload` right before every reset of the folder it already shows
  (the watcher/operation refresh, the hidden-file toggle, the flat toggle,
  the filter and the sort), and `Panel` captures the selected names and the
  current file into the same pending state a navigation uses, restoring
  them on the following `loaded`. Vanished names are skipped, a vanished
  current file leaves the cursor on the first row, and an empty pane
  restores nothing. A load of a *different* folder announces nothing, so
  the navigation's own remembered state still wins.
  `TestWindowUi::automaticRefreshKeepsTheSelectionAndCurrent` and
  `TestWindowUi::hiddenToggleAndFilterKeepTheSelectionAndCurrent` (both
  fail without the fix: the current name was empty after the reset).

- [x] Miller columns keep every column's place: each column's `DirModel`
  announces `aboutToReload` before its reset, `MillerColumnsView` captures
  the column's current name and selected names, and the load restores them
  through the same `restorePlace()` helper `restoreSelection()` uses.
  Vanished names are skipped, a vanished current entry falls on the first
  row, and an empty column restores nothing.
  `TestWindowUi::millerColumnsKeepTheirPlaceAcrossRescans` (fails without
  the fix: column 0's current name was empty after hiding dotfiles).

- [x] Drag and drop between panes works: `DirModel` carries the dragged
  entries, `ListerView` proposes a move (Ctrl copies), and `dropMimeData`
  refuses a file row as a target, an unwritable or non-folder destination,
  a folder dropped into itself and a *move* back into the folder the entry
  lives in (a copy there is a real duplicate). Rows carry a
  `Qt::ToolTipRole` naming the entry's real URI.
  `TestWindowUi::dropsBetweenPanesAndTooltips` drops a file from one pane
  on the other (moved), copies one, and checks the rejected drops and the
  tooltip. `TestWindowUi::multiFileDropsAndStaleMime` moves a two-file
  selection with a real drop event, copies through a real
  `Qt::CopyAction` event (Ctrl and plain), drops a payload whose source
  model was reset, and skips an invalid item of a mixed payload. No
  production code changed for it: the item loop and the drop-action
  handling from the previous pass already covered those cases.
- [x] Cross-filesystem and unwritable drops: a move across filesystems
  goes through the existing copy-verify-delete path in
  `FileOps::moveLocalEntry()` (the rename fails with EXDEV first), a copy
  lands byte for byte, and a drop onto an unwritable folder is refused
  with a status-line message through `DirModel::dropRefused`, leaving the
  source file, both listings and the selection untouched.
  `TestWindowUi::crossFilesystemAndUnwritableDrops` uses a tmpfs
  (`/dev/shm`) for the second filesystem and `/sys` for the unwritable
  folder, and skips with a reason when either is unavailable.
- [ ] Still open: a destination that exists is resolved by the modal
  conflict dialog, which cannot be driven headless.

- [x] Multi-tab session restore now remembers each tab's folder, active
  side, filter text, selection and scroll position for both panels
  (2026-12-05). Filter is applied synchronously; selection and scroll are
  restored once the folder has loaded. Covered by
  `TestSessionStore::perPanelStateRoundTrip` and the existing WindowUi
  session tests. Session restore is exercised off-screen; no real restart
  was observed on a display.

- [x] Checked-in listing benchmark (2026-12-10). `tests/bench_listing.cpp`
  builds a 20,000-entry folder and a 20-deep tree (325-character path, over
  `MAX_PATH`) through the same fixtures the listing suite uses
  (`tests/listingfixtures.h`), opens each through `DirModel` and prints
  `BENCH folder=… first-row-ms=… full-ms=…`. It is not a ctest test; all four
  CI jobs run it after the suite so each platform records its own numbers.
- [x] The metadata read: measured twice, then reverted (2026-12-10). A per-call
  probe suggested one `stat` per name (270 ms) would beat Qt's `QFileInfo`
  (547 ms per 20,000 entries), so `LocalBackend::list` on Unix was changed to
  one `entryList` plus one `lstat` per entry. The probe was wrong about the
  shipped loop: `entryInfoList` already fills each `QFileInfo` from the
  directory read, so the later calls cost no syscalls, and the probe paid for
  five fresh objects per entry. Both loops were then built and run on the same
  20,000-file folder, alternating the order: 21 and 41 rounds on tmpfs gave
  −6.2% and +5.0% for the new path (13 of 21 and 18 of 41 rounds faster), 11
  and 21 rounds on the 9p host mount gave −2.4% and +1.9% (7 of 11, 8 of 21).
  The sign changes between runs, so there is no win outside the noise; the
  change is reverted and every platform lists through Qt again. Numbers and
  method in `docs/COMPETITION.md`.
- [x] “Extract here” closes the one cheap capability gap the comparison
  exposed (2026-12-10). `file.extractHere` unpacks an archive's members next to
  the archive, with no `<archive name> extracted` folder in between, which is
  the plain action Dolphin, Thunar, Nautilus, Explorer and Files all offer;
  Listista only had the new-folder form. It shares the member listing and the
  transfer with `file.extract`, so a name that is already taken goes through
  the same conflict question and nothing is replaced silently. Covered by
  `TestArchiveExtract::extractHerePutsMembersNextToTheArchive`, and the
  existing three cases for `file.extract` are unchanged.

## Adversarial filesystem shapes (10 December 2026)

A sanitizer build (Debug, `-fsanitize=address,undefined
-fno-sanitize-recover=undefined`) ran the whole suite:

```
cmake -S . -B /tmp/asan -DLISTISTA_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_PREFIX_PATH=$HOME/qt-env \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build /tmp/asan --parallel 4
cd /tmp/asan && ASAN_OPTIONS=detect_leaks=1 \
  LSAN_OPTIONS=suppressions=/path/to/listista/tools/lsan.supp \
  UBSAN_OPTIONS=print_stacktrace=1 QT_QPA_PLATFORM=offscreen \
  LD_LIBRARY_PATH=$HOME/qt-env/lib ctest --output-on-failure -j 2
```

Result: `100% tests passed out of 70`, with no AddressSanitizer and no
UndefinedBehaviorSanitizer report. Without the suppression file 15 tests
"failed" on LeakSanitizer output alone: every reported block is an indirect leak
allocated inside Qt or OpenSSL, with no direct root and no Listista frame.
`tools/lsan.supp` names those libraries only, so a leak allocated by Listista
still fails the run.

A scratch folder of hostile entries was listed through the real local backend
and through `DirModel`, and the rows were compared with a raw
`readdir`+`lstat` oracle — the same calls `ls -l` and `stat` make, not another
Qt call. The comparison ran on tmpfs and on the 9p host mount. Cases, verdicts
and the tests that now hold them:

| Shape | Ground truth | Verdict |
| --- | --- | --- |
| combining marks (`e` + U+0301) | one entry, 1 byte | listed, name unchanged. No defect |
| emoji, ZWJ family (non-BMP) | one entry each | listed, name unchanged. No defect |
| invalid UTF-8 in a name (`0xFF`, `0xFE`) | two entries | **defect**: Qt's listing dropped both, so two files that `ls` shows were invisible in every window. Fixed by reading names with `opendir`/`readdir`; test `TestListingEdge::namesThatAreNotUtf8StillAppear` (fails on the old code: 1 row vs 3) |
| newline, tab in a name | one entry each | listed literally, 1:1 with the oracle. No defect |
| glob metacharacters (`*`, `?`, `[a-z]`, backslash) | one entry each | listed literally; the listing never treats a name as a pattern. No defect |
| copy-name with a trailing space, leading dash | one entry each | listed, size and kind match. No defect; the rename and create dialogs still refuse such names on purpose |
| hidden entry (`.hidden`) | one entry | shown with hidden files on, left out with them off, as before. No defect |
| dangling symbolic link | link, unreadable, size = link's own | **defect**: the row kept `unreadable`, but its size was 0 while `lstat` reports the link (14 bytes here). Fixed with the same raw listing; a row now matches `stat` |
| link to a file, link to a folder | target kind and size | match. No defect; `remove` still deletes the link, not the target |
| permission-denied folder (mode 000) | `opendir` fails | one error naming the folder, 0 rows, no partial rows. No defect |
| permission-denied file (mode 000) | still statable | row with its real size, not marked unreadable, as `ls` shows it. No defect |
| 100,000 entries in one folder | 100,000 entries | 100,000 rows, 0 mismatches (3.7 s against 1.4 s for the bare oracle on tmpfs). No defect |
| a path of 5,045 characters (over `PATH_MAX`) | `stat` fails `ENAMETOOLONG` | **defect**: the kernel cannot open it, but the app said "does not exist" for a folder that is there. It now says "is too long to open"; test `TestListingEdge::pathLongerThanTheSystemLimitIsReported` (fails on the old code) |
| 5,000 deletes and 5,000 renames during a 50,000-entry listing | 45,000 entries after the churn | the listing in flight is a snapshot (45,164 rows: some removed entries were read before deletion); it invents no row, and the next listing is exactly the oracle's 45,000. No defect: a panel that is open when entries change is refreshed the same way a watcher signal does |
| entries that appear during a listing | present after the next load | same snapshot rule; no duplicate and no missing row after the refresh. No defect |

Three more fixes came out of the same pass:

- **Case-only rename** (`File.txt` → `file.txt`) was refused on macOS and
  Windows, because the target resolves to the source file and the collision
  check said "already exists". Finder, Explorer, Dolphin and Thunar all rename
  it. Both rename paths now recognise the same file by canonical path;
  covered by `TestFileOps::caseOnlyRenameKeepsOneFile` and
  `TestListingEdge::caseOnlyRenameIsNotACollision` (the first fails on the old
  code on a case-insensitive volume).
- **A failed overwrite through `Vfs::put` deleted the file it was replacing**:
  the local backend removed the target and copied afterwards. It now copies to
  a staged sibling and publishes it, so a failed copy leaves the saved version
  intact. Covered by `TestUpload::failedLocalReplaceKeepsTheOldFile` (fails on
  the old code).
- The Unix listing therefore no longer uses `QDir::entryInfoList`; it reads
  names itself and stats each one. This is not a speed change: the measured
  A/B in `docs/COMPETITION.md` found no difference either way, so the raw read
  is kept for the correctness above, not for time.

Known limitations left open:

- A name that is not valid UTF-8 has no `QString` form. It is listed as its own
  row, renamed and deleted (see "Names that are not valid UTF-8" below), but it
  cannot be opened, copied or put in the trash, because those paths all go back
  through UTF-8. Closing the rest needs the byte-preserving path layer, and its
  cost is written down in the same section.
- **Flat View** still walks with `QDirIterator`, so it drops such a name. The
  same raw walk would have to be written for that mode.
- On Unix a path longer than `PATH_MAX` cannot be opened at all; the Windows
  extended-length form has no such limit and is used there. An absolute path
  that long also makes `getcwd` fail, so the app cannot form it from a current
  folder — it can only be reached if it is typed or stored.
- The 100,000-entry scratch case is not in the suite (creating the tree takes
  about a minute); the checked-in benchmark covers 20,000 entries on every CI
  platform.

## Names that are not valid UTF-8: what is closed, and what the rest costs

(11 December 2026)

A Unix filename is a byte string. A QString can hold a name that is not valid
UTF-8 only after replacing the bytes it cannot decode, so two files could show
as one row (both `not-utf8-\uFFFD.txt`), and every path the app built from that
name pointed at nothing. The listing fix made the files visible and let them be
renamed and deleted; the next change made them openable, copyable and
trashable without touching the copy or preview guarantees. This one makes the
operations around them honest too: Undo of a copy, move or trash reverses it by
the same bytes, a restore from the trash puts the recorded bytes back, copy and
paste carry the bytes through the clipboard, a rename can be undone back to the
exact old name, and the recovery bin keeps a raw leaf in its record. A drag or a
non-local destination still refuses with the same sentence instead of losing the
name.

Closed now, all by bytes:

| What | Before | Now | Test |
| --- | --- | --- | --- |
| Display | two names decoded to U+FFFD and looked the same | the readable parts stay, each other byte becomes `\xHH` and a backslash is doubled, so the rows stay apart | `TestRawName::displayTellsUndecodableNamesApart`; `TestListingEdge::namesThatAreNotUtf8StillAppear` now asserts two distinct rows and the exact bytes behind each |
| Address the entry | nothing held the bytes | `Entry::rawName` holds them, set only when the name does not survive decode and encode | the same listing case |
| Rename | failed (the new name was applied to a path that does not exist) | renamed by `rename(2)` on the bytes; an existing target is refused, never replaced; the result is an ordinary name, so copy, preview and the trash reach it again | `TestRawName::renameGivesTheEntryAnOrdinaryName`, `renameRefusesAnExistingName`, `renameRefusesAnUnusableName`; `TestListingEdge::undecodableNameCanBecomeAnOrdinaryName` |
| Delete | failed | `Delete` asks once, says it cannot be undone, then removes the entry by its bytes; a folder is walked with raw reads and a symlink is removed as a link | `TestRawName::removeDeletesOnlyTheChosenBytes`, `removeWalksAFolderWithoutFollowingLinks`, `removeReportsAMissingEntry` |
| Preview | said "This entry is gone" for a file that was there | says the name is not valid UTF-8, so the preview cannot read it | `TestPreviewWindow::undecodableNamesAreShownApartAndExplained` (through the real `MainWindow`) |
| Open | handed a lossy path to the desktop, so nothing opened | the URL carries the path percent-encoded, byte for byte, and the desktop decodes the same bytes before it runs the opener; a raw-named folder also goes to the desktop, because the app cannot enter it | `TestRawName::openUrlCarriesTheExactBytes` asserts the encoded `%FF`, decodes the URL the way a handler does, and stats the result |
| Copy and move | failed to find the source | `RawName::copyEntry` and `moveEntry` take the bytes at both ends. A file is staged as a private `O_EXCL` sibling, hashed while it is copied, `fsync`ed, read back through the same descriptor and compared by SHA-256, given the source's mode and timestamps, and only then renamed into place with a no-replace check and a parent-directory `fsync`; a folder is walked with raw reads and a failure removes what the copy created; a symlink is copied as a link. A move removes the original only after that verified publish | `TestRawName::copyKeepsTheBytesAndTheContent` (700 KiB, destination name and content), `copyRefusesAnExistingDestination`, `copyLeavesNothingBehindWhenItCannotFinish`, `moveRemovesTheSourceOnlyAfterTheCopy`; `TestPreviewWindow::copyingARawNameKeepsItsBytes` drives `file.copy` through the real window |
| Copy and paste | the clipboard refused, so such a file could not be copied to the other panel the way every other file can | the copy puts a private byte payload on the clipboard beside the ordinary URLs: the source folder, then one percent-encoded name per line. The paste decodes it and calls `MainWindow::startRawTransfer`, the same worker the copy command uses (staged sibling, hash read-back, fsync, undo record), so there is one copy path. A cut sets the same cut token the ordinary path uses, so a cut paste is a verified move, and Undo moves the bytes back. A folder whose filesystem will not take the bytes is refused before any data moves, with the shared sentence | `TestPreviewWindow::clipboardCopyAndPasteKeepARawName` (real window: the payload holds `%FF`, the pasted name and content are byte-identical, no refusal message), `clipboardCopyAndPasteKeepAnOrdinaryName` (the URL path is unchanged), `clipboardCutAndPasteMoveARawNameWithUndo` (the source leaves, then Undo puts the exact bytes back), `damagedRawPayloadPastesNothing`, `pastingIntoTheSourceFolderLeavesItAlone` |
| Undo of a copy or move | pushed no record, so Undo reversed the operation before it — silence, not a refusal | the journal entry carries the byte paths and the SHA-256 the copy verified. Undo of a copy removes the destination only if it still hashes to that digest; Undo of a move moves it back with the same verified copy, and refuses if the entry changed | `TestPreviewWindow::undoOfACopiedRawNameRemovesTheCopy`, `undoOfAMovedRawNamePutsTheBytesBack` (real window, exact bytes and content after the action); `TestRawName::copyReportsTheDigestItVerified` |
| Undo of a trash, and Restore from the trash | the record's `Path=` was read as text, so a restore would create a second file with replacement characters in its name | `FileOps::restoreFromTrash` reads `Path=` as bytes; when they are not valid UTF-8 it calls `RawName::restoreFromTrash`, which makes the folders, never replaces an existing name (`name (2)`), moves with the verified copy and removes the record. Undo of a trash is that same restore | `TestRawName::restorePutsTheExactBytesBack`, `restoreNeverOverwritesAnExistingName`; `TestPreviewWindow::trashRestorePutsTheExactBytesBack` (the path the Restore command takes), and the undo step inside `TestPreviewWindow::trashingARawNameMovesItOutOfTheFolder` |
| Rename of a raw name | the command renamed it and then said the old name was lost, because the journal stores QString paths | the journal entry carries both ends as bytes (`rawSources`, `rawDestinations`), and `RawName::renameEntry` renames by `rename(2)` on them, refusing to replace a name that is taken again. Redo repeats it from the same bytes instead of refusing | `TestPreviewWindow::renamingARawNameIsUndoneByItsBytes` (real window: the command runs whole, then Undo restores the exact name and content) and `renamingAnOrdinaryNameIsUndoneToo` (the text path is unchanged) |
| Recovery bin (a permanent delete) | every record held a QString path, so a raw leaf could not be stored or restored | `RecoveryBin::Item` gained `rawName`, the record writes `raw-name=` as percent-encoded bytes, and `takeRaw` puts the entry in the bin by `rename(2)` on the bytes (a verified copy across filesystems, with the entry put back if its record cannot be written). `restore` rebuilds the original path from the folder and the recorded bytes, `list` shows the escaped name, and `purge` removes it as any other entry. Undo of such a delete is the same `restoreEach`, and redo takes the bytes again. The entry may live somewhere other than the recorded folder when it is taken (a file emptied out of the trash): `RawEntry::sourcePath` names that file, and the record still holds the original folder and name | `TestRecoveryBin::takeRawKeepsTheNameAndRestorePutsItBack` (record read back from disk, restore byte-identical), `takeRawRefusesANameThatIsNotOneLeaf`, `purgeAndChangeChecksCoverARawItem` |
| Emptying the trash into the bin | the bin took the trash's stored `listista-…` path, so the original bytes in the `.trashinfo` record never reached the bin, and a restore could not give the name back | `FileOps::trashRecordedPath` reads `Path=` as bytes; the empty command hands a raw leaf to `RecoveryBin::takeRaw` as `{recorded folder, recorded leaf, stored path}`, so the bin moves the trash's file and records the original name. The trash record is removed by the stored name, not by the recorded one. Undo of that delete restores the exact name and content; redo takes it again | `TestPreviewWindow::emptyingTheTrashKeepsARawName` (real window: trash, empty, the bin lists `raw-empty-\\xFF.txt`, Undo restores the byte-identical name and content), `emptyingTheTrashKeepsAnOrdinaryEntry` (the text route is unchanged) |
| A destination that already has the name | refused with "already exists", so a raw name could not be copied over anything and could not be kept beside it | the transfer asks the ordinary copy's own question through `FileOps::Progress::conflict` and `MainWindow::resolveConflict` (Replace, Skip, Keep both, and the sticky "All" answers for the rest of the job). Skip counts in the job's skipped total; Replace publishes the copy over the old entry (a file in one rename, a folder through a private staging copy, so a failed replacement keeps the old entry); Keep both asks `RawName::uniqueName` for the ordinary `stem (2).ext` spelling as bytes and writes that exact name, which the undo journal then holds | `TestPreviewWindow::rawConflictReplaceSwapsTheBytes`, `rawConflictSkipKeepsTheDestination`, `rawConflictKeepBothWritesTheExactName` (real window: the box is clicked, the bytes are compared, and the kept name is read back from the folder with `readdir`; Undo removes only the kept copy) |
| Trash | the name could not be trashed at all, and Delete offered to remove it for good | `RawName::trash` puts the bytes in the same freedesktop trash folder (`rename` when it is the same filesystem, a verified copy when it is not) and writes `info/<name>.trashinfo` with the original path percent-encoded, so the record keeps every byte; if the record cannot be written the file goes back | `TestRawName::trashMovesTheEntryAndRecordsWhereItCameFrom` (reads the stored bytes and decodes `Path=` back to the source); `TestPreviewWindow::trashingARawNameMovesItOutOfTheFolder` drives `file.trash` through the real window |

Nothing on the bin route is lost now: a raw entry reaches the bin through the
rename of the file itself or through the trash record, and its name, content and
location come back byte for byte. A transfer onto a name that is taken asks the
same Replace, Skip or Keep both question an ordinary transfer asks, and Keep
both writes the same ` (2)` spelling by bytes. The remaining gaps are not about
the bin or the local copy: they are the drag payload and the non-local
destinations, both listed below.

Now refused, with the reason, instead of "missing file":

| Command | Message |
| --- | --- |
| Batch rename (`file.renameBatch`) | "`<name>` has a name that is not valid UTF-8; batch rename is not supported for it." |
| Properties (`file.properties`) | the same sentence with "properties" |
| Checksums (`file.checksums`) | the same sentence with "checksums" |
| Flat View (`view.flat`) | "Flat View cannot show names that are not valid UTF-8; they are left out." shown when the switch is turned on in a folder that has one |
| Starting a drag of the row | the same sentence with "dragging", shown in the status line, and the drag does not start |
| Copy to an archive or a server | the same sentence with "copying to a location that is not a local folder", before any bytes move |
| Redo of an undone copy or move | the same sentence with "redo": the record holds bytes, not the text paths a repeat would need |

The sentence comes from one place, `RawName::unsupported`, so every command
names the same problem. Every refusal above is asserted word for word through
the real window: `TestPreviewWindow::rawNameRefusesBatchRenameAndProperties`
(batch rename and properties), `rawNameRefusesChecksumsWithAReason` (checksums),
`flatViewSaysItCannotShowARawName` (its own sentence, not the shared one), and
`TestRawName::unsupportedSaysWhatIsWrong` (the shared sentence itself). The
drag refusal is its own production decision,
`ListerView::refuseDragForRawNames`, which `startDrag` calls before it creates
a drag: it emits `dragRefused`, `Panel` forwards that to `messageRequested`,
and the window shows it. Because the decision needs no window system, the real
test calls exactly that method: `TestPreviewWindow::draggingARawNameIsRefused`
checks that an ordinary row returns false and stays silent, that a raw row
returns true, that the emitted sentence, the panel message and the status line
are exactly "`<name>` has a name that is not valid UTF-8; dragging is not
supported for it.", and that the clipboard holds no URL. The only part not
exercised is Qt's own `QDrag::exec` after a name that is allowed to drag.

Two refusals belong to the payload rather than to a command. A payload that is
not one this window wrote is dropped before any task starts, so nothing is
created, probed or replaced: a folder line and no names, a name with a NUL
inside, or a name with a separator all show "The clipboard data is damaged;
nothing was pasted." The names are checked with `RawName::isPlainName`, the same
rule `destinationAcceptsName` uses. Copy then paste inside the same folder is a
no-op that says "The items are already in this folder." instead of starting a
job that would fail on itself, for a copy and for a cut alike. Tests:
`TestPreviewWindow::damagedRawPayloadPastesNothing`,
`TestPreviewWindow::pastingIntoTheSourceFolderLeavesItAlone`,
`TestRawName::plainNameIsOneLeafAndNothingElse`,
`TestRawName::clipboardPayloadRoundTripsEveryByte` (a `%` and a byte that is not
UTF-8 survive the round trip, and a line break cannot split a line).

Sessions were on the old list and work without a change: a session stores the
selection and the folders by text, and the display form of a raw name is
deterministic, so a restored tab selects the same row and its commands read
`Entry::rawName` again. Bookmarks are safe for the same reason a folder with a
raw name cannot be entered: it opens in the desktop instead, so it never becomes
a stored location. Nothing is silently skipped in any of those paths.

The trash browser lists the stored trash name (a plain `listista-…` name), not
the original, so a raw entry is not shown escaped there; restoring it still puts
the exact bytes back because the record is decoded as bytes. Nothing in that
view is silent.

### What a byte-preserving path layer would cost

This is the honest estimate from the code, not a guess. The app's unit of a
location is `VfsUri`, whose `path` and `inner` are QStrings, and 93 places in 12
source files turn one into a local path with `localPathOf`, `childUri` or
`toLocalPath`. `FileOps` is 3,249 lines of copy, move, verify, stage and fsync
that all take `QString` paths and pass them to `QFile`, `QDir` and `QFileInfo`.
A byte path has to exist at every one of those points, or a raw name reaches a
helper that silently loses it again.

The local operations no longer need that rewrite: `src/rawname.h` keeps the
bytes at the edge and does open, copy, move and trash on them, with the same
staged-copy, read-back and fsync steps as `FileOps::copyFileData`. What is left
is the set of places that must *name* such an entry as data, and the
destinations that are not local:

1. **A byte-carrying drag payload.** The clipboard now carries the bytes; a
   drag still refuses, because `text/uri-list` is what other applications
   understand and this payload is ours. Route a byte-aware drop through
   `MainWindow::startRawTransfer`, the way the paste now does. About 1–2 days.
2. **FileOps for a non-local destination.** Copying a raw name to an archive, a
   server or a device needs the remote helper to accept a byte leaf name. Today
   that destination is refused with the shared sentence. About 3–4 days.
3. **Tests.** A case for each newly reachable path. About 1 day.

Total: about five to seven days for one person, down from the week of the
previous slice and the 1–2 weeks before that. What is left is the drag payload
and the remote destinations, not the local copy, its conflict choice, its undo,
or the names in the journals and the bin.
cost counts were taken on this tree:

```
content search for localPathOf, childUri, toLocalPath in src   # 93 hits, 12 files
wc -l src/fileops.cpp                                          # 3249
```

The touch points were counted with the same search this document uses; nothing
was changed outside `src/rawname.h`, `src/entry.h`, `src/vfs_local.cpp`,
`src/dirmodel.h`, `src/dirmodel.cpp`, `src/panel.h`, `src/panel.cpp`,
`src/listerview.h`, `src/listerview.cpp`, `src/undostack.h`, `src/mainwindow.h`,
`src/mainwindow.cpp`, the one byte gate in `src/fileops.cpp` and the tests. The
ordinary copy path in `FileOps` was not modified: the byte copy mirrors its
guarantees in `RawName::copyEntry` instead of weakening it. `FileOps::restoreFromTrash`
gained one branch: a record whose `Path=` is not valid UTF-8 goes to the byte
restore, and every other record takes the path it always did.

### Verification

Both suites were rebuilt from this tree and run whole:

```
cd /tmp/b3 && QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH=$HOME/qt-env/lib ctest -j4
# 100% tests passed out of 73
cd /tmp/asan && ASAN_OPTIONS=detect_leaks=1 \
  LSAN_OPTIONS=suppressions=<tree>/tools/lsan.supp UBSAN_OPTIONS=print_stacktrace=1 \
  QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH=$HOME/qt-env/lib ctest -j2
# 100% tests passed out of 73, no sanitizer report
```

(12 December 2026) Both suites were run again on the tree that gives a raw-name
transfer the ordinary conflict choice: `100% tests passed out of 73` in `/tmp/b3`
(release) and `100% tests passed out of 73` in `/tmp/asan` with no
AddressSanitizer and no UndefinedBehaviorSanitizer report. The real-window case
`rawConflictKeepBothWritesTheExactName` was run eight times on its own and once
with three other copies of the suite in parallel, without a failure.

### Two one-off failures, and two more the stress found

(12 December 2026)

Two single failures in earlier runs were left unexplained. Both were chased
down; one had a cause that reproduces, the other did not. Stress also turned up
two more, both in the tests themselves.

**`copyingARawNameKeepsItsBytes` read an empty destination.** The case waited
for the destination *name* and then read it. A raw transfer first probes the
name with `RawName::destinationAcceptsName`, which creates that name with no
bytes and removes it at once, so the wait could catch the probe: 3 of 300 runs
of the case alone failed, each with the name present and
`readRawBytes(destination)` empty. The product is right — the verified copy is
staged under a private name and published by one rename — so all five
raw-transfer cases now wait for the bytes:
`copyingARawNameKeepsItsBytes`, `undoOfACopiedRawNameRemovesTheCopy`,
`undoOfAMovedRawNamePutsTheBytesBack`, `clipboardCopyAndPasteKeepARawName` and
`clipboardCutAndPasteMoveARawNameWithUndo`. `destinationAcceptsName` now says
in its comment that the name is visible for a moment with no bytes.

**Windows `ArchiveExtract` failed with no message.** The ctest run kept no
record of it: the failure printed nothing that reached the log, so the case and
the message were lost. The test itself was not hermetic — it shared one source
folder across its cases, closed the window as soon as the extracted file
appeared (while the job could still be finishing), and reported a missing row
only through `Q_ASSERT`, which a release build compiles out. Every case now
has its own temporary root, waits for the job's own "Done" line before the
window closes, and fails at once with the row name when a selection is missing.
The evidence is kept from now on: every ctest test writes its QTest log beside
its binary (`-o -,txt -o <test>.log,txt`), and the Windows job prints those
logs when the Test step fails. 200 runs of the case alone before the change and
500 after it passed; the Windows failure itself did not reproduce here, so the
next occurrence, not this note, has to say what it was.

**`WindowUi` deleted another run's screenshot.** With four suites in parallel,
`preferencesDialogShowsAndPersistsTheCommanderKeyset` failed on "the
Preferences screenshot is not on disk". It saved the image under a fixed name
in the working directory, and every suite that shares a build directory wrote
and removed the same file. The screenshot now goes into the case's own
temporary folder.

**`TransferPreflight` timed out under load.** The plan-shape case compares half
the items with all of them; under eight concurrent suites the full run came in
at 3.04 times the half run, just over the 3.0 bound, on a machine where every
measurement is inflated. Each size is now timed twice and the faster run is
used (a busy machine only adds time), and the ratio bound is 3.5 — linear work
is 2x and the old quadratic plan was 4x.

**A real defect found on the way.** The conflict callback a task worker calls
was posted to the window with a raw `this`, so a window closed during a copy
that met an existing destination could be called into after it was destroyed.
The callback is now built on the window's thread, holds a `QPointer` guard, and
is posted to the application object; with no window the worker skips the item
instead of touching freed memory. The conflict cases keep the window open, so
the closed-window path is source-reviewed, not driven by a test.

Under the changed tests: 1,000 runs of the five raw-transfer cases, 500 runs of
`ArchiveExtract`, three rounds of four full suites in parallel (eight test
processes on four cores, one round with `TMPDIR=/dev/shm`) and 100 more runs of
the two former flaky cases under ASan/UBSan all passed. The suite is 73 of 73
in the release build and 73 of 73 under ASan/UBSan. The parallel rounds are
what found the `WindowUi` and `TransferPreflight` cases above; both passed in
every round after the fix.

One Windows job on this tree stopped before it compiled anything: the
`msys2/setup-msys2` step could not reach `mirror.msys2.org` ("Operation too
slow"), exited 1, and skipped every later step. The same code had passed the
Windows job on `7c0b3134` minutes before. The token here cannot rerun a job, so
the next push was the rerun; the build and test steps are what decide a Windows
job, and this note is only here so nobody reads that red mark as a code fault.

Seventy-three ctest targets, unchanged in number: `RawName` grew from 10 cases
to 22 (open, copy with its digest, existing destination, no partial destination,
move, trash, restore by bytes, restore without overwriting, refusal wording),
and the real-window suite from 11 to 32 (copy, move, undo of both, trash, undo
of that trash, restore from the trash, copy/paste of a raw name and of an
ordinary one, cut/paste with undo, a damaged payload, a paste into the same
folder, Replace, Skip and Keep both at a taken name, rename of a raw name and
of an ordinary one with undo, emptying the trash into the bin for both kinds,
drag refusal, batch-rename and properties refusals, checksums refusal, Flat
View note). One old case was edited two slices back:
`TestListingEdge::namesThatAreNotUtf8StillAppear` asserted the U+FFFD display,
and now asserts that both rows are present, that they differ, and that each
row's bytes reach the file on disk. It checks more than before, not less. The
ordinary `FileOps` copy path was not touched, and its cases still pass.

The open path itself cannot be driven by the suite: it hands a URL to the
desktop, which the offscreen tests do not have. The test checks what that call
receives (the exact encoded bytes decode to a path that `stat`s), and the call
is a one-line `QDesktopServices::openUrl` on that URL. The rename dialog is
still only source-reviewed, the same limit the older rename cases had. The drag
refusal is now driven by a test through the production decision
(`ListerView::refuseDragForRawNames`), which needs no window system; only Qt's
`QDrag::exec` for a name that is allowed to drag is left out, because the
offscreen platform cannot run it.

`bench_paths` was rerun unchanged on the same trees (`tools/bench_tree.py
/dev/shm/bench 100000`): backend-warm 611 ms, model-warm-full 994.5 ms,
sort-type 374 ms, copy-5000 1436 ms, copy-items-5000 3381 ms, plan-5000 939 ms,
rename-5000 160 ms, delete-5000 118 ms. Every number is worse than the window
recorded earlier, including paths this change cannot touch (copy-5000 was 930 ms,
copy-items 1371 ms), so the two windows cannot be compared; the runner had also
restarted in between. The cost this change adds to a listing was measured alone
instead, on the same machine: one validity scan per name.

```
100000 checks ms= 1.7, 1.8, 1.7     # scratch probe, Qt 6.12.1, -O2
```

That is under 0.3% of the 611 ms warm listing of 100,000 entries, and it buys
the listing the ability to tell a lost byte from a real one.

### What the macOS job found, twice

The first version decided a name was lost by decoding it and encoding it back,
which is exactly right on Linux and FreeBSD. macOS encodes every path in NFD,
so the composed `café.txt` came back as different bytes and was shown escaped
and sent down the byte path — for every accented name on that platform. The fix
was to ask whether the bytes are valid UTF-8 under a UTF-8 locale instead of
comparing an encode with the raw bytes. That check is also 3–4× cheaper than the
encode it replaced.

The replacement probe had the same normalisation trap in a different place: it
recognised the codec as UTF-8 only when `é` encoded to its composed bytes
(`\xC3\xA9`), and macOS writes it decomposed (`e` + `\xCC\x81`). So on macOS the
probe said "not UTF-8", the code fell back to the round trip, and an ordinary
composed name was escaped again. The first macOS job that actually ran a step
(commit `8ee76c4a`) failed exactly there, on
`TestRawName::displayLeavesOrdinaryNamesUnchanged`; both spellings now count as
UTF-8, and the pinned test asserts the decomposed name too (commit `e2f5f18e`).
That is why the macOS job matters: neither bug is reachable on Linux, and the
earlier queue cancellations had hidden the second one.

The undo/restore/clipboard slice (commit `7c0b3134`) ran on all four jobs: macOS
built it, ran all 73 tests and packaged them, with `RawName` and the window
suite passing. The raw-name files themselves skip there for the reason below.

One platform limit to record: APFS and HFS+ reject a name whose bytes are not
valid UTF-8 (`open` returns `EILSEQ`), so a real `\xFF` file cannot exist there.
The macOS job therefore builds every byte path and runs all the ordinary cases,
and the on-disk raw cases report `QSKIP` with that reason. Linux and FreeBSD run
them for real; Windows has no such names and its stubs refuse them in words.

### Children with byte-only names inside an ordinary folder (copy, move, delete, verify)

A folder whose own name is ordinary can still hold a child whose name is not
valid UTF-8. The listing showed such a child, but the ordinary transfer path
listed children with `QDir::entryInfoList`, which cannot spell that name. A
recursive copy then skipped the child with no error; deleting the folder failed
on `rmdir` and left the child behind; and `TreeSnapshot` (used to verify a move
across filesystems and to undo) did not record the child, so a move that lost
it still passed verification. This was the last known place where data could be
dropped without a message.

Now `TreeSnapshot::capture` walks with the shared `RawWalk` reader, so every
child is hashed by its exact bytes. `removeTreeLocal` reads each folder with the
same raw reader and removes entries by their exact bytes. The copy path lists
folder children with `RawWalk::readFolder` and copies a lossy child's whole
subtree by bytes (`copyRawTree`): files and links through the verified
`RawName::copyEntry`, folders with their mode and times, and the parent folder
is synced like any other published name. `treeBytes` counts the same children so
the progress total is honest.

Tests: `TestTreeSnapshot::rawNamedChildIsInTheSnapshot` and
`TestFileOps::copyMoveAndDeleteKeepChildrenWithNonUtf8Names` create raw-named
files, a nested raw-named file and a raw-named folder, then copy, compare
snapshots, delete, and move across filesystems (`/dev/shm`). Linux runs them for
real; macOS skips the on-disk raw cases (`EILSEQ`), Windows uses Qt's listing.

The raw subtree copy now also keeps extended attributes and hard-link identity
for files below a byte-only folder name, and `RecentFiles` reads folders with
the same raw reader; both are described below.

### No rescan storm while a task writes into the shown folder

A task that writes into a folder an open panel is showing — a copy, a move, a
trim, an extraction — used to wake that panel's folder watcher on every burst
of writes. Each wake-up ran a full rescan of the growing folder while the task
was still running, so putting 5,000 files into the visible folder did dozens of
listings besides the copy itself, and every finished job then reloaded once
more through the window's own refresh.

`FolderWatcher::setPaused` now keeps the watch open but drops change reports
and any timer already waiting for its debounce. `MainWindow::startTask` pauses
the watchers of every panel in every tab for the duration of the task, and
`taskFinished` resumes them right after its own `refreshBoth()`, so the folder
is listed once with the final contents. The test
`TestFolderWatcher::pausesAndResumesWithoutReplayingChanges` writes a file,
pauses before the debounce fires, waits past it, checks that no report came,
and then checks that the watch still reports a later write. Nothing was
measured on a window here: the number of rescans is kept out by construction,
not timed.

### Stop a stale folder scan instead of letting it finish

`DirWorker` has one worker thread. When the user left a slow folder — a local
folder with tens of thousands of entries, a flat scan of a big tree, or an
archive or server — the old scan ran to the end before the new folder could
start, and its result was then thrown away by the token check in `DirModel`.

`DirModel::startScan` now stores the new token on the worker before the scan is
queued (`DirWorker::setCurrentToken`, one relaxed atomic). The running scan
polls its token:
- `FlatScan::scanLocal` stops in its visitor and returns an empty list;
- `LocalBackend::listWithProvisional` checks while reading names (every 256)
  and while reading metadata (every 64), then returns failure with
  "Stopped";
- remote and archive backends already accept a `cancelled` callback through
  `Vfs::list`, which is now passed.

A stopped or stale scan emits nothing. Tests:
`TestFlatScan::stopsWhenCancelled` checks a stopped scan returns no partial
listing, and `TestListingEdge::staleScanTokenStopsBeforeListing` checks a scan
with an old token emits no `scanned`, `failed` or `provisional` signal while
the current token lists normally. The mid-listing stop was not timed here.

### Raw-name corner closed: attributes, hard links, recent files

Two gaps were still recorded as open after the first raw-name pass:

- `copyRawTree` copied a file below a byte-only folder name through
  `RawName::copyEntry`, which carries bytes, mode and times but not extended
  attributes and not hard-link identity. `CopyJob` now keeps a byte-path map of
  the first destination of each multiply-named source file, beside the ordinary
  path map, so a second name under a raw folder becomes a hard link to the
  first, and a name under a raw folder and one outside it still reach one file.
  User extended attributes are read and written with the exact path bytes
  (`readUserXattrsRaw`, `applyXattrsRaw`); a copied read-only file gets the
  owner write bit for the write and gets its mode back afterwards. A created
  raw-named folder is made writable while its children are copied, receives its
  attributes, then takes its source mode and times. The test
  `TestFileOps::copyUnderRawNamedFolderKeepsXattrsAndHardLinks` copies a
  raw-named folder holding a read-only hard-linked pair with a user attribute
  and checks contents, inode identity, mode and attributes on the copy. It
  skips on platforms without user attributes or hard links through the same
  checks the older attribute and hard-link tests use.

- The older `TestFileOps::copyKeepsUserExtendedAttributes` never ran on Linux:
  the test helper passed a bare `listista.test` name to `setxattr`, which Linux
  rejects because user attributes need the `user.` prefix, and the test then
  skipped itself with "this filesystem does not store user extended
  attributes". The helper now adds the prefix on Linux (FreeBSD still takes the
  bare name), so the case runs for real and passes, along with the new raw-name
  attribute checks; the full suite on Linux reports no skipped test.

- `RecentFiles::scan` listed folders with `QDir::entryInfoList`, whose reader
  drops a name that is not valid UTF-8, so such a file never reached the list.
  It now reads each folder with `RawWalk::readFolderBytes` and carries exact
  bytes beside the display path in `RecentFiles::Entry::rawPath`. The list shows
  the escaped display name and folder, and "Open" and "Show in folder" use the
  exact bytes (`RawName::fileUrl`, nearest representable ancestor plus display
  name) so the action reaches the real file. The test
  `TestRecentFiles::resolvesNamesThatAreNotUtf8` covers a raw-named file and an
  ordinary file inside a raw-named folder, checks the bytes on disk, the
  escaped display form, the size and that an ordinary file keeps an empty
  `rawPath`. The dialog actions are wired through the same entry data but are
  not driven by an offscreen window test.

### Windows CI moved to MSYS2 UCRT64

MSYS2 removed the Qt6 packages from its deprecated MINGW64 environment on
2026-12-23 (`qt6-base: Drop mingw64`), so the Windows CI job failed in setup
with `target not found: mingw-w64-x86_64-qt6-base` before it configured or
ran a test. The job now uses `msystem: UCRT64` and the
`mingw-w64-ucrt-x86_64-*` packages for GCC, Qt6 base, libarchive, curl, cmake
and ninja. The build, tests and packaging passed in that environment on run
51812689471. Linux and FreeBSD passed in the same run; the macOS job did not
get a runner in that attempt (it was cancelled with no step started).
