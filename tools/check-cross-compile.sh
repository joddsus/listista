#!/bin/sh
# Cross-compile every source and test file for Windows and macOS.
#
# A CMake configure/build/CTest run needs the target machine itself (or a CI
# runner). This script covers the part that can be checked anywhere: it asks
# Zig's bundled clang, MinGW-w64 headers and Apple headers to compile every
# translation unit of the application and of the test suite for the target, so a
# POSIX-only include, a struct member spelled differently by the platform or a
# missing platform guard fails here instead of in a release run.
#
# It compiles, it does not link and it does not run the tests: run
# tools/build-qt64.sh on Linux and the `.github/workflows/build.yml` jobs on
# macOS and Windows to configure, build and run the CTest suite.
#
# Usage:
#   tools/check-cross-compile.sh                both targets
#   tools/check-cross-compile.sh windows        x86_64-windows-gnu only
#   tools/check-cross-compile.sh macos           aarch64-macos only
#   tools/check-cross-compile.sh --help
#
# Environment:
#   ZIG                 zig executable (default: zig on PATH)
#   LISTISTA_QT_INCLUDE Qt 6 header directory, the one holding QtCore/
#                       (default: qmake6 -query QT_INSTALL_HEADERS, else
#                       ~/qt64/usr/include/x86_64-linux-gnu/qt6, the prefix
#                       tools/build-qt64.sh provisions)
#   LISTISTA_MOC        moc executable (default: moc on PATH, else the one next
#                       to qmake6)
#
# The Qt headers only provide the class declarations, so the same headers
# describe the API on every platform; the compiler still applies the target's
# own preprocessor and system headers, which is what this script exercises.
#
# Known gap: Zig's bundled Apple headers ship no <sys/xattr.h>, although the
# real macOS SDK does, so src/fileops.cpp is reported as skipped, not failed,
# on the macOS target.

set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ZIG=${ZIG:-zig}
QT=${LISTISTA_QT_INCLUDE:-}
MOC=${LISTISTA_MOC:-}

die() {
    printf 'check-cross-compile: %s\n' "$*" >&2
    exit 1
}

usage() {
    sed -n '/^# Usage:/,/^#$/p' "$0" | sed 's/^# \{0,1\}//'
}

for arg in "$@"; do
    case $arg in
        -h|--help) usage; exit 0 ;;
        windows|macos) ;;
        *) die "unknown argument: $arg (try --help)" ;;
    esac
done
[ $# -gt 0 ] || set -- windows macos

command -v "$ZIG" >/dev/null 2>&1 || die "zig is required (set ZIG=/path/to/zig)"

if [ -z "$QT" ]; then
    if command -v qmake6 >/dev/null 2>&1; then
        QT=$(qmake6 -query QT_INSTALL_HEADERS)
    elif [ -d "$HOME/qt64/usr/include/x86_64-linux-gnu/qt6" ]; then
        QT=$HOME/qt64/usr/include/x86_64-linux-gnu/qt6
    else
        die "Qt 6 headers are required (set LISTISTA_QT_INCLUDE)"
    fi
fi
[ -d "$QT/QtCore" ] || die "$QT does not look like a Qt 6 include directory"

if [ -z "$MOC" ]; then
    if command -v moc >/dev/null 2>&1; then
        MOC=moc
    elif command -v qmake6 >/dev/null 2>&1; then
        MOC=$(dirname "$(qmake6 -query QT_HOST_LIBS)/")/libexec/moc
    else
        die "moc is required (set LISTISTA_MOC)"
    fi
fi
[ -x "$MOC" ] || command -v "$MOC" >/dev/null 2>&1 ||
    die "$MOC is not executable"

work=$(mktemp -d "${TMPDIR:-/tmp}/listista-cross.XXXXXX")

# Qt's host libraries (libQt6Core and friends) must be on the loader path
# for moc to start.
export LD_LIBRARY_PATH="$HOME/qt64/usr/lib/x86_64-linux-gnu:$HOME/qt6/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
trap 'rm -rf "$work"' EXIT INT TERM

# Qt exports QT_<MODULE>_LIB from its CMake targets; without them <QtTest>
# leaves mouseClick and keyClick out, exactly as it would in a real build that
# forgot to link the module.
DEFINES="-DQT_CORE_LIB -DQT_GUI_LIB -DQT_WIDGETS_LIB -DQT_CONCURRENT_LIB -DQT_TESTLIB_LIB -DLISTISTA_VERSION=\"cross\""
INCLUDES="-I$ROOT/src -I$ROOT/tests -I$QT -I$QT/QtCore -I$QT/QtGui -I$QT/QtWidgets -I$QT/QtConcurrent -I$QT/QtTest -I$HOME/qt6/include -I$HOME/qt6/include/x86_64-linux-gnu"

# The tests include their own .moc, so generate them once with the host moc:
# its output is target independent.
printf '== Generating moc files with %s\n' "$MOC"
for test in "$ROOT"/tests/*.cpp; do
    name=$(basename "$test" .cpp)
    # shellcheck disable=SC2086
    "$MOC" $INCLUDES -o "$work/$name.moc" "$test" 2>/dev/null || true
done
INCLUDES="$INCLUDES -I$work"

failed=0
skipped=0
for target in "$@"; do
    case $target in
        windows) triple=x86_64-windows-gnu ;;
        macos) triple=aarch64-macos ;;
    esac

    printf '== Compiling for %s (%s)\n' "$target" "$triple"
    count=0
    for file in "$ROOT"/src/*.cpp "$ROOT"/tests/*.cpp; do
        # shellcheck disable=SC2086
        out=$("$ZIG" c++ -target "$triple" -std=c++17 -w -fno-color-diagnostics \
                  $DEFINES $INCLUDES -c "$file" -o "$work/out.o" 2>&1) && count=$((count + 1)) && continue

        # Zig's bundled Apple headers omit <sys/xattr.h>; the real SDK has it,
        # so this one file cannot be checked here.
        if [ "$target" = macos ] &&
           printf '%s' "$out" | grep -q "sys/xattr.h' file not found"; then
            printf 'SKIP %s (Zig ships no sys/xattr.h; the macOS SDK does)\n' \
                "${file#"$ROOT"/}"
            skipped=$((skipped + 1))
            continue
        fi

        failed=$((failed + 1))
        printf 'FAIL %s\n%s\n' "${file#"$ROOT"/}" "$out"
    done
    printf '== %s: %s files compiled\n' "$target" "$count"
done

if [ "$failed" -ne 0 ]; then
    printf '\n%s file(s) do not compile for these targets\n' "$failed" >&2
    exit 1
fi
printf '\nEvery source and test file compiles for: %s' "$*"
[ "$skipped" -eq 0 ] || printf ' (%s skipped)' "$skipped"
printf '\n'
