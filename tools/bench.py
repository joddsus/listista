#!/usr/bin/env python3
"""One reproducible benchmark: Listista against the best references on this machine.

    tools/bench.py [--rounds N] [--files N] [--listista PATH] [--write PATH] [--keep]

The script owns the whole workload, so a run is one command:

1. It builds a fresh tree in a new temporary root (tmpfs when `/dev/shm` exists,
   else the system temp folder) and removes it at the end unless `--keep`:

     flat   20,000 empty files in one folder       directory enumeration
     tree   200 folders x 100 files, 20 of them    recursive name search
            named needle_XX.dat, so a finder
            must read every name and return 20
     ops    50 folders x 100 files x 1 KiB         bulk copy of 5,000 files
     big    four 16 MiB files                      bulk copy throughput

2. It measures Listista through `tests/bench_workload`, which calls the same
   classes the window does: `LocalBackend::list`, `SearchScan::run` and
   `FileOps::copyAllResult` (with its hash check, fsync and atomic publish).

3. It measures the references on the same tree: `find` for enumeration and
   name search, `fd` for name search, `cp -a` and `rsync -a` for copy, and the
   full-screen listing of `lf` and `ranger` through `tools/bench_competitors.py`
   when their binaries and `pyte` are present.

Every measurement has one untimed warm-up run and then `--rounds` runs; the
median is reported. Nothing here is a unit test, so a slow machine records slow
numbers. No tree is left behind.

The reference set on this machine, stated plainly: the package manager could
not install anything (no root and no package index), so `lf` is the upstream
static release binary and `ranger` is installed from PyPI; `find`, `cp`, `rsync`
and `fd` (upstream release binary) are the other references. `mc`, `nnn` and
`vifm` could not be installed: there is no root and no package index.
"""
import argparse
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
NEEDLE_COUNT = 20


def touch(path):
    with open(path, 'wb'):
        pass


