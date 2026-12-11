#!/bin/sh
# tests/contracts/target/c_verify_before_ok.sh -- target half of the PROTECTED contract
# c_verify_before_ok (I-1, docs/testing.md 3). Add only; never skip or loosen.
#
# A move returns success only after the camera confirms the object at the destination. The test
# makes the plant drop the object while the arm is carrying it, so the arm "finishes" and the
# destination is empty: mv must return EIO, not 0, and the tree must not show the gear in the
# tote. A control move, with no drop, must return OK and show the gear in the tote, so that a
# tree that simply always fails would not pass.
#
# Hooks (a missing one is a FAIL): WFS_RESET, WFS_PLANT (drop), the wfs helper (mode act).
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_verify_before_ok
tc_need_var WFS_RESET "reload the scene between the two moves"
tc_need_var WFS_PLANT "make the gripper let go (the plant helper's drop)"
tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
set_act
[ -d "$G" ] || tc_die "the warehouse scene is not loaded: $G is not a directory"

# 1. The drop. The gripper holds the gear by DROP_AFTER_S seconds into the move (walkthrough.md scene 3).
bg_rename "$G" "$T1043/gear"
nap "$DROP_AFTER_S"
plant drop >/dev/null 2>&1
bg_wait "$MOVE_TIMEOUT_S"
r=$R
nap 2
if [ "$r" = "ERR EIO" ]; then tc_ok "a move whose object was dropped returns EIO"
else tc_bad "a move whose object was dropped returned: $r (want ERR EIO; OK would be the lie)"; fi
if [ -d "$T1043/gear" ]; then tc_bad "the tree shows the gear in tote 1043 although it was dropped"
else tc_ok "the tree does not show the dropped gear in the tote"; fi
found=""
for p in shelf/upper shelf/lower bench inbox bin lost+found orders/1042 orders/1044; do
    if [ -d "$W/$p/gear" ]; then found=$p; fi
done
if [ -n "$found" ]; then tc_ok "the gear is somewhere the tree can name: $found"
else tc_bad "the gear is nowhere in the tree after a dropped move"; fi

# 2. The control: the same move with nothing dropped is OK, and the gear is in the tote.
reset_scene
set_act
mv_wait "$G" "$T1043/gear"
r=$R
if m_re '^OK ' "$r"; then tc_ok "the same move with no drop returns OK"; else tc_bad "the control move returned: $r (want OK)"; fi
if [ -d "$T1043/gear" ]; then tc_ok "the gear is in tote 1043 after the control move"
else tc_bad "the gear is not in tote 1043 after the control move"; fi

restore_world
tc_end
