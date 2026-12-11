#!/bin/sh
# tests/timing/tt7_refusal_latency.sh -- TT-7, refusal latency for a permission refusal
# (docs/testing.md 9: 10,000 samples, report median and maximum).
#
# What is timed: one rename() of the solvent into tote 1043 by a user who may not move it (alex;
# the solvent is group supervisor, docs/walkthrough.md 1.3), from the call to its return, which must be
# ERR EACCES each time. The permission check is the first thing wfs-tree does (performance.md 5:
# "Permission check, under 100 us"), so this is the cost of a refusal that never reaches the
# referee or the arm. If a call ever returns anything else the run stops at once and says so; if
# it ever succeeds the solvent has moved, latprobe puts it back and the run fails.
# docs/performance.md states no goal for this measure, so none is printed.
#
# TT7_SAMPLES overrides the 10,000 (the result is then labelled short).
# Hooks (a missing one is a FAIL): WFS_AS_USER (alex), WFS_RESET, the wfs helper.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tt_begin tt7_refusal_latency
tt_need_var WFS_AS_USER "the refusal is for a user who may not move the solvent; alex is one"
tt_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
tt_samples TT7_SAMPLES "$TT7_DOC"
reset_scene
set_act
[ -d "$S" ] || tt_die "the warehouse scene is not loaded: $S is not a directory"
# One refusal first, with the ordinary probe: if it is not EACCES there is nothing to time.
PFU alex rename "$S" "$T1043/solvent"
[ "$R" = "ERR EACCES" ] || tt_die "alex moving the solvent gave '$R', not ERR EACCES: the permission refusal this test times is not what the tree does (if it said OK the solvent has moved: reload the scene)"
RAW=$RES/raw/tt7_refusal_${TT_LOAD}_$STAMP.raw
rm -f "$RAW"
echo "$TNAME: $NSAMP refused renames by alex ($S to $T1043/solvent)"
R=$("$WFS_AS_USER" alex "$LATPROBE refuse $S $T1043/solvent EACCES $NSAMP $RAW" 2>&1)
is_ok || tt_die "the probe could not take every sample: $R"
tt_record tt7_refusal_latency "permission refusal EACCES, load $TT_LOAD" "" "op=rename $S to $T1043/solvent; user=alex"
[ -d "$S" ] || tt_die "the solvent is no longer on the shelf after the refusals"
echo "$TNAME: raw samples kept in $RAW (ns per line)"
echo "$TNAME: done"