def build_tree(root, files):
    """The whole workload. Same names and sizes on every run and machine."""
    flat = os.path.join(root, 'flat')
    os.makedirs(flat)
    for i in range(files):
        touch(os.path.join(flat, 'file_%06d.dat' % i))

    tree = os.path.join(root, 'tree')
    os.makedirs(tree)
    per_folder = max(1, files // 200)
    made = 0
    for d in range(200):
        folder = os.path.join(tree, 'dir_%03d' % d)
        os.makedirs(folder)
        for i in range(per_folder):
            name = 'item_%05d.dat' % (d * per_folder + i)
            touch(os.path.join(folder, name))
            made += 1
    # The search targets, spread over the tree, so a finder cannot stop early.
    for i in range(NEEDLE_COUNT):
        touch(os.path.join(tree, 'dir_%03d' % (i * 7 % 200), 'needle_%02d.dat' % i))

    ops = os.path.join(root, 'ops')
    os.makedirs(ops)
    payload = b'x' * 1024
    for d in range(50):
        folder = os.path.join(ops, 'dir_%02d' % d)
        os.makedirs(folder)
        for i in range(100):
            with open(os.path.join(folder, 'item_%03d.dat' % i), 'wb') as handle:
                handle.write(payload)

    big = os.path.join(root, 'big')
    os.makedirs(big)
    block = b'0' * (1024 * 1024)
    for i in range(4):
        with open(os.path.join(big, 'blob_%d.bin' % i), 'wb') as handle:
            for _ in range(16):
                handle.write(block)
    return flat, tree, ops, big, made


def timed(command, cwd=None):
    started = time.monotonic()
    subprocess.run(command, cwd=cwd, check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
    return (time.monotonic() - started) * 1000.0


def measure(run_once, rounds):
    """One untimed warm-up run, then `rounds` timed runs."""
    run_once()
    return [run_once() for _ in range(rounds)]


def median(values):
    return statistics.median(values) if values else float('nan')


def parse_benchworkload(output):
    """MEDIAN lines from tests/bench_workload, keyed by name."""
    results = {}
    for line in output.splitlines():
        if not line.startswith('MEDIAN '):
            continue
        parts = line.split()
        name = parts[1]
        fields = dict(piece.split('=', 1) for piece in parts[2:] if '=' in piece)
        results[name] = fields
    return results


PHASES = ['tree-walk', 'plan', 'item-check', 'list-folders', 'stat', 'open', 'read',
          'write', 'hash', 'flush', 'fsync-file', 'readback', 'meta-read', 'meta-apply',
          'rename', 'fsync-dir']


def parse_phases(output):
    """PHASE lines from tests/bench_workload: {case: {phase: [ms, ...]}}."""
    values = {}
    for line in output.splitlines():
        if not line.startswith('PHASE '):
            continue
        parts = line.split()
        if len(parts) < 3:
            continue
        case, phase = parts[1], parts[2]
        fields = dict(piece.split('=', 1) for piece in parts[3:] if '=' in piece)
        if 'ms' in fields:
            values.setdefault(case, {}).setdefault(phase, []).append(float(fields['ms']))
    return values


def parse_counts(output):
    """Integer PHASE fields: {case: {'files': n, 'dir-syncs': n, ...}}."""
    counts = {}
    for line in output.splitlines():
        if not line.startswith('PHASE '):
            continue
        parts = line.split()
        if len(parts) < 3:
            continue
        case = parts[1]
        fields = dict(piece.split('=', 1) for piece in parts[2:] if '=' in piece)
        for key in ('files', 'dir-syncs', 'unsynced-max'):
            if key in fields:
                try:
                    counts.setdefault(case, {})[key] = int(fields[key])
                except ValueError:
                    pass
    return counts


def merge_phases(into, more):
    for case, phases in more.items():
        for phase, values in phases.items():
            into.setdefault(case, {}).setdefault(phase, []).extend(values)
    return into


def copy_breakdown(phases, totals):
    """Per-phase medians for the two copy workloads, plus the unattributed rest."""
    cases = ('copy-small', 'copy-large')
    lines = ['| Copy phase | 5,000 x 1 KiB | one 64 MiB file |',
             '| --- | ---: | ---: |']
    sums = {case: 0.0 for case in cases}
    for phase in PHASES:
        cells = []
        for case in cases:
            values = phases.get(case, {}).get(phase)
            if values:
                value = median(values)
                sums[case] += value
                cells.append('%.1f ms' % value)
            else:
                cells.append('—')
        lines.append('| %s | %s | %s |' % (phase, cells[0], cells[1]))
    rest = [totals.get(case, 0.0) - sums[case] for case in cases]
    lines.append('| unattributed (Qt calls, per-item bookkeeping, close) | %.1f ms | %.1f ms |'
                 % (rest[0], rest[1]))
    lines.append('| **total** | **%.1f ms** | **%.1f ms** |'
                 % (totals.get('copy-small', 0.0), totals.get('copy-large', 0.0)))
    return '\n'.join(lines)


def competitor_tui(tool, root, rounds, folder='flat', count=20000, name='file_%06d.dat'):
    """The full-screen listing of a real file manager, when one is available."""
    entries = [(tool, os.path.join(HERE, 'bench_competitors.py'))]
    python = '/tmp/venv/bin/python' if os.path.exists('/tmp/venv/bin/python') else sys.executable
    if subprocess.run([python, '-c', 'import pyte'], capture_output=True).returncode != 0:
        return None, 'pyte not installed for %s' % python
    env = dict(os.environ)
    env['BENCH_FOLDER'] = folder
    env['BENCH_COUNT'] = str(count)
    env['BENCH_NAME'] = name
    started = time.monotonic()
    completed = subprocess.run([python, os.path.join(HERE, 'bench_competitors.py'), 'tui',
                                root, tool, str(rounds)],
                               env=env, capture_output=True, text=True, timeout=600)
    if completed.returncode != 0:
        return None, completed.stdout.strip() or completed.stderr.strip()
    firsts, fulls = [], []
    for line in completed.stdout.splitlines():
        if not line.startswith('COMPETITOR '):
            continue
        fields = dict(piece.split('=', 1) for piece in line.split()[2:] if '=' in piece)
        firsts.append(float(fields['first-frame-ms']))
        fulls.append(float(fields['full-ms']))
    return (median(firsts), median(fulls)), '%.0f s' % (time.monotonic() - started)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--rounds', type=int, default=3)
    parser.add_argument('--files', type=int, default=20000)
    parser.add_argument('--listista', default=None,
                        help='path to tests/bench_workload (default: search the build trees)')
    parser.add_argument('--before', default=None,
                        help='a bench_workload built from an older commit: it is measured on '
                             'the same tree, in the same window, so a before/after is paired')
    parser.add_argument('--write', default=None, help='write the recorded numbers here')
    parser.add_argument('--keep', action='store_true', help='keep the tree for inspection')
    args = parser.parse_args()

    listista = args.listista or find_binary('bench_workload')
    if not listista:
        print('tests/bench_workload was not found; build it (cmake --build <dir> --target '
              'bench_workload) and pass --listista', file=sys.stderr)
        return 2

    base = '/dev/shm' if os.path.isdir('/dev/shm') and os.access('/dev/shm', os.W_OK) else None
    root = tempfile.mkdtemp(prefix='listista-bench-', dir=base)
    print('root: %s' % root)
    print('rounds: %d (one warm-up run before each measurement)' % args.rounds)
    print('references: %s' % ', '.join(available_references()))
    try:
        flat, tree, ops, big, tree_files = build_tree(root, args.files)
        print('flat: %d files  tree: %d files  ops: 5000 files  big: 64 MiB'
              % (args.files, tree_files))

        if args.before:
            # A paired comparison. Two builds run back to back drift by two to
            # three times on this sandbox, so each pair runs one measured round
            # of each binary and the order swaps every pair. The reported value
            # is the median of the pairs, and an unchanged path should come out
            # even: that is the control.
            sample_time = {}
            sample_extra = {}
            phase_values = {}
            counts = {}
            for pair in range(args.rounds):
                order = ([('before', args.before), ('current', listista)] if pair % 2 == 0
                         else [('current', listista), ('before', args.before)])
                for key, binary in order:
                    completed = subprocess.run([binary, root, '1'], capture_output=True,
                                               text=True, timeout=1800)
                    if completed.returncode != 0:
                        print(completed.stdout)
                        print(completed.stderr, file=sys.stderr)
                        return completed.returncode
                    parsed = parse_benchworkload(completed.stdout + completed.stderr)
                    # Phases describe the build whose cost the table reports, so
                    # only the current build's rounds go into the breakdown.
                    if key == 'current':
                        merge_phases(phase_values, parse_phases(completed.stdout + completed.stderr))
                        counts = parse_counts(completed.stdout + completed.stderr)
                    for name, fields in parsed.items():
                        sample_extra[name] = fields
                        if 'ms' not in fields:
                            continue  # a one-off figure, not a timed round
                        sample_time.setdefault(name, {'before': [], 'current': []})[key].append(
                            float(fields['ms']))
            listista_results = {name: dict(sample_extra[name], ms='%.1f' % median(values['current']))
                                for name, values in sample_time.items()}
            before_results = {name: dict(sample_extra[name], ms='%.1f' % median(values['before']))
                              for name, values in sample_time.items()}
        else:
            completed = subprocess.run([listista, root, str(args.rounds)],
                                       capture_output=True, text=True, timeout=1800)
            if completed.returncode != 0:
                print(completed.stdout)
                print(completed.stderr, file=sys.stderr)
                return completed.returncode
            # qInfo writes to stderr, so both streams carry measurement lines.
            listista_results = parse_benchworkload(completed.stdout + completed.stderr)
            phase_values = parse_phases(completed.stdout + completed.stderr)
            counts = parse_counts(completed.stdout + completed.stderr)
            before_results = {}

        rows = []

        def add(operation, our_ms, reference, reference_ms, note='', before=None):
            rows.append((operation, our_ms, reference, reference_ms, note, before))
            print('%-22s Listista %8.0f ms%s   %-24s %8.0f ms  %s'
                  % (operation, our_ms,
                     '' if before is None else ' (before %5.0f)' % before,
                     reference, reference_ms, note))

        # --- directory enumeration: 20,000 entries in one folder
        add('enumerate 20,000',
            float(listista_results['enum-flat']['ms']),
            'find -printf %f %s %T@',
            median(measure(lambda: timed(['find', flat, '-mindepth', '1', '-maxdepth', '1',
                                          '-printf', '%f %s %T@\n']), args.rounds)),
            'same metadata per entry',
            before_ms(before_results, 'enum-flat'))

        # --- recursive name search: 20,000 files in 200 folders
        needle_matches = int(listista_results['search-name']['matches'])
        find_count = subprocess.run(['find', tree, '-name', '*needle*'],
                                    capture_output=True, text=True).stdout.count('\n')
        fd_count = None
        if fd_binary():
            fd_count = subprocess.run([fd_binary(), '--color', 'never', 'needle', tree],
                                      capture_output=True, text=True).stdout.count('\n')
        if find_count != needle_matches or (fd_count is not None and fd_count != needle_matches):
            print('MATCH MISMATCH: Listista=%d find=%d fd=%s'
                  % (needle_matches, find_count, fd_count), file=sys.stderr)
            return 3
        add('search 20,000 name',
            float(listista_results['search-name']['ms']),
            'find -name', median(measure(lambda: timed(['find', tree, '-name', '*needle*']),
                                         args.rounds)),
            '%d matches each' % needle_matches,
            before_ms(before_results, 'search-name'))
        if fd_binary():
            add('search 20,000 name', float(listista_results['search-name']['ms']),
                'fd name', median(measure(lambda: timed([fd_binary(), '--color', 'never',
                                                         'needle', tree]), args.rounds)),
                'fd uses %d threads' % os.cpu_count(),
                before_ms(before_results, 'search-name'))

        # --- bulk copy: 5,000 small files
        def cp_small(round_number=[0]):
            round_number[0] += 1
            destination = os.path.join(root, 'cp-%d' % round_number[0])
            shutil.rmtree(destination, ignore_errors=True)
            os.makedirs(destination)
            elapsed = timed(['cp', '-a', ops, os.path.join(destination, 'ops')])
            shutil.rmtree(destination, ignore_errors=True)
            return elapsed

        add('copy 5,000 small',
            float(listista_results['copy-small']['ms']),
            'cp -a', median(measure(cp_small, args.rounds)),
            'Listista also hashes and fsyncs',
            before_ms(before_results, 'copy-small'))

        def rsync_small(round_number=[0]):
            round_number[0] += 1
            destination = os.path.join(root, 'rsync-%d' % round_number[0])
            shutil.rmtree(destination, ignore_errors=True)
            os.makedirs(destination)
            elapsed = timed(['rsync', '-a', ops + '/', destination + '/'])
            shutil.rmtree(destination, ignore_errors=True)
            return elapsed

        add('copy 5,000 small', float(listista_results['copy-small']['ms']),
            'rsync -a', median(measure(rsync_small, args.rounds)), 'no verification',
            before_ms(before_results, 'copy-small'))

        # --- bulk copy: 64 MiB of large files
        def cp_big(round_number=[0]):
            round_number[0] += 1
            destination = os.path.join(root, 'cp-big-%d' % round_number[0])
            shutil.rmtree(destination, ignore_errors=True)
            os.makedirs(destination)
            elapsed = timed(['cp', '-a', big + '/.', destination + '/'])
            shutil.rmtree(destination, ignore_errors=True)
            return elapsed

        add('copy 64 MiB',
            float(listista_results['copy-large']['ms']),
            'cp -a', median(measure(cp_big, args.rounds)),
            'throughput %s MB/s' % listista_results['copy-large'].get('throughput', '?'),
            before_ms(before_results, 'copy-large'))

        # --- full-screen listing by real file managers
        # A full-screen program pays its own process start, and one slow start
        # aborts a whole ranger run, so it gets three rounds; the bytes on the
        # screen are still the same listing the other tools read.
        for tool in ('lf', 'ranger'):
            result, note = competitor_tui(tool, root, min(args.rounds, 3))
            if result is None:
                print('%-22s %-39s skipped (%s)' % ('list 20,000 (TUI)', tool, note))
                continue
            add('list 20,000 (TUI)', float(listista_results['enum-flat']['ms']), tool,
                result[1], 'first frame %.0f ms; includes process start' % result[0],
                before_ms(before_results, 'enum-flat'))

        totals = {'copy-small': float(listista_results['copy-small']['ms']),
                  'copy-large': float(listista_results['copy-large']['ms'])}
        breakdown = copy_breakdown(phase_values, totals)
        print()
        print('Copy cost by phase (median over the rounds above):')
        print(breakdown)
        fsync_line = ''
        if listista_results.get('dir-fsync', {}).get('us'):
            fsync_line = ('One folder-entry fsync on this filesystem: %s us'
                          % listista_results['dir-fsync']['us'])
            print(fsync_line)
        durability = ''
        if 'copy-small' in counts and 'dir-syncs' in counts['copy-small']:
            durability = ('Folder-entry syncs for the 5,000-file job: %d, largest unsynced '
                          'batch %d names.'
                          % (counts['copy-small']['dir-syncs'],
                             counts['copy-small'].get('unsynced-max', 0)))
            print(durability)
        print()
        table = markdown(rows, args.rounds, paired=bool(args.before))
        print(table)
        if args.write:
            with open(args.write, 'w') as handle:
                handle.write('## Copy cost by phase\n\n' + breakdown + '\n\n'
                             '%s\n\n## Against the references\n\n'
                             % durability)
                handle.write(table)
            print('written: %s' % args.write)
    finally:
        if not args.keep:
            shutil.rmtree(root, ignore_errors=True)
        else:
            print('kept: %s' % root)
    return 0


def find_binary(name):
    for base in ('/tmp/b3', '/tmp/asan', os.path.join(REPO, 'build')):
        candidate = os.path.join(base, 'tests', name)
        if os.path.exists(candidate):
            return candidate
    return shutil.which(name)


def before_ms(results, name):
    if name in results:
        return float(results[name]['ms'])
    return None


def fd_binary():
    if shutil.which('fd'):
        return shutil.which('fd')
    if os.path.exists('/tmp/fd'):
        return '/tmp/fd'
    return None


def available_references():
    found = []
    for tool in ('find', 'cp', 'rsync'):
        if shutil.which(tool):
            found.append(tool)
    if fd_binary():
        found.append('fd')
    for tool, path in (('lf', '/tmp/lf'), ('ranger', '/tmp/venv/bin/ranger')):
        if os.path.exists(path):
            found.append(tool)
    return found


def markdown(rows, rounds, paired=False):
    if paired:
        lines = ['| Operation | Listista before | Listista | Reference | Reference ms | Note |',
                 '| --- | ---: | ---: | --- | ---: | --- |']
    else:
        lines = ['| Operation | Listista | Reference | Reference ms | Note |',
                 '| --- | ---: | --- | ---: | --- |']
    for operation, our_ms, reference, reference_ms, note, before in rows:
        cells = ['%s' % operation]
        if paired:
            cells.append('%.0f ms' % before if before is not None else '—')
        cells += ['%.0f ms' % our_ms, reference, '%.0f ms' % reference_ms, note]
        lines.append('| ' + ' | '.join(cells) + ' |')
    lines.append('')
    if paired:
        lines.append('Median of %d paired rounds; the order of the two builds swaps every '
                     'round, so a drift in the machine hits both.' % rounds)
        lines.append('The before column is a `bench_workload` built from the commit named in '
                     'the text, measured on the same tree in the same window.')
    else:
        lines.append('Median of %d runs after one warm-up run, on one tree, in one window.'
                     % rounds)
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    sys.exit(main())
