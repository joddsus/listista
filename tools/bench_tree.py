#!/usr/bin/env python3
"""Build the scratch trees the competitor comparison measures.

    tools/bench_tree.py <root> [count]

Creates, idempotently:

  <root>/large      count empty files named file_000000.dat ...
  <root>/deep       a chain of 20 folders, absolute path over 300 characters,
                    with 200 files in the last one
  <root>/ops        50 folders of 100 one-kilobyte files (5,000 files)
  <root>/ops-dst    an empty folder, the copy target

All three tools are pointed at the same trees, so a number is comparable only
within one root. Use a tmpfs root for the cached case and a disk root for the
other; the filesystem is part of the context recorded next to the numbers.
"""
import os
import sys


def touch(path):
    with open(path, 'wb'):
        pass


def build_large(root, count):
    folder = os.path.join(root, 'large')
    os.makedirs(folder, exist_ok=True)
    for i in range(count):
        touch(os.path.join(folder, 'file_%06d.dat' % i))
    return folder


def build_deep(root):
    folder = os.path.join(root, 'deep')
    os.makedirs(folder, exist_ok=True)
    for i in range(20):
        folder = os.path.join(folder, 'deep folder %02d' % i)
        os.makedirs(folder, exist_ok=True)
    for i in range(200):
        touch(os.path.join(folder, 'file_%03d.dat' % i))
    return folder


def build_ops(root):
    folder = os.path.join(root, 'ops')
    os.makedirs(folder, exist_ok=True)
    payload = b'x' * 1024
    for d in range(50):
        sub = os.path.join(folder, 'dir_%02d' % d)
        os.makedirs(sub, exist_ok=True)
        for i in range(100):
            with open(os.path.join(sub, 'item_%03d.dat' % i), 'wb') as handle:
                handle.write(payload)
    os.makedirs(os.path.join(root, 'ops-dst'), exist_ok=True)
    return folder


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = os.path.abspath(sys.argv[1])
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 100000
    os.makedirs(root, exist_ok=True)
    large = build_large(root, count)
    deep = build_deep(root)
    ops = build_ops(root)
    print('large=%s entries=%d' % (large, count))
    print('deep=%s path-length=%d entries=200' % (deep, len(deep)))
    print('ops=%s files=5000 bytes=5120000' % ops)
    return 0


if __name__ == '__main__':
    sys.exit(main())
