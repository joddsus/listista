# Listista and Listi

Listi on Haiku is the original project and keeps that identity. A Listista is
a fan of Listi. This fan-made, independently developed, multi-platform Qt
adaptation is more inspired by Listi than a clone of it: it writes its own code
and makes its own technical and product choices while striving to do the same
things Listi does, and keeps a clearly recognisable workflow. Listista has its
own version numbers and release cadence and nothing to do with Listi's
development.

The project began as **listilin**, a port of Listi to Linux; when it became a
multi-platform Qt adaptation it took the name **Listista**.

Listista for Linux, Listista for FreeBSD, Listista for OpenBSD, Listista for
Windows and Listista for macOS are editions of the same product. Every edition is a proud member of the
Listi fan club.

## Pinned reference

- Repository: `kambuziarendal/listi`
- Branch: `work/format-review-20261118` (release tag `v0.32.1`)
- Version: `0.32.1`
- Commit: `d383d23cf37701a9156fe00d711a24002f19f481`

Listi is Copyright (c) 2026 Kambuzi EDB and is MIT licensed.

This pin records the Listi version used for the current parity review. It is a
reference, not a promise that Listista waits for Listi releases.

0.31.1 renamed the four workspaces to Einn, Askr, Tvískipt and Smiðja without
adding file-management behaviour; Listista keeps the old workspace command ids
as keymap migration aliases and reads the old single-panel setting as a
fallback.

0.32.0/0.32.1 is a large feature and stability round on top of that: Miller
columns as a selectable pane view (default in Einn), a session Shelf for
collecting entries, clipboard text and images saved to files, configurable
workspace tools and named layouts, individual job reports with waiting and
completed jobs in Operations, unreadable preferences preserved instead of being
overwritten by defaults, archive writers for ar, ARJ, Cabinet, LHA, ISO and
RAR5 in addition to ZIP/7z/tar, compressed TAR (Unix compress), clipboard
image drops with conversion, and rechecked committed local move destinations
before source removal. Listista has not ported these yet; the parity matrix
marks them as gaps.

The default `haiku-native` branch still describes 0.2.0. Compare against the
working branch/tag, not the default branch.

## Latest upstream check (2026-12-08)

- Repository: `kambuziarendal/listi`
- Branches checked: `test/integrated-2026-12-07` (test package 0.38.2-6466),
  `product/5684-through-6398`, `candidate/replace-with-backup-6398` and
  `candidate/small-file-copy-6398`.
- New since the 2026-11-25 check: a December 6 delivery order (recently
  modified, filename search as you type, linked panels) and the workflows built
  on it — saved and reloadable bulk-rename recipes, opt-in regular expressions
  in bulk rename, pasting a column of proposed names into the rename preview,
  verified UTF-16 text conversion, permission and modification-time comparison
  with tolerances in folder compare, case-collision warnings, saved compare
  profiles, linked panel roots, a bounded panel refresh during a local copy,
  lighter per-file copy bookkeeping, and explicit local replacement with a
  separately verified backup.
- Qt status (2026-12-08): **Recently modified** is implemented, with the same
  scope upstream chose for its first item — regular files under Home, the last
  seven days by default, newest first, open in place, reveal in the panel, and
  an honest report when the scan was bounded. It lives in `src/recentfiles.cpp`
  and `tests/test_recentfiles.cpp`, reachable from Go, the Places sidebar and
  `Ctrl+Shift+O`. Filename search as you type, linked panel roots, rename
  recipes/regular expressions/pasted name columns, UTF-16 conversion and
  replace-with-backup remain candidates; the two copy-performance candidates
  are Haiku bookkeeping and have no Qt counterpart yet.

## Earlier upstream check (2026-11-25)

- Repository: `kambuziarendal/listi`
- Branch checked: `release/alpha-0.38.0-22`
- Commit: `6195186d4b1c57ff8460fd3971372fd3e645e841`
- Date: 2026-11-25 02:00 +0100
- Newer than the pinned 0.32.1 reference: Flat View, saved versions / automatic
  folder history, working sets, per-panel CLI, recent folders, sidebars, Keep
  both conflict handling, select by pattern, SSH key suggestions/passphrase
  prompts, settings geometry, saved Shelf collections, attribute/timestamp
  preservation, FAT/NTFS copy compatibility and many reliability hardening
  changes.
- Qt status: saved Shelf collections, Keep both conflict handling and Select by
  pattern are now implemented. Haiku-specific BFS attributes, saved versions,
  automatic folder history and working sets remain outside the current Qt scope
  or are documented as not applicable. Flat View, recent folders and a per-panel
  shell are now implemented; SSH key handling is a candidate for a later slice.
- Re-check later on 2026-11-25: `release/alpha-0.38.0-22` remains
  `6195186d4b1c57ff8460fd3971372fd3e645e841` (tag `v0.38.0-23`). `haiku-native`
  advanced to `a38b552ccf07c5cce45ba52488fd3f3a8c98ce09` by merging that same
  release, so there are no new user-facing functions or security changes to
  port. The latest delta is documentation, screenshots and test fixtures.

## Platform status

