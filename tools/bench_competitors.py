#!/usr/bin/env python3
"""Run a competitor's own listing path on the trees bench_tree.py built.

    tools/bench_competitors.py tui <root> <ranger|lf> [rounds]
    tools/bench_competitors.py ops <root> <ranger|lf> [rounds]

`tui` starts the real program in a 120x40 pseudo-terminal and times two things
on the same run:

  first-frame  the moment a file name of the folder is on the screen
  full        the moment the last name is on the screen after pressing G

The second number is the closest a full-screen program gives to "the listing is
finished": nothing more can arrive after the last row is reachable.

`ops` measures the engine the program uses for copies and deletes: ranger
copies with shutil.copy2 and deletes with os.unlink, lf runs the shell's cp,
mv and rm. Each round works on a fresh copy of the 5,000-file tree.

Both tools need their own environment (TERM, HOME); the script makes a temporary
one so a personal configuration cannot change the numbers.
"""
import fcntl
import os
import pty
import re
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import time

import pyte

ROWS, COLS = 40, 120
# Six digits in the wide trees, three in the deep one.
NAME = re.compile(r'file_\d+\.dat')
FIRST_FRAME_TIMEOUT = 60


def screen_text(screen):
    return '\n'.join(line.rstrip() for line in screen.display)


def wait_for(master, screen, stream, predicate, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        ready, _, _ = select.select([master], [], [], 0.05)
        if ready:
            try:
                data = os.read(master, 65536)
            except OSError:
                return False
            if not data:
                return False
            stream.feed(data.decode('utf-8', 'replace'))
        if predicate(screen_text(screen)):
            return True
    return False


def _child_setup():
    # lf opens /dev/tty itself, so the pty has to be the controlling terminal,
    # not just stdin. A process group of its own is what lets it become one.
    os.setsid()
    fcntl.ioctl(0, termios.TIOCSCTTY, 0)


def spawn(command, cwd, home):
    master, slave = pty.openpty()
    # A fixed window: the program paints the same number of rows every run.
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', ROWS, COLS, 0, 0))
    env = dict(os.environ)
    env.update({
        'TERM': 'xterm-256color',
        'HOME': home,
        'XDG_CONFIG_HOME': os.path.join(home, 'config'),
        'XDG_DATA_HOME': os.path.join(home, 'data'),
        'XDG_CACHE_HOME': os.path.join(home, 'cache'),
        'LANG': 'C.UTF-8',
        'LC_ALL': 'C.UTF-8',
        'RANGER_LOAD_DEFAULT_RC': 'FALSE',
    })
    for key in ('config', 'data', 'cache'):
        os.makedirs(os.path.join(home, key), exist_ok=True)
    process = subprocess.Popen(command, cwd=cwd, stdin=slave, stdout=slave,
                               stderr=slave, env=env, close_fds=True,
                               preexec_fn=_child_setup)
    os.close(slave)
    return process, master


def measure_tui(tool, root, folder, rounds):
    # The deep tree numbers its files with three digits; BENCH_NAME overrides the
    # template so the same driver can find the last row in either tree.
    template = os.environ.get('BENCH_NAME', 'file_%06d.dat')
    last = template % (int(os.environ.get('BENCH_COUNT', '100000')) - 1)
    home = tempfile.mkdtemp(prefix='bench-home-')
    results = []
    try:
        for _ in range(rounds):
            if tool == 'ranger':
                command = ['/tmp/venv/bin/ranger', '--clean', folder]
            else:
                command = ['/tmp/lf', folder]
            screen = pyte.Screen(COLS, ROWS)
            stream = pyte.Stream(screen)
            started = time.monotonic()
            process, master = spawn(command, root, home)
            try:
                # One round that misses a frame is a lost sample, not a failed
                # measurement: the tool is restarted and the round is dropped,
                # so a single slow start cannot throw away the other rounds.
                if not wait_for(master, screen, stream,
                                lambda text: NAME.search(text) is not None,
                                FIRST_FRAME_TIMEOUT):
                    print('%s: no first frame in this round' % tool)
                    continue
                first = (time.monotonic() - started) * 1000.0
                os.write(master, b'G')
                if not wait_for(master, screen, stream, lambda text: last in text, 180):
                    print('%s: last entry never appeared in this round' % tool)
                    continue
                full = (time.monotonic() - started) * 1000.0
            finally:
                try:
                    os.write(master, b'q')
                    process.wait(timeout=10)
                except Exception:
                    process.kill()
                    process.wait()
                os.close(master)
            results.append((first, full))
            print('COMPETITOR %s first-frame-ms=%.0f full-ms=%.0f' % (tool, first, full))
    finally:
        shutil.rmtree(home, ignore_errors=True)
    if not results:
        print('%s: no round produced a frame' % tool)
        return 1
    return 0


def measure_ops(tool, root, rounds):
    ops = os.path.join(root, 'ops')
    for round_number in range(rounds):
        destination = os.path.join(root, 'ops-%s-%d' % (tool, round_number))
        shutil.rmtree(destination, ignore_errors=True)
        os.makedirs(destination)
        started = time.monotonic()
        if tool == 'ranger':
            shutil.copytree(ops, os.path.join(destination, 'ops'), copy_function=shutil.copy2)
        else:
            subprocess.run(['cp', '-a', ops, os.path.join(destination, 'ops')], check=True)
        copy_ms = (time.monotonic() - started) * 1000.0

        landed = os.path.join(destination, 'ops')
        started = time.monotonic()
        for folder in sorted(os.listdir(landed)):
            path = os.path.join(landed, folder)
            for name in os.listdir(path):
                if tool == 'ranger':
                    os.rename(os.path.join(path, name), os.path.join(path, 'r_' + name))
                else:
                    subprocess.run(['mv', os.path.join(path, name), os.path.join(path, 'r_' + name)],
                                   check=True)
        rename_ms = (time.monotonic() - started) * 1000.0

        started = time.monotonic()
        if tool == 'ranger':
            for folder in sorted(os.listdir(landed)):
                path = os.path.join(landed, folder)
                for name in os.listdir(path):
                    os.unlink(os.path.join(path, name))
                os.rmdir(path)
            os.rmdir(landed)
        else:
            subprocess.run(['rm', '-rf', landed], check=True)
        delete_ms = (time.monotonic() - started) * 1000.0
        shutil.rmtree(destination, ignore_errors=True)
        print('COMPETITOR %s copy-ms=%.0f rename-ms=%.0f delete-ms=%.0f'
              % (tool, copy_ms, rename_ms, delete_ms))
    return 0


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    mode, root, tool = sys.argv[1], os.path.abspath(sys.argv[2]), sys.argv[3]
    rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 3
    if mode == 'tui':
        if tool not in ('ranger', 'lf'):
            print('unknown tool')
            return 2
        folder = os.path.join(root, os.environ.get('BENCH_FOLDER', 'large'))
        return measure_tui(tool, root, folder, rounds)
    if mode == 'ops':
        return measure_ops(tool, root, rounds)
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main())
