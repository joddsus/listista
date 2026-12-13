#!/usr/bin/env python3
"""Kill a real bulk copy and check what it left behind.

    tools/crashcopy.py [--files N] [--kill-at 10,50,90] [--big-mib 64]
                       [--big-at 25,50,75] [--hold-ms N] [--keep]

The script builds `--files` small files with distinct content and one large
file of `--big-mib` MiB, starts the real copy (`tests/copy_job`, which calls
`FileOps::copyAllResult` with its hash check, fsync and atomic publish), watches
the lines the job prints as it reports files complete, and sends SIGKILL at
several points:

  * after `--kill-at` percent of the files were reported complete;
  * once after the job printed `JOB-OK`, so the process dies after success;
  * inside the write of the large file, once the staging file has reached each
    of the `--big-at` fractions of its size. The large file is last in the
    list, so those kills land in the data path and not between two files.

After every kill it re-reads the destination and, for each file the job
reported complete, checks that (a) the name is there, (b) the size matches and
(c) the SHA-256 matches the source. It then fsyncs each of those files and the
destination folder and checks again, so the result is not only the page cache.
For a kill inside the large file the check is different: the destination name
must be absent, or a complete file whose size and SHA-256 match the source. A
half-written staging file may stay behind, which the script counts.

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
import threading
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


BIG_NAME = 'big.bin'


def build_source(root, files, big_mib):
    """`files` distinct 1 KiB files, one large file, and the job's list.

    The large file is written last in the list, so the job copies every small
    file first and then writes it while the script watches the staging file.
    """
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
        if big_mib > 0:
            block = bytes(range(256)) * 4096  # 1 MiB, so the kill lands in data
            with open(os.path.join(source, BIG_NAME), 'wb') as one:
                for _ in range(big_mib):
                    one.write(block)
            handle.write(os.path.join(source, BIG_NAME) + '\n')
            names.append(BIG_NAME)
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
                parts = line.split(None, 2)
                name = parts[2].rstrip('\n') if len(parts) > 2 else ''
                reported.append((int(parts[1]), name))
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


def largest_staged(target):
    """Bytes in the biggest staging file, i.e. how far a write got."""
    largest = 0
    try:
        for name in os.listdir(target):
            if not name.startswith('.listista-'):
                continue
            try:
                largest = max(largest, os.path.getsize(os.path.join(target, name)))
            except OSError:
                pass
    except OSError:
        pass
    return largest


def run_and_kill_big(binary, listing, target, source, name, fraction, hold_ms,
                     timeout=60.0):
    """Copy until the large file is `fraction` written, then SIGKILL.

    Returns (reported, job_ok, staged_at_kill, seconds). `staged_at_kill` is the
    size of the staging file when the kill landed, which shows the kill was
    inside the write and not before or after it.
    """
    os.makedirs(target)
    threshold = max(1, int(os.path.getsize(os.path.join(source, name)) * fraction))
    started = time.monotonic()
    process = subprocess.Popen(
        [binary, listing, target, '--hold-ms', str(hold_ms)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1)
    lines = []

    def collect():
        for line in process.stdout:
            lines.append(line)

    reader = threading.Thread(target=collect, daemon=True)
    reader.start()
    staged_at_kill = 0
    job_ok = False
    try:
        while time.monotonic() - started < timeout:
            if any(line.startswith('JOB-OK') for line in lines):
                job_ok = True
                break
            staged = largest_staged(target)
            if staged >= threshold:
                process.kill()
                staged_at_kill = staged
                break
            time.sleep(0.001)
    finally:
        process.kill()
        process.wait()
        reader.join(timeout=5.0)
        seconds = time.monotonic() - started
    reported = []
    for line in lines:
        if line.startswith('DONE '):
            parts = line.split(None, 2)
            name = parts[2].rstrip('\n') if len(parts) > 2 else ''
            reported.append((int(parts[1]), name))
    return reported, job_ok, staged_at_kill, seconds


def check_big(source, target, name):
    """The destination name is absent, or a complete file. Nothing between."""
    origin = os.path.join(source, name)
    path = os.path.join(target, name)
    if not os.path.exists(path):
        return 'absent'
    if os.path.getsize(path) != os.path.getsize(origin):
        return 'truncated'
    if digest(path) != digest(origin):
        return 'different'
    return 'complete'


def sync_path(path):
    try:
        descriptor = os.open(path, os.O_RDONLY)
        try:
            os.fsync(descriptor)
        finally:
            os.close(descriptor)
        return None
    except OSError as problem:
        return '%s: %s' % (path, problem)


def verify(source, target, names, reported):
    """(a) name, (b) size, (c) contents for every file the job named.

    The name comes from the job's own DONE line, not from its position in the
    list: a job that fails an item still reports the ones it copied, and a
    position would then point at the failed source.
    """
    missing, truncated, different = [], [], []
    checked = 0
    for index, name in reported:
        if not name:
            missing.append('the DONE line at %d had no name' % index)
            continue
        path = os.path.join(target, name)
        origin = os.path.join(source, name)
        checked += 1
        if not os.path.exists(path):
            missing.append(name)
            continue
        if os.path.getsize(path) != os.path.getsize(origin):
            truncated.append(name)
            continue
        if digest(path) != digest(origin):
            different.append(name)
    return checked, missing, truncated, different


def sync_tree(target, names, reported):
    """Make the reported files and the folder durable, then let the caller check
    again: an unsynced name would only show up after this on a real power loss,
    but the filesystem call itself can also fail, which is worth knowing."""
    errors = []
    for index, name in reported:
        if not name:
            continue
        path = os.path.join(target, name)
        if not os.path.exists(path):
            continue
        try:
            descriptor = os.open(path, os.O_RDONLY)
            try:
                os.fsync(descriptor)
            finally:
                os.close(descriptor)
        except OSError as problem:
            errors.append('%s: %s' % (name, problem))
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
    parser.add_argument('--big-mib', type=int, default=64,
                        help='size of the file the mid-write kills target (0 turns it off)')
    parser.add_argument('--big-at', default='25,50,75',
                        help='percentages of the large file write to kill at')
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
    big_at = [int(piece) for piece in args.big_at.split(',') if piece.strip()]
    print('files: %d  kills: %s  and once after JOB-OK' % (args.files, args.kill_at))
    if args.big_mib > 0:
        print('large file: %d MiB, kills at %s%% of its write'
              % (args.big_mib, args.big_at))
    try:
        source, listing, names = build_source(root, args.files, args.big_mib)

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
            if killed_after_ok and percent is None and len(reported) != len(names):
                failures.append((label, [], [], [], ['only %d of %d reported'
                                                     % (len(reported), len(names))]))
            if not args.keep:
                shutil.rmtree(target, ignore_errors=True)

        if args.big_mib > 0:
            for percent in big_at:
                target = os.path.join(root, 'target-big-%d' % percent)
                reported, job_ok, staged, seconds = run_and_kill_big(
                    binary, listing, target, source, BIG_NAME, percent / 100.0,
                    args.hold_ms)
                checked, missing, truncated, different = verify(
                    source, target, names, reported)
                sync_errors = sync_tree(target, names, reported)
                big_path = os.path.join(target, BIG_NAME)
                if os.path.exists(big_path):
                    problem = sync_path(big_path)
                    if problem:
                        sync_errors.append(problem)
                problem = sync_path(target)
                if problem:
                    sync_errors.append(problem)
                state = check_big(source, target, BIG_NAME)
                leftover = staged_leftovers(target)
                label = 'big at %d%%' % percent
                print('%-12s staged=%-5.1f MiB reported=%-5d checked=%-5d name=%-9s '
                      'staged-left=%-2d %.2fs'
                      % (label, staged / (1024.0 * 1024.0), len(reported), checked,
                         state, leftover, seconds))
                if state not in ('absent', 'complete'):
                    failures.append((label, [], [state], [], []))
                if missing or truncated or different or sync_errors:
                    failures.append((label, missing[:5], truncated[:5], different[:5],
                                     sync_errors[:5]))
                if job_ok and percent < 100:
                    print('note: the copy finished before the kill point at %d%%' % percent)
                if not job_ok and staged == 0:
                    failures.append((label, [], [], [], ['the kill never landed in the write']))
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
