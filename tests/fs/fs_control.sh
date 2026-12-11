#!/bin/sh
# fs_control.sh -- FS-81 to FS-89 of docs/filesystem-spec.md: the control files in /world/.wfs and
# the views by-class and by-color.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# Users: alex (mover), ops (operator), docs/walkthrough.md 1.3. D-96 (docs/decisions.md on lane L10):
# every change inside a view is EROFS; the spec text of FS-25 and FS-54 still says EPERM and
# ENOTDIR. The view checks here follow D-96. D-99: a malformed control write is EINVAL.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 81 89

G=$W/shelf/upper/gear
SB=$W/shelf/upper/sensor-box
T1043=$W/orders/1043
PLACES="bench shelf/lower shelf/upper orders/1042 orders/1043 orders/1044 inbox bin"
# wr FILE TEXT [trunc|append]: write as an operator when users exist (as_user quotes TEXT).
wr() { _wp=$1; _wt=$2; shift 2; if [ -n "$WFS_AS_USER" ]; then PU ops write "$_wp" "'$_wt'" "$@"; else P write "$_wp" "$_wt" "$@"; fi; }
# rdo FILE: read a file as the operator when users exist; R is the probe line.
rdo() { if [ -n "$WFS_AS_USER" ]; then PU ops read "$1" 4000; else P read "$1" 4000; fi; }
# rdu USER FILE: read a file as a user.
rdu() { PU "$1" read "$2" 4000; }
has() { printf '%s\n' "$2" | grep -Eqi "$1"; }

# FS-81: a write of 1 to estop is accepted from any user who can walk into .wfs, in every mode.
# (estop is 0666.) The operator puts it back afterwards. NEEDS: WFS_AS_USER, the wfs helper.
if need_wfs 81 && need 81 WFS_AS_USER "alex (mover, not an operator) as the caller"; then
    for m in observe simulate act; do
        set_mode "$m" || { BAD="$BAD [could not set mode $m]"; continue; }
        PU alex write "$W/.wfs/estop" "'1\n'" trunc
        is_ok || BAD="$BAD [mode $m: alex's stop gave: $R]"
        [ "$(cat "$W/.wfs/estop" 2>/dev/null)" = 1 ] || BAD="$BAD [mode $m: estop reads '$(cat "$W/.wfs/estop" 2>/dev/null)' after the stop]"
        PU ops write "$W/.wfs/estop" "'0\n'" trunc
        rearm
    done
    set_mode act || :
    verdict 81
fi

# FS-82: the stop is handled at the caller's priority. A shell cannot see a priority. What it can
# see is the effect: a stop written in the middle of a move is accepted at once (inside the
# READ_MAX_MS bound, five referee timeouts, config.h WFS_REFEREE_TIMEOUT_MS) and the move ends in
# ECANCELED (FS-105). The priority itself is for the contract tests. NEEDS: WFS_RESET.
if need_act 82 && need 82 WFS_RESET "put the scene back after a stop in the middle of a move"; then
    mv_start "$G" "$T1043/gear"
    nap 2
    P write "$W/.wfs/estop" '1\n' trunc; w=$R; d=$(fld dur_ms)
    bg_wait "$MOVE_TIMEOUT_S"; r=$R
    rearm; reset_scene; set_mode act || :
    m_re '^OK ' "$w" || BAD="$BAD [the stop gave: $w]"
    m_re '^[0-9]+$' "$d" && [ "$d" -le "$READ_MAX_MS" ] || BAD="$BAD [the stop took '$d' ms during a move, limit $READ_MAX_MS ms]"
    [ "$r" = "ERR ECANCELED" ] || BAD="$BAD [the move that was stopped gave: $r]"
    verdict 82
fi

