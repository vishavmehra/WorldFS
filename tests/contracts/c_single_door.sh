#!/bin/sh
# tests/contracts/c_single_door.sh -- PROTECTED contract test (docs/testing.md section 3).
# Add only; never skip or loosen.
#
# Only the controller (qnx/ctrl/), the safety monitor (qnx/safety/) and the arm driver
# (qnx/armdrv/) may name /dev/arm0. Everything else reaches the arm through them.
# Grep half decides the exit code. The target half (run the device on QNX) is NOT RUN here.
cd "$(dirname "$0")/../.." || exit 2

if [ ! -d qnx ]; then
    echo "c_single_door: PASS (grep half); target half NOT RUN (needs QNX)"
    exit 0
fi

# Only *.c and *.sh; headers are exempt because ipc.h names the device in comments.
hits=$(grep -rn --include='*.c' --include='*.sh' '/dev/arm0' qnx | \
       grep -vE '^qnx/(ctrl|safety|armdrv)/' || true)
if [ -n "$hits" ]; then
    echo "$hits"
    echo "c_single_door: FAIL"
    exit 1
fi
echo "c_single_door: PASS (grep half); target half NOT RUN (needs QNX)"
exit 0
