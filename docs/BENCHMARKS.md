# Measured against the field: capability and speed

Last updated: 2027-01-01.

This is the answer to one question: how does Listista compare with the file
managers people actually use, on capability and on speed? The numbers below
come from two commands on this machine, `tools/bench.py` and `tools/bench_copy.py`,
each on a tree that it builds and removes itself. Every "Listista has" says
which class or test in this tree has it.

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

The copy-only comparison of the same two builds, which the durability section
records instead of the paired window:

```sh
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/compare_copy.py \
    --before /tmp/before-build/tests/bench_workload --runs 20 --rounds 5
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

## The numbers (13 December 2026)

Two paired comparisons of the copy, in the order they were made. Each has its
before column built from a named commit, runs both builds on the same tree in
the same window, swaps their order every paired round, and takes seven pairs
with one warm-up round each. Read a row against the reference in its own table,
not against a number from another one.

### The copy work, first window

The before column is `911791cc`, the commit before the copy work; the after
column is the copy work that followed it. This window was slow for the sandbox:
its own `cp -a` took 914 ms here and 792 ms an hour earlier.

| Operation | before | after | Reference | Reference ms | Note |
| --- | ---: | ---: | --- | ---: | --- |
| copy 5,000 × 1 KiB | 1,583 ms | **840 ms** | `cp -a` | 914 ms | Listista hashes, fsyncs and reads back every file |
| copy 5,000 × 1 KiB | 1,583 ms | **840 ms** | `rsync -a` | 960 ms | no verification |
| copy one 64 MiB file | 195 ms | 173 ms | `cp -a` | 90 ms | 308 MB/s through the verified path |

A copy of many small files was **faster than both reference tools** while it
still hashed, fsynced and read back every file. The same change measured 1.4×
and 1.7× faster in two other paired windows (1,559 → 1,116 ms and 750 → 455 ms).
The single large file improved only 11%, and "Where a copy's time goes" below
shows that the rest of it is the two SHA-256 passes.

### The durability change: what it costs

That copy work synced the destination folder once at the end of the job, which
left the names of a whole job exposed to a power loss. The copy now syncs the
folders holding unsynced names after at most 32 published names or 100 ms
(see "Does a crash lose a file that was reported complete?"). Before is
`8c0d6006` (the copy work, folder synced at job end); after is this change,
which syncs 200 times instead of once for the same 5,000 files.

The full paired harness is the wrong place to read that cost, because its
window drifts and moves rows whose code did not change. The recorded cost comes
from a copy-only comparison instead: `tools/compare_copy.py` reads only the two
copy lines of `tests/bench_workload`, builds the same tree, and alternates the
two builds on it, 20 runs of each, 5 copies per run in each binary's own
process. Two such comparisons, run one after the other:

| Copy | Comparison | before | after | difference |
| --- | --- | ---: | ---: | ---: |
| 5,000 × 1 KiB | first | 576 ms | 593 ms | +17 ms |
| 5,000 × 1 KiB | second | 680 ms | 642 ms | −38 ms |
| one 64 MiB file (control) | first | 170 ms | 180 ms | +10 ms |
| one 64 MiB file (control) | second | 147 ms | 149 ms | +2 ms |

The 64 MiB row is the control: this change adds three folder syncs there, so
its difference is noise. The small-file row moves by +17 ms in one comparison
and by −38 ms in the other, so its sign is not stable either. What the change
costs is also measured inside the job: `fsync-dir` went from 0.3 ms to
**3.0 ms** for the 5,000-file job, 200 folder syncs at 15 µs each, which is
0.5% of the job. The bound is free at this size.

### The window the paired comparison ran in

The paired harness ran in the window below, and the phase tables and the rest
of the harness table further down come from it. It is kept for that reason
only: its copy columns drifted, and its own `cp -a` took 779 ms, so they are not
the cost of this change.

| Operation | before | after | Reference | Reference ms | Note |
| --- | ---: | ---: | --- | ---: | --- |
| copy 5,000 × 1 KiB | 714 ms | 864 ms | `cp -a` | 779 ms | Listista hashes, fsyncs and reads back every file |
| copy 5,000 × 1 KiB | 714 ms | 864 ms | `rsync -a` | 528 ms | no verification |
| copy one 64 MiB file | 172 ms | 197 ms | `cp -a` | 63 ms | 337 MB/s through the verified path |

Rows whose code did not move drifted with it too: search 12 → 19 ms, and the
64 MiB copy 172 → 197 ms although it gains only three folder syncs. That is why
this table does not carry the cost.

### The rest of the harness, same window

| Operation | before | after | Reference | Reference ms | Note |
| --- | ---: | ---: | --- | ---: | --- |
| enumerate 20,000 | 147 ms | 148 ms | `find -printf %f %s %T@` | 69 ms | path unchanged: the control row |
| search 20,000, name | 12 ms | 19 ms | `find -name` | 26 ms | 20 matches, same set |
| search 20,000, name | 12 ms | 19 ms | `fd`, 4 threads | 21 ms | 20 matches, same set |
| list 20,000 (TUI) | 147 ms | 148 ms | `lf` r32 | 351 ms | `lf` frame 332 ms, includes process start |

Enumeration is the control: its code did not change and it came out even
(147 → 148 ms). The search row moved 12 → 19 ms in a window where enumeration
was steady, so treat that pair as noise; the search code did not change since
the 14 ms recorded an hour earlier. Recursive search is still the fastest name
search here apart from `fd` at four threads, which is within a few
milliseconds of it.

Earlier numbers on the same shape of machine, for context: a 100,000-entry
listing through the model was 672 ms against `lf` 710 ms (`docs/TODO.md`,
"Measured against ranger and lf").

## The copy against cp and rsync: four workloads, verified

`tools/bench_copy.py` copies the same tree four ways and five shapes, through
the job Listista runs (`tests/copy_job`, which calls `FileOps::copyAllResult`)
and through `cp -a` and `rsync -a`. Each workload is built fresh in `/dev/shm`,
the tools run interleaved in the same round, one warm-up round precedes the
timed ones, and the table holds the median of five rounds. After **every** run
the destination is compared with the source: file names (not folder names,
which a copy into an existing folder renames by design), bytes, symlink
targets, pipe types and modes must match. A fast copy that wrote anything else
fails the run; nothing is reported as a win unless it passed.

```sh
cmake --build build --target copy_job
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista build/tests/copy_job
# and the price of the second hash, measured in the same rounds:
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista build/tests/copy_job --hash-experiment
```

The `flat` workload is Select All: every one of its 5,000 files is handed to
the job as its own source, so `cp` and `rsync` get the same 5,000 paths in the
same round instead of the folder. For a folder copy `cp` is much faster with
one argument; with 5,000 it stats each one and takes 1,057 ms here.

| Workload | Items | Listista | before | `cp -a` | `rsync -a` |
| --- | ---: | ---: | ---: | ---: | ---: |
| 5,000 × 1 KiB in 50 folders | 5,000 | 927 ms | 1,046 ms | 1,093 ms | 771 ms |
| 5,000 × 1 KiB selected, one folder | 5,000 | 981 ms | 1,513 ms | 1,057 ms | 547 ms |
| one 256 MiB file | 1 | 778 ms | 771 ms | 250 ms | 836 ms |
| 120-level tree, 3 files per level | 360 | 144 ms | 279 ms | 91 ms | 1,010 ms |
| pipes, symlinks, empty and small files | 200 | 50 ms | 68 ms | 26 ms | 76 ms |

`before` is `778ab230`, built in a worktree and given the same `copy_job`
driver, so only the library code differs. Both binaries run on the same tree in
the same round; the sandbox drifts by up to 2× between windows, so the
reference columns in one row are the only numbers to read against each other.
All five rows passed the correctness check on the shipping build.

What the table says:

- **Small files and Select All are comparable or better.** Listista copies
  5,000 files in 50 folders faster than `cp -a` (927 vs 1,093 ms) and 1.2×
  behind `rsync`, while hashing, fsyncing and reading back every byte. Selecting
  the 5,000 files individually costs 54 ms more than copying the folder (981 vs
  927 ms), and beats `cp` with the same argument list.
- **One large file is 3.1× `cp`.** The job's own timers on this file in the
  same window split it as read 97 ms, write 309 ms, hash as it is written
  170 ms, readback 216 ms (reading and hashing again), and under 1 ms for
  everything else. Hashing is about 290 ms of the 778 ms: it is what the
  verification promises. Removing the second hash is a product decision, not a
  fix; its price was then measured (226–246 ms), and moving it to a second core
  returned 133–137 ms without dropping it. Both are at the end of this section.
- **The deep tree is 1.6× `cp` after the fix, down from 3.1×.** `cp` walks 120
  folders with no per-level path resolution; Listista was resolving the source
  and destination path for every folder.
- **The special tree is 1.9× `cp` at 50 ms.** 16 ms of that is process start
  (`copy_job` against `cp` measured empty: 16.3 vs 8.1 ms), and the rest is the
  verified path's per-entry work on 200 entries. In absolute terms it is 24 ms.

### The fixes this measurement produced

| Change | Workload | before → after | Why it is safe |
| --- | --- | ---: | --- |
| Carry the canonical source and destination paths down a recursive copy instead of resolving them for every folder (`copyRecursivelyImpl` in `src/fileops.cpp`) | deep tree | 279 → 144 ms | The guard answers the same question with one resolution per top-level source plus one for each merged folder; `copyFolderWhoseDestinationLinksInsideIsRefused` covers the merge path |
| Ask whether the destination name is taken (one `lstat`) before the symlink-aware identity check, in the per-item check and in `TransferPlan::validate` | Select All, small | 1,513 → 981 ms; 1,046 → 927 ms | A name that is not there cannot be the source; the comparison still runs whenever the name exists or is a symlink |
| Index selected sources by device and inode on Unix and skip the canonical-path lookup, in both directions | Select All | inside the row above | A device/inode pair identifies a file by every route to it; Windows keeps the canonical path, which is its only identity |

Every fix keeps the atomic final-name rule and the verification in place: the
tests above run against the same code, and `tools/crashcopy.py` still passes.
The first change also has a new case in `tests/test_fileops.cpp`
(`copyFolderWhoseDestinationLinksInsideIsRefused`), which merges into a folder
whose destination links back inside the source and requires the copy to be
refused.

### What hashing once instead of twice would save, measured

The job writes a staged file, hashes the bytes as they are written, fsyncs the
file, reads it back, hashes that and compares, and only then renames it into
place. That is the guarantee `docs/DURABILITY.md` states and the crash test
exercises, and it is the one place where the 256 MiB row could get much closer
to `cp -a`. So the price of the second hash was measured, not estimated.

`tools/bench_copy.py --hash-experiment` adds two Listista rows to every round,
with the same job on the same tree: `Listista once` takes no read-back, and
`Listista read-back` reads the staged file back without hashing it. The shipped
row, with both hashes, runs beside them in the same round, and every row is
still compared with the source byte for byte. The switch is
`tests/copy_job --readback`; the application cannot reach either extra mode,
and `FileOps::Progress::readback` defaults to the shipped verification.

| One 256 MiB file, median of a round of 5 | wall time | against shipped |
| --- | ---: | ---: |
| Listista, hashed twice (shipped) | 849 ms | — |
| Listista, read back without the hash | 661 ms | −188 ms |
| Listista, hashed once, no read-back | 623 ms | −226 ms |
| `cp -a`, same round | 431 ms | |

A second window of 7 rounds repeated the result: 823 / 602 / 577 ms with
`cp -a` at 354 ms. The saving is therefore 27–30% of the copy, 226–246 ms on
this host. The job's own timers in the same rounds say where it comes from: the
read-back phase is 218–235 ms with the hash and 21 ms without it, so about
200 ms is SHA-256 of the second pass and about 21 ms is the read itself.

The other workloads show no repeatable change: on 5,000 small files the three
rows differ by 13–70 ms in both directions, which is this host's noise, because
hashing 1 KiB costs less than the read-back call around it.

What this decides:

- Hashing once is a real saving of about a quarter of the copy, and it still
  does not reach `cp -a`: 577–623 ms against 354–431 ms, 1.4–1.6× its time.
  About 575 ms of the row is the write path and the first hash, which `cp` does
  not pay, so the second hash alone cannot close the gap.
- The gap would need a different write path, not a weaker check. The read-back
  hash is the only part of the copy that can report a read error or a torn
  page; without it a damaged file takes its final name silently.
- Whether that guarantee is worth 226–246 ms on a large file is a product
  decision. This measurement does not change the code: the shipped path still
  hashes twice, and `tools/crashcopy.py` still passes.

### Hashing the read-back on a second core, built and measured

The third option is now the shipped path for a file of 4 MiB or more. The copy
queues each 256 KiB chunk to a worker thread as it writes it, and the worker
reads that chunk back and hashes it while the copy writes the next one. The
copy joins the worker at the end of the file, before the fsync. Both hashes are
still taken and still compared, and the name is still published only on a
match; because the read-back now runs behind the write instead of after it, the
copy stops paying for it. Small files keep the inline read-back: on a 1 KiB
file the hand-over costs more than the read it removes, and that path is already
faster than `cp` and `rsync`.

| One 256 MiB file, median of a round | window 1 (5 rounds) | window 2 (7 rounds) |
| --- | ---: | ---: |
| Listista, read-back after the write (`b8fbf0c9`) | 447 ms | 489 ms |
| Listista, read-back on a second core | **310 ms** | **356 ms** |
| Listista, hashed once, no read-back | 281 ms | 324 ms |
| Listista, read-back without the hash | 305 ms | 338 ms |
| `cp -a`, same rounds | 127 ms | 136 ms |

The change returns **137 ms (31%)** in the first window and **133 ms (27%)** in
the second. The job's own timer says where it went: `PHASE readback` is **0.1
ms** for the shipped row, and that is the join, not the check — the read and its
hash ran behind `write` (105 ms) and the write-time `hash` (154 ms) and never
appear in the copy's thread. In the earlier window the same phase measured the
inline read-back at 218–235 ms.

The check is the same check, not a weaker one. Every byte written is queued,
read back through a second handle, hashed in the order it was written and
compared with the digest of the bytes the copy read from the source. A read
that comes short fails the item, and the file is still fsynced before its name
is published. Every row above passed the byte-for-byte compare of the whole
tree, and the new case `copyVerifiesALargeFileOnASecondCore` in
`tests/test_fileops.cpp` copies a file just above the threshold and compares all
its bytes. The read-back is also closed before the rename, because Windows will
not replace a file another handle has open.

`tools/crashcopy.py` with `tests/copy_job --files 5000` still passes on this
build: every file the job reported complete was exact after the kills at 10%,
50% and 90% and after `JOB-OK`, and the 64 MiB name was absent in all three
kills inside its write. The whole suite (73 tests) passes.

The cost is one worker thread per thread that copies, one queue entry per
256 KiB, one extra open of the staged file per large file, and a hand-over per
file over the threshold. Files below it do not enter the path: the 5,000 ×
1 KiB rows were 400 vs 400 ms in the first window and 452 vs 425 ms in the
second, in a window where the unchanged references moved the same way (`cp -a`
386 → 429 ms for the same tree), so the sign is this host's noise.

What is left of the gap is no longer the second hash. The row is now read 40 ms,
write 128 ms and write-time SHA-256 174 ms; `cp -a` does only the write. Moving
that first hash to a core of its own is a different change, and it would face
the same queue.

```sh
# the shipped path against the copy before this change, same tree, same round
git worktree add /tmp/before b8fbf0c9
cmake -S /tmp/before -B /tmp/before-build -DLISTISTA_BUILD_TESTS=ON \
    -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/before-build --target copy_job --parallel 4