# FS-83: why and plan belong to the caller. alex is refused (the solvent is not his) and ops is
# refused (the motor is over payload); each reads only his own sentence. Then each makes a dry
# run of a different move and reads only his own. NEEDS: WFS_AS_USER, mode act.
if need_act 83 && need 83 WFS_AS_USER "alex and ops as callers"; then
    PU alex rename "$W/shelf/lower/solvent" "$T1043/solvent"
    PU ops rename "$W/shelf/lower/motor" "$T1043/motor"
    rdu alex "$W/.wfs/why"; wa=$R
    rdu ops "$W/.wfs/why"; wo=$R
    has 'solvent' "$wa" || BAD="$BAD [alex's why does not name the solvent: $wa]"
    has 'motor' "$wa" && BAD="$BAD [alex's why shows ops's refusal: $wa]"
    has 'motor' "$wo" || BAD="$BAD [ops's why does not name the motor: $wo]"
    has 'solvent' "$wo" && BAD="$BAD [ops's why shows alex's refusal: $wo]"
    PU alex write "$W/.wfs/plan" "'mv shelf/upper/gear orders/1043/gear\n'" trunc
    PU ops write "$W/.wfs/plan" "'mv shelf/upper/bracket orders/1043/bracket\n'" trunc
    rdu alex "$W/.wfs/plan"; pa=$R
    rdu ops "$W/.wfs/plan"; po=$R
    has 'gear' "$pa" || BAD="$BAD [alex's plan does not name the gear: $pa]"
    has 'bracket' "$pa" && BAD="$BAD [alex's plan shows ops's dry run: $pa]"
    has 'bracket' "$po" || BAD="$BAD [ops's plan does not name the bracket: $po]"
    has 'gear' "$po" && BAD="$BAD [ops's plan shows alex's dry run: $po]"
    [ -d "$G" ] && [ -d "$W/shelf/upper/bracket" ] || BAD="$BAD [a dry run moved something]"
    verdict 83
fi

# FS-84: a rules write that fails leaves the old rules in force and names the failing line in
# why. The first line is a good rule (the walkthrough's), the second is not a rule. The failing write is
# EINVAL (D-99). The old text is read first and written back at the end.
rdo "$W/.wfs/rules"; orig=$(rst data); n0=$R
case $orig in *"'"*|"") t_skip 84 "the active rules cannot be quoted back safely or are not readable: $n0" ;; *)
    wr "$W/.wfs/rules" 'keep   class=vial   upright\nthis is not a rule\n' trunc
    [ "$R" = "ERR EINVAL" ] || BAD="$BAD [a bad rules text gave: $R]"
    rdo "$W/.wfs/rules"; now=$(rst data)
    [ "$now" = "$orig" ] || BAD="$BAD [the rules changed after a refused write: '$now']"
    rdo "$W/.wfs/why"; wy=$R
    m_re '(^|[^0-9])2([^0-9]|$)' "$(rst data)" || BAD="$BAD [why does not name line 2: $wy]"
    wr "$W/.wfs/rules" "$orig" trunc
    verdict 84 ;;
esac

# FS-85: mode refuses act with EBUSY while the stop is on and not cleared. The mode stays what it
# was. After the clear, act is accepted. NEEDS: the wfs helper (to clear).
if need_wfs 85; then
    set_mode observe || BAD="$BAD [could not set observe]"
    wr "$W/.wfs/estop" '1\n' trunc
    wr "$W/.wfs/mode" 'act\n' trunc
    [ "$R" = "ERR EBUSY" ] || BAD="$BAD [mode act while stopped gave: $R]"
    [ "$(get_mode)" = observe ] || BAD="$BAD [the mode became '$(get_mode)']"
    rearm
    wr "$W/.wfs/mode" 'act\n' trunc; is_ok || BAD="$BAD [mode act after the clear gave: $R]"
    set_mode act || :
    verdict 85
fi

