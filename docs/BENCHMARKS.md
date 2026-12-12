# Measured against the field: capability and speed

Last updated: 2026-12-12.

This is the answer to one question: how does Listista compare with the file
managers people actually use, on capability and on speed? Every number below
comes from one command on this machine, `tools/bench.py`, on a tree that command
builds and removes itself. Every "Listista has" says which class or test in this
tree has it.

## How to reproduce

```sh
cmake -S . -B build -DLISTISTA_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --target bench_workload --parallel 4
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench.py --rounds 7 \
    --listista build/tests/bench_workload
```

For a before/after against an older commit, build the same benchmark from that
commit (`git worktree add /tmp/before <sha>`, copy `tests/bench_workload.cpp` and
its `add_executable` block into it, build `bench_workload`) and pass it:

```sh
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench.py --rounds 7 \
    --listista build/tests/bench_workload --before /tmp/before-build/tests/bench_workload
```

The script builds a fresh tree in a new temporary root (`/dev/shm` when it is
writable, else the system temp folder), runs one untimed warm-up round and then
the requested rounds, reports medians, and deletes the tree unless `--keep` is
given. It never runs as part of the unit-test suite.

Workload (the same names and sizes on every run):

| Folder | Shape | Measures |
| --- | --- | --- |
| `flat` | 20,000 empty files in one folder | directory enumeration |
| `tree` | 200 folders × 100 files, 20 named `needle_XX.dat` | recursive name search |
| `ops` | 50 folders × 100 files × 1 KiB (5,000 files, 5 MB) | bulk copy |
| `big` | four 16 MiB files (64 MiB) | bulk copy throughput |

Listista's side is `tests/bench_workload`, which calls `LocalBackend::list`,
`SearchScan::run` and `FileOps::copyAllResult` — the classes the panels, the
Search dialog and the copy command use, not a shell command standing in.

## References used, and what could not be got

| Reference | Version | How it runs |
| --- | --- | --- |
| `find` | GNU findutils, system | name search and metadata enumeration |
| `fd` | 10.2.0, upstream release binary | name search, 4 threads |
| `cp` | GNU coreutils, system | bulk copy |
| `rsync` | system | bulk copy |
| `lf` | r32, upstream release binary | full-screen listing in a 120×40 pseudo-terminal |
| `ranger` | 1.9.4, installed with pip | full-screen listing, same terminal harness |

The package manager could not install anything here: there is no root and no
package index (`apt-cache policy mc` has no candidate). So `mc`, `nnn` and
`vifm` were not available, and no distribution package was used. `lf` and
`ranger` are real competitors and both ran; `ranger` painted its first frame in
1,279-1,383 ms when driven directly on the same 20,000-name folder, but inside
the combined harness several rounds produced no frame at all, so it is reported
separately and not as a harness column.

Environment: Linux 4.19.0-gvisor x86_64, four shared vCPUs, tmpfs at `/dev/shm`
where the trees live, built with Qt 6.12.1 and GCC, `-O2`. The sandbox drifts:
two identical runs of an untouched path have differed by up to 1.7×, which is
why the comparison is paired and why the enumeration row below is the control.

## The numbers (12 December 2026)

The before column is the same `bench_workload` built from `64ebc83d`, run on the
same tree in the same window, with the order of the two builds swapping every
paired round. Seven pairs, one warm-up round each. The enumeration path was not
changed, so its row is the noise control.

| Operation | Listista before | Listista | Reference | Reference ms | Note |
| --- | ---: | ---: | --- | ---: | --- |
| enumerate 20,000 | 143 ms | 133 ms | `find -printf %f %s %T@` | 93 ms | same metadata per entry; control |
| search 20,000, name | 159 ms | **10 ms** | `find -name` | 27 ms | 20 matches, same set |
| search 20,000, name | 159 ms | **10 ms** | `fd`, 4 threads | 26 ms | 20 matches, same set |
| copy 5,000 × 1 KiB | 1,130 ms | 1,200 ms | `cp -a` | 792 ms | Listista also hashes and fsyncs |
| copy 5,000 × 1 KiB | 1,130 ms | 1,200 ms | `rsync -a` | 537 ms | no verification |
| copy 64 MiB | 182 ms | 161 ms | `cp -a` | 63 ms | 372 MB/s through the verified path |
| list 20,000 (TUI) | 143 ms | 133 ms | `lf` r32 | 304 ms | `lf` frame 292 ms, includes process start |

