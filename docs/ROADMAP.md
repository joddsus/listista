# Listista Roadmap

Last updated: 2027-01-02.

Listista is an alpha adaptation of an alpha application. This roadmap is
deliberately honest: it records what has actually been built and verified,
what is built but only verified in part, and what is missing. A menu entry
that does nothing is worse than a missing one, so anything listed here as
"missing" is either absent or disabled rather than half-wired.

See also:

- `docs/PORTING.md` — pinned Listi reference, development principles and the
  parity matrix.
- `docs/CAPABILITY_GAP.md` — capability gap audit against Listi 0.32.1.
- `docs/COMPETITION.md` — survey of the file-manager field, the gaps that
  matter against it, and the measured performance numbers.
- `docs/TODO.md` — dated work log of completed and open items.
- `docs/SAFETY_FIXES.md` — file-operation safety audit and regression tests.

## Snapshot

- Off-screen test suite: 79 test programs, all passing on Ubuntu 24.04
  amd64, macOS, Windows, FreeBSD and OpenBSD in the CI workflow.
- Linux `.deb` and `.tar.gz`: built, packaged, installed into a temporary
  prefix, and run under Xvfb; the installed window opens and is viewable.
- Windows x86_64: cross-built with MinGW-w64, started under Wine; verified in
  CI on a real Windows runner (configure, build, all 79 tests and package).
- macOS arm64: verified in CI on macOS with Qt 6.9.0 (configure, build, all
  79 tests and package).
- SMB: code present (mkdir, rename, delete, upload), never run against a
  real server.
- Screenshots: `docs/screenshots/` holds off-screen captures of the built
  binary with readable text; see the README.

## Verified in this environment

- Linux build, tests, packaging and installed-payload run (Ubuntu 24.04
  amd64, Qt 6.4.2).
- Windows cross-build and Wine run (x86_64-windows-gnu, MinGW-w64).
- Off-screen GUI tests on the `offscreen` platform: keyboard, generated
  menus, settings round-trip and drop paths. Dialogs are built and driven in
  tests; screenshots are captured off-screen with a bundled DejaVu font.
- Remote write verification for SFTP, explicit-TLS FTPS, implicit-TLS FTPS
  and WebDAV against local test servers (WebDAV over plain HTTP with Basic
  auth; WebDAVS uses the same code over TLS but has no local TLS server).
- Archive read/write for ZIP, 7z, tar (gzip/bzip2/xz/zstd/compress), ISO,
  ar and cpio, including password retention across rebuilds.

## Not verified (builds that need another machine)

- **vcpkg/MSVC Windows build.** The CI Windows job uses MSYS2/MinGW-w64 and
  passes; the vcpkg/MSVC path is written in the README but has never been
  built.
- **NetBSD.** The Unix install rules are portable, but no build has run there
  yet. OpenBSD is verified in CI on OpenBSD 8.0 (configure, build, all tests,
  benchmark and package).
- **Interactive GUI.** There is no display in the verification environment,
  so no person has clicked through the window. Menus, tooltips and layout
  are checked by the `WindowUi` suite, by reading code and by off-screen
  screenshots (`docs/screenshots/`). Some items in `docs/TODO.md` are marked
  "still open" because they need a modal dialog driven headless.

## Not implemented (parity and feature gaps)

- **Haiku-only features are out of scope.** BFS attributes / Tracker
  metadata, saved versions, automatic folder history, working sets and
  icon-lookup device-open avoidance are Haiku-specific and are not planned
  for the Qt port.
- **Archive writers for ARJ, CAB, LHA and RAR5.** libarchive can read them
  but has no writers; Listista writes archives only through libarchive, so
  creation is refused with a clear message rather than producing a
  mislabelled archive. Split sets (`.z01`...`.zip`, `.001`...) are
  intentionally read-only so the parts are never flattened.
- **SMB against a real server.** The write code (mkdir, rename, delete,
  upload) exists and mirrors the FTP/SFTP path, but `libsmbclient` is
  optional and no SMB server or credentials exist in the build environment,
  so it has never been run.
- **OpenBSD, NetBSD, macOS and Windows extended attributes.** xattrs are
  preserved on Linux and FreeBSD (`user.*` namespace). OpenBSD has no
  user-attribute API the copy can use and reports that once per job. macOS
  keeps attributes in the system namespace and Windows has none, so copies
  there preserve modes and timestamps only.
