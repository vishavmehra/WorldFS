#!/bin/sh
# tests/timing/tt6_stat_roundtrip.sh -- TT-6, the `stat` round trip (docs/testing.md 9: 100,000
# samples, report median and 99th percentile; docs/performance.md P-7: stat on an object, target
# under 200 us, limit 2 ms; method in performance.md 4.3: the filesystem bench).
#
# What is timed: one stat() call on one object of /world, from the call to its return, with the
# monotonic clock, taken 100,000 times in one process (latprobe stat). The cost of reading the
# clock is printed with the result. No sample is dropped: the first, which may be slower because
# nothing is warm, is in the numbers (performance.md 9.2 rule 5). The result goes to
# results/timing.csv (median, 99.9th percentile, maximum) and results/timing_detail.csv (which also
# holds the 99th percentile that docs/testing.md 9 asks for for this measure; the columns of
# docs/testing.md 18b have none, see the report of the lane that wrote this).
#
# TT6_PATH is the object to stat (default the gear on the upper shelf, docs/walkthrough.md 1.2).
# TT6_SAMPLES overrides the 100,000 (the result is then labelled short).
# The load (TT_LOAD) is declared by you: start tests/load_l2.sh first for L2.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tt_begin tt6_stat_roundtrip
tt_samples TT6_SAMPLES "$TT6_DOC"
OBJ=${TT6_PATH:-$G}
PF stat "$OBJ"
is_ok || tt_die "the object to measure does not stat: $OBJ gave: $R (load the warehouse scene, or set TT6_PATH)"
RAW=$RES/raw/tt6_stat_${TT_LOAD}_$STAMP.raw
rm -f "$RAW"
echo "$TNAME: $NSAMP stat() calls on $OBJ as $(id -un 2>/dev/null)"
R=$("$LATPROBE" stat "$OBJ" "$NSAMP" "$RAW" 2>&1)
is_ok || tt_die "the probe could not take every sample: $R"
tt_record tt6_stat_roundtrip "stat of an object, load $TT_LOAD" "" "path=$OBJ; user=$(id -un 2>/dev/null)"
tt_goal "P-7 stat, median" "$(fld median_us)" "$P7_TARGET_US" "$P7_LIMIT_US"
tt_goal "P-7 stat, 99th percentile" "$(fld p99_us)" "$P7_TARGET_US" "$P7_LIMIT_US"
echo "$TNAME: raw samples kept in $RAW (ns per line; tests/timing_summary.py reads them)"
echo "$TNAME: done"
