#!/bin/sh
# tests/contracts/target/c_refuse_no_motion.sh -- target half of the PROTECTED contract
# c_refuse_no_motion (I-2, docs/testing.md 3). Add only; never skip or loosen.
#
# Runs the 80 should-refuse moves of tests/moves.yaml, each from a fresh scene, and records the
# arm's joint positions before and after. Every one must fail (non-zero exit) and no joint may
# move 0.01 degrees or more. The host half (tests/contracts/c_refuse_no_motion.c) judges 70 of the
# 80 through the real referee; this half is the only place that can see the arm itself, and the
# only place that covers the 10 reach and path refusals that belong to wfs-plan.
#
# Hooks (a missing one is a FAIL, see lib.sh):
#   WFS_RESET       called as: $WFS_RESET <scene>   (VERIFY: the plant helper's reset takes a scene)
#   WFS_PLANT       prefix of the plant helper; "joints" prints the joint angles in degrees
#   WFS_AS_USER     run a command as the entry's "as" user
#   WFS_MOVE_SETUP  called as: $WFS_MOVE_SETUP '<setup text>' for an entry that has a setup, for
#                   example {mode: observe}. It applies the keys named in the header of
#                   tests/moves.yaml (mode, stopped, scene_age_s, unseen, unsettled, busy, locked,
#                   hand_present, rules, rules_add, mass, resize, chmod, limit, on_top, fell).
#                   An entry with a setup and no hook is counted as a failure, never skipped.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_refuse_no_motion
tc_need_var WFS_RESET "load each entry's scene"
tc_need_var WFS_PLANT "read the joint positions before and after"
tc_need_var WFS_AS_USER "run each entry as its caller"
YAML=${WFS_MOVES_YAML:-$D/../../moves.yaml}
[ -f "$YAML" ] || tc_die "$YAML is missing (the move set of docs/testing.md 7)"

# One line per should-refuse entry: id|scene|as|expect|setup|cmd (setup is - when there is none)
awk '
function flush() {
    if (id != "" && expect != "ok" && expect != "")
        printf "%s|%s|%s|%s|%s|%s\n", id, scene, (as == "" ? "vishav" : as), expect, (setup == "" ? "-" : setup), cmd
    id = ""; scene = ""; as = ""; expect = ""; setup = ""; cmd = ""
}
/^- id:/ { flush(); id = $3; next }
/^  scene:/ { scene = $2; next }
/^  as:/ { as = $2; next }
/^  expect:/ { expect = $2; next }
/^  setup:/ { sub(/^  setup: */, ""); setup = $0; next }
/^  cmd:/ { sub(/^  cmd: */, ""); cmd = $0; next }
END { flush() }' "$YAML" > "$TMPD/refusals.txt"
total=$(wc -l < "$TMPD/refusals.txt" | awk '{ print $1 }')
[ "$total" -eq 80 ] || tc_die "tests/moves.yaml holds $total should-refuse entries, the contract needs exactly 80"

SEP="|"
while IFS="$SEP" read -r id scene as expect setup cmd; do
    $WFS_RESET "$scene" >/dev/null 2>&1 || { tc_bad "$id: WFS_RESET $scene failed"; continue; }
    nap 2
    if [ "$setup" != - ]; then
        if [ -z "$WFS_MOVE_SETUP" ]; then tc_bad "$id: needs WFS_MOVE_SETUP for the setup $setup (hook not set)"; continue; fi
        $WFS_MOVE_SETUP "$setup" >/dev/null 2>&1 || { tc_bad "$id: WFS_MOVE_SETUP failed for $setup"; continue; }
    fi
    before=$(joints)
    "$WFS_AS_USER" "$as" "$cmd" > "$TMPD/out" 2>&1 &
    pid=$!
    i=0
    while kill -0 "$pid" 2>/dev/null && [ "$i" -lt "$MOVE_TIMEOUT_S" ]; do nap 1; i=$((i + 1)); done
    if kill -0 "$pid" 2>/dev/null; then
        kill -s KILL "$pid" 2>/dev/null
        tc_bad "$id: the refused command was still running after $MOVE_TIMEOUT_S s: $cmd"
        continue
    fi
    wait "$pid"; rc=$?
    nap 1                                   # a motion that starts late still shows
    after=$(joints)
    d=$(max_delta "$before" "$after")
    if [ "$rc" -eq 0 ]; then tc_bad "$id: expected $expect, but the command exited 0: $cmd"; continue; fi
    if [ "$d" = bad ]; then tc_bad "$id: joint lists cannot be compared: before='$before' after='$after'"; continue; fi
    if lt "$d" "$MOVE_THRESH_DEG"; then tc_ok "$id $expect: refused, largest joint change $d deg"
    else tc_bad "$id $expect: the arm moved $d deg (limit $MOVE_THRESH_DEG): $cmd"; fi
done < "$TMPD/refusals.txt"
tc_end
