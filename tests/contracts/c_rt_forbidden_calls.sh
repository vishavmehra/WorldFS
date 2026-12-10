#!/bin/sh
# tests/contracts/c_rt_forbidden_calls.sh -- PROTECTED contract test, invariant I-6
# (docs/testing.md section 3). Add only; never skip or loosen.
#
# The real-time files must not allocate, lock, sleep or touch stdio or files. This greps the
# WHOLE file, not only the fenced regions: stricter than testing.md, and the same rule as the
# pre-commit hook. A mention in a comment also fails; reword the comment.
#
# It scans EVERY .c file under qnx/ctrl, qnx/safety and qnx/armdrv that exists, not a fixed list
# of three names: a list went quiet when a named file (qnx/ctrl/loop.c) was not on the branch,
# and a new file in these directories was never looked at. Each directory must also hold at least
# one .c file, so an empty or renamed directory fails instead of passing on nothing.
#
# One narrow waiver (lane L36, Opus review pending): a line whose own comment contains
# `rt-startup-only` is skipped. It is for the few lines that run before the loop or the monitor
# starts (a start-up failure message, the wait for another process to come up). Each waived line
# is printed as `waived: <file>:<line>` so a reader sees every one. A waiver in any file whose name
# is not main.c fails the test: a main.c is where a process starts, and nothing else may wait or
# print. Runtime messages go to the system logger (qnx/safety/rtlog.h), never to a waiver.
cd "$(dirname "$0")/../.." || exit 2

PATTERN='\b(malloc|calloc|realloc|free|printf|fprintf|sprintf|snprintf|puts'
PATTERN="$PATTERN"'|fopen|fwrite|fread|pthread_mutex_lock|pthread_mutex_trylock'
PATTERN="$PATTERN"'|sem_wait|sleep|usleep|nanosleep)\b'
DIRS="qnx/ctrl qnx/safety qnx/armdrv"

fail=0
total=0
for d in $DIRS; do
    files=$(find "$d" -type f -name '*.c' 2>/dev/null | sort)
    n=0
    for f in $files; do
        n=$((n + 1))
        # /dev/null forces grep to print the file name even for one file.
        all=$(grep -nE "$PATTERN" /dev/null "$f")
        hits=$(printf '%s
' "$all" | grep -v 'rt-startup-only')
        if [ -n "$hits" ]; then
            echo "$hits"
            fail=1
        fi
        waived=$(printf '%s
' "$all" | grep 'rt-startup-only' | cut -d: -f1,2)
        for w in $waived; do
            case "${w%%:*}" in
                */main.c) echo "waived: $w" ;;
                *) echo "$w: rt-startup-only waiver outside a main.c"; fail=1 ;;
            esac
        done
    done
    if [ "$n" -lt 1 ]; then
        echo "c_rt_forbidden_calls: $d holds no .c file, so nothing in it was scanned"
        fail=1
    fi
    echo "c_rt_forbidden_calls: scanned $n file(s) in $d"
    total=$((total + n))
done

if [ "$fail" -ne 0 ]; then
    echo "c_rt_forbidden_calls: FAIL"
    exit 1
fi
echo "c_rt_forbidden_calls: PASS ($total files scanned)"
