#!/usr/bin/env python3
"""Compare the copy of two builds on the same tree, one run after the other.

    tools/compare_copy.py --before OLD/tests/bench_workload [--current PATH] \
        [--runs 20] [--rounds 5] [--files 20000] [--keep]

`tests/bench_workload` measures several paths in one process, and those paths
drift between windows on this machine, so a full paired comparison can move a
row whose code did not change. This script reads only the two copy lines from
the workload (`MEDIAN copy-small` and `MEDIAN copy-large`) and ignores the rest.
That is the copy-only comparison the durability section of docs/BENCHMARKS.md
records.

Every run measures `--rounds` copies inside one process; the first of them is
the binary's own warm-up. `--runs` runs of each build alternate, and the build
that goes first swaps every run. The result is the median of the per-run
medians for each build, plus the difference, so a slow minute of the sandbox
moves both columns and not just one.

The tree is the one tools/bench.py builds (5,000 x 1 KiB in 50 folders and four
16 MiB files), made fresh in a temporary root and removed at the end unless
`--keep`. Nothing is left behind.
"""
import argparse
import os
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from bench import build_tree  # noqa: E402  (the tree shape must stay the same)


def find_binary(name):
    for base in ('/tmp/b3', '/tmp/asan', os.path.join(REPO, 'build')):
        candidate = os.path.join(base, 'tests', name)
        if os.path.exists(candidate):
            return candidate
    return shutil.which(name)


def copy_lines(output):
    """{case: ms} for the two copy workloads of one bench_workload run."""
    found = {}
    for line in output.splitlines():
        if not line.startswith('MEDIAN copy-'):
            continue
        parts = line.split()
        if len(parts) < 3:
            continue
        fields = dict(piece.split('=', 1) for piece in parts[2:] if '=' in piece)
        case = parts[1]
        try:
            found[case] = float(fields['ms'])
        except (KeyError, ValueError):
            pass
    return found


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--before', required=True,
                        help='bench_workload built from the older commit')
    parser.add_argument('--current', default=None,
                        help='bench_workload of this tree (default: search the build trees)')
    parser.add_argument('--runs', type=int, default=20,
                        help='runs of each build; the order swaps every run')
    parser.add_argument('--rounds', type=int, default=5,
                        help='copies per run of bench_workload')
    parser.add_argument('--files', type=int, default=20000,
                        help='files in the enumeration folder; the copy tree is fixed')
    parser.add_argument('--keep', action='store_true', help='keep the tree')
    args = parser.parse_args()

    current = args.current or find_binary('bench_workload')
    if not current or not os.path.exists(current):
        print('the current tests/bench_workload was not found', file=sys.stderr)
        return 2
    if not os.path.exists(args.before):
        print('the before tests/bench_workload was not found: %s' % args.before,
              file=sys.stderr)
        return 2

    base = '/dev/shm' if os.path.isdir('/dev/shm') and os.access('/dev/shm', os.W_OK) else None
    root = tempfile.mkdtemp(prefix='listista-compare-', dir=base)
    print('root: %s' % root)
    print('runs: %d, copies per run: %d (one warm-up inside each run)' % (args.runs, args.rounds))
    samples = {'before': {}, 'current': {}}
    try:
        build_tree(root, args.files)
        for run in range(args.runs):
            order = ([('before', args.before), ('current', current)] if run % 2 == 0
                     else [('current', current), ('before', args.before)])
            for key, binary in order:
                completed = subprocess.run([binary, root, str(args.rounds)],
                                           capture_output=True, text=True, timeout=1800)
                if completed.returncode != 0:
                    print(completed.stdout)
                    print(completed.stderr, file=sys.stderr)
                    return completed.returncode
                for case, value in copy_lines(completed.stdout + completed.stderr).items():
                    samples[key].setdefault(case, []).append(value)
    finally:
        if not args.keep:
            shutil.rmtree(root, ignore_errors=True)
        else:
            print('kept: %s' % root)

    lines = ['| Copy | before | after | difference |',
             '| --- | ---: | ---: | ---: |']
    print()
    for case in sorted(samples['before']):
        before = statistics.median(samples['before'][case])
        after = statistics.median(samples['current'].get(case, [float('nan')]))
        lines.append('| %s | %.0f ms | %.0f ms | %+.0f ms |' % (case, before, after, after - before))
        print('%-12s before %7.0f ms  after %7.0f ms  difference %+.0f ms'
              % (case, before, after, after - before))
    print()
    print('\n'.join(lines))
    return 0


if __name__ == '__main__':
    sys.exit(main())