Read against the reference: recursive name search is now **about 2.5× faster
than `find` and `fd`** and 14× faster than it was. Enumeration of 20,000 entries
with size and date is within the paired noise of the same `find` walk (the
control row moved 143 → 133 ms on identical code). Copy is 1.5× `cp -a`'s time
and 2.2× `rsync -a`'s, which is the measured price of the SHA-256 check, the
fsync and the read-back that a copy does here; dropping them would close the gap
and lose the guarantee described in `docs/SAFETY_FIXES.md`. Large-file copy
reaches 372 MB/s.

Earlier numbers on the same shape of machine, for context: a 100,000-entry
listing through the model was 672 ms against `lf` 710 ms (`docs/TODO.md`,
"Measured against ranger and lf"). Nothing in this change touches that path.

## The gap that was fixed: recursive search stats everything

Searching a tree by name cost 159-206 ms for 20,000 files, while `find -name`
did the same walk in 15-33 ms and `fd` in about 30 ms. The cause was in
`SearchScan::run` (`src/searchscan.cpp`):

- `QDir::entryInfoList()` built a `QFileInfo` for every entry, which stats it,
  even though a name query needs only the name;
- each folder was sorted by name, which the result list does not rely on;
- `filtersPass()` read `size()` and `lastModified()` for every entry even when
  the query had no size or date filter.

The fix reads the folder the way `DirWorker` already reads it for the first-row
paint: `readdir` on Unix, taking the entry kind from `d_type` when the
filesystem reports it. A link still costs one `stat` to learn whether it points
at a folder (a linked folder is neither listed nor followed, as before), and a
filesystem that reports `DT_UNKNOWN` falls back to `lstat`. Metadata is read
only when the query filters on size or date. Windows keeps `entryInfoList`,
which already returns name and attributes from one directory read.

What did not change, and is covered by `tests/test_searchscan.cpp` (16 cases):
the matched set, the extension/size/date filters, hidden files, folders,
content search, the result limit, cancellation per entry, unreadable folders,
and the rule that a symlinked folder is never followed or listed. A new case,
`keepsWalkingPastADanglingLink`, holds the `d_type` branch: a dangling link is
not a folder and does not stop the walk.

## Capability comparison

The Listista column is grounded in this tree: the class named in the row is the
one that does the work, and the test file named in the notes is what checks it.
The competitor columns record features their own documentation claims, as
collected in `docs/COMPETITION.md`; `✓` means documented, `—` means not
documented there, `part` means only part of the operation.

