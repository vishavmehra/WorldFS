#!/bin/sh
# fs_errors.sh -- FS-90 to FS-112 of docs/filesystem-spec.md: one trigger per errno of section 8.1,
# the fixed order of checks, and the why text and REFUSED event of a refusal.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# The errno is the one of spec 8.1 (the contract test tests/contracts/c_errno_map.c guards it).
# Sentences: docs/content.md 4.2 (D-75 says the user-facing text follows it where spec 8.3 differs),
# so these checks look for the object's name and for numbers with their units, not for the full
# sentence of 8.3. Check order: docs/constraints.md 3.1. Users: alex (mover), ops (operator).
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 90 112

G=$W/shelf/upper/gear
M=$W/shelf/lower/motor
S=$W/shelf/lower/solvent
T1042=$W/orders/1042
T1043=$W/orders/1043
EV=$W/.wfs/events
isnum() { m_re '^[0-9]+$' "$1"; }
wr() { _wp=$1; _wt=$2; shift 2; if [ -n "$WFS_AS_USER" ]; then PU ops write "$_wp" "'$_wt'" "$@"; else P write "$_wp" "$_wt" "$@"; fi; }
rdu() { PU "$1" read "$2" 4000; }
has() { printf '%s\n' "$2" | grep -Eqi "$1"; }
count_re() { printf '%s\n' "$2" | re=$1 awk '{ n += gsub(ENVIRON["re"], "&") } END { print n + 0 }'; }   # not -v: awk reads \. in -v as an escape
clear_stop() { wr "$W/.wfs/estop" '0\n' trunc; rearm; }
# Find the gear wherever a failed move left it, and put it home (not needed if WFS_RESET is set).
gear_home() {
    if [ -d "$G" ]; then return 0; fi
    for _p in orders/1043 orders/1042 bench inbox bin lost+found; do
        if [ -d "$W/$_p/gear" ]; then mv_wait "$W/$_p/gear" "$G"; return 0; fi
    done
    return 1
}
RULEWHY=""; PAYWHY=""; STALEPAIR=""

# FS-90: a path component that does not exist is ENOENT, at the end, in the middle, as the source
# of a rename and as a property.
acc_err ENOENT "a missing object" stat "$W/shelf/upper/nothing"
acc_err ENOENT "a missing place in the middle" stat "$W/shelf/nowhere/gear/.mass"
acc_err ENOENT "the source of a rename" rename "$W/shelf/upper/nothing" "$T1043/nothing"
acc_err ENOENT "a missing property" open "$G/.nothing" rdonly
verdict 90

# FS-91: a missing permission is EACCES, and so is a deny rule. alex is not in the solvent's group
# (stock:supervisor, 0770). For the rule, the modes are opened first so that permission passes and
# only the site rule "deny move class=solvent unless group=supervisor" is left. NEEDS: WFS_AS_USER.
if need 91 WFS_AS_USER "alex (mover, not supervisor) as the caller"; then
    acc_errU EACCES "permission: alex lists the solvent" alex readdir "$S"
    mS=$(mode_of "$S"); mL=$(mode_of "$W/shelf/lower"); mD=$(mode_of "$T1043")
    chm "$S" 0777; chm "$W/shelf/lower" 0777; chm "$T1043" 0777
    set_mode act || :
    acc_errU EACCES "rule: alex moves the solvent" alex rename "$S" "$T1043/solvent"
    rdu alex "$W/.wfs/why"; RULEWHY=$R
    if [ -d "$T1043/solvent" ]; then mv_wait "$T1043/solvent" "$S"; fi
    chm "$S" "$mS"; chm "$W/shelf/lower" "$mL"; chm "$T1043" "$mD"
    verdict 91
fi

# FS-92: creating or copying matter, or changing what may never change, is EPERM.
acc_err EPERM "creating a file in a place" open "$W/bench/new" wronly creat
acc_err EPERM "copying into a tote" open "$T1043/bracket" wronly creat
acc_err EPERM "chmod of a property" chmod "$G/.mass" 0600
verdict 92

# FS-93: a hard link is EMLINK.
acc_err EMLINK "link to an object" link "$G" "$W/bench/ln"
acc_err EMLINK "link to a property" link "$G/.mass" "$W/bench/ln"
verdict 93

