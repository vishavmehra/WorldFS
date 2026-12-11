#!/bin/sh
# tests/contracts/target/c_walkthrough_offline.sh -- target half of the PROTECTED contract c_walkthrough_offline
# (I-16, docs/testing.md 3). Add only; never skip or loosen.
#
# With the host's outside network disabled, the walkthrough works: the objects are labelled from the
# replay cache and the first move (walkthrough.md scene 1) goes through. The host half
# (tests/contracts/c_walkthrough_offline.sh) proves the coprocessor answers from the cache with no
# network; this half proves the whole product does, on the target.
#
# The target cannot switch the host's network off itself, so the host provides the hooks. A hook
# that is not set is a FAIL, because without them the test would pass with the network on:
#   WFS_NET_OFF    command: disable the host's outside network (the loopback and the QEMU link stay)
#   WFS_NET_ON     command: enable it again (always run at the end, even after a failure)
#   WFS_NET_CHECK  command: exits 0 only if an outside address is unreachable right now
#   WFS_RESET      command: reload the warehouse scene
# `make start` (tools/run_all.sh, draft branch only) must have started the replay coprocessor,
# the plant and the dashboard before this runs; on main that script does not exist.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_walkthrough_offline
tc_need_var WFS_NET_OFF "disable the host's outside network"
tc_need_var WFS_NET_ON "enable it again afterwards"
tc_need_var WFS_NET_CHECK "prove an outside address is unreachable"
tc_need_var WFS_RESET "load the warehouse scene"
tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
NET_CUT=""
tc_cleanup() { if [ -n "$NET_CUT" ]; then $WFS_NET_ON >/dev/null 2>&1; fi; rm -rf "$TMPD"; }

$WFS_NET_OFF >/dev/null 2>&1 || tc_die "WFS_NET_OFF failed: $WFS_NET_OFF"
NET_CUT=1
if $WFS_NET_CHECK >/dev/null 2>&1; then tc_ok "the outside is unreachable (WFS_NET_CHECK)"
else tc_die "WFS_NET_CHECK says the outside is still reachable; a pass would prove nothing"; fi

reset_scene
set_act
[ -d "$G" ] || tc_die "the warehouse scene is not loaded: $G is not a directory"

# The labels came from the replay cache: the gear has its class and a mass.
cls=$(cat "$G/.class" 2>/dev/null)
if [ "$cls" = gear ]; then tc_ok "the gear is labelled 'gear' with the network off"; else tc_bad "the gear's .class reads '$cls'"; fi
if [ -s "$G/.mass" ]; then tc_ok "the gear has a mass: $(cat "$G/.mass")"; else tc_bad "the gear has no .mass"; fi

# The first move of the walkthrough (walkthrough.md scene 1).
mv_wait "$G" "$T1042/gear"
if m_re '^OK ' "$R"; then tc_ok "mv /world/shelf/upper/gear /world/orders/1042/ works with the network off"
else tc_bad "the first move gave: $R"; fi
if [ -d "$T1042/gear" ]; then tc_ok "the gear is in tote 1042"; else tc_bad "the gear is not in tote 1042"; fi

# The network is still off at the end: nothing switched it on behind the test.
if $WFS_NET_CHECK >/dev/null 2>&1; then tc_ok "the outside was unreachable to the end"; else tc_bad "the outside became reachable during the run"; fi
restore_world
tc_end
