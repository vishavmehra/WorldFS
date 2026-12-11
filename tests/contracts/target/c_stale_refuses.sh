#!/bin/sh
# tests/contracts/target/c_stale_refuses.sh -- target half of the PROTECTED contract
# c_stale_refuses (I-14, docs/testing.md 3). Add only; never skip or loosen.
#
# Stop the frame stream. Writes must be refused with ESTALE within the stale limit plus 0.5 s
# (config.h WFS_STALE_LIMIT_NS = 2 s, so by 2.5 s), and reads must keep working, while the stop
# itself is still accepted (FS-117). Before the limit a write must NOT be stale, so the test would
# fail a tree that refuses writes all the time. The time is measured with the probe's own clock
# through polling, with a wide margin (docs/testing.md 3.1).
#
# Hooks (a missing one is a FAIL): WFS_PLANT (freeze_frames), WFS_RESET, the wfs helper.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_stale_refuses
tc_need_var WFS_PLANT "stop the frame stream (the plant helper's freeze_frames)"
tc_need_var WFS_RESET "start the frames again afterwards"
tc_need_var WFS_AS_USER "the operator makes the write that goes stale"
tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
set_act
[ -d "$G" ] || tc_die "the warehouse scene is not loaded: $G is not a directory"
SLACK_S=1                        # docs/testing.md 3: "the limit plus 0.5 s"; whole seconds are what a shell can wait

# Control: with fresh frames a write is not stale. (A harmless write, a chmod by the operator,
# the same call used below, so only the age of the scene differs.)
PU ops chmod "$G" 0664
if [ "$R" = "ERR ESTALE" ]; then tc_bad "a write is ESTALE while frames are flowing"; else tc_ok "a write is not ESTALE while frames are flowing: $R"; fi

plant freeze_frames >/dev/null 2>&1
t=0
first=""
# Poll once a second up to the limit plus the slack plus a margin; record the first ESTALE.
while [ "$t" -le $((STALE_LIMIT_S + SLACK_S + 2)) ]; do
    nap 1; t=$((t + 1))
    PU ops chmod "$G" 0664
    if [ "$R" = "ERR ESTALE" ] && [ -z "$first" ]; then first=$t; fi
done
if [ -z "$first" ]; then tc_bad "no write was ESTALE within $((STALE_LIMIT_S + SLACK_S + 2)) s of stopping the frames"
elif [ "$first" -le $((STALE_LIMIT_S + SLACK_S)) ]; then tc_ok "the first ESTALE came at about ${first} s (limit ${STALE_LIMIT_S} s)"
else tc_bad "the first ESTALE came at about ${first} s, later than the limit ${STALE_LIMIT_S} s plus ${SLACK_S} s"; fi
if [ -n "$first" ] && [ "$first" -lt "$STALE_LIMIT_S" ]; then tc_bad "ESTALE came at about ${first} s, before the limit of ${STALE_LIMIT_S} s"; fi

# Still stale: every write is refused, a move too, and nothing moves.
want_err "a move with no frames" ESTALE rename "$G" "$T1043/gear"
want_err "a discard with no frames" ESTALE unlink "$W/shelf/upper/bracket"
[ -d "$G" ] && tc_ok "the gear did not move" || tc_bad "the gear moved with no frames"
# Reads go on (FS-117).
want_ok "a listing with no frames" readdir "$W/shelf/upper"
want_ok "a property read with no frames" read "$G/.mass"
want_ok "a status read with no frames" read "$W/.wfs/status"
seen=$(awk '{ print $1 }' "$G/.seen" 2>/dev/null)
if [ -n "$seen" ] && lt "$STALE_LIMIT_S" "$seen"; then tc_ok ".seen shows the age: $seen s, over the limit"
else tc_bad ".seen reads '$seen' s with no frames (want more than $STALE_LIMIT_S)"; fi
# The stop still works when stale (FS-81, FS-117).
P write "$W/.wfs/estop" '1\n' trunc
if is_ok; then tc_ok "a stop is accepted while stale"; else tc_bad "a stop was refused while stale: $R"; fi

restore_world
# Frames are back: a write is no longer stale.
nap 3
PU ops chmod "$G" 0664
if [ "$R" = "ERR ESTALE" ]; then tc_bad "still ESTALE after the frames came back"; else tc_ok "writes are not ESTALE once the frames are back: $R"; fi
tc_end