- **Per-panel shell is a command field, not a terminal.** Full-screen
  terminal programs are not supported because there is no pseudo-terminal.
- **Preferences dialog edits one key per command.** A command with two
  built-in keys (Up, Redo) replaces both with the single typed key, and no
  warning is given when a key is assigned to a second command in the same
  pass.
- **macOS packaging** ships a `.tar.gz` containing `Listista.app`; no `.dmg`
  is produced.
- **Windows packaging** ships `bin/listista.exe`, `listista.ico`, LICENSE and
  README, but not the Qt runtime. A Windows user needs Qt installed or a
  `windeployqt` step that is not yet in the build.
- **The shell-style merged trash view** is not built: Windows reads the
  current user's `$Recycle.Bin/<sid>` folders on every drive directly (items
  show stored `$R…` names, `$I…` records are hidden, other users' bins are not
  enumerated), and macOS Places Trash opens `~/.Trash` while per-volume
  `.Trashes/<uid>` bins are covered by Empty trash and Restore.

## Closed since the last roadmap update

- **OpenBSD build verified (2 January 2027).** The CI workflow now boots an
  OpenBSD 8.0 virtual machine, installs Qt 6, libarchive, libcurl and Python
  from packages, configures, builds, runs all 79 test programs, records the
  listing benchmark and produces the `listista-openbsd` `.tar.gz` artifact.
  OpenBSD uses the freedesktop trash on every volume and watches files through
  Qt's kqueue backend, including file vnode watches for writes in place. The
  xattr support note is now selected at compile time, so Linux and FreeBSD no
  longer add it while OpenBSD does.

- **Native Windows and macOS trash (1 January 2027).** Windows Empty trash,
  Places Trash, listing and Restore now use the real `$Recycle.Bin/<sid>` on
  every drive; macOS Empty trash, listing and Restore cover `~/.Trash` plus
  every mounted volume's `.Trashes/<uid>` and clean each entry's sidecar
  record. `FileOps::macTrashBasesForVolumes`,
  `FileOps::recycleBinBasesForVolumes` and `FileOps::emptyTrashBasesFor`
  expose the multi-bin rules so Linux tests drive fake layouts, and CI covers
  the native paths. Covered by `TestFileOps::emptyTrashEmptiesFakeMacVolumeBins`,
  `TestFileOps::emptyTrashEmptiesFakeRecycleBins`,
  `TestFileOps::nativeTrashListingAndRestoreUseRealLocations`,
  `TestFileOps::emptyTrashEmptiesNativeTrash` and
  `TestPreviewWindow::emptyingTheNativeTrashThroughTheCommand`.

- **Empty trash covers per-volume trashes (1 January 2027).** On Linux and
  FreeBSD `file.emptyTrash` and `FileOps::emptyTrash` visited only the home
  trash, so items in `/dev/shm/.Trash-<uid>` or another volume's trash stayed
  behind while the command reported the trash empty. They now visit every
  trash base for the user, remove each entry's record from the right base,
  and resolve a raw name's volume-relative record before the recovery bin so
  Undo restores it to the volume folder. Covered by
  `TestFileOps::emptyTrashEmptiesVolumeTrashBases` and
  `TestPreviewWindow::emptyingTheTrashEmptiesVolumeTrash`.
- **WebDAV and WebDAVS (1 January 2027).** `webdav://` and `webdavs://` are
  accepted by the Connect dialog and `RemoteUri`, backed by `CurlBackend`:
  PROPFIND listing with metadata and hidden filtering, GET/head, PUT without
  overwrite unless requested, MKCOL, MOVE without overwrite, DELETE and
  recursive delete. Covered by `tests/test_webdav.cpp` against the new local
  `tests/webdav_test_server.py` (HTTP + Basic auth).

- **Native trash and per-volume trash** (2027-01-01): Delete uses
  `IFileOperation` with the Recycle Bin on Windows and
  `NSFileManager trashItemAtURL:` on macOS; Linux and FreeBSD keep the home
  trash and use `$topdir/.Trash/$uid` or `$topdir/.Trash-$uid` for items on
  another volume, with relative `Path=` records. Restore finds the entry by
  its recorded base, keeps exact bytes, and puts a duplicate under the next
  free name instead of overwriting. Platform-specific tests skip where the
  API is not used.

