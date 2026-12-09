#!/bin/sh
# tests/kill/run_kill.sh -- the resilience tests of docs/testing.md 8, on the QNX target.
#
#   sh tests/kill/run_kill.sh                 eyes scene plan referee tree ctrl safety, in that order
#   sh tests/kill/run_kill.sh eyes tree       only those
#
# Each process is killed TR_TRIALS (10) times idle and as many times during a move; one row per
# trial goes to results/kill.csv (docs/testing.md 18b). Reached as `tests/run.sh kill`. About 20 minutes
# in all by the estimate of docs/testing.md 2; this has not been run on QNX. The last line is
#   kill: <p> passed, <f> failed
# A process passes only if every one of its trials met the criteria of docs/testing.md 8. Exit
# status 0 only if all passed. Needs the hooks and variables listed in tests/kill/lib.sh and
# tests/timing/lib.sh (TT_* record, WFS_PIDOF).
D=${0%/*}; [ "$D" = "$0" ] && D=.
TT_CMD="sh tests/kill/run_kill.sh $*"
export TT_CMD
if [ $# -eq 0 ]; then set -- eyes scene plan referee tree ctrl safety; fi
p=0; f=0
for t in "$@"; do
    case $t in
        eyes | scene | plan | referee | tree | ctrl | safety) ;;
        *) echo "kill: FAIL: unknown process '$t' (eyes scene plan referee tree ctrl safety)"; f=$((f + 1)); continue ;;
    esac
    echo "=== TR-$t (tr_$t.sh)"
    if sh "$D/tr_$t.sh"; then p=$((p + 1)); else f=$((f + 1)); echo "FAILED: TR-$t"; fi
done
echo "kill: $p passed, $f failed"
[ "$f" -eq 0 ]