1. Linux, Qt 6: implemented and verified (Ubuntu 24.04 amd64, Qt 6.4.2). The
   `.deb` and the `.tar.gz` install `bin/listista`, the desktop entry and
   every hicolor and pixmap icon the entry names.
2. FreeBSD, Qt 6: verified. `.github/workflows/build.yml` runs a FreeBSD 14.5
   virtual machine, installs Qt 6, libarchive and libcurl from packages,
   configures, builds, runs every CTest program and produces the `.tar.gz`.
   User-defined extended attributes are preserved on a copy or move there
   (`src/fileops.cpp` uses the FreeBSD `extattr_*` API). `test_fileops` writes
   an attribute and reads it back from the copy; the FreeBSD job shows that
   case passing, and it asks to be skipped only on a filesystem that stores no
   user attributes. The VM runs as
   root, so two settings-safety cases ask to be skipped there: root writes a
   mode-000 file anyway, and the Linux job covers those refusals as an ordinary
   user.
3. OpenBSD, Qt 6: verified. `.github/workflows/build.yml` runs an OpenBSD 8.0
   virtual machine, installs Qt 6, libarchive, libcurl and Python from
   packages, configures, builds, runs every CTest program and produces the
   `.tar.gz`. OpenBSD uses the freedesktop trash, including per-volume
   trashes, and Qt's kqueue watcher with file vnode watches for in-place
   writes. It has no user-attribute API the copy uses, so a copy there reports
   once per job that extended attributes are not copied instead of losing them
   silently.
4. NetBSD, Qt 6: portable source, no build run. It has no user-attribute API
   the copy uses, so a copy there reports once per job that extended
   attributes are not copied instead of losing them silently.
5. macOS, Qt 6: verified in CI on macOS with Qt 6.9.0. The CMake project
   builds a `Listista.app` bundle with `Info.plist`, `Listista.icns`, LICENSE
   and README; configure, build, all tests and the package pass there.
6. Windows, Qt 6 (MinGW-w64): cross-built for x86_64-windows-gnu and started
   under Wine, where it keeps running and creates a top-level `Listista`
   window. The `.zip` carries `bin/listista.exe` (with its icon resource),
   `listista.ico`, LICENSE and README. The Windows CI job runs configure,
   build, all tests and the package on MSYS2/MinGW-w64.
7. Haiku: not a Listista target. Listi is the native Haiku application.

The shared product name does not imply that every platform edition is equally
mature. State what has actually been built and checked.

## Building against the minimum Qt version

The minimum supported Qt is 6.4. Ubuntu 24.04 (noble) ships Qt 6.4.2, which is
the version the package is built and checked against. `tools/build-qt64.sh`
makes that build reproducible on a machine without root: it downloads the
pinned noble packages, unpacks them into `~/qt64`, fixes the relocated paths,
and then configures, builds and tests `build-qt64/`.

    tools/build-qt64.sh

The first run downloads about 13 MB into `~/.cache/listista-qt64` and checks
every archive against a pinned SHA-256. Later runs reuse the cache after
re-checking it, and a corrupt archive is downloaded again. `--refresh`
re-unpacks the prefix, `--setup-only` stops after unpacking, `--no-tests` skips
the unit tests, and `--help` lists the options. `QT64_PREFIX` changes the
prefix, `QT64_CACHE` the cache, `QT64_BASE_URL` the archive mirror (the
checksums still apply), `QT64_EXTRA_PREFIX` the extra prefix for
libcurl/libarchive and `QT64_JOBS` the default job count. The script unpacks
exactly the pinned package list, so a stray `.deb` in the cache is ignored.

The packages are pinned to `6.4.2+dfsg-21.1build5`:

- Qt runtime: `libqt6core6t64`, `libqt6gui6t64`, `libqt6widgets6t64`,
  `libqt6network6t64`, `libqt6concurrent6t64`, `libqt6dbus6t64`,
  `libqt6test6t64`, `libqt6sql6t64`, `libqt6xml6t64`, `libqt6opengl6t64`,
  `libqt6openglwidgets6t64`, `libqt6printsupport6t64`
- Qt development files and tools: `qt6-base-dev`, `qt6-base-dev-tools`,
  `qt6-qpa-plugins`, `qmake6`, `qmake6-bin`
- Runtime support: `libb2-1`, `libglvnd0`, `libmd4c0`, `libopengl0`

`dpkg-deb -x` unpacks each archive under `~/qt64`, but the Qt CMake files
contain absolute `/usr/...` paths. The script rewrites `/usr/` to
`~/qt64/usr/` in the CMake, pkg-config and mkspecs files. The CMake prefix is
therefore **`$HOME/qt64/usr`**, not `$HOME/qt64`:

    cmake -S . -B build-qt64 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH="$HOME/qt64/usr" -DLISTISTA_BUILD_TESTS=ON
    cmake --build build-qt64

The script reads the generated `build-qt64/CMakeCache.txt` and stops with an
explanation if CMake resolved `Qt6Core` from somewhere other than the private
prefix, for example because an old `build-qt64/` was configured against a
system Qt.

