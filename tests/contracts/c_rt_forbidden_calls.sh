#!/bin/sh
# tests/contracts/c_rt_forbidden_calls.sh -- PROTECTED contract test, invariant I-6
# (docs/testing.md section 3). Add only; never skip or loosen.
#
# The real-time files must not allocate, lock, sleep or touch stdio or files. This greps the
# WHOLE file, not only the fenced regions: stricter than testing.md, and the same rule as the
# pre-commit hook. A mention in a comment also fails; reword the comment.
cd "$(dirname "$0")/../.." || exit 2

PATTERN='\b(malloc|calloc|realloc|free|printf|fprintf|sprintf|snprintf|puts'
PATTERN="$PATTERN"'|fopen|fwrite|fread|pthread_mutex_lock|pthread_mutex_trylock'
PATTERN="$PATTERN"'|sem_wait|sleep|usleep|nanosleep)\b'
FILES="qnx/ctrl/loop.c qnx/safety/monitor.c qnx/armdrv/limits.c"

fail=0
for f in $FILES; do
    if [ ! -f "$f" ]; then
        echo "c_rt_forbidden_calls: $f absent on this branch"
        continue
    fi
    # /dev/null forces grep to print the file name even for one file.
    hits=$(grep -nE "$PATTERN" /dev/null "$f")
    if [ -n "$hits" ]; then
        echo "$hits"
        fail=1
    fi
done

if [ "$fail" -ne 0 ]; then
    echo "c_rt_forbidden_calls: FAIL"
    exit 1
fi
echo "c_rt_forbidden_calls: PASS"
