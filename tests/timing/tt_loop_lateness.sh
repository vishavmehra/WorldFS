#!/bin/sh
# tests/timing/tt_loop_lateness.sh -- collect the loop's lateness over a long run IN CHUNKS
# (docs/testing.md 9: 600,000 samples = 10 minutes; performance.md P-2 to P-5, 9.2 rule 2).
#
# THE MISMATCH, stated plainly. docs/testing.md 9 and performance.md 9.2 promise percentiles over
# 600,000 samples. The loop keeps a ring of 65,536 (WFS_CTRL_TIMING_RING; protected; 65.5 s at
# 1 kHz) and /world/.wfs/timing publishes only the percentiles of the last min(ticks, 65,536)
# (filesystem-spec 6.3), not the samples. Percentiles cannot be merged from windows. So this script
# polls the file every TT_LAT_INTERVAL_S (default 30) seconds, which is shorter than the ring, so
# no tick falls between two polls, and reports only what that supports EXACTLY or as a stated bound:
#
#   ticks covered     last `samples` minus first (checked: no gap between polls, no restart)
#   overruns          last `overruns` minus first (the loop's own counter, exact; P-5)
#   max_us            the largest `max_us` of any poll. An UPPER BOUND for the run: the first
#                     windows reach up to 65.5 s back before the run began (P-4)
#   median_us, p99.9  NOT reported over the run (left empty in timing.csv). The per-window values are
#                     in timing_detail.csv (worst window p99.9, median of window medians), labelled.
#
# To get true run-wide percentiles the loop needs a larger ring or a counting histogram, or the
# tree a raw dump of the ring, so the poll could append samples: a change to protected code and to
# the spec, which this script does not make. See the report of the lane that wrote it.
#
# Reading /world/.wfs/timing also resets window_max_us for every other reader (D-124); the dashboard
# loses a window while this runs. Duration TT_LAT_DURATION_S (default 600, performance.md 9.2 rule 2),
# interval TT_LAT_INTERVAL_S (default 30). Start the load yourself and say which in TT_LOAD.
# VERIFY IN QNX 8.0: `samples` counts all ticks since the loop started (timing.h: head), not the window.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tt_begin tt_loop_lateness
DUR=${TT_LAT_DURATION_S:-600}
IVL=${TT_LAT_INTERVAL_S:-30}
case $DUR$IVL in *[!0-9]* | '') tt_die "TT_LAT_DURATION_S and TT_LAT_INTERVAL_S must be whole numbers" ;; esac
[ "$IVL" -ge 1 ] && [ "$DUR" -ge "$IVL" ] || tt_die "need 1 <= TT_LAT_INTERVAL_S <= TT_LAT_DURATION_S"
TIMING=$W/.wfs/timing
read_timing() { cat "$TIMING" 2>/dev/null; }
key() { printf '%s\n' "$1" | awk -v k="$2" '$1 == k { print $2; exit }'; }
T0=$(read_timing)
PERIOD=$(key "$T0" period_us)
[ -n "$PERIOD" ] || tt_die "$TIMING has no period_us line"
# No gap: ticks between two polls must stay below the ring.
awk -v i="$IVL" -v p="$PERIOD" -v r="$RING_TICKS" 'BEGIN { exit !(i * 1000000 / p < r) }' ||
    tt_die "an interval of $IVL s is $((IVL * 1000000 / PERIOD)) ticks, not below the ring of $RING_TICKS: ticks would be missed between polls"