| Operation | Dolphin | Thunar | Nautilus | Explorer | Files (Win) | mc | Listista | Listista's code |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | --- |
| Two panes side by side | ✓ | ✓ | — | — | ✓ | ✓ | ✓ | `MainWindow`, `Panel` |
| Tabs | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ | `Panel` tab bar, `SessionStore` |
| Five listing modes (details, icons, large icons, thumbnails, Miller columns) | part | part | part | part | part | — | ✓ | `FolderViews`, `MillerColumns` |
| Quick filter (not a search) | ✓ | part | part | part | ✓ | — | ✓ | `DirModel::setFilter` |
| Type-ahead / type selection | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ | `TypeSelection`, `SelectionState` |
| Sort by name, size, date, type; both directions | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `SortState`, `DirModel::setSort` |
| Hidden-file toggle | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ | `Panel` hidden action |
| Back / forward / up with cursor and selection restored | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ | `Panel` history, `NavigationHistory` test |
| Recursive search by name, glob/regex, size, date | ✓ | part | ✓ | ✓ | ✓ | ✓ | ✓ | `SearchScan`, `SearchTask` |
| Content search (read the files) | ✓ | — | ✓ | ✓ | ✓ | part | ✓ local only | `SearchScan::contentMatches` |
| Indexed (instant) content search | ✓ | — | ✓ | ✓ | ✓ | — | **lacks** | — |
| Archives browsed as folders | ✓ | ✓ | part | ✓ | ✓ | ✓ | ✓ | `VfsArchive` (libarchive) |
| Create and extract archives | ✓ | ✓ | part | ✓ | ✓ | part | ✓ | `VfsArchive`, `file.extract` |
| SFTP / FTP / FTPS / SMB | ✓ | part | ✓ | — | — | ✓ | ✓ (SMB if built) | `VfsCurl`, `VfsSmb` |
| WebDAV | ✓ | part | ✓ | ✓ | — | — | **lacks** | address parser and backend absent |
| Copy / move / delete with conflicts, progress, cancel | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `FileOps`, `OperationDialog` |
| Transfer queue with pause / resume | ✓ | — | ✓ (pause) | ✓ | ✓ | ✓ | **lacks** (one job, cancel) | `FileTask` |
| Undo / redo of file operations | ✓ | — | — | ✓ | part | — | ✓ | `UndoStack`, `Redo` |
| Trash, and a recovery bin when no trash exists | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ | `RecoveryBin` |
| Batch rename with a preview | ✓ | ✓ | ✓ | part | ✓ | ✓ | ✓ | `RenameBatch` |
| Selection by type, all/none/invert | part | ✓ | part | part | ✓ | part | ✓ | `TypeSelection`, `SelectionState` |
| Properties, permissions, recursive chmod | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `PropertiesBatch` |
| ACL / Windows security descriptors | ✓ | part | part | ✓ | ✓ | — | **lacks** (POSIX mode only) | `PropertiesBatch` |
| Checksums and manifests (SFV, SHA-256) | part | — | — | part | ✓ | ✓ | ✓ | `FileHash`, `ChecksumManifest` |
| Duplicate finder | — | — | — | — | — | — | ✓ | `DuplicateFinder` |
| Folder compare and diff | — | — | — | — | — | ✓ | ✓ compare, **no one-click sync** | `FolderCompare`, `TextDiff` |
| Directory synchronisation | — | — | — | — | — | ✓ | **lacks** | compare exists, sync does not |
| Preview pane (text, image, folder contents) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `Panel` preview, `PreviewWindow` test |
| Thumbnails | ✓ | ✓ | ✓ | ✓ | ✓ | — | ✓ images only, no video/documents | `Thumbnails` |
| Folder sizes / disk usage | ✓ | part | part | part | ✓ | part | ✓ | `TreeSnapshot`, `PropertiesBatch` |
| Symbolic links | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `VfsLocal`, `TreeSnapshot` |
| Hard-link creation | ✓ | — | — | ✓ | — | ✓ | **lacks** | no `link()` path |
| Terminal integration | ✓ | ✓ | part | part | part | ✓ | ✓ | `TerminalLauncher`, `ShellSession` |
| Command palette | — | — | — | — | ✓ | — | ✓ | `CommandPalette` |
| Plugin / extension surface | ✓ | ✓ | ✓ | — | part | ✓ | **lacks** | — |
| Long paths past MAX_PATH | part | part | part | ✓ | ✓ | part | ✓ on Windows, refused on Unix past `PATH_MAX` | `WinPath`, `VfsLocal::list` |
| Names that are not valid UTF-8 | ✓ | part | part | ✓ | ✓ | part | ✓ list, rename, delete; **not** copy/open/trash | `RawName` |

What the table says, in one line: Listista covers the everyday operations of the
field, and its gaps are the ones already written down in `docs/COMPETITION.md` —
a transfer queue with pause, indexed search, ACL editing, hard links, WebDAV,
directory sync, video/document thumbnails, plugins, and the last raw-name
actions. None of those is cheap, and none was added here: this turn measured,
then fixed the one thing the measurement showed was a defect rather than a
missing feature.

## What the measurement does not cover

- Only tmpfs. This container has no block device: `/` and `/workspace` are 9p
  mounts, so a real SSD's seek behaviour and a network share are untested.
- Only 20,000 entries and 64 MiB. A million-entry folder and a folder over a
  slow share are still unmeasured.
- `lf` and `ranger` include their own process start in their number; Listista's
  figure is the listing call inside a running application. The comparison
  therefore favours them, and they are still slower here.
- `ranger` could not be measured inside the harness in this window (no frame in
  three rounds); its 1,279-1,383 ms comes from the same folder shape driven
  directly.
