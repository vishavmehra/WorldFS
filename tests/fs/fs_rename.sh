#!/bin/sh
# fs_rename.sh -- FS-47 to FS-58 of docs/filesystem-spec.md: a rename across parents is a
# physical move; a rename inside one parent is only a relabel.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# Moves take about 8 s each (walkthrough.md scene 3). Every check puts the gear back where it started.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 47 58

G=$W/shelf/upper/gear
T1043=$W/orders/1043
isnum() { m_re '^[0-9]+$' "$1"; }
home_gear() {
    if [ ! -d "$G" ] && [ -d "$T1043/gear" ]; then mv_wait "$T1043/gear" "$G"; fi
}
# wfs_mv SRC DST: the helper in the background; its text lands in $TMP/wfsmv.
wfs_mv() {
    : > "$TMP/wfsmv"
    wfs mv "$1" "$2" >"$TMP/wfsmv" 2>&1 &
    _wp=$!; BGPIDS="$BGPIDS $_wp"; _n=0
    while [ "$_n" -lt "$MOVE_TIMEOUT_S" ] && ! bg_has "$TMP/wfsmv" 'REFUSED|FAILED|^done'; do
        nap 1; _n=$((_n + 1))
    done
}

# FS-47: the sequence is fixed. The part a shell can see is the helper's stage words, which
# content.md 8 fixes as checking, planning, moving, verifying, done, in that order.
# PLACEHOLDER: each stage line of "wfs mv" starts with its stage word.
if need_act 47; then
    wfs_mv shelf/upper/gear orders/1043
    seq=$(awk '$1 == "checking" && !a { a = NR } $1 == "planning" && !b { b = NR }
               $1 == "moving" && !c { c = NR } $1 == "verifying" && !d { d = NR }
               $1 == "done" && !e { e = NR }
               END { if (a && b && c && d && e && a < b && b < c && c < d && d < e) print "ordered"
                     else print "a=" a " b=" b " c=" c " d=" d " e=" e }' "$TMP/wfsmv")
    home_gear
    if [ "$seq" = ordered ]; then t_pass 47
    else t_fail 47 "stage lines checking/planning/moving/verifying/done not found in order ($seq): $(cat "$TMP/wfsmv")"; fi
fi

# FS-48, FS-49: one move, measured. It blocks until the outcome is known (the caller is back only
# when the object is already at the destination, and not sooner than MOVE_MIN_S), and it returns 0
# only once the camera has the object inside the tote, within the verify tolerance. VERIFY_TOL_M is
# config.h WFS_VERIFY_TOL_M (0.02 m). The tote is TOTE_X_MIN.. TOTE_Y_MAX (tests/scenes/warehouse.yaml).
if need_act 48; then
    mv_wait "$G" "$T1043/gear"; r=$R; d=$(fld dur_ms)
    at_dst=0; [ -d "$T1043/gear" ] && [ ! -d "$G" ] && at_dst=1
    xy=$(obj_xy "$T1043/gear" 2>/dev/null); seen=$(awk '{ print $1 }' "$T1043/gear/.seen" 2>/dev/null)
    home_gear
    if ! m_re '^OK ' "$r"; then
        t_fail 48 "the move gave: $r"; t_fail 49 "the move gave: $r"
    else
        if [ "$at_dst" = 1 ] && isnum "$d" && [ "$d" -ge $((MOVE_MIN_S * 1000)) ]; then t_pass 48
        else t_fail 48 "back after '$d' ms (a move takes at least $MOVE_MIN_S s) with the object at the destination=$at_dst"; fi
        set -- $xy
        if [ -n "$1" ] && [ -n "$2" ] && in_rect "$1" "$2" $TOTE_X_MIN $TOTE_X_MAX $TOTE_Y_MIN $TOTE_Y_MAX "$VERIFY_TOL_M" \
           && [ -n "$seen" ] && lt "$seen" "$STALE_LIMIT_S"; then t_pass 49
        else t_fail 49 "returned 0 but the camera has gear at x=$1 y=$2 (tote x $TOTE_X_MIN..$TOTE_X_MAX y $TOTE_Y_MIN..$TOTE_Y_MAX, tolerance $VERIFY_TOL_M m), last seen '$seen' s ago"; fi
    fi
else
    t_skip 49 "needs the wfs helper and mode act, as FS-48 does"
fi

# FS-50: a refusal before the arm starts leaves every joint where it was. Three refusals that
# the referee makes at different points: over payload (motor), observe mode, a name that exists.
# PLACEHOLDER: "plant joints" prints one number per joint (see same_joints in lib.sh).
if need_act 50 && need 50 WFS_PLANT "read the joints (lib/plant.py joints)"; then
    b=$(joints)
    if [ -z "$b" ]; then t_skip 50 "plant joints printed nothing"
    else
        P rename "$W/shelf/lower/motor" "$T1043/motor"; is_ok && BAD="$BAD [motor was not refused]"
        a=$(joints); same_joints "$b" "$a" || BAD="$BAD [joints moved on the motor refusal: $b -> $a]"
        set_mode observe
        P rename "$G" "$T1043/gear"; is_ok && BAD="$BAD [observe mode did not refuse]"
        a=$(joints); same_joints "$b" "$a" || BAD="$BAD [joints moved on the observe refusal: $b -> $a]"
        set_mode act
        P rename "$G" "$W/orders/1042/gear.3"; is_ok && BAD="$BAD [an existing name was not refused]"
        a=$(joints); same_joints "$b" "$a" || BAD="$BAD [joints moved on the EEXIST refusal: $b -> $a]"
        home_gear
        verdict 50
    fi
fi

# FS-51: the gripper lets go mid-move. The caller gets EIO, the object is at rest in exactly one
# place, and the tree shows that place. DROP_AFTER_S: the part is held by then (walkthrough.md scene 3).
# NEEDS: WFS_PLANT drop.
if need_act 51 && need 51 WFS_PLANT "make the gripper let go (lib/plant.py drop)"; then
    mv_start "$G" "$T1043/gear"
    nap "$DROP_AFTER_S"
    plant drop >/dev/null 2>&1
    bg_wait "$MOVE_TIMEOUT_S"; r=$R
    nap 2
    where=""; n=0
    for p in shelf/upper orders/1043 orders/1042 bench inbox bin lost+found; do
        if [ -d "$W/$p/gear" ]; then where="$p"; n=$((n + 1)); fi
    done
    [ "$r" = "ERR EIO" ] || BAD="$BAD [the move gave: $r]"
    if [ "$n" = 1 ]; then
        s=$(cat "$W/$where/gear/.state" 2>/dev/null)
        case $s in held|moving|"") BAD="$BAD [gear is in $where with state '$s']" ;; esac
    else BAD="$BAD [gear is in $n places]"; fi
    if [ -n "$WFS_RESET" ]; then reset_scene
    elif [ "$n" = 1 ] && [ "$where" != shelf/upper ]; then mv_wait "$W/$where/gear" "$G"; fi
    verdict 51
