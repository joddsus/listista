# Listista among the file managers

Last updated: 2027-01-01.

This is the competitive survey behind the capability work: what the file
managers people actually use in 2026 offer, what Listista already does, and
what it still does not. It is a survey of *documented, user-visible features*;
vendor "fast" claims are not comparable numbers. For speed, there is a
same-machine measurement of enumeration, recursive search and bulk copy against
`find`, `fd`, `cp`, `rsync`, `lf` and `ranger`, with the per-product capability
table, in `docs/BENCHMARKS.md`. The earlier, listing-only comparison is in
`docs/TODO.md` under "Measured against ranger and lf".

Where this file says Listista has something, it means the code and the test
suite have it (see `docs/ROADMAP.md` for what is verified on which platform).
Where it says another product has something, the link is the source.

## The field

| Product | Form | What a user notices |
| --- | --- | --- |
| [Total Commander](https://www.ghisler.com/featurel.htm) | Windows, dual pane | F-key workflow, tabs, quick filter, archive browsing, multi-rename with regex, directory sync, duplicate search, content search in archives, built-in FTP/FTPS |
| [Double Commander](https://doublecmd.github.io/doc/en/help.html) | Cross-platform, dual pane | Twin panels, tabs, threaded operations, search in files and archives, sync directories, operation queue, packer plugins |
| [Dolphin](https://docs.kde.org/trunk_kf6/en/dolphin/dolphin/dolphin.pdf) | KDE, split view | Tabs, filter bar, type-ahead, batch rename, undo/redo, embedded terminal, KIO protocols (SFTP, SMB, WebDAV, FTP, NFS) |
| [Nautilus](https://apps.gnome.org/Nautilus/) | GNOME | Tabs, type-to-search, batch rename, thumbnails, permissions editing, GVfs protocols |
| [PCManFM-Qt](https://github.com/lxqt/pcmanfm-qt) | LXQt, tabbed single pane | Tabs, Places sidebar, find files, drag and drop, volume mount/eject through UDisks, preview and thumbnails, optional desktop-icon manager |
| [Midnight Commander](https://midnight-commander.org/) | Terminal, dual pane | F-key workflow, internal viewer/editor, subshell, VFS for archives and FTP/SFTP, directory compare, copy/move progress in the terminal |
| [Thunar](https://docs.xfce.org/xfce/thunar/4.20/start) | Xfce | Tabs, split view, bulk renamer with preview, pattern selection, optional checksum-on-copy, transfer settings |
| [Nemo](https://www.linuxmint.com/rel_zena_whatsnew.php?pubDate=20260207) | Cinnamon | Tabs and dual pane, recursive content search, regex names, pause/resume of file operations |
| [Krusader](https://docs.kde.org/trunk_kf6/en/krusader/krusader/features.html) | KDE, dual pane | Twin panels, queue manager, synchronizer, checksums, archive-as-directory, permission editing, KIO protocols |
| [ranger](https://ranger.github.io/) | Terminal | Three-column parent/current/preview layout, file previews, tabs, bookmarks, file launcher, plugin commands |
| [lf](https://github.com/gokcehan/lf) | Terminal | Ranger-like three-column view, previews, marks/tags, shell integration, client/server remote commands |
| [fman](https://fman.io/docs) | Cross-platform | Two directories, type-to-filter, command palette, GoTo, ZIP browsing, plugin API |
| [Yazi](https://yazi-rs.github.io/features/) | Terminal | Multi-tab, incremental find, previews, task manager, bulk rename, plugin system in Lua |
| [Files (Windows)](https://files.community/blog/posts/v4-3-0) | Windows 11 | Tabs, dual pane, column layout, tags, command palette, folder sizes, hashes, preview pane |

The union of what users now expect from a modern manager:

- fast listing with keyboard navigation and type-ahead;
- tabs, bookmarks, history, hidden toggle, several view modes;
- two panes side by side, with copy/move straight between them;
- multi-select, pattern selection, a quick filter that is not a search;
- copy/move/delete with conflicts, progress, cancel, and a task list;
- trash and undo;
- recursive search by name and by content, with plain/glob/regex modes;
- preview, thumbnails, properties with permissions;
- batch rename with a preview;
- folder sizes and disk usage;
- checksums, file compare, folder compare/sync, duplicate finding;
- archives browsed as folders, extract selection, create archives;
- remote filesystems (SFTP, SMB, WebDAV, FTP);
- permissions/ACL editing, symlink and hardlink handling;
- terminal integration, command palette, external actions;
- extensibility, localisation, long-path and Unicode correctness.

## Where Listista stands

Have (in the tree, covered by the off-screen suite):

- Dual pane Commander workspace, tabs, session restore per tab (folder, side,
  filter, selection, scroll).
- Five listing modes including a full-width Miller column browser, plus Flat
  View of a whole subtree.
- Quick filter, type-selection, select all/none/invert, same-type selection,
  Go to root/desktop/trash, navigation history and recent folders.
- Recently modified: the regular files changed in the last days under Home,
  newest first with folder, size and age, open or reveal from the list, with
  every scan bound (time, rows, cancel) reported instead of hidden.
- Find files: recursive name, extension, size and age filters in local folders
  and through the VFS (archives and remote folders). The name field takes
  plain text, a glob (`*`, `?`, `[...]`, whole name) or a regular expression
  (any part), all case-insensitive; an invalid glob or regular expression is
  reported in the dialog before the scan starts. Results are a sortable,
  multi-select table with Open, Show in folder, Copy path and Send to Shelf;
  unknown sizes and dates sort after known values, folder sizes stay blank,
  and a remote password is hidden in the table, tooltips and copied paths.
  Content search is optional, local-only and plain-text only. Covered by
  `tests/test_searchscan.cpp`, `tests/test_searchtask.cpp` and
  `TestWindowUi::findResultsListIsSortableMultiSelectAndSendsToShelf`,
  `TestWindowUi::remoteFindResultsRedactCredentialsAndSortMissingLast` and
  `TestWindowUi::findResultsCancelShowsCancelledAndRerunHasFreshResults`.
- Numeric-aware name sort (`file2` before `file10`), size and modified sorts
  that keep folders first, per-folder view memory.
- Copy/move/delete/rename/mkdir/symlink/hard link with conflict policies, a
  progress task, cancellation, a task list, undo/redo, and a recovery bin for
  deletes that cannot reach a trash. `file.hardlink` creates a hard link to the
  selected regular file in the same local folder and refuses directories,
  symlinks, occupied names and cross-filesystem links; `file.symlink` now uses
  the same free-name check and reports failures instead of silently ignoring
  them. Both are in the file context menu.
- A transfer queue, cancelling a queued job, and pause/resume of the active job
  (`MainWindow::startTask`/`startNextTask`/`cancelJob`, `FileTask::pause`/
  `resume`, `OperationDialog::pauseRequested`, `FileOps::waitIfPaused`). The
  paused-download path is covered by `TestPreviewWindow`; the queue is recorded
  in the job report and Operations dock. This corrects the earlier survey,
  which wrongly listed queue and pause as missing.
- Dry-run transfer and destination-filesystem preflight (FAT32/exFAT/NTFS/
  ext4/HFS+/APFS size, name, character and metadata rules).
- Archives browsed as folders through libarchive (ZIP, 7z, tar family, ISO,
  ar, cpio), create/extract, split sets read-only. Extraction goes either to a
  fresh `<archive name> extracted` folder (`file.extract`) or next to the
  archive itself (`file.extractHere`), which is the plain action Dolphin,
  Thunar, Nautilus, Explorer and Files all offer under that name.
- SFTP, FTP, explicit and implicit FTPS and WebDAV/WebDAVS over libcurl, SMB
  through libsmbclient when it is present; credentials redacted in the UI.
  WebDAV supports PROPFIND listing with metadata and hidden-file filtering,
  GET/head, PUT (no overwrite unless replace is chosen), MKCOL, MOVE (refuses
  an existing destination), DELETE and recursive deletion. Covered by
  `tests/test_webdav.cpp` against `tests/webdav_test_server.py` (plain HTTP
  with Basic auth; WebDAVS uses the same code over TLS and is not exercised
  against a TLS server here).
- Checksums: SHA-256/SHA-1/MD5, plus interoperable SFV and GNU SHA-256
  manifests (create and verify).
- Duplicate finder (size, then partial, then full hash), folder compare with
  a diff view, text diff.
- Batch rename with a preview, all-or-nothing.
- Recursive folder sizes in the main Size column, counted on the background
  worker and sent in batches. The pass stops after 1000 folders or 200000
  entries, and Preferences (`view/folderSizes`) can turn it off, so a huge
  folder stays quick to browse. **Tools > Disk usage…** shows the recursive
  size of each subfolder and the largest files and folders in a tree on a
  worker thread with cancel. Covered by `tests/test_foldersizes.cpp` and
  `tests/test_diskusage.cpp`.
- Properties for a selection, permissions, folder properties, tree snapshot
  for size calculations.
- Command palette, configurable keys, Preferences, shortcut sheet.
- Shelf (a paned collection for staging copies), per-panel shell field, open
  terminal here, external tools.

Closed in the 29 December pass: hard-link creation (`file.hardlink`,
`FileOps::createHardLink`), safe symbolic-link creation
(`FileOps::createSymbolicLink`, used by `file.symlink`), and context-menu
entries for duplicate and both link commands. The queue/pause item from the
10 December survey was a documentation error, not a product gap; the code and
tests above are the correction.

Closed in the 30-31 December pass: recursive folder sizes in the main Size
column (background worker, token cancellation, Size sort uses the recursive
total, hidden files included, symlinks not followed), the `view/folderSizes`
setting with a work limit of 1000 folders and 200000 entries per listing, the
**Tools > Disk usage…** dialog with a subfolder tree and largest-items list,
and a fix to the Miller column width so the name column is no longer squeezed
to a few letters.

Closed in the 1 January pass: the Find results list is now a sortable table
(Name, Folder, Size, Modified) with multi-select and Open, Show in folder,
Copy path and Send to Shelf, and the name field supports glob and regular
-expression matching on both local and VFS searches. The earlier claim that
globs and regex were covered is now true. A stabilization pass on the same
day fixed invalid glob validation, inconsistent sorting of unknown sizes and
dates, missing folder and remote metadata, a server-password leak in the
Folder column, tooltip and Copy path, duplicate-Shelf messages and the
per-search task leak; each fix has an automated test. The same day's trash
pass fixed Empty trash ignoring per-volume trashes on Linux, FreeBSD and OpenBSD (the
home trash and every per-volume trash now go through the recovery bin, and a
raw name's relative volume record is resolved before Undo), and added the
WebDAV/WebDAVS backend above with a local test server; covered by
`TestFileOps::emptyTrashEmptiesVolumeTrashBases`,
`TestPreviewWindow::emptyingTheTrashEmptiesVolumeTrash` and
`tests/test_webdav.cpp`. The native trash follow-up closed the Windows and
macOS gaps: Windows Empty trash, Places Trash, listing and restore now use the
current user's real `$Recycle.Bin/<sid>` on every drive, and macOS Empty trash
and restore cover `~/.Trash` plus every mounted volume's `.Trashes/<uid>` bin,
removing each entry's sidecar record. Covered by
`TestFileOps::emptyTrashEmptiesFakeMacVolumeBins`,
`TestFileOps::emptyTrashEmptiesFakeRecycleBins`,
`TestFileOps::nativeTrashListingAndRestoreUseRealLocations`,
`TestFileOps::emptyTrashEmptiesNativeTrash` and
`TestPreviewWindow::emptyingTheNativeTrashThroughTheCommand`.

Not there yet, in the order that matters for a general audience, with the
reason each was skipped in this pass:

1. **Indexed content search.** Listista searches file contents by reading
   files (`SearchScan`); Nautilus and Windows use a persistent search index.
   Names, globs and regex are covered; instant content search over a home
   directory is not. Skipped: it needs an index store, invalidation on folder
   changes and a background indexing service, which is a separate subsystem,
   not a file-manager command.
2. **Directory synchronisation** with a preview of actions (compare exists;
   one-click sync does not). Skipped: overwriting changed files and deleting
   entries that exist on only one side is a destructive policy decision (which
   direction, what to delete, what to keep) that needs the user's choice; only
   the non-destructive compare is shipped.
3. **Permission/ACL editing beyond the POSIX mode bits** (Linux ACLs, macOS
   ACLs, Windows security descriptors). Skipped: no libacl/polkit or platform
   ACL test environment is available here, and the dialog is platform-specific.
4. **Thumbnails for video and documents**, and a thumbnail cache on disk.
   Skipped: video and document previews need ffmpeg/PDF/office tools that are
   not project dependencies or present in this build environment.
5. **A plugin/extension surface** for custom filesystems and columns. Skipped:
   it is an architecture-level API and sandbox decision, not a single gap.
6. **Native macOS/Windows packaging polish** (dmg, bundled Qt runtime).
   Skipped: release/packaging work, not application behaviour.
7. **A merged shell-style Recycle Bin/Trash view.** Windows reads the current
   user's `$Recycle.Bin/<sid>` folders directly, so items show their stored
   `$R…` names and other users' bins are not enumerated; on macOS the Places
   Trash row opens `~/.Trash` and per-volume `.Trashes/<uid>` bins are covered
   by Empty trash and Restore but are not merged into one virtual list. This
   is the remaining platform limit, not a freedesktop-layout fallback.

## Performance: what is measured

Everything below is measured on this machine (Ubuntu 24.04 container, Qt
6.12.1, GCC, `-O2`), with small standalone benchmarks against the same source
files the application uses. They are order-of-magnitude numbers, useful for
spotting regressions, not marketing.

### Repainting a thumbnail grid

The thumbnail delegate used to ask a fresh `QMimeDatabase` whether each row
was a picture on every paint. That is a header read per row per repaint:

| 1,000 rows, 5 repaints | before | after |
| --- | --- | --- |
| MIME decision | 620 ms | 108 ms |

After: the answer is cached per file version (path, size, mtime), so the cost
is paid once per file and repaints are hash lookups. The same change made the
database object a shared static instead of one per row.

### Sorting names

The name column now compares numbers as numbers. On 20,000 names:

| Data | plain case-insensitive (before) | numeric-aware (after) |
| --- | --- | --- |
| `IMG_<n>.jpg` (digits) | 10 ms | 12 ms |
| letter-only names | 24 ms | 34 ms |

Sorting a whole 20,000-entry folder therefore costs about 10 ms more than
before, once per load, in exchange for the order every other manager shows.
Names without digits take a fast path that is a plain case-insensitive
compare; the extra time is the digit scan that decides which path to take.

### First rows of a very large folder

A folder of 100,000 entries took 1.2-2.4 s to show anything, because the whole
listing waited for a stat of every entry. A local folder with 2,000 or more
names now publishes the names from one directory read first (POSIX `readdir`,
Windows `FindFirstFileW`), and the full listing replaces them when the metadata
is ready. The order, sizes and kinds of the
settled listing are unchanged: the provisional rows are only an early paint.

Measured on this machine, Release build, tmpfs folder, three runs. Two
figures:

- **First frame.** Process start to the first row on screen, with a temporary
  paint timer in both builds (removed afterwards). This is the number a person
  sees.
- **First rows.** What the shipped code prints with `LISTISTA_LOG_LOAD_MS=1`
  ("first rows for <folder>: N rows in M ms"). It measures from the start of
  the scan, so it is lower than the first frame; it is the number you can
  reproduce.

| Entries | First frame, before | First frame, after | First rows, after (3 runs) | Settled listing (before → after) |
| --- | --- | --- | --- | --- |
| 100,000 | 1999 (1725-2408) | 110 (105-114) | 51, 52, 57 | 1942 (1688-2337) → 1961 (1688-2123) |
| 500,000 | 7921 (7677-9368) | 362 (358-419) | 252, 273, 289 | 7615 (7615-9296) → 6903 (6691-7699) |

The settled listing at 500,000 entries stays in the same range as before; the
extra readdir pass is inside the run-to-run spread here, so it is not a cost
you can measure on this machine. The first row arrives about 20 times sooner.
There is no provisional pass for a folder under 2,000 entries, so ordinary
folders paint exactly as before.

### First listing of a big folder

Every panel used to list its folder twice: once for the visible list and once
for a Miller column stack that was not on screen. The hidden stack was fed by
`Panel::navigateTo()` on every navigation, so the wait was paid on startup and
on every folder change. Measured on this machine (Release build, tmpfs folder,
`LISTISTA_LOG_LOAD_MS=1 listista --path <folder>`, best of three):

| Entries | before (two listings) | after (one listing) | change |
| --- | --- | --- | --- |
| 20,000 | 469–538 ms | 271–286 ms | about 45% less |
| 100,000 | 2052–2528 ms | 1221–1388 ms | about 40% less |

The column stack is now fed when it is shown (`setMillerView()` reads the
panel's URI), which also means a panel in the icon or details view does no
work for a view nobody is looking at. Sorting is not the cost: the name pass
is 21–29 ms for 20,000 rows and 122–161 ms for 100,000.

### Thumbnail arrival

A remote or archive thumbnail arriving used to walk the whole listing to find
its row. It now uses an index built on demand, so K photos arriving into an
N-row folder cost K lookups instead of K×N.

### The checked-in listing benchmark (10 December 2026)

`tests/bench_listing.cpp` is part of the tree now, built by `tests/CMakeLists.txt`
and run by every CI job (Linux, macOS, Windows, FreeBSD, OpenBSD) after the suite, so each
platform records its own numbers in its job log. It builds its tree with the
same fixtures the listing suite uses (`tests/listingfixtures.h`, moved out of
`test_listingedge.cpp`), so the shapes are identical:

- a folder of 20,000 files, opened cold and again warm;
- a tree of 20 folders whose path is 325 characters — longer than `MAX_PATH` —
  with 200 files in the deepest folder.

Each open goes through the real `DirModel` and prints one line per shape:

```
BENCH folder=large entries=20000 first-row-ms=.. full-ms=.. path-length=..
BENCH folder=large-second entries=20000 first-row-ms=.. full-ms=.. path-length=..
BENCH folder=deep entries=200 first-row-ms=.. full-ms=.. path-length=325
```

`first-row-ms` is the wait until the model publishes rows (the provisional
paint for a large folder, the finished listing for a small one); `full-ms` is
the wait until sizes, dates and kinds are all there. The binary is not a ctest
test: a slow machine records slow numbers instead of failing the suite.

Measured here (Ubuntu 24.04 container, 4 shared vCPUs, Release build):

| Shape | first row | full listing |
| --- | --- | --- |
| 20,000 entries, cold | 27–350 ms | 0.9–4.2 s |
| 20,000 entries, second open | 6–121 ms | 0.4–3.3 s |
| 200 entries at depth 20 (325 chars) | 5–274 ms | 5–274 ms |

The spread is the machine: one build on one folder varies by three to four
times between runs, and the isolated probe below agrees with the low end. Read
these as order-of-magnitude, and compare a platform against itself rather than
against another platform's job.

### The metadata read: measured and reverted (10 December 2026)

Inside the worker, a 20,000-entry listing spends 0.3–0.5 s in the readdir pass,
0.05–0.1 s sorting, and the rest reading metadata one entry at a time. A
per-call probe suggested Qt's `QFileInfo` costs three to five directory calls
per entry (`isDir`, `size`, `lastModified`, `isSymLink`, `exists` each fill
metadata of their own) and that one `stat` per name would be cheaper:

| 20,000 entries | probe time |
| --- | --- |
| `entryInfoList` alone | 46 ms |
| `isDir` + `size` + `lastModified` | 411 ms |
| … + `isSymLink` | 463 ms |
| … + `exists` | 547 ms |
| one `stat` per name | 270 ms |

`LocalBackend::list` on Unix was changed to do exactly that: names from one
`entryList`, then one `lstat` per entry (one `stat` more only for a symbolic
link, to reach its target).

The shipped loop never paid the probe's price. It makes one metadata call per
entry: the first `isDir` or `size` question fills a `QFileInfo` from
`entryInfoList`, and the later `lastModified`, `isSymLink` and `exists` calls
read that cached answer instead of asking the kernel again. The 547 ms came
from five fresh `QFileInfo` objects per entry, which the real code never
creates.

So both loops were compiled against the same source and run on the same folder,
back to back, swapping the order every round so neither side inherits the
machine's drift. 20,000 empty files, warm, 21 and 41 rounds on tmpfs and 11 and
21 on the host-backed mount. The rows were identical in every run (same names,
kinds, link flags, sizes, dates and unreadable flags, checked by fingerprint):

| Filesystem | rounds | new `lstat` median | old `QFileInfo` median | paired median | new faster in |
| --- | --- | --- | --- | --- | --- |
| tmpfs (`/dev/shm`) | 21 | 246.5 ms | 250.6 ms | −6.2% | 13 of 21 |
| tmpfs (`/dev/shm`) | 41 | 258.4 ms | 246.4 ms | +5.0% | 18 of 41 |
| 9p host mount (`/tmp`) | 11 | 406.8 ms | 422.1 ms | −2.4% | 7 of 11 |
| 9p host mount (`/tmp`) | 21 | 612.2 ms | 585.9 ms | +1.9% | 8 of 21 |

The paired median changes sign between runs of the same pair, and none of these
counts is a result on its own. There is no win outside the noise on either
filesystem, so the change was reverted: `LocalBackend::list` went back to the
`entryInfoList` loop, and the benchmark stays.

It has since come back for a different reason. Qt's own listing drops a
filename that is not valid UTF-8, and a file `ls` shows must not be invisible in
the window. The Unix backend now reads the names with `readdir` — it needs the
raw bytes for that — and stats each one. The numbers above still say that this
loop is no faster; it is there for correctness. See the adversarial cases in
`docs/TODO.md`.

Such a name is now shown as its own escaped row, and can be renamed, deleted,
opened, copied, moved and put in the trash, all by the bytes `readdir`
returned, with Undo and the recovery bin keeping the same bytes. A copy onto a
taken name asks the ordinary Replace, Skip or Keep both question. What is still
refused is a drag to another application and a destination that is an archive or
a server; what closing those would cost is written down in `docs/TODO.md`.

There is no real disk here to test on: this container has no block device.
`/dev/shm` is tmpfs, and `/` and `/workspace` are 9p mounts of a host directory
(a loop-mounted ext4 image is not permitted), so the second filesystem has a
real round trip per metadata call but no seek or rotation. It shows the largest
spread and, like tmpfs, no difference. The same probe on an ordinary laptop SSD
is still worth running; the result on this machine does not predict it.

An earlier end-to-end A/B of the two complete binaries, five alternating runs
each, had already said the same: 3860 vs 3571 ms cold, 3036 vs 3090 ms warm,
161 vs 167 ms to the first row. That was inside the spread, and it is why no
end-to-end speedup was ever claimed for this change.

### Current re-measurement (29 December 2026)

Release build on this machine (Ubuntu 24.04 container, Qt 6.12.1, GCC, four
shared vCPUs, tree in the system temporary folder). Commands:

```sh
python3 tools/bench.py --rounds 5 --listista build/tests/bench_workload
./build/tests/bench_listing
```

| Workload | Listista | Reference on the same run |
| --- | ---: | --- |
| Enumerate 20,000 files (`LocalBackend::list`) | 79 ms | `find -printf '%f %s %T@'` 45 ms |
| Recursive name search, 20,000 files | 18 ms | `find -name` 16 ms |
| Copy 5,000 × 1 KiB (50 folders) | 270 ms | `cp -a` 84 ms; `rsync -a` 172 ms |
| Copy one 64 MiB file | 82 ms (780.5 MB/s) | `cp -a` 35 ms |

`lf` and `ranger` were skipped in this window (`pyte` is not installed), and
`fd` is not installed either; the 13 December rows for those tools in
`docs/BENCHMARKS.md` are historical measurements, not rerun here.

The copy phase table for the 5,000-file run (same `tests/copy_job --timing`
instrumentation as in `docs/BENCHMARKS.md`): tree walk 31.5 ms, open 43.6 ms,
write 14.7 ms, hash 3.1 ms, read-back 11.5 ms, rename 28.3 ms, unattributed
115.2 ms. For the 64 MiB file: read 14.2 ms, write 27.9 ms, hash 39.5 ms.
`tests/bench_listing` on 20,000 entries: first row 25 ms / full listing 187 ms
cold, 15 ms / 143 ms on the second open; 200 entries at depth 20 (325-char
path): 5 ms first row and full.

How to read these numbers:

- Listing and search are in the same range as the reference tools: first row
  is 25 ms for 20,000 entries, full metadata 187 ms, recursive name search
  within 2 ms of `find`. Metadata work is on the `DirWorker` thread, not the
  UI thread; search runs in `SearchTask`.
- Small-file copy is 3.2× `cp -a` and 1.6× `rsync -a` in this window. The
  gap is the durability path (every file fsynced, read back and SHA-256
  checked) plus 115 ms of unattributed per-item bookkeeping, 43.6 ms of opens
  and 31.5 ms of tree walk. Earlier paired windows in `docs/BENCHMARKS.md`
  measured the same code faster than `rsync`/`cp`; the sandbox drifts, so only
  same-window comparisons are meaningful. Closing the rest would need either
  dropping guarantees (a product decision) or a deeper rewrite of the per-file
  bookkeeping, and was not attempted here.
- The 64 MiB copy is 2.3× `cp -a`; 39.5 ms of its 82 ms is the two SHA-256
  passes that `cp` does not do.
- No synchronous directory I/O was found on the UI path in these workloads:
  listing is in `DirWorker`, search in `SearchTask`, and copy in `FileTask`.

## What to measure next

`docs/BENCHMARKS.md` records what is measured now: enumeration of 20,000
entries, recursive name search and bulk copy against `find`, `fd`, `cp`,
`rsync`, `lf` and `ranger`, with medians over paired rounds. In the 29
December environment only `find`, `cp` and `rsync` were installed, so the
`lf`/`ranger`/`fd` columns were not rerun. Still unmeasured:

- cold and warm listing of 1M entry folders (10k, 100k and 500k are measured
  on tmpfs: see "First listing of a big folder" and "First rows of a very
  large folder");
- listing and copy over a slow network share, and on a real disk;
- startup to first painted row;
- scroll frame time in the thumbnail grid.

Each of these is a benchmark worth adding under `tools/` so a change can be
compared instead of argued about.