cmake --build build --target copy_job
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista build/tests/copy_job --before /tmp/before-build/tests/copy_job \
    --hash-experiment
```

## Where a copy's time goes

`FileOps::CopyTiming` (`src/fileops.h`) adds up the time of each phase. A caller
opts in by putting one in `FileOps::Progress::timing`; nothing in the application
does, so the shipped path pays one pointer test per phase. Only the benchmark
and the two durability cases in `tests/test_fileops.cpp` set it.
`tests/bench_workload` passes one for the two copy workloads and prints a
`PHASE` line per round, so these numbers come from the same rounds as the
totals. `tools/bench.py` prints the table below on every run.

Each table is one window: the first is the path as it was, measured with the
same timers before any of the fixes; the second is the path as it ships. Each
column is the median of its rounds, so a phase can miss the window's total by a
few percent: it is the median of sums, not the sum of medians.

**Before, 5,000 × 1 KiB (total 741 ms):**

| Phase | ms | share |
| --- | ---: | ---: |
| per-file identity check (`samePath` + existence) | 171.0 | 23% |
| metadata read (`readMetadata`) | 80.4 | 11% |
| readback verification | 79.8 | 11% |
| metadata apply (`applyMetadata`) | 78.4 | 11% |
| rename (each with its own folder fsync) | 77.7 | 10% |
| unattributed (Qt objects, per-item bookkeeping, close) | 74.5 | 10% |
| source read (data + the read that finds EOF) | 61.9 | 8% |
| open source and staged file | 45.1 | 6% |
| per-file flush | 31.9 | 4% |
| walking the tree to size the job | 11.1 | 2% |
| special-file `lstat` | 9.5 | 1% |
| destination folder listing | 4.2 | 1% |
| write to the staged file | 7.2 | 1% |
| fsync of the staged file | 4.7 | 1% |
| SHA-256 of the bytes as they are written | 3.6 | <1% |

**After, 5,000 × 1 KiB (total 864 ms in the paired window, `cp -a` 779 ms):**

| Phase | ms | share |
| --- | ---: | ---: |
| unattributed (Qt objects, per-item bookkeeping, close) | 189.2 | 22% |
| metadata read (`llistxattr` plus the caller's stat) | 147.2 | 17% |
| open source and staged file | 92.3 | 11% |
| source read (one read per chunk, no EOF probe) | 87.9 | 10% |
| rename | 86.1 | 10% |
| metadata apply (one `futimens`, one `chmod`) | 84.2 | 10% |
| write to the staged file (unbuffered) | 73.7 | 9% |
| readback verification (`pread`, exactly the bytes written) | 32.3 | 4% |
| per-file identity check | 21.4 | 2% |
| walking the tree to size the job | 18.9 | 2% |
| fsync of the staged file | 12.5 | 1% |
| destination folder listing | 9.2 | 1% |
| SHA-256 of the bytes as they are written | 5.7 | 1% |
| **folder syncs: 200 of them, one per 32 published names** | **3.0** | **<1%** |
| per-file flush | 0.3 | <1% |
| special-file `lstat` (the caller already knows) | 0.0 | 0% |

**After, one 64 MiB file (total 197 ms, same window as the 864 ms above):**

| Phase | ms | share |
| --- | ---: | ---: |
| readback verification (read 64 MiB, hash it) | 67.9 | 34% |
| SHA-256 of the bytes as they are written | 65.8 | 33% |
| write to the staged file | 46.9 | 24% |
| source read | 19.2 | 10% |
| open, metadata, rename, folder sync | 0.7 | <1% |

The two hashing passes are 134 ms of the 197 ms, and the work a copy does
besides verification is about 63 ms, which is **no more than `cp -a`'s 63 ms**
in the same window. The remaining difference from `cp` is the digest check
itself: SHA-256 of the file once as it is written and once as it is read back.
That table was measured before the read-back moved to a second core; from a file
size of 4 MiB the second pass now runs behind the write, which took 133–137 ms
back from the 256 MiB row (see the measurement above). The first pass, over the
bytes as they are written, is still on the copy's thread.

### What was changed, and what each change was worth

| Change | Evidence |
| --- | --- |
| Sync the folders that hold unsynced names after at most 32 names or 100 ms, and at the end of the job, instead of once at the end | `fsync-dir` 0.3 → 3.0 ms for 200 syncs; copy-only comparison, 20 runs of each build: 576 vs 593 ms and 680 vs 642 ms, with the unchanged 64 MiB row at +10 and +2 ms |
| Ask whether the destination exists (one `lstat`) before the identity check (`samePath`, canonical paths), not after | identity check 171 → 19 ms, 23% → 2% |
| One cross-platform existence test becomes one `lstat` on Unix instead of `exists()` + `isSymLink()` | inside the line above; two syscalls become one per file |
| Sync the destination folder once per job instead of once per file | folder fsync 0.3 ms for the job against about 5 µs × 5,000 files, measured directly by `bench_workload` (`dir-fsync`) |
| Write unbuffered and retry a short write, so there is no per-file flush copy | flush 31.9 → 0.4 ms; the write syscall moves into the write phase |
| Carry metadata through the descriptor the copy still has open, and set both times with one `futimens` | removes an open and a close per file and one time syscall; metadata apply 78.4 → 100.0 ms **in a slower window**, which is why the paired total, not this column, is the claim |
| Take the source size from the caller's stat, so the last read reaches the end instead of being followed by a read that can only return zero | source read 61.9 → 89.5 ms in the slower window with one syscall per file fewer; a source that ends early now fails the item instead of publishing a short copy |
| Read the staged file back with `pread` at an offset instead of `seek` then `read` | readback 79.8 → 30.5 ms (two syscalls become one per file) |
| Read back exactly the bytes written, not one more | inside the readback row |
| Skip the special-file `lstat` when the caller's `QFileInfo` already says it is a regular file | 9.5 → 0.0 ms |

The guarantee is unchanged: every file is hashed as it is written, fsynced,
read back, hashed again and compared before its name is published, and a failed
check removes the staged file and leaves any existing destination untouched.
The name is made durable by syncing the folder that holds it, and that sync is
batched: a job in flight can have at most 32 published names that no folder
sync covers yet, and a name never waits longer than 100 ms. The section below
has the crash test behind that number.

## Does a crash lose a file that was reported complete?

`tools/crashcopy.py` and `tests/copy_job` answer it by running a real bulk copy
and killing it. `copy_job` passes 5,000 individual files to
`FileOps::copyAllResult` and prints `DONE` for every item the job reports
complete; the script reads those lines, sends SIGKILL at 10%, 50% and 90% of
them, once after the job printed `JOB-OK`, and three times inside the write of a
64 MiB file that the list puts last, so the kill lands in the data path and not
between two files. After every kill it checks, for each reported file, that the
name exists, the size matches and the SHA-256 matches the source, then fsyncs
each of those files and the folder and checks again. It also counts the staged
files a kill leaves behind and removes every tree it made.

| Build | Kill point | Reported | Missing | Truncated | Different |
| --- | --- | ---: | ---: | ---: | ---: |
| `8c0d6006`, folder synced only at job end | 10% | 500 | 0 | 0 | 0 |
| `8c0d6006`, folder synced only at job end | 50% | 2,500 | 0 | 0 | 0 |
| `8c0d6006`, folder synced only at job end | 90% | 4,500 | 0 | 0 | 0 |
| `8c0d6006`, folder synced only at job end | after `JOB-OK` | 5,000 | 0 | 0 | 0 |
| This commit, folder synced every 32 names | 10% | 500 | 0 | 0 | 0 |
| This commit, folder synced every 32 names | 50% | 2,500 | 0 | 0 | 0 |
| This commit, folder synced every 32 names | 90% | 4,500 | 0 | 0 | 0 |
| This commit, folder synced every 32 names | after `JOB-OK` | 5,000 | 0 | 0 | 0 |

So a killed job loses no file it reported complete, on both builds. That is not
luck: every file is fsynced before its rename, and `rename` is atomic, so the
name either points at the old file or at the complete new one. The kill test
does **not** show more than that, and it is important to say why: SIGKILL ends
the process, not the machine. The pages it wrote and the directory entries it
renamed are still in the page cache and in the filesystem, so a test on a
machine that stays up cannot observe an unsynced name.

### A kill inside a 64 MiB write

The small files are fsynced before their rename, so a kill between them can
only show the old name or the complete new one. A kill in the middle of a large
write is the harder case, and the script produces it: after the 5,000 small
files are reported, it watches the staging file in the destination folder and
sends SIGKILL when that file reaches 25%, 50% and 75% of the source size. The
check is not "the name and the contents" but the only two states a reader may
see: the destination name is **absent**, or it is a complete file whose size and
SHA-256 match the source. A half-written `.listista-` staging file may stay
behind, and the script counts it.

| Kill inside the 64 MiB write | Staging file at the kill | Reported files | Their check | Destination name | Staged left |
| --- | ---: | ---: | --- | --- | ---: |
| 25% | 16.0 MiB | 5,000 | all exact | absent | 1 |
| 50% | 33.5 MiB | 5,000 | all exact | absent | 1 |
| 75% | 49.0 MiB | 5,000 | all exact | absent | 1 |

In all three kills the destination name was absent, which is one of the two
accepted states; the other appears in the `JOB-OK` run above, where the name was
there as a complete 64 MiB file with the source's SHA-256 (5,001 of 5,001 items
reported, none missing, truncated or different). This test was run on this
build only: the per-file fsync and the atomic rename it exercises did not change
in this commit, while the small-file table above already covers the earlier
build.

What is left is a power loss or a kernel crash, which no test on this host can
produce. There the difference between the two builds is real: `8c0d6006` left
the names of the whole job unsynced until the end, and this commit leaves at
most 32 of them unsynced, for at most 100 ms, and always syncs them before the
job returns. The bound is measured by the job itself (`PHASE … dir-syncs`,
`PHASE … unsynced-max`), it is held by two cases in `tests/test_fileops.cpp`
(`copySyncsTheDestinationFolderWithinTheBound` and
`copySyncsAFolderWhoseNamesWaited`), and it has a price measured above: 3.0 ms
of folder syncs for a 5,000-file job.

Repeat it with:

```sh
cmake --build build --target copy_job
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/crashcopy.py --files 5000 \
    --binary build/tests/copy_job