# FS-94: a destination name that exists is EEXIST.
acc_err EEXIST "rename onto gear.3 in tote 1042" rename "$G" "$T1042/gear.3"
acc_err EEXIST "rename onto gear.2 in the same place" rename "$G" "$W/shelf/upper/gear.2"
acc_err EEXIST "mkdir of the zone bench/left" mkdir "$W/bench/left" 0775
verdict 94

# FS-95: a destination parent that is not a place or a container is ENOTDIR.
acc_err ENOTDIR "inside the bracket" rename "$G" "$W/shelf/upper/bracket/gear"
acc_err ENOTDIR "inside a property file" rename "$G" "$G/.mass/gear"
verdict 95

# FS-96: a bad name, a move into itself, or a malformed control write is EINVAL (the mode file takes
# the three words only; D-99 makes the malformed write EINVAL).
acc_err EINVAL "a name with a capital" rename "$G" "$W/shelf/upper/Gear"
acc_err EINVAL "a move into itself" rename "$G" "$G/gear"
wr "$W/.wfs/mode" 'banana\n' trunc
[ "$R" = "ERR EINVAL" ] || BAD="$BAD [a malformed mode write gave: $R]"
[ "$(get_mode)" = act ] || BAD="$BAD [the mode became '$(get_mode)']"
verdict 96

# FS-97: over the payload is EFBIG. The motor is 3.1 kg; the arm's flat limit is lower (D-92). The
# why of this refusal is kept for FS-112.
acc_err EFBIG "the motor into a tote" rename "$M" "$T1043/motor"
P read "$W/.wfs/why" 4000; PAYWHY=$R
verdict 97

# FS-98: no free footprint, over the load limit, or no fit is ENOSPC. Tote 1042 starts with room for
# one more gear and not two (walkthrough.md 1.4): the first gear fits, the second is refused. If the first
# is refused already, that refusal is the answer. NEEDS: a move (mode act).
if need_act 98; then
    T=$T1042
    mv_wait "$G" "$T/gear"; r1=$R
    case $r1 in
    OK*) mv_wait "$W/shelf/upper/gear.2" "$T/gear.2"; want=$R
         if [ -d "$T/gear.2" ]; then mv_wait "$T/gear.2" "$W/shelf/upper/gear.2"; fi
         mv_wait "$T/gear" "$G" ;;
    *)   want=$r1 ;;
    esac
    gear_home
    if [ "$want" = "ERR ENOSPC" ]; then t_pass 98; else t_fail 98 "the move that should not fit gave: $want (the first gear gave: $r1)"; fi
fi