WHERE=$(key "$T0" where)
[ -n "$WHERE" ] || echo "$TNAME: NOTE: $TIMING has no 'where' line: the origin of the numbers is not stated (D-124)"
LOG=$RES/raw/lateness_${TT_LOAD}_$STAMP.polls
{ echo "# poll samples max_us median_us p99_us p999_us overruns"; } > "$LOG"
NPOLL=0; PREV=; FIRST_S=; FIRST_O=; LAST_S=; LAST_O=; MAXV=0; WP999=0; GAP=0; RESTART=0
echo "$TNAME: $((DUR / IVL + 1)) polls, one every $IVL s, over $DUR s; ring $RING_TICKS ticks; period $PERIOD us"
i=0
while :; do
    T=$(read_timing)
    s=$(key "$T" samples); mx=$(key "$T" max_us); md=$(key "$T" median_us)
    p99=$(key "$T" p99_us); p999=$(key "$T" p999_us); ov=$(key "$T" overruns)
    [ -n "$s" ] && [ -n "$mx" ] && [ -n "$ov" ] || tt_die "poll $i: $TIMING lacks samples, max_us or overruns: $T"
    echo "$i $s $mx $md $p99 $p999 $ov" >> "$LOG"
    if [ -z "$FIRST_S" ]; then FIRST_S=$s; FIRST_O=$ov; fi
    if [ -n "$PREV" ]; then
        if [ "$s" -lt "$PREV" ]; then RESTART=1; fi
        if [ "$((s - PREV))" -gt "$RING_TICKS" ]; then GAP=$((GAP + 1)); fi
    fi
    PREV=$s; LAST_S=$s; LAST_O=$ov
    MAXV=$(awk -v a="$MAXV" -v b="$mx" 'BEGIN { print (b > a ? b : a) }')
    WP999=$(awk -v a="$WP999" -v b="${p999:-0}" 'BEGIN { print (b > a ? b : a) }')
    i=$((i + 1))
    [ "$((i * IVL))" -gt "$DUR" ] && break
    sleep "$IVL"
done
MEDW=$(awk 'NR > 1 && $4 != "" { print $4 }' "$LOG" | sort -n | awk '{ a[NR] = $1 } END { r = int(NR / 2 + 0.5); if (r < 1) r = 1; print a[r] }')
[ "$RESTART" -eq 0 ] || tt_die "samples went backwards: the loop restarted during the run; the run is void (the polls are in $LOG)"
[ "$GAP" -eq 0 ] || tt_die "$GAP gap(s) of more than $RING_TICKS ticks between polls: ticks were missed, so max_us and overruns would not cover the run (the polls are in $LOG)"
TICKS=$((LAST_S - FIRST_S)); OVR=$((LAST_O - FIRST_O))
tt_csv_open
_cond="loop lateness, load $TT_LOAD, $i polls every $IVL s; max_us is an upper bound, median and p99.9 not available over the run"
[ "$DUR" -ge 600 ] || _cond="$_cond (short run: $DUR s of 600 s; a trial, not a published number)"
printf '%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' loop_lateness "$(csvq "$_cond")" "$TICKS" "" "" "$MAXV" "$OVR" \
    "$(csvq "$TT_HOST_CPU")" "$TT_QEMU_CORES" "$TT_KVM" "$TT_COMMIT" >> "$RES/timing.csv"
printf '%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' loop_lateness "$(csvq "$_cond")" "$TICKS" "" "$MEDW" "" "$WP999" "$MAXV" "" \
    "$(csvq "median_us=median of window medians (not a run median); p999_us=worst window p99.9 (not a run p99.9); where=${WHERE:-not stated}")" "$STAMP" >> "$RES/timing_detail.csv"
echo "$TNAME: ticks covered $TICKS of the 600,000 docs/testing.md 9 asks for; overruns $OVR (exact); max_us $MAXV (upper bound)"
echo "$TNAME: worst window p99.9 $WP999 us, median of window medians ${MEDW:-?} us; these are NOT 600,000-sample percentiles"
tt_goal "P-4 worst lateness (upper bound)" "$MAXV" "$P4_TARGET_US" "$P4_LIMIT_US"
[ "$TICKS" -ge 600000 ] || echo "$TNAME: NOTE: $TICKS ticks is below the 600,000 of a published number (performance.md 9.2 rule 2)"
echo "$TNAME: polls kept in $LOG"
echo "$TNAME: done"