- **Find results list and name patterns** (2027-01-01): the Find results dialog
  is a sortable, multi-select table (Name, Folder, Size, Modified) with Open,
  Show in folder, Copy path and Send to Shelf. The name field supports plain
  text, glob and regular-expression matching on local and VFS searches, with
  an invalid expression reported before the scan. Covered by
  `tests/test_searchscan.cpp` and
  `TestWindowUi::findResultsListIsSortableMultiSelectAndSendsToShelf`.
- **Recursive folder sizes and disk usage** (2026-12-30): folder rows in the
  main Size column show their recursive total, counted on the background
  worker with token cancellation and hidden files included. The Size sort
  uses the recursive total and re-sorts once the sizes arrive. Preferences
  has a folder-sizes checkbox (`view/folderSizes`, on by default), and the
  pass stops after 1000 folders or 200000 entries per listing so a huge
  folder stays quick. **Tools > Disk usage…** shows the recursive size of
  each subfolder and the largest items in a tree. Covered by
  `tests/test_foldersizes.cpp`, `tests/test_diskusage.cpp` and
  `TestWindowUi::preferencesDialogTurnsFolderSizesOffAndOn`.
- **Miller columns are readable** (2026-12-31): a Miller column was 200-260
  px wide while the details layout reserves 226 px for the icon gutter, size
  and date, so the name had almost no room and elided to `A...e`. Columns are
  now 320-400 px wide and names show in full.
- **Name sorting matches the field** (2026-12-07): the name column compares a
  run of digits as a number, so `file2` sorts before `file10`. The comparison
  is a total order with a fast path for names without digits; sorting 20,000
  names costs ~12 ms with digits and ~34 ms without, against ~10 ms and
  ~24 ms for the plain case-insensitive compare (see `docs/COMPETITION.md`).
  Covered by `tests/test_namesort.cpp`.

- **Newline-safe drag payload** (2026-12-07): the private `x-lister-items`
  payload escaped nothing, so a dragged file named `notes\nd|file:///etc`
  became two items and the second was taken at face value. Backslash, newline
  and carriage return are now escaped and unescaped in one place
  (`src/dragpayload.h`) used by the lister, the Shelf and the drop handler;
  old payloads parse unchanged. Covered by `tests/test_dragpayload.cpp`.

- **Thumbnail paint cost** (2026-12-07): deciding whether a row is a picture
  was a `QMimeDatabase` and a header read per row *per repaint*. It is now
  cached per file version with a shared database — 620 ms to 108 ms for 1,000
  rows over five repaints in a micro-benchmark. An arriving remote thumbnail
  also repaints its row through an on-demand URI index instead of walking the
  listing. The listing is also sorted and filtered once per load instead of
  twice.

- **Shelf drop path test seam** (2026-12-05): `Shelf::addFromMimeData(Store &,
  const QMimeData *)` encapsulates parse + dedup + add and returns the number
  added, so the drop path can be exercised without a real drag. Covered by
  `tests/test_shelf.cpp::addFromMimeDataAddsAndSkipsDuplicates`. The rest of
  the drop handling (refresh, dock visibility, status message) stays in
  `MainWindow::eventFilter` and is unchanged.

- **Multi-tab session restore** (2026-12-05): each tab now persists and
  restores its folder, active side, filter text, selection and scroll
  position for both panels. Filter is applied synchronously; selection and
  scroll are restored once the folder has loaded. Covered by
  `tests/test_sessionstore.cpp::perPanelStateRoundTrip` (data layer) and the
  existing `tests/test_windowui` session tests (window wiring).

