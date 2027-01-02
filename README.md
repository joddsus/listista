# Listista

**A proud member of the Listi fan club.**

Listista is a fan-made, independently developed multi-platform Qt adaptation
of [Listi](https://github.com/kambuziarendal/listi) for Haiku. It is more
inspired by Listi than a clone of it: it writes its own code and makes its own
choices, while striving to do the same things Listi does, and keeps a clearly
recognisable workflow. It has its own version numbers and release cadence, and
it may implement ideas from Listi's roadmap before the Haiku edition does.
Every platform edition is a proud member of the Listi fan club.

The project began as **listilin**, a port of Listi to Linux; when it became a
multi-platform Qt adaptation it took the name **Listista**. Listi on Haiku
remains the original and the reference.

This is an alpha adaptation of an alpha application. File operations are
checked before they start and verified before a source is removed, but the
software is still alpha: keep backups. The safety rules and the regression
tests behind them are listed in `docs/SAFETY_FIXES.md`.

## Relationship to Listi

Listista has nothing to do with Listi's development. We are a pure fan
adaptation.

Listista for Linux, Listista for FreeBSD, Listista for OpenBSD, Listista for
Windows and Listista for macOS are editions of the same product. The program name is always Listista;
the platform is a qualifier, not a different application.

See [docs/PORTING.md](docs/PORTING.md) for the pinned Listi reference, the
development principles and the parity matrix.

## Screenshots

![Two panels with recursive folder sizes in the Size column](docs/screenshots/main-window.png)

Two panels. Folder rows show their recursive size in the Size column.

![Icon view](docs/screenshots/icons.png)

Icon view, one of the five listing modes.

![Miller columns view](docs/screenshots/miller-columns.png)

Miller columns. Each column is one folder level.

![Preferences with the Commander keyset and folder sizes](docs/screenshots/preferences.png)

Preferences: the Commander keyset and the automatic recursive folder sizes.

![Disk usage dialog](docs/screenshots/disk-usage.png)

Tools > Disk usage…: recursive size of each subfolder and the largest items.

These are real captures of the built binary on a sample folder, rendered
off-screen. The main window, icon view and Miller columns use `--screenshot`;
the two dialogs are captured by `test_windowui` when
`LISTISTA_SCREENSHOT_DIR` is set. See [Configuration](#configuration) for the
commands.

## Platform support

Listista is developed and verified on Linux: the package is built and checked
off-screen on Ubuntu 24.04 amd64 against Qt 6.4. Every source and test file
also compiles for the macOS (arm64-apple-macos) and Windows
(x86_64-windows-gnu, MinGW-w64) targets on a Linux machine, so the
platform-specific code paths are exercised by a real compiler; see
`tools/check-cross-compile.sh`. The Windows edition was also cross-built and
started under Wine on that machine. The macOS, Windows, FreeBSD and OpenBSD
jobs in `.github/workflows/build.yml` now run a full configure, build, CTest
and package on those systems; FreeBSD runs inside a FreeBSD 14.5 virtual
machine and OpenBSD runs inside an OpenBSD 8.0 virtual machine.

Every platform package installs the program together with the icon and the
launcher that desktop reads, so no payload path points at a missing file.

| Platform | Package payload | Status |
| --- | --- | --- |
| Linux | `.deb` and `.tar.gz`: `bin/listista`, `applications/listista.desktop`, every hicolor PNG (16–256) and the scalable SVG plus `pixmaps` the entry names | Implemented; built, packaged and checked off-screen on Ubuntu 24.04 amd64 with Qt 6.4 |
| FreeBSD | `.tar.gz`: the same Unix install tree as Linux (`bin/listista`, the desktop entry and the icons it names) | Verified in CI on FreeBSD 14.5 with Qt 6: configure, build, all 79 test programs and the package, which is kept as the `listista-freebsd` workflow artifact |
| OpenBSD | `.tar.gz`: the same Unix install tree as Linux (`bin/listista`, the desktop entry and the icons it names) | Verified in CI on OpenBSD 8.0 with Qt 6: configure, build, all 79 test programs and the package, which is kept as the `listista-openbsd` workflow artifact |
| NetBSD | `.tar.gz`: the same Unix install tree as Linux | Portable Qt source; no build has been run |
| macOS | `.tar.gz` containing `Listista.app`: `Contents/Info.plist`, `Contents/Resources/Listista.icns`, LICENSE and README | Verified in CI on macOS with Qt 6.9.0: configure, build, all 79 test programs and the package |
| Windows | `.zip`: `bin/listista.exe` (with its icon resource), `listista.ico`, LICENSE and README at the top level | Cross-built with MinGW-w64 for x86_64-windows-gnu and started under Wine; verified in CI on a real Windows runner (MSYS2/MinGW-w64): configure, build, all 79 test programs and the package |
| Haiku | none | Not a Listista target; Listi is the native Haiku application |

The current development build has 79 passing off-screen test programs covering
the pure modules (RecentFiles (the bounded recently-modified walk), PathSafety, RemoteUri, SettingsSafety, ArchivePaths,
MoveRecheck, FileHash, FileShred, FileListExport, TerminalLauncher, FlatScan,
RecentFolders, RenameBatch, TextDiff, JobReport, Shelf, LayoutStore,
MillerColumns, ClipboardToFile, ImageDrop, UndoStack, Redo, RecoveryBin,
FolderViews, ListerGrid, SelectionState, SortState, ShellSession, SshAuth,
PropertiesBatch, FolderWatcher, TransferPlan, TreeSnapshot, AtomicFile,
SearchScan (local and VFS search), SearchTask, UploadUndo, MoveOut,
RemoteMove, TemporaryCopy, FileOps, NameSort (the numeric-aware name order),
DragPayload (the newline-safe drag payload), ModelFailure (a listing that
fails to reload empties itself), DiskUsage (recursive folder sizes, the
largest-items list and the entry budget), FolderSizes (recursive sizes in the
Size column, sorting, cancellation, the setting and the work limit) and
ListingEdge (a 20,000-row folder, Unicode and awkward names, a missing folder,
an unreadable one and links to a file, a folder and nothing), and others, plus
real-window suites such as NavigationHistory, StatusCounts, SameFolder,
SelectionSummary, TypeSelection, GoLocations and ArchiveExtract).
No widget is clicked in the tests: the newest suite (`test_windowui`)
builds the real window and drives its keyboard, generated menus, settings
round-trip and drop path off-screen, but no dialog, menu popup or drag is
actually shown.

On 2 January 2027 the CI workflow built the tree from source and ran all 79
test programs on Linux, macOS, Windows, FreeBSD and OpenBSD. The
binary starts off-screen, creates `~/.config/Listista/Listista.conf` on a first
launch and renders a window (`--screenshot`). Every test that needs a window
runs on the offscreen platform, so the suite never aborts on a headless
machine.

## Building

Requirements: Qt 6 (Core, Gui, Widgets, Concurrent), libarchive, libcurl, a C++17
compiler, CMake 3.21+ and Ninja.

Debian / Ubuntu:

    sudo apt install build-essential cmake ninja-build \
        qt6-base-dev libarchive-dev libcurl4-openssl-dev

Arch Linux:

    sudo pacman -S base-devel cmake ninja qt6-base libarchive curl

Fedora:

    sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel \
        libarchive-devel libcurl-devel

FreeBSD:

    sudo pkg install cmake ninja qt6-base libarchive curl

OpenBSD:

    doas pkg_add cmake ninja qt6-qtbase libarchive curl

macOS (Homebrew):

    brew install cmake ninja qt libarchive curl
    export CMAKE_PREFIX_PATH="$(brew --prefix qt)"

Windows (vcpkg with the Qt and CMake toolchains):

    vcpkg install qtbase libarchive curl --triplet x64-windows

The `.github/workflows/build.yml` job instead builds the Windows edition with
the MinGW-w64 toolchain that ships with Qt (MSYS2 provides libarchive and
curl there), because that is the toolchain the cross-compile check in
`tools/check-cross-compile.sh` can exercise on a Linux machine; the vcpkg/MSVC
path is written but has not been built here.

Pass the vcpkg toolchain so CMake finds Qt and the two C libraries:

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake

Then, on Linux, the BSDs and macOS (on Windows use the command above and
`--parallel` instead of `nproc`):

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel
    ./build/listista

To build and test against the minimum supported Qt (6.4) on Ubuntu 24.04
without installing Qt system-wide:

    tools/build-qt64.sh

The script downloads pinned Qt 6.4.2 packages and unpacks them into `~/qt64`
(the CMake prefix is `~/qt64/usr`), then builds `build-qt64/` and runs the unit
tests. See
[docs/PORTING.md](docs/PORTING.md#building-against-the-minimum-qt-version) for
the package list and the manual commands.

To install, and to build a package with CPack:

    sudo cmake --install build --prefix /usr/local
    cmake --build build --target package

`package` writes a `listista_<version>_<arch>.deb` and a `.tar.gz` on Linux,
a `Listista.app` inside a `.tar.gz` on macOS, the same Unix install tree in a
`.tar.gz` on the BSDs, and a `.zip` with `bin/listista.exe`, `listista.ico`,
LICENSE and README on Windows, so one command describes every platform's
payload. The `.deb` dependencies are listed in `CMakeLists.txt`; override
them with `-DCPACK_DEBIAN_PACKAGE_DEPENDS="..."` if your distribution uses
other names.

Every push and pull request in `.github/workflows/build.yml` keeps the package
of each platform as a workflow artifact: `listista-linux`, `listista-macos`,
`listista-windows`, `listista-freebsd` and `listista-openbsd`. To get a
package without building it yourself, open the run in the repository's
**Actions** tab and download the artifact from the **Artifacts** section at
the bottom of the run page. The FreeBSD and OpenBSD artifacts are the
`.tar.gz` packages made inside the FreeBSD 14.5 and OpenBSD 8.0 virtual
machines. Artifacts have a retention limit, so a package older than the limit
must be rebuilt.

The artwork lives in `icons/`: the SVG and the 16–256 PNGs are installed
into the hicolor theme for Linux and the BSDs, the same PNGs are embedded in
the binary as the window icon, and `tools/make-platform-icons.py` repacks
them into `icons/listista.ico` (the Windows executable icon and
`listista.ico` beside it) and `icons/listista.icns` (the macOS bundle icon)
when the artwork changes.

## Running

    ./build/listista                # opens your home folder
    ./build/listista --path /tmp    # open a specific folder
    ./build/listista -p /tmp/demo

The first run shows a short introduction. `Ctrl+K` opens the command palette;
`Ctrl+Shift+K` lists every shortcut. `Help > About Listista` shows the project
identity, version and the link to Listi.

## Configuration

Settings live in `~/.config/Listista/Listista.conf` (INI). On first launch
after the rename, Listista copies an existing `~/.config/Lister/Lister.conf`
into the new location, so sessions, bookmarks and the keymap survive. The old
file is left untouched. Internal command ids such as `lister.open` keep their
old prefix for the same compatibility reason.

There you can change which buttons appear in the toolbar (`ui/buttons`), rebind
any command (`keymap/<command id>`), or restore the defaults by deleting the
file. `Ctrl+,` opens a Preferences dialog that edits the same keymap by hand,
turns the Commander function keys on, and turns the automatic recursive folder
sizes on or off:

![Preferences with the Commander keyset and folder sizes](docs/screenshots/preferences.png)

The folder-size checkbox writes `view/folderSizes`; it is on by default. When
it is off, no size pass runs and folder rows keep an empty Size cell. When it
is on, the size pass walks each folder on the background worker and stops
after 1000 folders or 200000 entries; rows past the limit keep an empty Size
cell and the listing itself is complete. The size scan stops when the folder
is left or the window closes.

The README screenshots are reproducible. A machine with no fonts draws empty
boxes, so point `FONTCONFIG_FILE` at a config that names a sans TTF (for
example DejaVu Sans) first. Then run:

    LISTER_SCREENSHOT_DELAY=3000 ./build/listista --path /tmp/demo \
        --screenshot docs/screenshots/main-window.png
    LISTER_SCREENSHOT_DELAY=3000 LISTER_SCREENSHOT_COMMAND=view.icons \
        ./build/listista --path /tmp/demo --screenshot docs/screenshots/icons.png
    LISTER_SCREENSHOT_DELAY=3000 LISTER_SCREENSHOT_COMMAND=view.millerColumns \
        ./build/listista --path /tmp/demo \
        --screenshot docs/screenshots/miller-columns.png
    LISTISTA_SCREENSHOT_DIR=docs/screenshots ./build/tests/test_windowui \
        preferencesDialogShowsAndPersistsTheCommanderKeyset \
        diskUsageDialogShowsRecursiveFolderSizesAndLargestItems

The last command also presses the Commander checkbox, checks the saved
`keys/commander` and relaunches to see the F3–F8 bindings arrive and then
leave again.

## What works today

- A local folder with 2,000 or more entries shows its names as soon as the
  folder is read, and fills in sizes, dates and kinds when they are ready: on
  this machine the first row of a 100,000-entry folder appears in about 110 ms
  instead of about 2 s, and of a 500,000-entry folder in about 360 ms   instead of about 8 s. The settled listing is the same as before, and smaller folders
  are unchanged.
- Folder rows show their recursive size in the Size column. The count runs on
  the background worker, arrives in small batches and follows navigation
  cancellation. It stops after 1000 folders or 200000 entries so a huge folder
  stays quick to browse. Turn it off in Preferences (`view/folderSizes=false`).
  **Tools > Disk usage…** shows the recursive size of each subfolder and the
  largest files and folders in a tree, also on a worker thread, with cancel.
- Two panels sorted by Name, Size, Modified or Type in either direction. Type
  groups files by their last suffix, case-insensitively, with folders first
  and names without a suffix before the rest; the View menu and palette sort
  both panels in every view, including the icon grids and Miller columns where
  there is no column header, and the choice is restored at startup. Async scanning and an empty state when a folder has
  nothing in it. Open local folders watch the filesystem and reload themselves
  when files appear, change or disappear.
- Copy, move, new folder, rename, trash and permanent delete, with a progress
  dialog and cancel for big operations. Delete uses the native Recycle Bin on
  Windows and Trash on macOS; Linux, FreeBSD and OpenBSD use the freedesktop
  trash, with a per-volume trash folder for items on another volume. Empty
  trash visits every trash that exists for the user: the home trash and
  per-volume trashes on Linux, FreeBSD and OpenBSD, every drive's
  `$Recycle.Bin/<sid>` on Windows,
  and `~/.Trash` plus every mounted volume's `.Trashes/<uid>` on macOS. Each
  entry moves through the recovery bin so Undo still works, and its trash
  record is removed with it. Restore puts an entry back with its exact bytes
  and never replaces an existing name.
  Further operations queue behind the current one instead of being refused.
  A move onto itself is a no-op, a folder cannot be moved into itself, and a
  cross-volume move keeps the source until the destination has been proved to
  be a complete copy (names, types, link targets, contents and metadata).
  Same-volume moves use a real rename, so hard links, modes, timestamps and
  extended attributes survive. Symlinks and hard links are never followed by
  Delete, Empty trash or Secure delete.
- Archives (zip, tar, 7z, rar, iso, …), FTP, FTPS (implicit and explicit),
  SFTP, SMB, WebDAV and WebDAVS browsed as folders; files are fetched out on
  demand. SFTP can
  authenticate with a private key (with an optional passphrase, kept only in
  memory) and verify host keys against a known_hosts file. Split sets
  (`.z01`…`.zip`, `.001`…) are joined for reading; editing them in place is
  refused so the parts are never flattened by accident.
- Drag and drop between the panels, and dropping onto a folder row enters it.
- Recursive folder compare with topmost-only missing entries, size checks and
  optional SHA-256 content verification. It runs off the UI thread and can be
  cancelled while large trees are being read.
- “Compress to archive…” turns a selection into a ZIP, 7z, tar (gzip, bzip2,
  xz, zstd or Unix compress), ISO, ar or cpio archive in one step, optionally
  password-protected (ZIP AES-256); “Extract to new folder” unpacks a selected
  archive into a fresh `<archive name> extracted` folder in the other panel, so a
  repeat extraction never merges into or replaces an earlier result, and
  “Extract here” unpacks it next to the archive, asking before a member would
  replace a file that is already there.
- “Rename selected…” renames many files at once with find/replace, prefix,
  suffix, numbering and extension preservation, with a live preview.
- “Select by pattern…” selects visible entries matching a wildcard pattern,
  with a live match count before replacing the selection. Select all
  (`Ctrl+A`), Select none (`Ctrl+Shift+A`) and Invert selection
  (`Ctrl+Shift+I`) act on the active panel's visible list, including the
  rightmost Miller column; the current filter and hidden-file setting decide
  what they can touch.
- Back, Forward and Up return to the same file with the same selection. Up also
  leaves the folder just left current and selected, and Miller columns restore
  their whole open column stack, not only the top folder.
- Flat View lists a local folder tree recursively with relative paths;
  “Recent folders…” revisits earlier locations per panel.
- “Recently modified…” (`Ctrl+Shift+O`, the Go menu or the Places sidebar)
  lists the regular files under the home folder whose modification time is in
  the last days, newest first, with their folder, size and age. Enter opens a
  file and “Show in folder” selects it in the active panel. The walk is bounded
  by a time limit, a row limit and cancel, and every bound it hits is stated
  above the list, so a shortened list is never presented as the whole folder.
- “Find files…” (`Ctrl+Shift+F`, Tools menu) searches the active folder
  recursively by name, extension, size and age, in local folders and inside
  archives and remote folders. The name field takes plain text, a glob (`*`,
  `?` and `[...]`) or a regular expression, all case-insensitive; a glob
  covers the whole name, a regular expression can match any part, and a bad
  pattern is reported before the search starts. Content search reads local
  text files and works with plain text only. The results table shows name,
  folder, size and date, sorts by any column, and supports multi-select with
  **Open**, **Show in folder**, **Copy path** and **Send to Shelf**. Folder
  rows have no file size, and unknown sizes or dates sort after known values.
  A remote result and its copied path hide the server password. The window
  tests also time the table on 20,000 synthetic results (offscreen Qt), so a
  large list cannot quietly become slow; see `docs/BENCHMARKS.md`.
- Command palette, shortcut sheet, menus and toolbar all generated from one
  registry, so adding a command makes it discoverable everywhere.
- Right-click menus split into file commands and folder commands, with a
  one-click switch between them.
- Session restore, a “Places” sidebar (Home, Trash, volumes) and bookmarks
  (`Ctrl+D`) for local, archive and remote locations.
- Workspace layouts in the View menu: Einn, Askr, Tvískipt and Smiðja, each a
  named combination of panels, folder tree and Places. Einn and Askr use the
  active panel and hide the other one without discarding it. Tvískipt keeps two
  tall panels with the action bar; Smiðja adds preview panes. "Save workspace
  layout…” and “Apply workspace layout…” store your own combinations.
- A session Shelf collects entries from any panel (`file.collectToShelf`) and
  shows them in a dock; double-click navigates to an entry and Delete removes
  it. “Show or hide Shelf” and “Clear Shelf” live in the View menu. Shelf
  contents can now be saved and reloaded as named collections.
- Job reports: waiting, running, completed, failed and cancelled transfers are
  recorded and listed by “Job reports…” in the View menu.
- The panel footer starts with separate counts for the visible listing: total
  entries, folders, files, symlinks and entries whose metadata could not be
  read. Hidden files and the live filter change the counts, as does the current
  panel, view mode or Miller column; a dangling symlink stays visible instead
  of disappearing from the folder.
- Live folder filter (`Ctrl+F`), preview panes in Smiðja for text and images,
  a properties dialog (`Alt+Enter`) and “Open terminal here” (`Ctrl+T`).
  Properties works on a whole selection: it shows the combined size and common
  folder, edits permissions with mixed values shown as partially checked, and
  can apply the change recursively inside selected folders.
- A per-panel shell dock (“Show or hide shell” in the View menu) runs commands
  in the active panel's folder, keeps a separate transcript per panel, and can
  be dragged out of the window. It is a command field, not a terminal
  emulator: full-screen programs are not supported. It runs the command with
  the user's `SHELL`, or with `cmd.exe` (`COMSPEC`) on Windows.
- Listi's five display modes: the sortable details view, an Icon view
  (`Ctrl+I`, 32 px file-type icons), a Large icons view (64 px) and a
  Thumbnails view (128 px, with real previews for local images loaded on
  demand), next to the Miller column browser. A folder can keep its own view
  (“Remember this folder's view”) and return to the default (“Forget this
  folder's view”); the last view chosen from the View menu is the default for
  every other folder, and remembered views survive a restart.
- Checksums (`file.checksums`) copy SHA-256 digests of selected files to the
  clipboard, and `file.secureDelete` overwrites file contents before removal.
- Duplicate-file finder (`tools.findDuplicates`) groups files by size and hash,
  and `tools.compareFiles` shows a unified diff of two text files.
- Path-safety validation rejects unsafe names in New folder and Rename.
- Undo (`Ctrl+Z`) reverses the last rename, new folder, trash, copy, move or
  permanent delete, within the session.
- A permanent delete that cannot use the trash, and **Empty trash**, move the
  entries into a recovery bin instead of unlinking them, so Undo can bring them
  back and Redo can delete them again. Each stored entry keeps a small record of
  where it came from, so **Deleted files…** (`file.recoveryBin`) lists the bin
  from disk and restores an entry deleted before a restart, under the same
  shape check; an entry whose record is gone is listed as unrestorable rather
  than guessed at. Restoring and "Delete selected for good" run as background
  tasks with progress and cancel, and the latter purges just the chosen entries.
  **Empty deleted files** (`file.emptyRecovery`) is the
  command that really frees the space; until it runs, deleted items keep using
  disk. A remote or archive delete, and shredding, stay permanent.
- Redo (`Ctrl+Shift+Z` or `Ctrl+Y`) replays an undone operation, including
  uploads into an archive or server and moves between two of them. It refuses
  instead of overwriting when a destination is taken or a source is gone, and a
  redo that stops part-way is reported as incomplete rather than recorded as a
  success.
- Remote and archive listings are sanitised at the boundary: entry names that
  are not a single safe path component (traversal, reserved device names,
  control characters) are dropped, and extracted/copied remote entries are
  contained inside the destination directory (`PathSafety::safeJoin`), so a
  malicious share or archive cannot write outside the target folder.

## Known limitations

- Menus and buttons say which key runs them, and the keys themselves are
  session-wide. A key is not stolen from a text field: the path bar, the
  filter bar and the shell keep Tab, Return, Delete and the editing keys, and
  a file list routes them to the command registry instead. `Tab` switches
  panes only while a file list has focus.
- The Preferences dialog edits one key per command. A command that has two
  built-in keys (Up is `Backspace` and `Alt+Up`, redo is `Ctrl+Shift+Z` and
  `Ctrl+Y`) replaces both with the single key typed there, and nothing warns
  when a key is given to a second command in the same pass, where the later
  command wins.
- The GUI has still not been clicked through by hand: there is no display in
  the verification environment. Screenshots are rendered off-screen with a
  bundled DejaVu font (see [Screenshots](#screenshots)). Menus, tooltips and
  layout are checked by the WindowUi suite and by reading the code, not by a
  person clicking.
- Recursive folder sizes stop after 1000 folders or 200000 entries per
  listing; rows past the limit show no recursive size. A sparse file is
  counted by its apparent size, not by the blocks it uses on disk.
- Extended attributes are copied on Linux and FreeBSD, where the portable
  `user.*` namespace exists. OpenBSD has no user-attribute API the copy can
  use, so a copy there reports once per job that extended attributes were not
  copied. macOS keeps its attributes in the system namespace and Windows has
  none, so a copy there preserves modes and timestamps only.
- ARJ, CAB, LHA and RAR5 archives can be browsed and extracted, but not
  created: libarchive has readers for them but no writers, and Listista only
  writes archives through libarchive.
- Windows Trash reads the current user's `$Recycle.Bin/<sid>` folders on every
  drive directly, not the localized shell virtual folder: other users' bins are
  not enumerated and items keep their stored `$R…` names while the `$I…`
  records stay hidden. On macOS the Places Trash row opens `~/.Trash`;
  per-volume `.Trashes/<uid>` bins are covered by `FileOps::trashBases()`,
  Empty trash and Restore, but are not merged into one virtual folder.
- Archives and remote locations (FTP, FTPS, SFTP, WebDAV) can now be written
  to: new folders, rename, delete and copy/move in. SMB has the same write
  code (mkdir, rename, delete, upload) but `libsmbclient` is optional, so
  whether it is available depends on the system. WebDAV was verified
  end-to-end against the local HTTP test server (`tests/webdav_test_server.py`):
  PROPFIND listing with metadata, Basic auth, fetch/head, upload, mkdir,
  rename, delete and recursive delete. WebDAVS uses the same code over HTTPS
  through libcurl; no TLS test server is present in this environment.
- SMB has never been run against a real server (`libsmbclient` is not in
  conda-forge and no root was available to install it). Explicit FTPS
  (`ftpes://`, AUTH TLS) and implicit FTPS (`ftps://`, TLS from the first
  byte) were both verified end-to-end against a local pyftpdlib server:
  listing, mkdir, upload, rename, download and removal. SFTP writes (mkdir,
  rename, delete, upload, recursive delete) were verified end-to-end against a
  local test server.
- Folder compare works on local folders only. Size differences are always
  checked; content differences require the SHA-256 option and read both files.
- A pipe, socket or device in a folder is listed but never opened by copy,
  checksums, compare, preview, shredding or the editor. Copying a pipe
  recreates it with its mode and timestamps instead of waiting for a writer,
  and the other commands refuse it with a message, so a folder such as `/tmp`
  cannot freeze the window. The trash keeps and empties a dangling symlink,
  and trashing an entry whose name is already taken in the trash never
  replaces the link that is there.
- Clipboard works: `Ctrl+C`/`Ctrl+X`/`Ctrl+V` move files between folders and
  panels. `Alt+V` views a file and `Alt+E` edits it in the built-in editor.
- Built-in text viewer/editor and preview panes in Smiðja. An edited file is
written back in its own encoding (UTF-8, or Latin-1 when it is not valid
UTF-8) and with its own line endings (a CRLF file stays CRLF), and a save
that would lose characters is refused; saving through a symlink writes the
file the link names and keeps the link. The Thumbnails view
  shows real previews for local images and, loaded in the background, for
  images inside archives and on FTP/SFTP/SMB shares (files up to 8 MB, two at a
  time); the Icon and Large-icon views deliberately stay file-type icons so a
  huge photo folder lists instantly.
- Tabs: one source/destination pair per tab, named after the folder it shows,
  with new/close/next/previous and “Open in new tab” in the Window menu and the
  context menus.
- Shortcuts are global: they work even when no file list has focus, but never
  steal keys from a text field.
- No interactive tests exist; everything has been verified off-screen. Expect
  to find rough edges the first time you click around.
- Automatic refresh watches the open local folder only, not every folder below
  it; archives and remote locations still refresh on navigation or `F5`.
- Wayland: build against a Qt that ships the `wayland` platform plugin, or
  run with `QT_QPA_PLATFORM=xcb` under XWayland.

## Troubleshooting

- `archive.h` or `curl/curl.h` not found: install the dev packages above.
- `tools/build-qt64.sh` now unpacks Qt and the Qt runtime libraries it needs
(`libpcre2-16`, `libdouble-conversion`, `libglib-2.0`, `libicu`, `libxkbcommon`,
`libdbus-1`, `libfontconfig`, `libfreetype`, `libegl`, `libx11` and
`qt6-image-formats-plugins`) into the private prefix, so a machine without any
system Qt can build and run the tests. If a tool still fails to start with a
missing shared library, that library is not in the pinned list yet; install the
distribution's matching package or extend the list in `tools/build-qt64.sh`.
- Black or empty window on Wayland: `QT_QPA_PLATFORM=xcb ./build/listista`.
- Want the Commander keyset (F3 view, F4 edit, F5 copy, F6 move, F7 new
  folder, F8 delete): tick “Function keys work too” in `Ctrl+,` Preferences,
  or set `keys/commander=true` in `~/.config/Listista/Listista.conf`. The
  keys are added next to the plain combos above instead of replacing them, so
  both keysets work, and a key you rebind yourself wins over the preset.

## Roadmap and known gaps

What is still missing, platform by platform, is recorded honestly in
[docs/ROADMAP.md](docs/ROADMAP.md): it separates what has been built and
verified, what is built but only cross-compiled, and what is not implemented
yet (ARJ/CAB/LHA/RAR5 writers, SMB against a real server, macOS/Windows
extended attributes, and a few Haiku-specific features that are out of
scope). The dated work log is in
[docs/TODO.md](docs/TODO.md) and the parity matrix against Listi is in
[docs/PORTING.md](docs/PORTING.md).

## Credits

Listi is the original project and the reference for Listista:
<https://github.com/kambuziarendal/listi>. Listi is Copyright © 2026 Kambuzi
EDB and is MIT licensed. Listista is maintained by joddsus and is also MIT
licensed; see `LICENSE` for both copyright notices.
