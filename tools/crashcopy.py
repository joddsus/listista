#!/usr/bin/env python3
"""Kill a real bulk copy and check what it left behind.

    tools/crashcopy.py [--files N] [--kill-at 10,50,90] [--hold-ms N] [--keep]

The script builds `--files` small files with distinct content, starts the real
copy (`tests/copy_job`, which calls `FileOps::copyAllResult` with its hash
check, fsync and atomic publish), watches the lines the job prints as it reports
files complete, and sends SIGKILL at several points:

  * after `--kill-at` percent of the files were reported complete;
  * once after the job printed `JOB-OK`, so the process dies after success.

After every kill it re-reads the destination and, for each file the job
reported complete, checks that (a) the name is there, (b) the size matches and
(c) the SHA-256 matches the source. It then fsyncs each of those files and the
destination folder and checks again, so the result is not only the page cache.
It also counts the staged files a kill leaves behind.

What this proves: a process crash loses no file that was reported complete.
What it cannot prove: a power loss, because the page cache and the filesystem
itself survive a process kill. That case is bounded by the copy itself (see
docs/BENCHMARKS.md) and cannot be produced without a machine the script may cut
power to.

Every tree it makes is removed unless `--keep`. Exit status is non-zero if any
reported file is missing, truncated or different.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)


def find_binary():
    for base in ('/tmp/b3', '/tmp/asan', os.path.join(REPO, 'build')):
        candidate = os.path.join(base, 'tests', 'copy_job')
        if os.path.exists(candidate):
            return candidate
    return shutil.which('copy_job')


def digest(path):
    hasher = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            hasher.update(block)
    return hasher.hexdigest()


def build_source(root, files):
    """`files` distinct 1 KiB files, one folder, and the list file for the job."""
    source = os.path.join(root, 'source')
    os.makedirs(source)
    listing = os.path.join(root, 'list.txt')
    names = []
    with open(listing, 'w') as handle:
        for i in range(files):
            name = 'item_%05d.dat' % i
            payload = (b'%06d' % i) * (1024 // 6)
            with open(os.path.join(source, name), 'wb') as one:
                one.write(payload)
            handle.write(os.path.join(source, name) + '\n')
            names.append(name)
    return source, listing, names


def run_and_kill(binary, listing, target, kill_after, hold_ms):
    """Start the job, kill it at `kill_after` reported files (or after JOB-OK).

    Returns (reported, job_ok, killed_after_ok, seconds).
    """
    os.makedirs(target)
    started = time.monotonic()
    process = subprocess.Popen(
        [binary, listing, target, '--hold-ms', str(hold_ms)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1)
    reported = []
    job_ok = False
    killed_after_ok = False
    try:
        for line in process.stdout:
            if line.startswith('DONE '):
                parts = line.split()
                reported.append((int(parts[1]), parts[2] if len(parts) > 2 else ''))
                if kill_after is not None and len(reported) >= kill_after:
                    process.kill()
                    break
            elif line.startswith('JOB-OK'):
                job_ok = True
                # The job is done and its final sync returned. Kill it now, so
                # nothing it does afterwards can help the files.
                process.kill()
                killed_after_ok = True
                break
            elif line.startswith('JOB-FAIL'):
                print('job failed: %s' % line.strip(), file=sys.stderr)
    finally:
        process.wait()
        seconds = time.monotonic() - started
    return reported, job_ok, killed_after_ok, seconds


def verify(source, target, names, reported):
    """(a) name, (b) size, (c) contents for every reported file."""
    missing, truncated, different = [], [], []
    checked = 0
    for index, _ in reported:
        if index >= len(names):
            missing.append('index %d beyond the list' % index)
            continue
        path = os.path.join(target, names[index])
        origin = os.path.join(source, names[index])
        checked += 1
        if not os.path.exists(path):
            missing.append(names[index])
            continue
        if os.path.getsize(path) != os.path.getsize(origin):
            truncated.append(names[index])
            continue
        if digest(path) != digest(origin):
            different.append(names[index])
    return checked, missing, truncated, different


def sync_tree(target, names, reported):
    """Make the reported files and the folder durable, then let the caller check
    again: an unsynced name would only show up after this on a real power loss,
    but the filesystem call itself can also fail, which is worth knowing."""
    errors = []
    for index, _ in reported:
        if index >= len(names):
            continue
        path = os.path.join(target, names[index])
        if not os.path.exists(path):
            continue
        try:
            descriptor = os.open(path, os.O_RDONLY)
            try:
                os.fsync(descriptor)
            finally:
                os.close(descriptor)
        except OSError as problem:
            errors.append('%s: %s' % (names[index], problem))
    try:
        descriptor = os.open(target, os.O_RDONLY)
        try:
            os.fsync(descriptor)
        finally:
            os.close(descriptor)
    except OSError as problem:
        errors.append('folder: %s' % problem)
    return errors


def staged_leftovers(target):
    count = 0
    for name in os.listdir(target):
        if name.startswith('.listista-'):
            count += 1
    return count


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--files', type=int, default=2000)
    parser.add_argument('--kill-at', default='10,50,90',
                        help='percentages of reported files to kill at')
    parser.add_argument('--hold-ms', type=int, default=3000,
                        help='how long the job stays alive after JOB-OK')
    parser.add_argument('--binary', default=None, help='path to tests/copy_job')
    parser.add_argument('--keep', action='store_true', help='keep the trees')
    args = parser.parse_args()

    binary = args.binary or find_binary()
    if not binary:
        print('tests/copy_job was not found; build it (cmake --build <dir> --target copy_job)',
              file=sys.stderr)
        return 2

    kill_at = [int(piece) for piece in args.kill_at.split(',') if piece.strip()]
    base = '/dev/shm' if os.path.isdir('/dev/shm') and os.access('/dev/shm', os.W_OK) else None
    root = tempfile.mkdtemp(prefix='listista-crash-', dir=base)
    failures = []
    print('root: %s' % root)
    print('files: %d  kills: %s  and once after JOB-OK' % (args.files, args.kill_at))
    try:
        source, listing, names = build_source(root, args.files)

        plans = [(percent, max(1, args.files * percent // 100)) for percent in kill_at]
        plans.append((None, None))  # after the job reports success
        for percent, kill_after in plans:
            target = os.path.join(root, 'target-%s' % ('ok' if percent is None else percent))
            reported, job_ok, killed_after_ok, seconds = run_and_kill(
                binary, listing, target, kill_after, args.hold_ms)
            checked, missing, truncated, different = verify(source, target, names, reported)
            sync_errors = sync_tree(target, names, reported)
            again = verify(source, target, names, reported) if not sync_errors else ([], [], [], [])
            leftover = staged_leftovers(target)
            sync_errors += again[1] + again[2] + again[3]
            label = 'after JOB-OK' if percent is None else 'at %d%%' % percent
            print('%-12s reported=%-5d checked=%-5d missing=%-3d truncated=%-3d '
                  'different=%-3d staged-left=%-2d %.2fs'
                  % (label, len(reported), checked, len(missing), len(truncated),
                     len(different), leftover, seconds))
            if missing or truncated or different or sync_errors:
                failures.append((label, missing[:5], truncated[:5], different[:5],
                                 sync_errors[:5]))
            if job_ok and percent is not None:
                print('note: the job finished before the kill point at %d%%' % percent)
            if killed_after_ok and percent is None and len(reported) != args.files:
                failures.append((label, [], [], [], ['only %d of %d reported'
                                                     % (len(reported), args.files)]))
            if not args.keep:
                shutil.rmtree(target, ignore_errors=True)
    finally:
        if args.keep:
            print('kept: %s' % root)
        else:
            shutil.rmtree(root, ignore_errors=True)

    if failures:
        print()
        print('FAIL: a file that was reported complete is not on disk:')
        for label, missing, truncated, different, errors in failures:
            print('  %s: missing=%s truncated=%s different=%s errors=%s'
                  % (label, missing, truncated, different, errors))
        return 1
    print()
    print('PASS: every file reported complete has its name, its size and its exact '
          'contents after SIGKILL, before and after a filesystem sync.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
