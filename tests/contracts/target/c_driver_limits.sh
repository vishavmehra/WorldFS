#!/bin/sh
# tests/contracts/target/c_driver_limits.sh -- target half of the PROTECTED contract
# c_driver_limits (I-5, docs/testing.md 3). Add only; never skip or loosen.
#
# Writes out-of-range and malformed commands straight to /dev/arm0 from a test process that is
# allowed to connect (tests/contracts/target/armpoke.c, built with qcc). Each must be rejected with
# the driver's own errno (qnx/armdrv/limits.h: ERANGE for a limit or a value that is not finite,
# EINVAL for a malformed message), the driver's reject counter must go up by exactly one, and the
# joints must not move.
#
# Hooks (a missing one is a FAIL): ARMPOKE (the built armpoke, default armpoke on the path),
# WFS_PLANT (joints), WFS_RESET, WFS_AS_USER. The driver must be enabled (WFS_ARM_DCMD_ENABLE,
# done by wfs-ctrl at start) or it answers EBUSY to everything.
# The code under test is qnx/armdrv/io.c and main.c, on the draft branch only, so on main this
# script can only fail.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_driver_limits
ARMPOKE=${ARMPOKE:-armpoke}
tc_need_cmd "$ARMPOKE" "build tests/contracts/target/armpoke.c with qcc for the target"
tc_need_var WFS_PLANT "read the joint positions before and after"
tc_need_var WFS_RESET "start from a known scene"
tc_need_var WFS_AS_USER "armpoke runs as the user the security policy lets open /dev/arm0 (ARM_USER, default ops)"
ARM_USER=${ARM_USER:-ops}
[ -e /dev/arm0 ] || tc_die "/dev/arm0 does not exist: wfs-armdrv is not running"
reset_scene

poke() { R=$("$WFS_AS_USER" "$ARM_USER" "$ARMPOKE $*" 2>&1); }
rejected_count() { poke status; case $R in OK*) fld rejected ;; *) echo bad ;; esac; }

poke status
case $R in OK*) ;; *) tc_die "armpoke status failed: $R (a process allowed to connect must be able to read the status)" ;; esac
[ "$(fld enabled)" = 1 ] || tc_die "the driver is not enabled ($R): every command would be EBUSY"

# class  errno
for pair in "pos ERANGE" "tau ERANGE" "grip_open ERANGE" "grip_force ERANGE" "nan ERANGE" \
            "badtype EINVAL" "badversion EINVAL" "badmode EINVAL" "short EINVAL"; do
    set -- $pair
    cls=$1; want=$2
    before=$(rejected_count)
    j0=$(joints)
    poke send "$cls"
    if [ "$R" = "ERR $want" ]; then tc_ok "$cls: rejected with ERR $want"; else tc_bad "$cls: want ERR $want, got: $R"; fi
    after=$(rejected_count)
    if m_re '^[0-9]+$' "$before" && m_re '^[0-9]+$' "$after" && [ "$after" -eq $((before + 1)) ]; then
        tc_ok "$cls: the reject counter went from $before to $after"
    else tc_bad "$cls: the reject counter went from '$before' to '$after' (want +1)"; fi
    nap 1
    d=$(max_delta "$j0" "$(joints)")
    if [ "$d" = bad ]; then tc_bad "$cls: joint lists cannot be compared"
    elif lt "$d" "$MOVE_THRESH_DEG"; then tc_ok "$cls: the joints moved $d deg (limit $MOVE_THRESH_DEG)"
    else tc_bad "$cls: the joints moved $d deg after a rejected command"; fi
done
tc_end