- **Interoperable checksum manifests** (2026-12-05): the planned "additional
  interoperable checksum format" from Listi's integrity roadmap. `Create
  checksum file…` writes a CRC-32 SFV manifest or a GNU-format SHA-256
  manifest for the selected local regular files; `Verify checksum file…` checks
  a selected `.sfv`/`.sha256` manifest in its own folder. Both SFV and
  GNU/BSD SHA-256 lines are parsed, an absolute or traversal name is refused
  instead of followed, and verification never writes or repairs anything.
  `ChecksumManifest` is widget-free and covered by
  `tests/test_checksummanifest.cpp`, including known CRC-32 vectors, an
  SFV/SHA-256 round trip, tampering, missing entries, hostile names and
  cancellation.

- **Destination-filesystem preflight** (2026-12-05): the planned transfer
  compatibility check. `Check destination…` asks which filesystem the
  destination is (FAT32, exFAT, NTFS, ext4, HFS+ or APFS; never guessed) and
  reports per file whether the job would be rejected (size beyond the 4 GiB-1
  FAT32 limit, name or path length, forbidden characters, reserved device
  names, trailing dot/space, case-insensitive sibling collisions) or silently
  lose metadata (POSIX owner/permissions, coarser timestamps). Hard errors
  and warnings are distinguished. `Destination` is widget-free and covered
  by `tests/test_destinationrules.cpp`.

- **Global dry run for transfers** (2026-12-05): the planned dry run.
  `Dry run transfer…` asks the declared destination filesystem and the
  conflict policy, then runs the same `FileOps::copyUrisResult` planning and
  conflict code path as a real job with `Progress::planned` set, so nothing is
  created, overwritten, removed or journaled. It reports what would be
  created, overwritten, kept as new copies, skipped or rejected.
  `tests/test_transferpreflight.cpp` checksums a fixture tree before and after
  the dry run (byte-for-byte unchanged), then performs the real job and
  checks that the created names and actions match the reported plan.

- **`ConflictAbort` reused `ConflictKeepBothAll`'s number** (2026-12-05): the
  `ConflictKeep = ConflictKeepBoth` alias was followed by an uninitialised
  `ConflictAbort`, which C++ numbers as alias + 1, so "keep both" (5) also
  matched Abort (5) and aborted the job. `ConflictAbort` is now explicitly
  6; `tests/test_transferpreflight.cpp` exercises keep-both through the real
  copy path.

- **Refuse a folder copied into itself** (2026-12-05): ported from upstream
  `product/5684-through-6092` commit `8135827` (upstream's default
  `haiku-native` has no source changes since `v0.38.2-1`). A dry run now names
  the refused item instead of returning an unexplained empty plan, and the real
  job still refuses the batch before writing. A recursive copy also checks
  containment itself, so a script or a copy reached outside the transfer
  planning path cannot walk the children it is creating. Sibling names that
  merely share a prefix (`one` and `one-extra`) are not treated as nested;
  Windows path comparison is case-insensitive. Covered by
  `tests/test_transferpreflight.cpp` (copy, move, direct recursion, sibling
  prefix).

## Known blockers and environment limits

- `libsmbclient` is not available in conda-forge and root was not available
  to install it, so SMB cannot be tested here.
- `gtk-update-icon-cache` and `update-desktop-database` are not installed in
  the container; the package's postinst guards them with `command -v`, so
  the installed icon cache is not refreshed automatically.
- macOS CI uses Qt 6.9.0 while the documented minimum is 6.4.2; the
  minimum-version build is only exercised on Linux.
- Wayland needs a Qt built with the wayland platform plugin, or
  `QT_QPA_PLATFORM=xcb` under XWayland.

## Near-term (next slices)

These are candidates, not a committed schedule. Each is small enough to be a
vertical slice with a test.

1. Run the Windows and macOS CI jobs and fix whatever fails; record the
   results here. This is the single biggest honesty gap today.
2. Add a `windeployqt` step to the Windows packaging so the zip is
   self-contained, or document the Qt runtime requirement prominently.
3. Produce and verify a macOS `.dmg` (or decide to stay with `.tar.gz`).
4. Run SMB against a real server or a local Samba container and record the
   result; drop the code if it cannot be verified.
5. Add a test seam for the Shelf drop path. *(Done 2026-12-05.)*
6. Drive the conflict dialog and tab restore under a real display (or a
   virtual framebuffer with fonts) and close those two open TODO items.
7. Decide on freedesktop trash for macOS/Windows.

## Non-goals

- Haiku native application (Listi is the native Haiku application; Listista
  does not target Haiku).
- BFS attributes / Tracker metadata.
- Replacing Listi's BeAPI UI; Listista reimplements the interaction with
  Qt widgets.
- Sharing Listi's settings file format; Listista uses INI.
- Shipping a pseudo-terminal in the per-panel shell.

## How to read status claims

- "Verified" means built and exercised on the named platform with the named
  Qt version, including tests where applicable.
- "Cross-compiled" means the sources and tests compile for the target on a
  Linux machine; it says nothing about runtime behaviour.
- "Code present" means the implementation exists but has not been run.
- Nothing here claims a feature works on a platform it has not been run on.
