#!/usr/bin/env python3
"""Compare Listista's copy job with `cp -a` and `rsync -a`, and prove each copy.

    tools/bench_copy.py [--rounds 5] [--listista PATH] [--before PATH]
                        [--workloads small,flat] [--hash-experiment] [--keep]
                        [--write PATH]

Four workloads, each built once in a fresh temporary root on tmpfs and then
copied into a new empty destination by every tool:

  small     5,000 x 1 KiB files in 50 folders
  flat      5,000 x 1 KiB files in one folder, each its own source
  large     one 256 MiB file
  deep      a 120-level tree, three files per level (0 B, 4 KiB, 64 KiB)
  special   pipes, symlinks, empty files and small files in one tree

Listista runs through `tests/copy_job`, which calls `FileOps::copyAllResult`
with the real path: hash while writing, read-back hash, fsync, atomic rename
and the folder-sync batch. The tools get the same source tree:

  cp -a src/. dst/
  rsync -a src/ dst/

Each run is timed from process start to exit into a fresh destination. After
every run the destination is compared with the source entry by entry: type,
size, SHA-256 of every file, the exact target bytes of every symlink, and no
extra entries. A fast copy that differs is printed as WRONG and is not a win.

One warm-up run per tool precedes the timed rounds, and the tool order swaps
every round. The table reports the median wall time and items per second. One
item is a file, a link or a pipe; folders are not counted.

With --before, a copy_job built from an older commit runs too, on the same
source tree in the same round. That is the honest before/after: the sandbox
drifts by tens of percent between windows, so a number from another run is not
a comparison. With --workloads only the named workloads are built and timed.

With --hash-experiment, two more Listista rows run in every round, through the
same job whose only difference is what it does with the staged file after the
fsync: `Listista once` takes no read-back, and `Listista read-back` reads the
file back without hashing it. The shipped run still hashes twice; the extra
rows price the second hash on the same tree in the same window, and print the
phase medians of the large file. Every row is still checked byte for byte, so
the experiment cannot pass by copying less.

Nothing is left behind unless --keep. Only the Python standard library is used,
and the script never runs as part of the unit-test suite.
"""
import argparse
import hashlib
import os
import shutil
import stat
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
BIG_MIB = 256


def find_binary(name):
    for base in ('/tmp/b3', '/tmp/asan', os.path.join(REPO, 'build')):
        candidate = os.path.join(base, 'tests', name)
        if os.path.exists(candidate):
            return candidate
    return shutil.which(name)


def digest(path):
    hasher = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            hasher.update(block)
    return hasher.hexdigest()


def fingerprint(root):
    """Every entry below `root`, by relative path, with what a copy must keep."""
    found = {}
    stack = ['']
    while stack:
        relative = stack.pop()
        folder = os.path.join(root, relative) if relative else root
        with os.scandir(folder) as entries:
            for entry in entries:
                child = os.path.join(relative, entry.name) if relative else entry.name
                path = os.path.join(root, child)
                if entry.is_symlink():
                    found[child] = ('link', os.readlink(path))
                elif entry.is_dir(follow_symlinks=False):
                    found[child] = ('dir',)
                    stack.append(child)
                elif entry.is_file(follow_symlinks=False):
                    found[child] = ('file', entry.stat(follow_symlinks=False).st_size,
                                    digest(path))
                else:
                    mode = entry.stat(follow_symlinks=False).st_mode
                    found[child] = ('fifo' if stat.S_ISFIFO(mode) else 'other',)
    return found


def compare(source, target):
    """Differences between two trees, as short strings. Empty means equal."""
    left = fingerprint(source)
    right = fingerprint(target)
    problems = []
    for name in sorted(set(left) | set(right)):
        if name not in right:
            problems.append('%s is missing' % name)
        elif name not in left:
            problems.append('%s is extra' % name)
        elif left[name] != right[name]:
            problems.append('%s differs: %r vs %r' % (name, left[name], right[name]))
        if len(problems) >= 5:
            break
    return problems