# view_check VIEW FILE VALUE: every object whose FILE reads VALUE is in VIEW/VALUE, once, named as
# the object, and is a symbolic link to the object's current path; nothing else is.
view_check() {
    _vw=$1; _pf=$2; _val=$3; _ex=""; _en=""
    if [ -z "$_val" ]; then BAD="$BAD [gear has no $_pf to name its group]"; return; fi
    for _p in $PLACES; do
        for _n in $(kids "$W/$_p"); do
            [ -d "$W/$_p/$_n" ] || continue
            if [ "$(cat "$W/$_p/$_n/$_pf" 2>/dev/null)" = "$_val" ]; then _ex="$_ex $_p/$_n"; fi
        done
    done
    if [ -z "$_ex" ]; then BAD="$BAD [no object has $_pf '$_val']"; return; fi
    _en=$(for _x in $_ex; do echo "${_x##*/}"; done | sort | awk '{ printf "%s ", $0 }')
    _an=$(kids "$W/$_vw/$_val" | sort | awk '{ printf "%s ", $0 }')
    [ "$_an" = "$_en" ] || BAD="$BAD [$_vw/$_val holds '$_an', the objects are '$_en']"
    for _x in $_ex; do
        _ent=$W/$_vw/$_val/${_x##*/}
        P stat "$_ent" nofollow; [ "$(fld type)" = l ] || BAD="$BAD [$_vw/$_val/${_x##*/} is not a symbolic link: $R]"
        P readlink "$_ent"; [ "$(rst target)" = "$W/$_x" ] || BAD="$BAD [$_vw/$_val/${_x##*/} points to '$(rst target)', not $W/$_x]"
    done
}

# FS-86: by-class/<class>/ has one link per object of the class, named as the object, to its path.
cls=$(cat "$G/.class" 2>/dev/null)
view_check by-class .class "$cls"
verdict 86

# FS-87: by-color/<color>/ likewise.
col=$(cat "$G/.color" 2>/dev/null)
view_check by-color .color "$col"
verdict 87

# FS-88: a view is computed at every read. A relabel (no motion) shows in the view at once, in both
# views, and is gone again after the name is put back.
P rename "$SB" "$SB-x"
if is_ok; then
    c=$(cat "$SB-x/.class" 2>/dev/null); k=$(cat "$SB-x/.color" 2>/dev/null)
    [ -e "$W/by-class/$c/sensor-box-x" ] || BAD="$BAD [by-class/$c does not show sensor-box-x]"
    [ -e "$W/by-class/$c/sensor-box" ] && BAD="$BAD [by-class/$c still shows sensor-box]"
    [ -e "$W/by-color/$k/sensor-box-x" ] || BAD="$BAD [by-color/$k does not show sensor-box-x]"
    P rename "$SB-x" "$SB"
    [ -e "$W/by-class/$c/sensor-box" ] || BAD="$BAD [by-class/$c does not show sensor-box again]"
else BAD="$BAD [relabel: $R]"; fi
verdict 88

# FS-89: views are read-only: mkdir, create, symlink, rename out of or into, and unlink inside a view
# are EROFS (D-96). The view directories themselves are fixed (FS-29, FS-37).
[ -n "$cls" ] && [ -n "$col" ] || BAD="$BAD [gear has no .class or .color]"
acc_err EROFS "mkdir of a class" mkdir "$W/by-class/zz"
acc_err EROFS "mkdir in a class" mkdir "$W/by-class/$cls/zz"
acc_err EROFS "create in a class" open "$W/by-class/$cls/newfile" wronly creat
acc_err EROFS "symlink in a class" symlink "$G" "$W/by-class/$cls/lk"
acc_err EROFS "rename inside a class" rename "$W/by-class/$cls/gear" "$W/by-class/$cls/gear-z"
acc_err EROFS "rename into a class" rename "$G" "$W/by-class/$cls/gear-z"
acc_err EROFS "unlink in a class" unlink "$W/by-class/$cls/gear"
acc_err EROFS "create in a colour" open "$W/by-color/$col/newfile" wronly creat
acc_err EROFS "unlink in a colour" unlink "$W/by-color/$col/gear"
[ -d "$G" ] || BAD="$BAD [the gear is gone]"
verdict 89

t_done
