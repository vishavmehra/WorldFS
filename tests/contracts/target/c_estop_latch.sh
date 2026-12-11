#!/bin/sh
# tests/contracts/target/c_estop_latch.sh -- target half of the PROTECTED contract c_estop_latch
# (I-8, docs/testing.md 3). Add only; never skip or loosen.
#
# Stop; attempt to re-arm as a non-operator; attempt a move. The stop is accepted from anyone
# (FS-81), a re-arm by a non-operator is refused and the stop stays (FS-38), a move while stopped
# is ECANCELED (FS-105), the stop survives a restart of wfs-tree, and only the operator's re-arm
# lets a move through again. A stop written during a move is accepted at once and the move ends
# in ECANCELED (FS-82).
#
# Hooks (a missing one is a FAIL): WFS_AS_USER (alex, sam, ops), WFS_RESET, WFS_PROC, the wfs helper.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_estop_latch
tc_need_var WFS_AS_USER "alex and sam are not operators; ops is"
tc_need_var WFS_RESET "put the scene back after a stopped move"
tc_need_var WFS_PROC "restart wfs-tree: the latch must outlive it"
tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode and clears the stop"
set_act
[ -d "$G" ] || tc_die "the warehouse scene is not loaded: $G is not a directory"
READ_MAX_MS=500           # five referee timeouts (config.h WFS_REFEREE_TIMEOUT_MS = 100), as tests/fs

stopped() { [ "$(cat "$W/.wfs/estop" 2>/dev/null)" = 1 ]; }

# 1. Anyone may stop.
PU alex write "$W/.wfs/estop" "'1\n'" trunc
if is_ok; then tc_ok "alex (not an operator) can stop the world"; else tc_bad "alex could not stop the world: $R"; fi
if stopped; then tc_ok "estop reads 1 after the stop"; else tc_bad "estop reads '$(cat "$W/.wfs/estop" 2>/dev/null)' after the stop"; fi

# 2. A non-operator cannot re-arm, and the stop stays.
for u in alex sam; do
    PU "$u" write "$W/.wfs/estop" "'0\n'" trunc
    if [ "$R" = "ERR EACCES" ]; then tc_ok "$u cannot re-arm: ERR EACCES"
    else tc_bad "$u re-arming gave: $R (want ERR EACCES)"; fi
    if stopped; then tc_ok "the stop is still on after $u tried to clear it"
    else tc_bad "the stop was cleared by $u, who is not an operator"; fi
done
"$WFS_AS_USER" alex "wfs clear" >/dev/null 2>&1
if stopped; then tc_ok "wfs clear by alex leaves the stop on"; else tc_bad "wfs clear by alex cleared the stop"; fi

# 3. A move while stopped is ECANCELED, for a mover and for the operator.
want_err_u alex "a move by alex while stopped" ECANCELED rename "$G" "$T1043/gear"
want_err_u ops "a move by the operator while stopped" ECANCELED rename "$G" "$T1043/gear"
[ -d "$G" ] && tc_ok "the gear did not move" || tc_bad "the gear left the shelf while the world was stopped"

# 4. The latch outlives wfs-tree.
$WFS_PROC restart wfs-tree >/dev/null 2>&1
i=0; while [ ! -d "$W/.wfs" ] && [ "$i" -lt 30 ]; do nap 1; i=$((i + 1)); done
[ -d "$W/.wfs" ] || tc_die "$W did not come back within 30 s of restarting wfs-tree"
if stopped; then tc_ok "the stop survived a restart of wfs-tree"; else tc_bad "the stop was lost when wfs-tree restarted"; fi
want_err_u alex "a move after the restart, still stopped" ECANCELED rename "$G" "$T1043/gear"

# 5. The operator re-arms, and then a move goes through.
PU ops write "$W/.wfs/estop" "'0\n'" trunc
if is_ok; then tc_ok "the operator re-arms"; else tc_bad "the operator's re-arm gave: $R"; fi
"$WFS_AS_USER" ops "wfs clear" >/dev/null 2>&1
set_act
if stopped; then tc_bad "estop still reads 1 after the operator's re-arm"; else tc_ok "estop reads 0 after the operator's re-arm"; fi
mv_wait "$G" "$T1043/gear"
if m_re '^OK ' "$R"; then tc_ok "a move works after the re-arm"; else tc_bad "a move after the re-arm gave: $R"; fi
reset_scene
set_act

# 6. A stop in the middle of a move: accepted at once, the move ends in ECANCELED.
bg_rename "$G" "$T1043/gear"
nap 2
PU alex write "$W/.wfs/estop" "'1\n'" trunc
w=$R; d=$(fld dur_ms)
bg_wait "$MOVE_TIMEOUT_S"; r=$R
if m_re '^OK ' "$w"; then tc_ok "a stop written during a move is accepted"; else tc_bad "a stop written during a move gave: $w"; fi
if m_re '^[0-9]+$' "$d" && [ "$d" -le "$READ_MAX_MS" ]; then tc_ok "the stop took $d ms during a move (limit $READ_MAX_MS)"
else tc_bad "the stop took '$d' ms during a move (limit $READ_MAX_MS)"; fi
if [ "$r" = "ERR ECANCELED" ]; then tc_ok "the move that was stopped ends in ECANCELED"; else tc_bad "the move that was stopped gave: $r"; fi

restore_world
tc_end