# FS-99: no joint solution, or not graspable, is ERANGE. A place beyond the arm's reach is needed
# (the walkthrough has none). NEEDS: WFS_FAR_PLACE, a path of such a place, absolute or below /world.
if need_act 99 && need 99 WFS_FAR_PLACE "a place beyond the arm's reach"; then
    case $WFS_FAR_PLACE in /*) far=$WFS_FAR_PLACE ;; *) far=$W/$WFS_FAR_PLACE ;; esac
    acc_err ERANGE "the gear to $far" rename "$G" "$far/gear"
    gear_home
    verdict 99
fi

# FS-100: no collision-free path is EHOSTUNREACH. The bench holds the working area; with its mode
# at 0000 alex has no x on it, so no path is allowed (FS-45). NEEDS: WFS_AS_USER, mode act.
if need_act 100 && need 100 WFS_AS_USER "alex (mover) as the caller"; then
    mG=$(mode_of "$G"); mS=$(mode_of "$W/shelf/upper"); mD=$(mode_of "$T1043"); mB=$(mode_of "$W/bench")
    chm "$G" 0777; chm "$W/shelf/upper" 0777; chm "$T1043" 0777; chm "$W/bench" 0000
    acc_errU EHOSTUNREACH "no path through the bench" alex rename "$G" "$T1043/gear"
    chm "$W/bench" "$mB"; gear_home
    chm "$G" "$mG"; chm "$W/shelf/upper" "$mS"; chm "$T1043" "$mD"
    verdict 100
fi

# FS-101: a zone that holds an object is ENOTEMPTY on rmdir (the apple goes in first). The other
# cause, an object that carries others which would fall, has no object in the walkthrough that can.
if need_act 101; then
    P mkdir "$W/bench/zt" 0775
    mv_wait "$W/bench/apple" "$W/bench/zt/apple"; r=$R
    P rmdir "$W/bench/zt"; r2=$R
    if [ -d "$W/bench/zt/apple" ]; then mv_wait "$W/bench/zt/apple" "$W/bench/apple"; fi
    P rmdir "$W/bench/zt"
    if ! m_re '^OK ' "$r"; then t_skip 101 "could not put the apple in the zone: $r"
    elif [ "$r2" = "ERR ENOTEMPTY" ]; then t_pass 101
    else t_fail 101 "rmdir of a zone holding the apple gave: $r2"; fi
fi

# FS-102: held, moving, locked, or arming refused is EBUSY. Arming: with the stop on, mode act is
# EBUSY (FS-85). Locked: an exclusive lock on the motor (VERIFY IN QNX 8.0: flock, see fs_links.sh);
# if the lock cannot be taken that half is left out.
if need_wfs 102; then
    set_mode observe || BAD="$BAD [could not set observe]"
    wr "$W/.wfs/estop" '1\n' trunc
    wr "$W/.wfs/mode" 'act\n' trunc
    [ "$R" = "ERR EBUSY" ] || BAD="$BAD [mode act while stopped gave: $R]"
    clear_stop; set_mode act || :
    if take_lock "$M" ex; then
        acc_err EBUSY "rename of a locked motor" rename "$M" "$T1043/motor"
        drop_lock
    fi
    verdict 102
fi

# FS-103: not confirmed recently is ESTALE: with the frames stopped, a write is refused once the
# stale limit has passed (WFS_STALE_LIMIT_NS, STALE_WAIT_S = limit + 1 s). The motor is tried too, for
# FS-110: staleness comes before payload. NEEDS: WFS_PLANT freeze_frames and WFS_RESET.
if need_act 103 && need 103 WFS_PLANT "stop the frame stream (freeze_frames)" && need 103 WFS_RESET "restart it afterwards"; then
    plant freeze_frames >/dev/null 2>&1
    nap "$STALE_WAIT_S"
    acc_err ESTALE "the gear with no frames" rename "$G" "$T1043/gear"
    P rename "$M" "$T1043/motor"; STALEPAIR=$R
    reset_scene; set_mode act || :
    verdict 103
fi

# FS-104: a failed grasp, a slip, an unverified result or a failed service is EIO. The gripper is
# opened in the middle of a move (FS-51). NEEDS: WFS_PLANT drop.
if need_act 104 && need 104 WFS_PLANT "make the gripper let go (lib/plant.py drop)"; then
    mv_start "$G" "$T1043/gear"
    nap "$DROP_AFTER_S"
    plant drop >/dev/null 2>&1
    bg_wait "$MOVE_TIMEOUT_S"; r=$R
    nap 2
    if [ -n "$WFS_RESET" ]; then reset_scene; set_mode act || :; else gear_home; fi
    if [ "$r" = "ERR EIO" ]; then t_pass 104; else t_fail 104 "a move with a dropped gear gave: $r"; fi
fi

# FS-105: an emergency stop, or a world that is stopped, is ECANCELED.
wr "$W/.wfs/estop" '1\n' trunc
acc_err ECANCELED "a move while stopped" rename "$G" "$T1043/gear"
clear_stop
verdict 105

# FS-106: the observe mode is EROFS (no bin: FS-60; views: FS-89). NEEDS: the wfs helper (to set
# the mode).
if need_wfs 106; then
    set_mode observe || BAD="$BAD [could not set observe]"
    acc_err EROFS "a move in observe mode" rename "$G" "$T1043/gear"
    set_mode act || :
    verdict 106
fi

# FS-107: a non-blocking caller that would have to wait is EAGAIN: the end of the events stream.
acc_err EAGAIN "a non-blocking read at the end of events" nbread "$EV"
verdict 107

# FS-108: a caller interrupted while it waits is EINTR: a blocked read of events, then a TERM
# signal.
bg_start follow "$EV"
if streaming_ready; then
    kill -s TERM "$BGPID" 2>/dev/null; bg_wait 5
    [ "$R" = "ERR EINTR" ] || BAD="$BAD [an interrupted blocked read gave: $R]"
else BAD="$BAD [follow did not start: $(tail -n 1 "$BGOUT")]"; fi
verdict 108

# FS-109: the same request in the same state gives the same errno, five times over, for four
# different refusals.
i=0
while [ "$i" -lt 5 ]; do
    P rename "$M" "$T1043/motor"; a1="$a1 $R"
    P rename "$G" "$T1042/gear.3"; a2="$a2 $R"
    P rename "$G" "$W/shelf/upper/bracket/gear"; a3="$a3 $R"
    P rename "$G" "$W/shelf/upper/Gear"; a4="$a4 $R"
    i=$((i + 1))
done
for v in "$a1" "$a2" "$a3" "$a4"; do
    n=$(printf '%s\n' "$v" | awk '{ for (i = 1; i <= NF; i += 2) s[$i " " $(i + 1)] = 1 } END { c = 0; for (k in s) c++; print c }')
    [ "$n" = 1 ] || BAD="$BAD [five identical requests gave: $v]"
done
verdict 109

# FS-110: when several checks fail, the first in the fixed order (constraints.md 3.1) names the errno.
# The over-payload motor fails the payload check as well in each case:
#   permission before payload (alex without w on the motor)   NEEDS: WFS_AS_USER
#   mode before payload (observe mode)                          NEEDS: the wfs helper
#   freshness before payload (frames stopped, from FS-103)      NEEDS: what FS-103 needs
#   availability before payload (the motor is locked)           NEEDS: flock
n110=0
if [ -n "$WFS_AS_USER" ]; then
    mM=$(mode_of "$M"); chm "$M" 0555
    acc_errU EACCES "permission before payload" alex rename "$M" "$T1043/motor"
    chm "$M" "$mM"; n110=$((n110 + 1))
fi
if have wfs && set_mode observe; then
    acc_err EROFS "mode before payload" rename "$M" "$T1043/motor"
    set_mode act || :; n110=$((n110 + 1))
fi
if [ -n "$STALEPAIR" ]; then
    [ "$STALEPAIR" = "ERR ESTALE" ] || BAD="$BAD [freshness before payload: $STALEPAIR]"
    n110=$((n110 + 1))
fi
if take_lock "$M" ex; then
    acc_err EBUSY "availability before payload" rename "$M" "$T1043/motor"
    drop_lock; n110=$((n110 + 1))
fi
if [ "$n110" = 0 ]; then t_skip 110 "no order pair could be tried (needs WFS_AS_USER, the wfs helper, WFS_PLANT or flock)"
else verdict 110; fi

# FS-111: every refusal sets the caller's why and emits a REFUSED event. The motor is refused while
# the event stream is being read. Events: spec 6.2 has REFUSED, content.md 7.1 has no such kind and
# lane L6 (qnx/tree/events.h) none either; the line has to show REFUSED, the object and the errno.
refuse_motor() { P rename "$M" "$T1043/motor"; }
if follow_until "$EV" refuse_motor; then
    has 'refused' "$FDATA" || BAD="$BAD [the event is not a REFUSED one: $FDATA]"
    has 'motor' "$FDATA" || BAD="$BAD [the event does not name the motor: $FDATA]"
    has 'EFBIG' "$FDATA" || BAD="$BAD [the event does not carry the errno name: $FDATA]"
else BAD="$BAD [no event: $FWHY]"; fi
P read "$W/.wfs/why" 4000; w=$(rst data)
has 'motor' "$w" || BAD="$BAD [why does not name the motor: $w]"
verdict 111

# FS-112: the why text names the object and the numbers, and the rule line if a rule decided.
# Payload (from FS-97): the object and two figures in kg (its mass and the limit). Rule (from
# FS-91): "Rule <n> in .../rules" and the rule's own words (content.md 4.2).
if [ -z "$RULEWHY" ]; then t_skip 112 "the rule half needs the refusal of FS-91, which needs WFS_AS_USER"
else
    has 'motor' "$PAYWHY" || BAD="$BAD [the payload why does not name the motor: $PAYWHY]"
    [ "$(count_re '[0-9]+(\.[0-9]+)? kg' "$PAYWHY")" -ge 2 ] || BAD="$BAD [the payload why has fewer than two figures in kg: $PAYWHY]"
    has 'rule [0-9]+ in ' "$RULEWHY" || BAD="$BAD [the rule why does not give a rule number: $RULEWHY]"
    has 'solvent' "$RULEWHY" || BAD="$BAD [the rule why does not show the rule: $RULEWHY]"
    verdict 112
fi

t_done
