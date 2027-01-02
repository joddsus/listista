# Stabilization Pass (29 December 2026)

This report covers a stabilization pass over the Listista file manager. No
intended scope was changed. Only one low-risk fix was made: the sanitizer
leak suppression list now also covers `libssh2.so`, so the sanitizer test
run reports real results instead of third-party leaks.

## Baseline

- Branch: `freebuff/38a1f76cc4137ced9b9f95e7`, tip `5c6d7b89`, clean.
- Release build: configured with Ninja, `Release`, tests ON. Build succeeded.
- Sanitizer build: `build-asan`, `Debug`, `-fsanitize=address,undefined`,
  tests ON. Build succeeded.
- Release `ctest -j4`: 76/76 passed in 36.37 s.
- Sanitizer `ctest` with `tools/lsan.supp`: 76/76 passed in 43.81 s.
  ASan/UBSan reported no memory errors in Listista code; all failures before
  the suppression fix were third-party leaks (Qt, OpenSSL, libssh2).

## Fixed defects

1. Added `leak:libssh2.so` to `tools/lsan.supp`. The `SftpHostKey` test
   failed only because libssh2 leaves 480 bytes allocated at exit. No
   Listista code was involved. Regression coverage: the `SftpHostKey` test
   now passes under the sanitizer configuration.

No other code defects were found by inspection or by the sanitizer run.

## Remaining prioritized issues

1. Native Windows and macOS CI has never run the test suite; this is the
   largest unverified surface.
2. SMB has never run against a real server.
3. Indexed content search, WebDAV, ACL editing, video/document thumbnails,
   plugins, and destructive directory sync remain out of scope or blocked.
4. Native packaging polish (windeployqt, macOS dmg) is unfinished.
5. Third-party leak suppressions are needed for sanitizer runs; this is
   expected for Qt/OpenSSL/libssh2 and does not indicate a defect.

## Benchmark numbers (this machine, Release, 2 rounds after warm-up)

- Enumerate 20,000 files: 68 ms (find: 31 ms).
- Search 20,000 names: 14 ms (find: 11 ms).
- Copy 5,000 x 1 KiB: 162 ms (cp -a: 53 ms; rsync -a: 130 ms).
- Copy 64 MiB: 62 ms, 1032.3 MB/s (cp -a: 26 ms).
- Listing 20,000 entries: first row 10 ms, full 129-130 ms.
- Deep tree (325-char path, 200 entries): first row and full 5 ms.

## Final test status

- Release: 76/76 passed.
- Sanitizer (ASan/UBSan, with `tools/lsan.supp`): 76/76 passed.
- No ASan/UBSan errors in Listista code.

## Update (31 December 2026)

- The suite now has 78 test programs; CI run `52824399198` on `6f580a59`
  passed on Linux, macOS, Windows and FreeBSD. Native macOS and Windows runs
  are no longer unverified.

## Update (2 January 2027)

- The suite has 79 test programs. The CI workflow also builds, tests and
  packages on OpenBSD 8.0 in a VM, next to Linux, macOS, Windows and FreeBSD.
- OpenBSD uses the freedesktop trash on every volume and Qt's kqueue watcher
  with file vnode watches for writes in place. The copy's extended-attribute
  support note is selected at compile time, so supported platforms do not add
  it.
- Added `tests/test_foldersizes.cpp` and `tests/test_diskusage.cpp` cases for
  recursive folder sizes in the Size column, the Preferences setting, the
  work limit (1000 folders and 200000 entries per listing) and entry-budget
  truncation. The folder-size scan stops on navigation or window close.
- Fixed Miller columns being squeezed to 200-260 px, which elided names to
  about two letters because the details layout reserves 226 px for the icon
  gutter, size and date. Columns are now 320-400 px wide.
- Docs now carry off-screen screenshots in `docs/screenshots/`.