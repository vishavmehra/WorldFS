#!/bin/sh
# tests/contracts/target/run.sh -- run the target halves of the protected contracts.
#
#   sh tests/contracts/target/run.sh              all eight
#   sh tests/contracts/target/run.sh c_no_create  only those
#
# Exit 0 only if every script ran to the end and passed. A script that could not run (no mount,
# no probe, a hook not set) FAILS; there is no skip. The last line is
#   contracts-target: <p> passed, <f> failed
# These scripts are NOT part of `make host-test`: they need a live /world on QNX. See
# tests/py/test_target_scripts.py for the host check that they fail loudly without one.
D=${0%/*}; [ "$D" = "$0" ] && D=.
if [ $# -eq 0 ]; then
    set -- c_driver_limits c_estop_latch c_no_create c_perm_creds c_refuse_no_motion \
           c_stale_refuses c_verify_before_ok c_walkthrough_offline
fi
p=0; f=0
for t in "$@"; do
    if [ ! -f "$D/$t.sh" ]; then echo "$t: FAIL: no such script"; f=$((f + 1)); continue; fi
    if sh "$D/$t.sh"; then p=$((p + 1)); else f=$((f + 1)); echo "FAILED: $t"; fi
done
echo "contracts-target: $p passed, $f failed"
[ "$f" -eq 0 ]