```

Repeat the copy comparison, including a before build, with:

```sh
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench_copy.py --rounds 5 \
    --listista build/tests/copy_job --before /tmp/before-build/tests/copy_job
```

Repeat a breakdown with:

```sh
cmake --build build --target bench_workload
LD_LIBRARY_PATH=$HOME/qt-env/lib python3 tools/bench.py --rounds 7 --listista build/tests/bench_workload
```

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

What did not change, and is covered by `tests/test_searchscan.cpp`: the
matched set, the extension/size/date filters, hidden files, folders, content
search, glob and regular-expression names (local and VFS), invalid pattern
reporting for both globs and regex, match metadata, the result limit,
cancellation per entry, unreadable folders, and the rule that a symlinked
folder is never followed or listed. A new case,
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
| Transfer queue with pause / resume | ✓ | — | ✓ (pause) | ✓ | ✓ | ✓ | ✓ | `MainWindow::startTask`/`startNextTask`/`cancelJob`, `FileTask::pause`/`resume`, `OperationDialog::pauseRequested`, `FileOps::waitIfPaused`; paused download covered by `tests/test_previewwindow.cpp` |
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
| Folder sizes / disk usage | ✓ | part | part | part | ✓ | part | ✓ | `DirWorker::measureFolderSizes`, `DiskUsage`, `TreeSnapshot`, `PropertiesBatch`; `tests/test_foldersizes.cpp`, `tests/test_diskusage.cpp` |
| Symbolic links | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `FileOps::createSymbolicLink`, `file.symlink`; refuses an occupied name (including a dangling link) and reports failure; tested in `tests/test_core_regressions.cpp` |
| Hard-link creation | ✓ | — | — | ✓ | — | ✓ | ✓ | `FileOps::createHardLink`, `file.hardlink`; same-folder link to a regular local file, refuses directories, symlinks, occupied names and cross-filesystem links; `tests/test_core_regressions.cpp` and `tests/test_windowui.cpp` |
| Terminal integration | ✓ | ✓ | part | part | part | ✓ | ✓ | `TerminalLauncher`, `ShellSession` |
| Command palette | — | — | — | — | ✓ | — | ✓ | `CommandPalette` |
| Plugin / extension surface | ✓ | ✓ | ✓ | — | part | ✓ | **lacks** | — |
| Long paths past MAX_PATH | part | part | part | ✓ | ✓ | part | ✓ on Windows, refused on Unix past `PATH_MAX` | `WinPath`, `VfsLocal::list` |
| Names that are not valid UTF-8 | ✓ | part | part | ✓ | ✓ | part | ✓ list, open, copy, move, rename, delete, trash, Undo; drag to another app and archive/server destinations refused | `RawName` |

What the table says, in one line: Listista covers the everyday operations of the
field, including hard-link creation and the transfer queue with pause/resume
that the earlier table wrongly marked as missing. Its remaining gaps are the
ones written down in `docs/COMPETITION.md` — indexed content search, ACL
editing, WebDAV, destructive directory sync, video/document thumbnails,
plugins, and the last raw-name actions — each skipped in the 29 December pass
for the reason recorded there.

## What the measurement does not cover

- The automatic folder-size pass is not timed here. It runs on the directory
  worker after the listing, and it stops after 1000 folders or 200000 entries
  (`DirWorker::kDefaultMaxFolders` and `kDefaultMaxEntries`) so a huge folder
  stays quick to browse; the listing itself is never shortened.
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

## Where the copy spent its time (14 December 2026)

The 5,000-file copy was slower than `rsync -a` on `small` (a folder of 50
folders) and `flat` (Select All: 5,000 separate sources). The per-file identity
call added for hard links was already measured as noise (about 5 ms per 5,000
files), so the cost was somewhere else. It was found by measurement, not by
reading the code:

- **A sampling profile.** `ITIMER_PROF` does not tick in this container
  (gprof recorded 2 samples of a 2.7 s run), so a small `LD_PRELOAD` library
  set `ITIMER_REAL` every 100 µs and recorded the interrupted program counter
  from the signal context, then resolved it against `/proc/self/maps`. 4,000
  samples over 20,000 files put the time in syscalls reached from
  `copyFileData` (38%), `TransferPlan::problem` (12%), `copyAllResult` (10%),
  `readMetadata` (8%), `AtomicFile::publish` (4%), the folder recursion (4%),
  and the staging-name call (3%).
- **The phase table** of `copy_job --timing`, medians of seven runs, said the
  same in milliseconds: `meta-read` 84 ms, `plan` 88 ms, `read` 57 ms,
  `open` 52 ms, `item-check` 49 ms, `meta-apply` 49 ms, `rename` 44 ms on
  `flat`.
- **A syscall micro-benchmark** (3,000 calls each) priced the primitives on this
  machine: `lstat` 2.0 µs, `open`+`close` 4.6 µs, `open`+`read`+`close` 8.1 µs,
  `rename` 3.4 µs, `fsync` 3.4 µs, `chmod` 1.7 µs, `llistxattr` 1.9 µs.

The copy made about 22 syscalls per file, and about eight of them asked a
question the job already had the answer to:

| Asked twice or three times | Now |
| --- | --- |
| the destination name, once for "is it the source" and once for "is it taken" | one `lstat`, both answers |
| the same destination name again inside the folder recursion | the answer is passed down |
| the source file's own stat in `TransferPlan`, in the job loop and in the recursion | the job's own `QFileInfo` is passed down |
| the staged file and the target folder on `publish`'s success path | asked only when the rename fails |
| a failed inode lookup for every destination name of a fresh folder | skipped when no destination exists |
| a UUID per staged file, and a `QDateTime` round trip per timestamp | a counter plus a per-process salt; raw nanoseconds from the stat the copy already makes |

Two more costs came from the same profile: every file allocated a 256 KiB
buffer even when it was 1 KiB (1.3 GB of memory traffic for 5 MB of data), and
the hard-link identity used its own `fstat`. The identity now comes from the
same `fstat` that also carries the file's times, so the metadata step keeps
them as integers instead of converting two dates twice. The mode and the
attributes now go in through the descriptor the copy already has (`fchmod`,
`flistxattr`) instead of through the path.

`tools/bench_copy.py --rounds 31 --workloads small,flat --before <build of
138e2091>` on tmpfs, every copy checked byte for byte and link for link:

| Workload | Tool | Median | Items/s | Paired difference | Rounds quicker |
| --- | --- | ---: | ---: | ---: | --- |
| small | Listista | 293 ms | 17,050 | −129 ms vs before | 31 of 31 |
| small | Listista before | 430 ms | 11,635 | | |
| small | `cp -a` | 387 ms | 12,910 | | |
| small | `rsync -a` | 336 ms | 14,874 | | |
| flat | Listista | 338 ms | 14,800 | −195 ms vs before | 31 of 31 |
| flat | Listista before | 536 ms | 9,325 | | |
| flat | `cp -a` | 431 ms | 11,608 | | |
| flat | `rsync -a` | 292 ms | 17,133 | | |

- `small`: Listista is 13% faster than `rsync -a` and 24% faster than `cp -a`.
- `flat`: Listista is 16% behind `rsync -a` (46 ms of 338) and 22% faster than
  `cp -a`. The remaining gap is the per-source bookkeeping that only this
  workload pays, about 31 ms of `plan` for 5,000 separate sources, plus two Qt
  opens per file. It is also the price of three guarantees `rsync -a` does not
  give: every file is fsynced before its name is published, read back and
  hashed against the bytes that were written, and its `user.` attributes are
  copied.
- Both workloads still open one hard-link `fstat` per file, and `small` still
  walks the tree once to size the job (the total the progress bar starts from).

This is a command-line measurement of `tests/copy_job`, not of the window.

## Closing the `flat` gap (14 December 2026)

The pass above took `flat` (5,000 separate sources, the shape Select All
produces) from 536 ms to 338 ms but left it 11-16% behind `rsync -a`. The next
profile named the remaining cost per call site, and two of them were answered
without touching a guarantee.

**What the profile said.** The `ITIMER_REAL` sampler ran on a 20,000-file copy
and resolved 16,948 samples to file and line, then a small Qt program priced
each call on its own:

| Site | Share | Measured cost |
| --- | ---: | --- |
| `QFileInfo::permissions()` in `readMetadata` | 12.1% | 6.75 µs, and it stats again even when the QFileInfo already has the metadata |
| `AtomicFile::publish` rename | 4.9% | 3.4 µs syscall, kept |
| `out.write` in the copy loop | 7.6% | 6.2 µs, against 3.5 µs for `::write` |
| `TransferPlan::validate` destination `lstat` | 7.6% | 1.7-2.7 µs syscall, kept |
| source `in.open` / staged `out.open` | 6.0% + 5.8% | 5.1 µs each, against 3.2 µs for `::open` |
| `entryExists` in the job loop | 5.8% | `lstat`, kept |
| `treeBytes` per source | 4.6% | `stat` for the job's byte total, kept |
| `read` in the copy loop | 8-9% | 10.6 µs, against 3.5 µs for `::read` |

**What changed.**

- The mode of a copied file now comes from the `fstat` the copy already makes
  for the hard-link identity, so `QFileInfo::permissions()` is no longer asked
  at all. That was the single largest line in the profile, and it was a second
  stat of a file the copy had just stat'ed.
- On Unix the copy loop moves its bytes through the descriptors it already has
  (`::read`, `::write`, with `EINTR` retried) instead of through the QIODevice
  layer. For a 1 KiB file that layer cost about 7 µs a read and 3 µs a write
  against a 3.5 µs syscall. Windows keeps the Qt calls.
- The identity `fstat` also carries the mode word, so `isDir`/`permissions`
  conversions no longer round-trip the mode.

The three guarantees are untouched: every file is still fsynced before its name
is published, read back and hashed against the bytes that were written, and its
`user.` attributes are copied.

**The result.** `tools/bench_copy.py --rounds 31 --before <build of
26dd71de>`, both workloads in the same rounds, every copy checked byte for byte
and link for link:

| Workload | Tool | Median | Items/s | Paired difference | Rounds quicker |
| --- | --- | ---: | ---: | ---: | --- |
| small | Listista | 270 ms | 18,536 | −93 ms vs before | 30 of 31 |
| small | Listista before | 370 ms | 13,518 | | |
| small | `cp -a` | 461 ms | 10,858 | | |
| small | `rsync -a` | 414 ms | 12,071 | | |
| flat | Listista | 354 ms | 14,114 | −90 ms vs before | 28 of 31 |
| flat | Listista before | 494 ms | 10,126 | | |
| flat | `cp -a` | 614 ms | 8,147 | | |
| flat | `rsync -a` | 402 ms | 12,424 | | |

A second, independent run of 25 rounds on both workloads put `flat` at 322 ms
against `rsync -a` at 337 ms and `small` at 244 ms against 358 ms, so the
result holds across windows. The paired difference is the number to trust on
this machine: `rsync`'s own median moved between 292 and 402 ms across windows
while the paired gain stayed at 68-140 ms.

`flat` is now 12% faster than `rsync -a` and 42% faster than `cp -a`, with the
three guarantees above that neither of them provides. What remains is the plan
pass (about 35 ms for 5,000 separate sources), one destination `lstat` per item
and the job's own byte-counting walk; none of them is large enough to be worth
a behaviour change.

This is still a command-line measurement of `tests/copy_job`, not of the
window.

## Duplicate finder: screening by a 64 KiB prefix (28 December 2026)

`DuplicateFinder::findDuplicates` used to SHA-256 every full file in a group of
same-sized files, even when the group's files differed in their first bytes.
It now hashes only the first 64 KiB of each large file, splits by that prefix,
and hashes a file fully only when another same-sized file shares its prefix
(the full hash still decides every reported group). Files of 64 KiB or less are
hashed whole in the first pass and are not read twice.

`tests/bench_duplicates <root> 60 2` builds 60 files of 2 MiB with the same
size and a different prefix, then reports the median of three rounds on tmpfs
(`/dev/shm`):

| Code | Median | Groups |
| --- | ---: | ---: |
| Before (full hash of every file) | 101.7 ms | 0 |
| After (64 KiB prefix, full hash only on prefix matches) | 5.4 ms | 0 |

That is about 19× faster for a same-sized, non-duplicate set (120 MiB read
before against about 3.8 MiB of prefixes after). A real duplicate group still
pays the same full hash for its members, plus one 64 KiB prefix read per file.

## Re-measurement and hard links (29 December 2026)

A fresh measurement on this machine (Release build, Ubuntu 24.04 container, Qt
6.12.1, GCC, four shared vCPUs, tree in the system temporary folder):

| Workload | Listista | Reference on the same run |
| --- | ---: | --- |
| Enumerate 20,000 files (`tools/bench.py --rounds 5`) | 79 ms | `find -printf '%f %s %T@'` 45 ms |
| Recursive name search, 20,000 files | 18 ms | `find -name` 16 ms |
| Copy 5,000 × 1 KiB | 270 ms | `cp -a` 84 ms; `rsync -a` 172 ms |
| Copy one 64 MiB file | 82 ms (780.5 MB/s) | `cp -a` 35 ms |

`lf` and `ranger` were skipped (`pyte` not installed) and `fd` is not
installed here; the 13 December reference rows above are not rerun in this
window. Copy phases for the 5,000-file run: tree walk 31.5 ms, open 43.6 ms,
write 14.7 ms, hash 3.1 ms, read-back 11.5 ms, rename 28.3 ms, unattributed
115.2 ms. For the 64 MiB file: read 14.2 ms, write 27.9 ms, hash 39.5 ms.
`tests/bench_listing`: 20,000 entries first row 25 ms / full 187 ms cold,
15 ms / 143 ms on the second open; 200 entries at depth 20: 5 ms / 5 ms.

The small-copy gap against `cp`/`rsync` in this window is the durability path
(fsync, read-back, SHA-256) plus per-item bookkeeping; earlier paired windows
in this document measured the same code faster than the reference tools, so
compare rows only within one window. No synchronous directory I/O is on the UI
path: listing runs in `DirWorker`, search in `SearchTask`, copy in `FileTask`.

Product change in the same pass: `FileOps::createHardLink` and
`FileOps::createSymbolicLink` back the new `file.hardlink` command and the
hardened `file.symlink` command. Both refuse an occupied link name (a dangling
symlink counts as occupied), hard links accept only regular local files and
report cross-filesystem failures, and no existing entry is replaced. The file
context menu now offers Duplicate, Create link and Create hard link. Covered by
`TestCoreRegressions::createHardLinkSharesTheFile`,
`createHardLinkRefusesUnsafeTargets`,
`createHardLinkCommandUsesSelectedFile` and the context-menu assertions in
`TestWindowUi::contextMenuFollowsThePaneState`.

## Find results table on 20,000 rows (1 January 2027)

This section is measured by an automated test, not by `tools/bench.py`:
`TestWindowUi::findResultsLargeTableStaysFast` in `tests/test_windowui.cpp`,
which runs in the normal `WindowUi` CTest target under offscreen Qt on every
platform. It uses `src/findresults.*`, the same fill, sort, Copy path and Send
to Shelf code as the Find results dialog.

Machine and build: AMD Ryzen 7 3800X (four shared vCPUs visible), Ubuntu 24.04
x86_64, GCC 13.3.0, Qt 6.12.1, CMake 4.5.1, Release build (`-O3`). These are
single-machine headless timings, not paired comparisons; the sandbox can
drift, so repeated runs of the full path were 1.1-1.4 s.

Data set: 20,000 synthetic remote/VFS results, every address carrying a
server password, with folders (missing size, present date), regular files
with size and date, files with a missing size, files with a missing date, and
files missing both. The worker phase scans 20,000 synthetic VFS files
through `SearchTask::startVfs` with `maximumResults = 0`. The product Find
dialog still caps a normal search at 5,000 rows; this test goes past that cap
to leave headroom and to exercise the table path at tens of thousands of rows.

Measured on the final code (one run, milliseconds):

| Phase | ms |
| --- | ---: |
| Worker scan and collection, 20,000 VFS files | 85.7 |
| Fill the table, 20,000 rows (all columns and metadata) | 116.4 |
| Initial Name ascending sort | 59.5 |
| Sort Name ascending | 52.8 |
| Sort Name descending | 106.4 |
| Sort Folder ascending | 137.9 |
| Sort Folder descending | 175.1 |
| Sort Size ascending | 77.5 |
| Sort Size descending | 54.9 |
| Sort Modified ascending | 67.9 |
| Sort Modified descending | 43.9 |
| Re-sort Name ascending after the other sorts | 99.8 |
| Select all rows | 15.2 |
| Copy path across all 20,000 selected rows (including clipboard) | 23.2 |
| Send to Shelf across all 20,000 selected rows | 13.3 |
| Send the same 20,000 rows to the Shelf again | 8.9 |
| Total measured phases | 1,138.4 |

What the first timing run exposed and what changed:

- Send to Shelf was quadratic. For every selected row the dialog called
  `Shelf::Store::contains`, then `Shelf::Store::addUnique`, which called
  `contains` again, and each call scanned the whole Shelf. The same benchmark
  on the old code took 2,472.8 ms for the first send and 2,549.9 ms for the
  repeat send. `FindResults::addToShelf` now builds a `QSet` of existing URIs
  once and adds each new row once, giving 13.3 ms and 8.9 ms.
- The table sorted twice on open: `setSortingEnabled(true)` sorted once, then
  `sortByColumn(0, Qt::AscendingOrder)` sorted the whole table again. The old
  code took 153.5 ms in that phase; setting the header indicator first and
  enabling sorting once took 50.8-85.2 ms over repeated runs.
- Remote rows redacted the address twice per row (parent and tooltip), and the
  row count was grown one `insertRow` at a time. The code now redacts once per
  row and sets the row count once. Those two changes were within run noise at
  20,000 rows (about 128-143 ms versus 116-139 ms for fill), so no speedup is
  claimed for them. The fill stays linear and does no file I/O.

The test enforces these bounds, generous for slow CI machines but able to catch
the old quadratic Shelf path: worker scan 15,000 ms; fill 5,000 ms; initial
sort and every column sort 5,000 ms; select all, Copy path, first Shelf send
and repeat Shelf send 2,000 ms each; total 30,000 ms. The old 2.5 s Shelf sends
fail the 2,000 ms bounds.

Measured: the headless offscreen timings above on this Linux machine. Not
verified by hand: a real display, mouse or keyboard interaction, macOS,
Windows, FreeBSD or OpenBSD timings (CI runs the same test and its bounds, with no
recorded per-step numbers here), and a live remote server. The CI jobs check
that the test passes on all four platforms; they do not prove the same
millisecond figures on those platforms.
