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
        hits=$(grep -nE "$PATTERN" /dev/null "$f")
        if [ -n "$hits" ]; then
            echo "$hits"
            fail=1
        fi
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
