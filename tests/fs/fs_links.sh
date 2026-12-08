#!/bin/sh
# fs_links.sh -- FS-67 to FS-72 of docs/filesystem-spec.md: symbolic links to objects, and
# advisory locks.
# Scene: the demo scene (docs/demo.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# The locks use fsprobe's "lock" command, which calls flock(); that call is marked
# "VERIFY IN QNX 8.0" in fsprobe.c. If it is not there, FS-70 to FS-72 print SKIP.
# The locked object is the motor: its move is refused as over payload (EFBIG) when it is free,
# and "locked" (EBUSY) is checked before payload, so no check here moves the arm.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 67 72

G=$W/shelf/upper/gear
M=$W/shelf/lower/motor
T1043=$W/orders/1043
LK=$W/bench/left/lk

# FS-67: a symbolic link to an object may be made in a zone the caller can write, or anywhere
# outside /world. A caller who cannot write the place is refused (EACCES).
P symlink "$G" "$LK"; is_ok || BAD="$BAD [in a zone: $R]"
P unlink "$LK"
P symlink "$G" "$TMP/ln_out"; is_ok || BAD="$BAD [outside /world: $R]"
rm -f "$TMP/ln_out"
if [ -n "$WFS_AS_USER" ]; then
    mB=$(mode_of "$W/bench/left"); chm "$W/bench/left" 0555
    acc_errU EACCES "alex in a zone without w" alex symlink "$G" "$LK"
    chm "$W/bench/left" "$mB"
fi
verdict 67

# FS-68: a link inside /world follows the object by its ID: readlink gives the object's current
# absolute path, before and after a move. NEEDS: a move (mode act).
if need_act 68; then
    P symlink "$G" "$LK"
    if is_ok; then
        P readlink "$LK"; t0=$(rst target)
        mv_wait "$G" "$T1043/gear"; r=$R
        P readlink "$LK"; t1=$(rst target)
        mv_wait "$T1043/gear" "$G"
        P readlink "$LK"; t2=$(rst target)
        P unlink "$LK"
        m_re '^OK ' "$r" || BAD="$BAD [the move gave: $r]"
        [ "$t0" = "$G" ] || BAD="$BAD [before the move readlink says '$t0', not $G]"
        [ "$t1" = "$T1043/gear" ] || BAD="$BAD [after the move readlink says '$t1', not $T1043/gear]"
        [ "$t2" = "$G" ] || BAD="$BAD [after the move back readlink says '$t2', not $G]"
    else BAD="$BAD [symlink: $R]"; fi
    verdict 68
fi

# FS-69: when the object is lost, readlink still gives its last known path, and opening through
# the link is ENOENT. NEEDS: WFS_PLANT_REMOVE (take sensor-box out of the camera's view), then
# TRACK_LOST_S (config.h WFS_TRACK_LOST_S) plus a margin.
SB=$W/shelf/upper/sensor-box
if need 69 WFS_PLANT_REMOVE "make an object vanish from the camera"; then
    P symlink "$SB" "$LK"
    if is_ok; then
        P readlink "$LK"; t0=$(rst target)
        $WFS_PLANT_REMOVE sensor-box >/dev/null 2>&1
        nap $((TRACK_LOST_S + 3))
        P readlink "$LK"; t1=$(rst target)
        P open "$LK/.mass" rdonly; o=$R
        P unlink "$LK"
        [ -n "$t1" ] && [ "$t1" = "$t0" ] || BAD="$BAD [last known path '$t0', readlink after the loss '$t1']"
        [ "$o" = "ERR ENOENT" ] || BAD="$BAD [opening through the link: $o]"
        reset_scene || :
        verdict 69
    else t_fail 69 "symlink: $R"; fi
fi

# A lock that has been taken: lock_hold put the probe in the background and waited for its
# first line. take_lock PATH ex|sh leaves its pid in LP, or returns 1 and says why in LWHY.
take_lock() {
    lock_hold "$1" "$2" 60; LP=$BGPID
    if bg_has "$BGOUT" '^LOCKED'; then return 0; fi
    LWHY=$(cat "$BGOUT" 2>/dev/null); return 1
}
# Let go by asking the holder to stop (it closes the file), then wait for it.
drop_lock() { kill -s TERM "$LP" 2>/dev/null; BGPID=$LP; bg_wait 5 || :; }

# FS-70: an exclusive lock on an object makes other callers' rename and unlink fail with EBUSY.
if take_lock "$M" ex; then
    acc_err EBUSY "rename of a locked object" rename "$M" "$T1043/motor"
    acc_err EBUSY "unlink of a locked object" unlink "$M"
    drop_lock
    verdict 70
else t_skip 70 "could not take the lock (VERIFY IN QNX 8.0: flock): $LWHY"; fi

# FS-71: the lock goes when the holder lets go, and when it dies. Both ways, the next request is
# the plain payload refusal (EFBIG), not EBUSY.
if take_lock "$M" ex; then
    drop_lock
    acc_err EFBIG "after the holder closed the file" rename "$M" "$T1043/motor"
    if take_lock "$M" ex; then
        kill -s KILL "$LP" 2>/dev/null
        nap 1
        acc_err EFBIG "after the holder was killed" rename "$M" "$T1043/motor"
    else BAD="$BAD [could not take the second lock: $LWHY]"; fi
    verdict 71
else t_skip 71 "could not take the lock (VERIFY IN QNX 8.0: flock): $LWHY"; fi

# FS-72: a shared lock has no effect on moves.
if take_lock "$M" sh; then
    acc_err EFBIG "rename under a shared lock" rename "$M" "$T1043/motor"
    drop_lock
    verdict 72
else t_skip 72 "could not take the lock (VERIFY IN QNX 8.0: flock): $LWHY"; fi

t_done
