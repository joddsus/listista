# Competitor parity audit (2026-12-25)

Audited against Windows Explorer, macOS Finder, Nautilus, Dolphin and
Total Commander across copy, move, delete, rename, trash, open, sorting,
selection and path handling.

| Area | Gap | Status |
|---|---|---|
| Copy | Verified copy with digest on every local copy | Fixed (existing) |
| Copy | Conflict choice (replace/skip/keep both/abort) with all/none variants | Fixed (existing) |
| Move | Cross-filesystem move verified, source removed only after check | Fixed (existing) |
| Delete | Permanent delete and empty trash move into a recovery bin | Fixed (existing) |
| Delete | Link-safe removal (symlinks not followed) | Fixed (existing) |
| Rename | Raw (non-UTF-8) names renamable to ordinary names | Fixed (existing) |
| Trash | Restore by exact bytes, never overwrites | Fixed (existing) |
| Open | Raw-named files open via percent-encoded URL | Fixed (existing) |
| Open | Built-in viewer/editor reads and writes raw-named files | Fixed (this pass) |
| Open | Raw-named folders open in the system file manager | Fixed (this pass) |
| Sorting | Name/size/date/type, both directions, persisted | Fixed (existing) |
| Selection | All/none/invert, type selection, summary counts | Fixed (existing) |
| Path handling | Raw (non-UTF-8) leaf names round-trip through copy/open/trash | Fixed (existing + tests) |
| Path handling | Empty/whitespace-only names refused | Fixed (existing, PathSafety) |
| Path handling | Trailing spaces/dots refused on Windows | Fixed (existing, PathSafety) |
| Path handling | Very long paths (>255 per component) refused | Fixed (existing, PathSafety) |
| Concurrency | Folder watchers paused during a transfer | Fixed (existing) |
| Concurrency | Stale folder scan cancelled before refresh | Fixed (existing) |
| Out of scope | In-app browsing inside raw-named folders (VFS URI is QString-based) | Out of scope |
| Out of scope | Drag-and-drop of raw-named entries to other apps | Out of scope (refused cleanly) |
| Out of scope | Network (SMB) against a real server | Blocked: no server in env |
| Out of scope | Archive writers (RAR5 etc.) | Blocked: libarchive has none |