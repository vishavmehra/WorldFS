#!/bin/sh
# tests/timing/run_timing.sh -- the timing tests of docs/testing.md 9, on the QNX target.
#
#   sh tests/timing/run_timing.sh                       tt8 tt5 tt6 tt7 lateness, in that order
#   sh tests/timing/run_timing.sh tt6 tt7               only those
#
# Names: tt8 (environment record, always first), tt5 (stop latency), tt6 (stat round trip),
# tt7 (refusal latency), lateness (the loop's wake-up lateness, in chunks; see
# tt_loop_lateness.sh for why it cannot give 600,000-sample percentiles). Reached as
# `tests/run.sh timing`. For L1/L2 loads start the load yourself (tests/load_l2.sh) and say so in
# TT_LOAD; for each load run this again with a fresh or the same WFS_RESULTS (same environment only).
#
# A timing test never passes by assertion (docs/testing.md 9): a script exits 0 only when every
# sample was taken, and prints its numbers and the goal beside them. The last line is
#   timing: <n> ran to the end, <f> did not
# Exit status 0 only if none failed. Results: $WFS_RESULTS (default results): timing.csv,
# timing_detail.csv, timing_env.txt, raw/. Needs the hooks and variables listed in lib.sh.
D=${0%/*}; [ "$D" = "$0" ] && D=.
TT_CMD="sh tests/timing/run_timing.sh $*"
export TT_CMD
if [ $# -eq 0 ]; then set -- tt8 tt5 tt6 tt7 lateness; fi
n=0; f=0
for t in "$@"; do
    case $t in
        tt8) s=tt8_env_record ;;
        tt5) s=tt5_stop_latency ;;
        tt6) s=tt6_stat_roundtrip ;;
        tt7) s=tt7_refusal_latency ;;
        lateness) s=tt_loop_lateness ;;
        *) echo "timing: FAIL: unknown test '$t' (tt8 tt5 tt6 tt7 lateness)"; f=$((f + 1)); continue ;;
    esac
    echo "=== $t ($s.sh)"
    if sh "$D/$s.sh"; then n=$((n + 1)); else f=$((f + 1)); echo "FAILED: $t"; fi
done
RESD=${WFS_RESULTS:-results}
[ -f "$RESD/timing.csv" ] && { echo "=== $RESD/timing.csv"; cat "$RESD/timing.csv"; }
echo "timing: $n ran to the end, $f did not"
[ "$f" -eq 0 ]