fi

# FS-52: the last component of the destination renames the object in the same call. The bad
# names of FS-6 and FS-10 are refused in this call too.
if need_act 52; then
    mv_wait "$G" "$T1043/cog"; r=$R
    [ -d "$T1043/cog" ] && [ ! -d "$G" ] || BAD="$BAD [after the move: cog in 1043=$([ -d "$T1043/cog" ] && echo yes || echo no)]"
    m_re '^OK ' "$r" || BAD="$BAD [move and relabel gave: $r]"
    if [ -d "$T1043/cog" ]; then mv_wait "$T1043/cog" "$G"; fi
    acc_err EINVAL "upper case in the new name" rename "$G" "$T1043/Gear"
    acc_err EINVAL "dot in front of the new name" rename "$G" "$T1043/.gear"
    home_gear
    verdict 52
fi

# FS-53: a destination that names an existing object is EEXIST, in another parent and in the
# same one. (OP-3: renaming onto an existing tote is not covered here.)
acc_err EEXIST "gear.3 is in tote 1042" rename "$G" "$W/orders/1042/gear.3"
acc_err EEXIST "gear.2 is in the same parent" rename "$G" "$W/shelf/upper/gear.2"
verdict 53

# FS-54: the destination parent has to be a place or a container: an object (bracket) or a
# property file is not.
acc_err ENOTDIR "bracket is not a place" rename "$G" "$W/shelf/upper/bracket/gear"
acc_err ENOTDIR "a property file is not a place" rename "$G" "$W/shelf/upper/bracket/.mass/gear"
verdict 54