When libcurl and libarchive are not installed system-wide but live in `~/qt6`
(as in the Freebuff cloud workspace), append that prefix:
`-DCMAKE_PREFIX_PATH="$HOME/qt64/usr;$HOME/qt6"`. The script does this
automatically when `~/qt6/lib/libcurl.so` exists. CMake separates list entries
with `;`, not `:`; with a colon only the first prefix is searched, so OpenGL,
libcurl and libarchive from `~/qt6` go missing.

The tests and the application must load the relocated Qt libraries first:

    export LD_LIBRARY_PATH="$HOME/qt64/usr/lib/x86_64-linux-gnu:$HOME/qt6/lib:$LD_LIBRARY_PATH"
    ./build-qt64/tests/test_vfsuri
    ./build-qt64/tests/test_foldercompare
    ./build-qt64/tests/test_archive
    ./build-qt64/tests/test_renamebatch

    QT_QPA_PLATFORM=offscreen \
    QT_PLUGIN_PATH="$HOME/qt64/usr/lib/x86_64-linux-gnu/qt6/plugins" \
        ./build-qt64/listista --path /tmp --screenshot /tmp/listista-qt64.png

The `$HOME/qt6/lib` entry in `LD_LIBRARY_PATH` supplies libcurl and libarchive
in the Freebuff cloud workspace; drop it when those libraries are installed
system-wide (the loader ignores directories that do not exist).

`cmake` and `ninja` must be on `PATH`. In the Freebuff cloud workspace they
live in `~/pypkg/bin` and the pip `cmake` wrapper needs `PYTHONPATH=~/pypkg`;
the script adds both when `cmake` is not already on `PATH`.

## Development principles

- **Listi is the reference.** Port what a person can do and see, not the BeAPI
  class layout. Listi's source is the starting point; Qt idioms are the
  implementation.
- **Listista is independent.** It may make technical and product choices that
  differ from Listi. Record the reason for a divergence and keep the shared
  workflow recognisable.
- **No waiting for a release.** Listista may implement an item from Listi's
  roadmap before the Haiku edition does. If Listi later chooses another design,
  document the difference rather than silently following either side.
- **No copied UI code.** Both projects are MIT, but BeAPI views, messages and
  layout code do not translate. Reimplement the interaction with Qt widgets.
- **Preserve attribution.** Keep Listi's MIT notice and credit, and keep
  Listista's own copyright and license notices intact.
- **Platform code stays at the edge.** URI parsing, entries, sorting, filters,
  job descriptions and conflict policy should not depend on Qt widgets.
- **Safety beats parity.** If Listi verifies a move by reading the destination
  back before deleting the source, Listista must not skip that check just to
  ship the menu item earlier.
- **Mark the gaps.** A menu entry that does nothing is worse than a missing one.
  Disable it, label it, or leave it out until the behaviour exists.

## Reviewing the reference

There is no background synchronisation. On request:

1. Fetch the current Listi working branch.
2. Update the pin and the matrix below.
3. Choose the next slice using Listista's roadmap and priorities.
4. Adapt it as a vertical slice: model/operation first, then the Qt UI.
5. Build and check the slice.
6. Note what is still missing.

A Listi release is a reason to review the reference and choose the next slice,
not a reason to rewrite Listista. Listista's release notes describe its own
changes, not Listi's.

## Parity matrix

Status: **yes** = behaviour exists, **partial** = some paths work, **no** = not
adapted yet.

| Area | Listi 0.31.1 | Listista | Next step |
|---|---|---|---|
| Two panels, source/destination roles | yes | yes | Keep |
| Editable paths, back/forward, refresh | yes | yes | Keep; Back and Forward also return to the same file, selection and Miller column stack (`tests/test_navigationhistory.cpp`) |
| Back/forward restore the cursor and selection; Up selects the folder just left | yes | yes (all five views, per panel) | `Panel` history entries store the current name, selected names and open Miller URIs; restoration waits for the real folder load and uses `NoUpdate`/`EnsureVisible` so a multi-selection survives. `Panel::goUp()` selects the child, and Miller columns rebuild the remembered column path and focus its rightmost column. Covered by `tests/test_navigationhistory.cpp` |
| Go to root, desktop and trash | yes | yes (`lister.root`, `lister.desktop`, `lister.trash`; Home and Parent existed; Disks maps to the Places volume list) | `GoLocations` resolves each target on demand and refuses a missing desktop or trash without creating it; `MainWindow::goToTarget()` moves only the active panel, focuses its list and does not reload or add history when the panel is already there. Covered by `tests/test_golocations.cpp` |
| Extraction goes to a new “... extracted” folder | yes (no silent merge) | yes (`file.extract`, “Extract to new folder”) | The archive's members are extracted into a fresh `<archive name> extracted` folder chosen by `uniqueChildFolder()`, so a second extraction gets `... (2)` instead of merging; a selection without an archive or a non-local destination is refused before anything is created. Covered by `tests/test_archiveextract.cpp` |
| Places, saved locations | yes | yes | Bookmarks add/remove/rename; volumes and home |
| Same folder in other panel | yes | yes (Windows menu and palette; the active panel keeps focus, and Flat View and Miller columns open the folder being read) | `panel.sameFolder` gives the active panel's URI to the other panel through `Panel::setUri()`, refusing a hidden other panel or one already showing that folder. Covered by `tests/test_samefolder.cpp` |

