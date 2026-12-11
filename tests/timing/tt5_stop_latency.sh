#!/bin/sh
# tests/timing/tt5_stop_latency.sh -- TT-5, stop latency (docs/testing.md 9: 1,000 samples, report
# the maximum; docs/performance.md P-14: "request to zero commanded motion", target under 5 ms,
# limit 10 ms).
#
# What is timed, exactly: from just before the write of 1 to /world/.wfs/estop to the first
# status read of the arm driver (devctl on /dev/arm0) that says braked. That is an upper bound on
# "request to zero commanded motion": it includes one status round trip of the driver, which is
# measured and printed beside it (devctl_rtt_median_us). The time the write itself took to return
# is printed too (write_median_us). Nothing here measures the motor; the plant's joints are
# only used to see that the arm was moving in the second phase.
#
#   Phase idle: 1,000 times: re-arm (as the operator), wait, stop, read the driver. The arm holds
#               still, so this times the path request -> brake and not the arm's deceleration.
#   Phase move: TT5_MOVE_SAMPLES (default 20; a harness choice, docs fix only the 1,000) times: load
#               the warehouse scene, start the gear move, wait until the plant shows the arm moving, stop.
#               A sample where the arm was not seen moving is counted and reported but kept out of
#               the "move" row (performance.md 9.2 rule 5: record why, do not hide it).
#
# Harness parameters (pacing and give-up times, not criteria): TT5_SETTLE_MS (default 100) between
# re-arm and stop; TT5_TIMEOUT_MS (default 1000) after which a sample counts as "not braked", which
# fails the run. TT5_SAMPLES overrides the 1,000 (the result is then labelled short).
#
# Hooks (a missing one is a FAIL): WFS_AS_USER (ops re-arms a stop), WFS_RESET and WFS_PLANT
# (move phase), the wfs helper, latprobe built for the target (it needs QNX: devctl).
# VERIFY IN QNX 8.0: re-arming a stop makes the driver report braked=0 again; if it does not,
# latprobe ends the run with "ERR ETIMEDOUT still_braked_after_rearm" and this script fails.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tt_begin tt5_stop_latency
tt_need_var WFS_AS_USER "a stop is released only by an operator (FS-38); ops is one"
tt_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
tt_samples TT5_SAMPLES "$TT5_DOC"
N_IDLE=$NSAMP
SHORT_IDLE=$SHORT
SETTLE_MS=${TT5_SETTLE_MS:-100}
TIMEOUT_MS=${TT5_TIMEOUT_MS:-1000}
N_MOVE=${TT5_MOVE_SAMPLES:-20}
case $N_MOVE in '' | *[!0-9]*) tt_die "TT5_MOVE_SAMPLES must be a whole number, it is '$N_MOVE'" ;; esac
ESTOP=$W/.wfs/estop
FAILED=0

rearm() {
    $WFS_AS_USER ops "wfs clear" >/dev/null 2>&1
    [ "$(cat "$ESTOP" 2>/dev/null)" = 0 ] || tt_die "the operator could not re-arm: $ESTOP reads '$(cat "$ESTOP" 2>/dev/null)'"
    set_act
}
rearm

# ---- idle phase ----------------------------------------------------------------------------------
RAW=$RES/raw/tt5_idle_${TT_LOAD}_$STAMP.raw
rm -f "$RAW"
echo "$TNAME: idle phase: $N_IDLE stops, settle $SETTLE_MS ms, give-up $TIMEOUT_MS ms"
R=$("$WFS_AS_USER" ops "$LATPROBE stop $ESTOP $N_IDLE $SETTLE_MS $TIMEOUT_MS $RAW" 2>&1)
is_ok || tt_die "the stop probe failed: $R (raw samples so far are in $RAW)"
WM=$(fld write_median_us); WX=$(fld write_max_us); RT=$(fld devctl_rtt_median_us)
SHORT=$SHORT_IDLE
tt_record tt5_stop_latency idle "" "write_median_us=$WM; write_max_us=$WX; devctl_rtt_median_us=$RT; interval=estop write to first driver status braked"
echo "  the write returned after a median of $WM us (max $WX); one driver status call costs a median of $RT us"
tt_goal "P-14 stop, median" "$(fld median_us)" "$P14_TARGET_US" "$P14_LIMIT_US"
tt_goal "P-14 stop, maximum" "$(fld max_us)" "$P14_TARGET_US" "$P14_LIMIT_US"
rearm