def build_small(root):
    source = os.path.join(root, 'small')
    os.makedirs(source)
    payload = b's' * 1024
    for folder in range(50):
        path = os.path.join(source, 'dir_%02d' % folder)
        os.makedirs(path)
        for index in range(100):
            with open(os.path.join(path, 'item_%03d.dat' % index), 'wb') as handle:
                handle.write(payload)
    return source, 5000


def build_flat(root):
    """One folder of 5,000 files, the shape a user gets after Select All."""
    source = os.path.join(root, 'flat')
    os.makedirs(source)
    payload = b'f' * 1024
    for index in range(5000):
        with open(os.path.join(source, 'file_%04d.dat' % index), 'wb') as handle:
            handle.write(payload)
    return source, 5000


def build_large(root):
    source = os.path.join(root, 'large')
    os.makedirs(source)
    block = b'L' * (1 << 20)
    with open(os.path.join(source, 'blob_256MiB.bin'), 'wb') as handle:
        for _ in range(BIG_MIB):
            handle.write(block)
    return source, 1


def build_deep(root):
    source = os.path.join(root, 'deep')
    os.makedirs(source)
    folder = source
    sizes = (0, 4 * 1024, 64 * 1024)
    for level in range(120):
        folder = os.path.join(folder, 'd%03d' % level)
        os.makedirs(folder)
        for index, size in enumerate(sizes):
            with open(os.path.join(folder, 'f%d.dat' % index), 'wb') as handle:
                handle.write(bytes([index]) * size)
    return source, 120 * len(sizes)


def build_special(root):
    source = os.path.join(root, 'special')
    os.makedirs(source)
    for index in range(50):
        os.mkfifo(os.path.join(source, 'pipe_%02d' % index), 0o640)
        with open(os.path.join(source, 'empty_%02d.dat' % index), 'wb'):
            pass
        with open(os.path.join(source, 'small_%02d.dat' % index), 'wb') as handle:
            handle.write(b'x' * 1024)
        os.symlink('small_%02d.dat' % index, os.path.join(source, 'link_%02d' % index))
    return source, 200


# (name, builder, per-entry): a per-entry workload hands every top-level file
# to the job as its own source, which is what Select All does, so cp and rsync
# get the same list of paths instead of the folder.
WORKLOADS = (
    ('small', build_small, False),
    ('flat', build_flat, True),
    ('large', build_large, False),
    ('deep', build_deep, False),
    ('special', build_special, False),
)


def top_level(source):
    """The source's own entries, which is what a copy of its contents starts at."""
    return sorted(os.path.join(source, name) for name in os.listdir(source))


def run_command(command):
    completed = subprocess.run(command, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
    return completed


def parse_phases(output):
    """The `PHASE <name> ms=<value>` lines of tests/copy_job, by name."""
    phases = {}
    for line in output.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0] == 'PHASE' and parts[2].startswith('ms='):
            try:
                phases[parts[1]] = float(parts[2][3:])
            except ValueError:
                pass
    return phases


def copy_with_cp(source, target):
    return run_command(['cp', '-a', source + '/.', target + '/'])


def copy_with_rsync(source, target):
    return run_command(['rsync', '-a', source + '/', target + '/'])