| Split listing summary (total, folders, files, symlinks, unreadable) | yes | yes (both panels, all five views, Flat View and Miller columns; hidden files and name filter honoured) | `DirModel::visibleCounts()` classifies the same visible rows the view paints; `Entry` carries backend-reported `isSymLink`/`unreadable`, local scans use `QDir::System` so stat-failing entries are shown, and `format.h` owns the count labels. Covered by `tests/test_statuscounts.cpp` |
| Workspaces (Einn/Askr/Tvískipt/Smiðja) | yes | yes | Four named layouts over panels, folder tree and Places; Tvískipt keeps tall panels, Smiðja adds previews |
| Workspace settings compatibility | yes | yes | Numeric and ASCII workspace ids, the legacy `ui/singlePanel` flag, and old `view.*` key bindings all load |
| Live local folder refresh (file monitoring) | yes | yes | `FolderWatcher` watches the open local folder and coalesces a burst of changes into one reload; remote and archive locations still refresh on navigation or refresh |
| Folder tree | yes | yes | Optional folder tree dock (view.toggleFolderTree) |
| Details/icons/large icons/thumbnails | yes | all five modes | Details, a 32 px Icon grid, a 64 px Large-icons grid and a 128 px Thumbnails grid (real previews for local files and, in the background, for archive and remote images), plus Miller columns. The two icon grids never decode pictures. Cell geometry lives in `ListerGrid`; covered by `tests/test_listergrid.cpp` and `tests/test_listerrender.cpp` |
| Remember a folder's view | yes | yes (any of Details, Icons, Large icons, Thumbnails or Miller per folder, forget to return to the default) | `FolderViews` stores `view/mode/<uri>` records and one `view/mode/default`; `view.rememberView`/`view.forgetView` drive it, `setUri()` applies a record on navigation, and the old `ui/iconView`/`view/iconView/<uri>` flags are migrated on read. Covered by `tests/test_folderviews.cpp` |
| Sort by name, size, modified or type, either direction | yes | yes (both panels, all five views, from the View menu or palette; last choice restored at startup; type groups by the case-folded last suffix with folders first and suffixless names before the rest) | `DirModel` sorts; `SortState` persists `view/sortColumn` and `view/sortOrder`, tolerates hand-written names and validates the column; `Panel` restores the selection and current file across a sort and shows the order in its status line; Miller columns pass the sort to every column model. Covered by `tests/test_sortstate.cpp`, `tests/test_sorting.cpp` and `tests/test_sortcommands.cpp` |
| Selection summary (folder/link counts, unknown sizes) |
| Select files of same type (extension, compound suffixes) | yes | yes (case-insensitive extension; folders and links excluded; `.tar.gz` is one type and `.gz` another) | `TypeSelection::suffixOf()` recognises the compressed-TAR family before the last dot and treats a leading dot as a hidden name; `isOrdinaryFile()` excludes folders, symlinks and unreadable rows. The command reads the visible rows through `DirModel::entriesForRows()`, so a filtered listing cannot select hidden entries, and refusals only show a message. Covered by `tests/test_typeselection.cpp` |
 yes | yes (active panel, all five views, Flat View and Miller columns; folder contents and link targets are never counted) | `SelectionSummary` classifies the selected entries with the same rule as `DirModel::visibleCounts()`, adds bytes only for regular files whose backend reported a size, and names rows whose size is unavailable instead of treating them as zero. `Panel::selectedEntries()` returns the flat selection or Miller's deepest selected column. Covered by `tests/test_selectionsummary.cpp` |