# ---- move phase ----------------------------------------------------------------------------------
if [ "$N_MOVE" -gt 0 ]; then
    tt_need_var WFS_RESET "load the warehouse scene before each move"
    tt_need_var WFS_PLANT "see that the arm is moving"
    RAW2=$RES/raw/tt5_move_${TT_LOAD}_$STAMP.raw
    FLAGS=$TMPD/tt5_flags
    OUT=$TMPD/tt5_move_out
    rm -f "$RAW2"; : > "$FLAGS"
    echo "$TNAME: move phase: $N_MOVE stops during the gear move"
    i=0
    while [ "$i" -lt "$N_MOVE" ]; do
        i=$((i + 1))
        reset_scene
        rearm
        : > "$OUT"
        "$FSPROBE" rename "$G" "$T1043/gear" >"$OUT" 2>&1 &
        MP=$!
        sleep 3
        j1=$(joints); sleep 1; j2=$(joints)
        d=$(max_delta "$j1" "$j2")
        mv_flag=0
        case $d in bad | '') ;; *) if lt "$MOVE_THRESH_DEG" "$d"; then mv_flag=1; fi ;; esac
        R=$("$WFS_AS_USER" ops "$LATPROBE stop $ESTOP 1 $SETTLE_MS $TIMEOUT_MS $RAW2" 2>&1)
        if ! is_ok; then echo "$TNAME: move sample $i: the stop probe failed: $R"; FAILED=1; kill "$MP" 2>/dev/null; break; fi
        echo "$mv_flag" >> "$FLAGS"
        wait_line "$OUT" "$MOVE_TIMEOUT_S" || { kill "$MP" 2>/dev/null; echo "$TNAME: move sample $i: the move did not end in $MOVE_TIMEOUT_S s after the stop"; FAILED=1; }
        wait "$MP" 2>/dev/null
        rearm
    done
    NF=$(wc -l < "$FLAGS" | tr -d ' ')
    NM=$(awk '$1 == 1 { n++ } END { print n + 0 }' "$FLAGS")
    echo "$TNAME: $NM of $NF stops were taken while the plant showed the arm moving (joint change above $MOVE_THRESH_DEG deg in 1 s)"
    if [ "$NM" -eq 0 ]; then
        echo "$TNAME: FAIL: the arm was not seen moving in any move sample; there is no move-phase number to report"
        FAILED=1
    else
        awk 'NR == FNR { f[FNR] = $1; next } f[FNR] == 1' "$FLAGS" "$RAW2" > "$TMPD/tt5_move_ok.raw"
        R=$("$LATPROBE" summarize "$TMPD/tt5_move_ok.raw" 1 2>&1)
        is_ok || tt_die "cannot summarise the move samples: $R"
        R2=$("$LATPROBE" summarize "$TMPD/tt5_move_ok.raw" 2 2>&1)
        R3=$("$LATPROBE" summarize "$TMPD/tt5_move_ok.raw" 3 2>&1)
        R_BRAKE=$R
        R=$R2; WM=$(fld median_us); WX=$(fld max_us)
        R=$R3; RT=$(fld median_us)
        R=$R_BRAKE
        if [ "$NF" -lt "$N_MOVE" ]; then SHORT=" (short run: $NF of $N_MOVE move samples)"; else SHORT=" ($NM of $NF samples seen moving; $((NF - NM)) not seen moving and left out)"; fi
        tt_record tt5_stop_latency move "" "write_median_us=$WM; write_max_us=$WX; devctl_rtt_median_us=$RT; unverified_moving=$((NF - NM))"
        tt_goal "P-14 stop during a move, maximum" "$(fld max_us)" "$P14_TARGET_US" "$P14_LIMIT_US"
    fi
fi
rearm
echo "$TNAME: raw samples kept in $RES/raw (ns per line: brake, write, devctl round trip)"
[ "$FAILED" -eq 0 ] || { echo "$TNAME: FAIL: a sample could not be taken"; exit 1; }
echo "$TNAME: done"