def one_run(runner, source, target):
    """Copy into a fresh destination, timed, then check the tree.

    Returns (ms, problems, output), where output is what a copy_job run printed.
    """
    shutil.rmtree(target, ignore_errors=True)
    os.makedirs(target)
    started = time.monotonic()
    completed = runner(source, target)
    elapsed = (time.monotonic() - started) * 1000.0
    problems = []
    if completed.returncode != 0:
        problems.append('exit %d: %s' % (completed.returncode,
                                         completed.stderr.strip()[:200]))
    problems.extend(compare(source, target))
    return elapsed, problems, completed.stdout or ''


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--rounds', type=int, default=5, help='timed runs per tool')
    parser.add_argument('--listista', default=None, help='path to tests/copy_job')
    parser.add_argument('--before', default=None,
                        help='a tests/copy_job built from an older commit: it runs on the '
                             'same tree in the same round, so the change is paired')
    parser.add_argument('--workloads', default=None,
                        help='comma-separated workload names to run (default: all)')
    parser.add_argument('--hash-experiment', action='store_true',
                        help='add Listista rows that skip the read-back hash, to price it')
    parser.add_argument('--keep', action='store_true', help='keep the trees')
    parser.add_argument('--write', default=None, help='write the markdown table here')
    args = parser.parse_args()

    listista = args.listista or find_binary('copy_job')
    if not listista or not os.path.exists(listista):
        print('tests/copy_job was not found; build it (cmake --build <dir> --target copy_job)',
              file=sys.stderr)
        return 2

    base = '/dev/shm' if os.path.isdir('/dev/shm') and os.access('/dev/shm', os.W_OK) else None
    root = tempfile.mkdtemp(prefix='listista-benchcopy-', dir=base)
    print('root: %s' % root)
    print('rounds: %d (one warm-up run before each tool)' % args.rounds)

    workloads = WORKLOADS
    if args.workloads:
        wanted = [part.strip() for part in args.workloads.split(',') if part.strip()]
        known = [entry[0] for entry in WORKLOADS]
        unknown = [part for part in wanted if part not in known]
        if unknown:
            print('unknown workload(s): %s; known: %s'
                  % (', '.join(unknown), ', '.join(known)), file=sys.stderr)
            return 2
        workloads = tuple(entry for entry in WORKLOADS if entry[0] in wanted)

    rows = []
    failures = []
    try:
        for name, builder, per_entry in workloads:
            source, items = builder(root)
            entries = top_level(source)
            list_file = os.path.join(root, name + '-list.txt')
            with open(list_file, 'w') as handle:
                for path in entries:
                    handle.write(path + '\n')
            if per_entry:
                # The same job for every tool: these files, into this folder.
                def cp_entries(s, t, entries=entries):
                    return run_command(['cp', '-a', '--'] + entries + [t + '/'])

                def rsync_entries(s, t, entries=entries):
                    return run_command(['rsync', '-a', '--'] + entries + [t + '/'])

                cp_tool = ('cp -a', cp_entries)
                rsync_tool = ('rsync -a', rsync_entries)
            else:
                cp_tool = ('cp -a', copy_with_cp)
                rsync_tool = ('rsync -a', copy_with_rsync)
            # Every Listista row is timed with --timing so the phase table can
            # say which part of the work the run paid for.
            def ours(mode, s, t):
                return run_command([listista, list_file, t, '--quiet', '--timing',
                                    '--readback', mode])

            tools = [
                ('Listista', lambda s, t: ours('and-hash', s, t)),
            ]
            if args.hash_experiment:
                tools.append(('Listista once', lambda s, t: ours('none', s, t)))
                tools.append(('Listista read-back', lambda s, t: ours('read-only', s, t)))
            tools.extend([cp_tool, rsync_tool])
            if args.before:
                before = args.before
                tools.insert(1, ('Listista before',
                                 lambda s, t: run_command([before, list_file, t, '--quiet'])))
            print('\n%s: %d items' % (name, items))
            results = {}
            phases = {tool[0]: {} for tool in tools}
            for warm, (tool_name, runner) in enumerate(tools):
                target = os.path.join(root, 'warm-%s-%d' % (name, warm))
                _, problems, _ = one_run(runner, source, target)
                if problems:
                    failures.append((name, tool_name, problems))
                    print('  %-10s WRONG in the warm-up: %s' % (tool_name, problems[0]))
                shutil.rmtree(target, ignore_errors=True)

            samples = {tool[0]: [] for tool in tools}
            for round_number in range(args.rounds):
                order = tools if round_number % 2 == 0 else list(reversed(tools))
                for number, (tool_name, runner) in enumerate(order):
                    target = os.path.join(root, 'dst-%s-%d-%d' % (name, round_number, number))
                    elapsed, problems, output = one_run(runner, source, target)
                    if problems:
                        failures.append((name, tool_name, problems))
                        print('  %-10s WRONG: %s' % (tool_name, problems[0]))
                    samples[tool_name].append(elapsed)
                    for phase, value in parse_phases(output).items():
                        phases[tool_name].setdefault(phase, []).append(value)
                    shutil.rmtree(target, ignore_errors=True)

            for tool_name, _ in tools:
                times = samples[tool_name]
                if not times:
                    continue
                milliseconds = statistics.median(times)
                rate = items * 1000.0 / milliseconds if milliseconds > 0 else 0.0
                results[tool_name] = milliseconds
                rows.append((name, tool_name, milliseconds, rate, items))
                print('  %-10s %8.0f ms  %9.1f items/s' % (tool_name, milliseconds, rate))
            if args.hash_experiment and name == 'large' and phases['Listista']:
                columns = [tool_name for tool_name in phases if phases[tool_name]]
                print('  phase medians of the same rounds:')
                print('    %-11s' % 'phase' + ''.join('%20s' % column for column in columns))
                for phase in ('read', 'write', 'hash', 'flush', 'fsync-file', 'readback',
                              'rename', 'fsync-dir'):
                    cells = []
                    for column in columns:
                        values = phases[column].get(phase)
                        cells.append('%17.1f ms' % statistics.median(values) if values else ' ' * 20)
                    print('    %-11s' % phase + ''.join(cells))
            if results:
                reference = {key: value for key, value in results.items()
                             if not key.startswith('Listista')}
                best = min(reference.values()) if reference else None
                ours = results.get('Listista')
                if ours and best:
                    print('  Listista is %.2fx the best reference' % (ours / best))
                before = results.get('Listista before')
                if ours and before:
                    print('  %-19s %+6.0f ms  (%.2fx before)'
                          % ('vs before', ours - before, ours / before))
                    # Each round ran both builds on the same tree, so the
                    # per-round difference is a paired sample: it shows whether
                    # the change is bigger than the drift of the window.
                    ours_samples = samples.get('Listista', [])
                    before_samples = samples.get('Listista before', [])
                    if len(ours_samples) == len(before_samples) and ours_samples:
                        deltas = [here - earlier for here, earlier
                                  in zip(ours_samples, before_samples)]
                        quicker = sum(1 for delta in deltas if delta < 0)
                        print('  %-19s %+6.0f ms  (paired median, %d of %d rounds quicker)'
                              % ('paired difference', statistics.median(deltas),
                                 quicker, len(deltas)))
                # Negative means the variant finished sooner than the shipped run.
                for extra in ('Listista once', 'Listista read-back'):
                    if ours and extra in results:
                        print('  %-19s %+6.0f ms  (%.2fx Listista)'
                              % (extra, results[extra] - ours, results[extra] / ours))
            if not args.keep:
                shutil.rmtree(source, ignore_errors=True)
    finally:
        if not args.keep:
            shutil.rmtree(root, ignore_errors=True)
        else:
            print('kept: %s' % root)

    table = ['| Workload | Tool | Median wall time | Items/s |',
             '| --- | --- | ---: | ---: |']
    for name, tool_name, milliseconds, rate, _ in rows:
        table.append('| %s | %s | %.0f ms | %.1f |' % (name, tool_name, milliseconds, rate))
    text = '\n'.join(table)
    print('\n' + text)
    if args.write:
        with open(args.write, 'w') as handle:
            handle.write(text + '\n')
        print('written: %s' % args.write)

    if failures:
        print('\nFAIL: a copy did not match its source:')
        for name, tool_name, problems in failures[:8]:
            print('  %s: %s: %s' % (name, tool_name, '; '.join(problems[:3])))
        return 1
    print('\nPASS: every copy matched its source byte for byte, link for link.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
