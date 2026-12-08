#!/bin/sh
# tests/contracts/c_pure_files.sh -- PROTECTED contract test (docs/testing.md section 3; CLAUDE.md 3.1).
# Add only; never skip or loosen.
#
# Every PURE file must build on the host with an empty QNX include path, and must not include a
# QNX-only header. GLUE files are the ones that talk to QNX; they are exempt. The split follows
# the master prompt's lane L8 ownership list: the basenames below, and the folders below.
cd "$(dirname "$0")/../.." || exit 2

CC_BIN="${CC:-gcc}"
QNX_ONLY='sys/(neutrino|dispatch|iofunc|iomsg|resmgr|netmgr|procmgr|syspage|trace|siginfo)\.h'
GLUE_BASENAMES='main.c io.c connect.c queue.c loop.c'
GLUE_DIRS='qnx/armdrv/ qnx/safety/ qnx/supervisor/ qnx/wfs/ qnx/tools/'

is_glue() {
    base=$(basename "$1")
    for b in $GLUE_BASENAMES; do [ "$base" = "$b" ] && return 0; done
    for d in $GLUE_DIRS; do
        case "$1" in "$d"*) return 0 ;; esac
    done
    return 1
}

pure=""
for f in $(find qnx -type f -name '*.c' | sort); do
    is_glue "$f" || pure="$pure $f"
done

count=0
failed=0
for f in $pure; do
    count=$((count + 1))
    if grep -nE "^[[:space:]]*#[[:space:]]*include[[:space:]]*<${QNX_ONLY}>" "$f"; then
        echo "$f: includes a QNX-only header"
        failed=$((failed + 1))
        continue
    fi
    err=$("$CC_BIN" -std=c11 -Wall -Wextra -Werror -fsyntax-only -Iqnx/common -Itests/unit "$f" 2>&1)
    if [ $? -ne 0 ]; then
        echo "$f: $(printf '%s\n' "$err" | grep -m1 -E 'error|warning' || printf '%s\n' "$err" | head -1)"
        failed=$((failed + 1))
    fi
done

# An empty file list is a broken find, not a pass.
if [ "$count" -eq 0 ]; then
    echo "c_pure_files: FAIL (no pure files found)"
    exit 1
fi
if [ "$failed" -ne 0 ]; then
    echo "c_pure_files: FAIL ($failed of $count files)"
    exit 1
fi
echo "c_pure_files: PASS ($count files)"
exit 0