| All / None / Invert selection | yes | yes (active panel's visible list, including the rightmost Miller column; filtered and hidden entries excluded) | `selection.all`, `selection.none` and `selection.invert` use `SelectionState` and `Panel::visibleList*`; Ctrl+A is routed by the focused lister so text fields keep their own select-all. Covered by `tests/test_selectionstate.cpp` and `tests/test_selectioncommands.cpp` |
| Image preview | yes | yes | Keep |
| Name filter | yes | yes | Keep |
| Copy/move/mkdir/rename/trash | yes | yes | Keep |
| Operation queue, pause/resume | yes | yes | Pause/resume wired in OperationDialog; conflict policy landed together |
| Conflict policy (Replace/Skip/All/Abort) | yes | yes | Replace/Skip/Replace All/Skip All/Abort dialog in copy/move |
| Transactional copy, read-back before source removal | yes | yes | Size verification before source removal in moves; SHA-256 read-back verification for copied files |
| Trash restore | yes | yes | FileOps::restoreFromTrash + emptyTrash command |
| Duplicate, symbolic link, hard link | yes | yes | `file.duplicate`, `file.symlink` and `file.hardlink` commands; `FileOps::createSymbolicLink`/`createHardLink` refuse occupied names and report failures, hard links are local regular files only; covered by `tests/test_core_regressions.cpp` |
| Properties, permissions, BFS attributes | yes | yes for local files (multi-selection and recursive chmod); BFS attributes Haiku-only | Qt permissions editor handles the whole selection, shows mixed bits as partially checked, and can apply changes recursively (`PropertiesBatch`) |
| Open with | yes | yes | file.openWith application chooser |
| Clipboard copy/cut/paste | yes | yes | Keep |
| Drag and drop | yes | yes | Internal and external drops handled |
| Archives: browse/read | yes | yes | Keep |
| Archives: write/edit, passwords, multipart | yes | partial (rebuild write, encrypted ZIP creation and password retention, split sets read-only, unsupported ARJ/CAB/LHA/RAR5 writers rejected clearly) | Split `.z01/.zip` and `.001` sets are joined for browsing and extraction; editing them in place is refused instead of silently flattening the set. ARJ/CAB/LHA/RAR5 can be browsed and extracted, but libarchive cannot write them, so creation now fails with a clear message instead of producing a mislabelled archive |
| Archive extraction jobs | yes | yes | runTransfer progress + conflict policy; moving archive/remote entries to a local folder removes the original only after the copy matches the listed size/digest or a read-back hash, and Undo uploads it back with verification. Moving between two archives or servers stages each entry locally, verifies it against its source listing, uploads it with a read-back check and only then removes the original; Undo moves it back the same way (`tests/test_remotemove.cpp`) |
| SMB/SFTP/FTP/FTPS connection UI | yes | yes | tools.connect dialog (credentials in URI/memory) |
| Remote write | partial | partial (all schemes implemented; SFTP verified end-to-end locally and supports explicit private keys, key passphrases and known_hosts verification; explicit-TLS FTPS (ftpes://) and implicit-TLS FTPS (ftps://) verified end-to-end against a local pyftpdlib server; SMB untested) | Remote connection inputs are validated by RemoteUri before a URI is built; `SshAuth` validates key files; test real SMB servers |
| Recursive search | yes | yes | findFiles with name/ext/size/date filters, in local folders and through the VFS for archives and remote folders; the name field takes plain text, glob (whole name) or regular expression (any part), all case-insensitive, with an invalid pattern reported before the scan; results are a sortable multi-select table with Open, Show in folder, Copy path and Send to Shelf, using worker-collected sizes and dates, missing values sorted last and remote passwords redacted (content search is local-only and plain-text only) |
| Folder compare | yes | yes | Recursive topmost-only compare with size checks and optional SHA-256; optional extension filter in the compare dialog |
| Command palette, shortcut sheet | no | yes | Keep as a Listista convenience |
| Rebindable keys | partial | yes | Keep; default to Listi's actions |
| Config | BMessage | INI | Keep; do not share the file format. Existing `Lister` settings are migrated to the `Listista` path on first launch |
| Packaging | HPKG | CMake install + DEB/TGZ | `cmake --build build --target package` |
| Miller columns pane view | yes (default in Einn) | yes (panel view mode) | `MillerColumns::Navigator` models the column stack; `MillerColumnsView` is embedded in the panel's stacked body, replacing the flat lister while keeping the path bar, filter and status line. Choose it with `view.millerColumns`; it is one of the five modes a folder can remember |
| Session Shelf (collect entries) | yes | yes (store, dock, context-menu send, drag-and-drop, navigation, delete, and whole-Shelf copy/move through the operation queue) | `file.collectToShelf`, `view.showShelf` and `view.clearShelf` operate on a session Shelf store covered by tests/test_shelf.cpp; the file context menu has **Send to Shelf**, the Shelf accepts Listista and external URL drops via `Shelf::entriesFromMimeData`, Delete removes one, and double-click navigates to it. `shelf.copyToFolder` and `shelf.moveToFolder` send the whole Shelf through the operation queue |
| Clipboard text/image to file | yes | yes | `file.clipboardToFile` saves clipboard text or images to the active local folder with a non-clobbering name; ClipboardToFile module covered by tests/test_clipboardtofile.cpp |
| Named workspace layouts/tools | yes | yes (four named layouts, saved layouts, configurable external tools with editor dialog and menu rebuild) | `view.saveLayout` and `view.applyLayout` store named layouts (panel count, folder tree, Places, panel URIs) in QSettings; LayoutStore serialisation is covered by tests/test_layoutstore.cpp. `tools.external.*` commands are loaded from the `tools/external` settings list ("name|program|args") and launched with the active panel's folder as working directory |
| Job reports (waiting/completed) | yes | yes (waiting/running/completed/failed/cancelled reports, report dialog, and throttled Operations dock with per-job cancel, clear-finished and double-click to open reports) | JobReport::Store records waiting, running, completed, failed and cancelled jobs; `view.jobReports` lists them and `view.clearJobReports` clears finished ones. The Operations dock updates live but coalesces progress rebuilds to one refresh per 250 ms, and repaints immediately on queue/start/finish; individual waiting/running jobs can be cancelled from the dock, finished reports can be cleared, and double-clicking a row opens the full report dialog. Covered by tests/test_jobreport.cpp |
| Preserve unreadable preferences | yes | yes (migration and writes guarded) | Legacy-to-Listista migration preserves an existing but unreadable settings file; SettingsSafety validates keys/values and writes settings atomically; covered by tests/test_settingsmigration.cpp and tests/test_settingsafety.cpp |
| Archive writers (ar, ARJ, CAB, LHA, ISO, RAR5, compress TAR) | yes | partial (ZIP, 7z, tar with gzip/bzip2/xz/zstd/compress, ISO, ar, cpio) | Writable formats now include `.tar`, `.tar.gz/.bz2/.xz/.zst/.Z`, `.7z`, `.iso`, `.ar` and `.cpio` via libarchive; ARJ, CAB, LHA and RAR5 are readable but cannot be written by libarchive, and attempts to create them are rejected with a clear message. Archive entry paths and split-archive detection are covered by tests/test_archivepaths.cpp |
| Clipboard image drops with conversion | yes | yes (ImageDrop conversion, convert command, and drag-and-drop save as PNG) | ImageDrop detects and converts images (PNG, JPEG, WebP, BMP, GIF, TIFF), covered by tests/test_imagedrop.cpp; a dropped image is saved as PNG in the target folder, and `file.convertImage` converts selected images to a chosen format. Clipboard-to-file still writes PNG only |
| Move destination recheck before source removal | yes | yes (size + identity/device recheck before source removal) | MoveRecheck module snapshots and re-checks the committed destination; covered by tests/test_moverecheck.cpp |
| Icon lookup device-open avoidance | yes | n/a | Haiku-specific performance; no direct Qt equivalent |

## Possible next slices

These are candidates, not a queue dictated by Listi's release schedule. The
operation queue, trash restore, archive jobs and workspaces listed earlier are
already present.

0. **Sorting in every view.** (implemented) The View menu and palette sort both
   panels by name, size or modified, ascending or descending, in all five
   views; the choice is remembered across restarts and the panel's status line
   names it. Covered by `tests/test_sortstate.cpp`, `tests/test_sorting.cpp`
   and `tests/test_sortcommands.cpp`.
0a. **All / None / Invert selection.** (implemented) `selection.all`,
   `selection.none` and `selection.invert` replace the active panel's visible
   selection (Ctrl+A, Ctrl+Shift+A, Ctrl+Shift+I) in all five views, with
   filtered and hidden entries excluded; Miller acts on its rightmost column.
   Toggle, same-type and select-by-pattern now use that same visible column.
   Covered by `tests/test_selectionstate.cpp` and
   `tests/test_selectioncommands.cpp`.
0b. **Navigation cursor restoration.** (implemented) `lister.historyBack`,
   `lister.historyForward` and `lister.parent` now restore the current file and
   selected names after the target folder finishes loading. Up also selects
   the folder just left. Each panel keeps its own history state, and Miller
   columns rebuild their open column path and focus the rightmost column.
   Covered by `tests/test_navigationhistory.cpp`.
0c. **Recursive folder sizes and disk usage.** (implemented) Folder rows in the
   main Size column show their recursive size, counted on the directory worker
   after the listing, sent in batches, cancelled by navigation and sorted by
   Size. Preferences has a `view/folderSizes` checkbox (on by default) and the
   pass stops after 1000 folders or 200000 entries per listing. **Tools >
   Disk usage…** shows a subfolder tree with recursive sizes and the largest
   items. Covered by `tests/test_foldersizes.cpp`, `tests/test_diskusage.cpp`
   and `TestWindowUi::preferencesDialogTurnsFolderSizesOffAndOn`.
1. **Select files of the same type.** (implemented) Context-menu action
   `selection.sameType` selects every file sharing the current file's extension.
1a. **Select by pattern.** (implemented) Context-menu/command-palette action
   `selection.byPattern` selects visible entries matching a wildcard pattern,
   with a live match count before replacing the selection.
1b. **Flat View.** (implemented) `view.flat` scans a local tree recursively and
   lists entries by relative path. The scan lives in `FlatScan` and is covered
   by `tests/test_flatscan.cpp`.
1c. **Recent folders.** (implemented) `go.recent` lists the active panel's
   previous folders from its navigation history, newest first, with duplicate
   and current-folder filtering in `RecentFolders` and `tests/test_recentfolders.cpp`.
1d. **Per-panel shell.** (implemented) `view.toggleShell` shows a dock with one
   command line and transcript per panel. It follows the panel's local folder,
   keeps separate scrollback when the active panel changes, and can be dragged
   out of the window. This is Listi's optional command field, not its detached
   terminal: commands run through the user's shell without a pseudo-terminal, so
   full-screen programs are unsupported. A plain literal `cd` (including quoted
   `cd "my folder"` and `cd ~/Notes`) is tracked here so the panel follows it;
   a `cd` the shell must expand (`cd $HOME`, `cd "$dir"`, `cd *`, `cd ~user`) is
   handed to the shell instead. The parsing and execution live in
   `src/shellsession.*` and are covered by `tests/test_shellsession.cpp`.
2. **Saved search criteria.** (implemented) The Find dialog now saves and
   recalls named filter sets via QSettings.
3. **Mass rename.** (implemented) `file.renameBatch` opens a dialog that
   transforms every selected file's name with find/replace, prefix, suffix,
   optional numbering and extension preservation, with a live preview and
   per-item error reporting. The transformation lives in
   `src/renamebatch.*` and is covered by `tests/test_renamebatch.cpp`, so the
   naming rules are tested without a dialog.
4. **Archive encryption.** (implemented) Compress now prompts for an optional
   password (ZIP AES-256 via libarchive) and cached passwords are reused and
   retained across archive edits/rebuilds.
5. **Remote write verification.** SFTP verified end-to-end against a local
   server (mkdir, put, list, rename, remove, recursive remove). Both
   explicit-TLS FTPS (`ftpes://`, AUTH TLS on a plain FTP connection) and
   implicit-TLS FTPS (`ftps://`, TLS from the first byte) were verified
   end-to-end against a local pyftpdlib server, including uploads and
   downloads over the TLS data channel. SMB remains unverified: this
   environment has neither libsmbclient nor an SMB server/credentials, so no
   real-server SMB test was attempted.
6. **Archive write tests.** `tests/test_archive.cpp` (8 tests) exercises put,
   list, mkdir, rename, remove and password preservation across rebuilds.
7. **Archive editing.** Passwords, multipart sets and editing existing archives
   remain partial; split sets are intentionally read-only.
8. **BFS attributes.** Keep this Haiku-only except for the local permission
   editor already implemented.
9. **Move destination recheck.** (implemented) `FileOps::moveLocalEntry`
   checks destination identity before the source is removed. A same-volume
   move to a new name is one atomic `NoReplace::rename` and copies no bytes, so
   it needs no recheck. A cross-volume move or a merge (destination existed)
   captures a `TreeSnapshot` of the source before the copy, requires every
   source item to have arrived at the destination with the same bytes and
   metadata (`TreeSnapshot::missing`, `metadataDifferences`), and requires the
   source tree to be unchanged (`TreeSnapshot::compare`) before `removeTreeLocal`.
   `RawName::moveEntry` for names that are not valid UTF-8 (files, links and
   folders) hashes the entry's type and exact bytes with
   `detail::treeFingerprint` before the copy, then re-checks the published
   destination and the source before `removeTree`. `MoveRecheck` is a
   standalone stat+digest helper with its own tests; it is not called by
   `FileOps::copyAll` or `copyUris`, and no move route needs it.
10. **Preserve unreadable settings.** (implemented) Legacy-to-Listista
    migration preserves unreadable files and `SettingsSafety` validates keys and
    values and persists settings atomically; covered by tests.
11. **Clipboard to file.** (implemented) `file.clipboardToFile` saves clipboard
    text or images to the active local folder with a suggested, non-clobbering
    name; `ClipboardToFile` module covered by tests.
12. **Miller columns view.** (implemented) `MillerColumnsView` shows folders in
    columns as a panel view chosen with `view.millerColumns`; activating an entry
    drives the active panel so commands operate on it.
13. **Session Shelf.** (implemented) The Shelf store, collect/show/clear commands,
    a dock with navigation and Delete-to-remove, whole-Shelf copy/move through
    the operation queue (`shelf.copyToFolder`, `shelf.moveToFolder`), and
    saved/reloaded named Shelf collections (`shelf.saveCollection`,
    `shelf.loadCollection`) all exist.
14. **Named workspace layouts.** (implemented) Layouts can be saved and applied;
    configurable external tools are ported and editable.
15. **Job reports.** (implemented) Waiting/running/completed/failed/cancelled
    reports are recorded and listed; an Operations dock is ported.
16. **Clipboard image drops.** (implemented) `ImageDrop` converts images between
    supported formats and is tested; drag-and-drop wiring is present.
16a. **SSH keys.** (implemented) The Connect dialog takes a private key
    (`~/.ssh/id_ed25519` and friends are suggested), an optional key
    passphrase and a known_hosts file for SFTP. Paths are persisted; the
    passphrase only lives in memory. `SshAuth` validates the files and
    `src/vfs_curl.cpp` applies them to every SFTP handle, including saved
    session URIs, and host-key checking is enabled once known_hosts is set.
16c. **Live folder refresh.** (implemented) `FolderWatcher` watches the active
    local folder with `QFileSystemWatcher` and debounces bursts into one
    rescan, so files created by another program or an extraction appear
    without pressing refresh. Covered by `tests/test_folderwatcher.cpp`.
16b. **Multi-file and recursive properties.** (implemented) The Properties
    dialog now summarizes a whole selection (counts, total size, common
    folder), shows mixed permission bits as partially checked, and can apply
    the change to everything inside selected folders. `PropertiesBatch`
    performs the summary and the change, including the owner/user alias pair
    Qt uses, and is covered by `tests/test_propertiesbatch.cpp`.
17. **Archive writers.** (partial) libarchive-backed writing now covers ZIP, 7z,
    tar with gzip/bzip2/xz/zstd/compress, ISO, ar and cpio. ARJ/CAB/LHA/RAR5
    are readable through libarchive but have no writer there; creation is now
    rejected with a clear message instead of producing a mislabelled archive.
18. **Path containment for untrusted listings.** (implemented) Remote (FTP,
    FTPS, SFTP, SMB) and archive entry names are validated as single safe
    path components at the listing boundary, and `PathSafety::safeJoin` keeps
    extracted/copied entries inside the destination directory, defeating
    path-traversal and zip-slip style writes. Covered by
    `tests/test_pathsafety.cpp`.
19. **Undo of file operations.** (implemented) `UndoStack` records rename,
    mkdir, trash, copy and move operations, uploads into archives/servers,
    moves out of them and moves between two of them; `edit.undo` (`Ctrl+Z`)
    reverses the last one. Covered by `tests/test_undostack.cpp` and the
    operation-specific tests.
20. **Undo of a permanent delete.** (implemented) A local permanent delete that
    cannot use the freedesktop trash, and `Empty trash`, move their entries into
    a per-session recovery bin (`RecoveryBin`) and journal them as
    `UndoStack::OpType::Delete`; Undo restores them deepest-first after a shape
    check, Redo deletes them again, and `file.emptyRecovery` frees the space for
    good. Every stored entry keeps a record beside it, so `file.recoveryBin`
    ("Deleted files…") can list, restore and individually purge entries deleted
    before a restart, with the same shape checks and refusals; both actions run
    on the task worker like any other file operation. Network deletes (`file.trash` on SFTP/SMB/FTP) are still permanent but no longer recursive from the job: `ConfirmedDelete` captures the approved list, re-checks each path and its folder's child set before a non-recursive `Vfs::remove`, and returns a one-line-per-path receipt also on stop, abort and no answer (`tests/test_confirmeddelete.cpp`, `tests/test_windowui.cpp`). Archive deletes and shredding stay permanent. Covered by
    `tests/test_recoverybin.cpp` and the delete cases in `tests/test_redo.cpp`.
21. **Redo of file operations.** (implemented) `Redo::run` replays an undone
    journal entry with a preflight (sources present, destinations free, names
    unchanged), verified transfers for archives and servers, and no success
    record for a run that stopped part-way; `edit.redo` (`Ctrl+Shift+Z` or
    `Ctrl+Y`) drives it from the Edit menu, palette and shortcut sheet.
    Covered by `tests/test_redo.cpp` and `tests/test_undostack.cpp`.
22. **Views and their sizes.** (implemented) `FolderViews` keeps a display
    mode — Details, Icons, Large icons, Thumbnails or Miller columns — per
    folder, `view.rememberView` / `view.forgetView` save and drop it, and folders
    without a record follow the last view chosen from the View menu. `ListerGrid`
    owns the 32/64/128 px cell geometry shared by the delegate and the view, and
    the delegate only decodes previews for Thumbnails. The old global and
    per-folder icon flags are read as Thumbnails, the look they used to mean.
    Covered by `tests/test_folderviews.cpp`, `tests/test_listergrid.cpp` and
    `tests/test_listerrender.cpp`.
23. **Same folder in other panel.** (implemented) `panel.sameFolder` opens the
    folder the active panel is showing on the other side and leaves focus
    where it was, so the next copy or move still uses the folder being read.
    A single-panel workspace and an already-matching other panel are refused
    without reloading or touching history, and Flat View/Miller resolve to the
    folder the user is actually reading. Covered by `tests/test_samefolder.cpp`.
24. **Selection summary.** (implemented) The footer's selection segment now
    names selected folders, files, symlinks and unreadable entries, adds bytes
    only for regular files with a reported size, and says "sizes unknown" for
    rows the backend could not size. Folder contents and link targets are never
    read; Miller reports its deepest selected column and an empty selection has
    no segment. Covered by `tests/test_selectionsummary.cpp`.
25. **Compound-suffix type selection.** (implemented) "Select files of same
    type" now treats a recognised compressed-TAR suffix as one type, keeps a
    plain compressed stream separate, matches case-insensitively, and excludes
    folders, symlinks and unreadable rows. It compares the visible rows, so a
    name filter can no longer make it select hidden entries; folder, link and
    no-current-row cases only report why nothing changed. Covered by
    `tests/test_typeselection.cpp`.
26. **Go to root, desktop and trash.** (implemented) The Navigation category
    gained `lister.root`, `lister.desktop` and `lister.trash`. Each target is
    resolved when invoked; a missing desktop or unused trash is refused without
    creating a folder, and a panel already at the destination is not reloaded
    or given a history entry. Only the active panel moves. Covered by
    `tests/test_golocations.cpp`.

27. **Extraction into a new folder.** (implemented) `file.extract` no longer
    merges an archive's members into the destination: it creates a fresh
    `<archive name> extracted` folder (stripping compound suffixes) and
    extracts there, choosing `... (2)` when the name is taken, so a repeat
    extraction never replaces an earlier result. A selection without an archive
    is refused before any folder exists. Covered by
    `tests/test_archiveextract.cpp`.

## Non-goals for now

- A shared C or C++ core before both projects need the same concrete code.
- Qt on Haiku as the primary build.
- Tracker/BFS attributes in Listista.
- Plan 9 or 9front support.
- A universal provider/plugin framework.