# FS-55: an object cannot go into itself. (Its own contents: the warehouse scene has no object that
# carries others, so only the first half can be tried. Spec 4.1 says EINVAL here, where FS-54 on
# its own would say ENOTDIR for a non-container; see the report.)
acc_err EINVAL "into itself" rename "$G" "$G/gear"
verdict 55

# FS-56: a rename inside one parent is a relabel: no referee (the over-payload motor, which a move
# refuses, can be relabelled), no motion, and quick: RELABEL_MAX_MS is ten referee timeouts
# (config.h WFS_REFEREE_TIMEOUT_MS).
M=$W/shelf/lower/motor
b=""; [ -n "$WFS_PLANT" ] && b=$(joints)
P rename "$M" "$W/shelf/lower/motor-b"; d=$(fld dur_ms)
if is_ok; then
    [ -d "$W/shelf/lower/motor-b" ] || BAD="$BAD [motor-b is not there]"
    isnum "$d" && [ "$d" -le "$RELABEL_MAX_MS" ] || BAD="$BAD [the relabel took '$d' ms, limit $RELABEL_MAX_MS ms]"
    if [ -n "$b" ]; then a=$(joints); same_joints "$b" "$a" || BAD="$BAD [joints moved: $b -> $a]"; fi
    P rename "$W/shelf/lower/motor-b" "$M"
else BAD="$BAD [relabel of motor: $R]"; fi
verdict 56

# FS-57: a relabel needs w on the object and on the parent. NEEDS: WFS_AS_USER.
if need 57 WFS_AS_USER "alex (mover) as the caller"; then
    mG=$(mode_of "$G"); mS=$(mode_of "$W/shelf/upper")
    chm "$G" 0777; chm "$W/shelf/upper" 0777
    PU alex rename "$G" "$W/shelf/upper/sprocket"; is_ok || BAD="$BAD [with w on both: $R]"
    PU alex rename "$W/shelf/upper/sprocket" "$G"
    chm "$G" 0555; acc_errU EACCES "no w on the object" alex rename "$G" "$W/shelf/upper/sprocket"; chm "$G" 0777
    chm "$W/shelf/upper" 0555; acc_errU EACCES "no w on the parent" alex rename "$G" "$W/shelf/upper/sprocket"
    chm "$W/shelf/upper" "$mS"; chm "$G" "$mG"
    [ -d "$W/shelf/upper/sprocket" ] && P rename "$W/shelf/upper/sprocket" "$G"
    verdict 57
fi

# FS-58: a relabel marks the name as the user's: it stays when wfs-eyes and wfs-scene come back
# and the model labels again. NEEDS: WFS_PROC.
if need 58 WFS_PROC "restart wfs-eyes and wfs-scene"; then
    acc_ok "relabel" rename "$G" "$W/shelf/upper/sprocket"
    proc_do restart wfs-eyes; restart_proc wfs-scene
    [ -d "$W/shelf/upper/sprocket" ] || BAD="$BAD [the user's name sprocket is gone]"
    [ -d "$G" ] && BAD="$BAD [the model's name gear came back]"
    [ -d "$W/shelf/upper/sprocket" ] && P rename "$W/shelf/upper/sprocket" "$G"
    verdict 58
fi

t_done
