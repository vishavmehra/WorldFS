#!/bin/sh
# fs_stat.sh -- FS-30 to FS-46 of docs/filesystem-spec.md: stat fields, chmod, chown, utime, and
# the permission rules of a move. Scene: the warehouse scene (docs/walkthrough.md 1.2).
# NOT RUN on QNX yet. See lib.sh for the hooks. Users: alex (mover), sam (mover, supervisor),
# ops (operator), docs/walkthrough.md 1.3. Modes are set by ops (chm in lib.sh), so the checks do not
# depend on what the warehouse's name table seeds.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 30 46

G=$W/shelf/upper/gear
SB=$W/shelf/upper/sensor-box
T1043=$W/orders/1043
isnum() { m_re '^[0-9]+$' "$1"; }
# Put the gear back where it started, if a check left it in tote 1043.
home_gear() {
    if [ ! -d "$G" ] && [ -d "$T1043/gear" ]; then mv_wait "$T1043/gear" "$G"; fi
}

# FS-30: st_size of an object is its mass in grams. A place holds the sum of what it contains
# (spec 3.1); every term is rounded to a gram, so the sum may be off by one gram per object.
for p in shelf/upper/gear shelf/upper/bracket shelf/lower/vial shelf/lower/motor; do
    g=$(mass_g "$W/$p/.mass"); s=$(st size "$W/$p")
    if isnum "$g" && isnum "$s" && near "$s" "$g" 1; then :
    else BAD="$BAD [$p: st_size '$s', .mass says '$g' g]"; fi
done
sum=0; n=0
for c in $(kids "$W/shelf/upper"); do
    v=$(st size "$W/shelf/upper/$c")
    if isnum "$v"; then sum=$((sum + v)); n=$((n + 1)); else BAD="$BAD [shelf/upper/$c: st_size '$v']"; fi
done
ps=$(st size "$W/shelf/upper")
if isnum "$ps" && near "$ps" "$sum" "$n"; then :
else BAD="$BAD [shelf/upper: st_size '$ps', its $n objects add up to $sum]"; fi
verdict 30

# FS-31: st_mtime changes only when the position changes by more than the move threshold.
# Nudge sensor-box by half the threshold (no change) and by three times it (a change), then back.
# MOVE_THRESH_M is config.h WFS_MOVE_THRESH_M (0.01 m). PLACEHOLDER: a nudge shows up in the tree
# within two camera frames; the wait below is nap 2.
if need 31 WFS_PLANT "nudge an object (lib/plant.py perturb)"; then
    nap 2
    m0=$(st mtime "$SB")
    plant perturb sensor-box 0.005 0 >/dev/null 2>&1; r1=$?
    nap 2; m1=$(st mtime "$SB")
    plant perturb sensor-box 0.03 0 >/dev/null 2>&1; r2=$?
    nap 2; m2=$(st mtime "$SB")
    plant perturb sensor-box -0.035 0 >/dev/null 2>&1
    nap 2
    if [ "$r1" != 0 ] || [ "$r2" != 0 ]; then t_skip 31 "plant perturb failed (WFS_PLANT=$WFS_PLANT)"
    elif [ "$m0" != "$m1" ]; then t_fail 31 "mtime went from $m0 to $m1 after a 5 mm nudge, below the $MOVE_THRESH_M m threshold"
    elif lt "$m1" "$m2"; then t_pass 31
    else t_fail 31 "mtime stayed $m1 after a 30 mm nudge, above the $MOVE_THRESH_M m threshold"; fi
fi

# FS-32: st_atime is the last camera confirmation, not the last access. While frames flow it is
# recent; once the stream stops it stands still however often the object is read.
# NEEDS: WFS_PLANT freeze_frames, and WFS_RESET to start the stream again.
if need 32 WFS_PLANT "stop the frame stream (freeze_frames)" && need 32 WFS_RESET "restart it afterwards"; then
    nap 1
    a0=$(st atime "$G"); t0=$(now_s)
    if isnum "$a0" && isnum "$t0"; then
        age=$((t0 - a0))
        # one second of rounding on top of the limit: WFS_STALE_LIMIT_NS (STALE_LIMIT_S)
        [ "$age" -le $((STALE_LIMIT_S + 1)) ] || BAD="$BAD [with the camera running atime is $age s old]"
    else BAD="$BAD [atime '$a0', clock '$t0']"; fi
    plant freeze_frames >/dev/null 2>&1
    nap 1
    a1=$(st atime "$G")
    for i in 1 2 3; do cat "$G/.mass" "$G/.class" >/dev/null 2>&1; done
    nap 3
    a2=$(st atime "$G")
    reset_scene
    [ "$a1" = "$a2" ] || BAD="$BAD [atime moved from $a1 to $a2 on reads, with no frames]"
    verdict 32
fi

# FS-33: stat takes under 50 microseconds, median. STAT_MAX_US is that number (spec 3.1). QEMU
# is not the target of this claim: the number measured here belongs to the machine it ran on.
P bench stat "$G" 1000
med=$(fld median_us)
if [ -n "$med" ] && lt "$med" "$STAT_MAX_US"; then t_pass 33
else t_fail 33 "median stat $med us, limit $STAT_MAX_US us: $R"; fi

# FS-34: chmod is for the owner and for operators, EPERM for anybody else.
# NEEDS: WFS_AS_USER. The owner is this caller: a zone belongs to whoever made it (FS-24).
if need 34 WFS_AS_USER "alex is not the owner, ops is an operator"; then
    P mkdir "$W/bench/zt" 0775
    if is_ok; then
        acc_ok "the owner's chmod" chmod "$W/bench/zt" 0755
        [ "$(mode_of "$W/bench/zt")" = 0755 ] || BAD="$BAD [mode after the owner's chmod: $(mode_of "$W/bench/zt")]"
        P rmdir "$W/bench/zt"
    else BAD="$BAD [mkdir of a zone to own: $R]"; fi
    m0=$(mode_of "$G")
    acc_errU EPERM "alex chmod" alex chmod "$G" 0600
    [ "$(mode_of "$G")" = "$m0" ] || BAD="$BAD [alex's refused chmod changed the mode]"
    PU ops chmod "$G" 0640; is_ok || BAD="$BAD [ops chmod: $R]"
    [ "$(mode_of "$G")" = 0640 ] || BAD="$BAD [mode after the operator's chmod: $(mode_of "$G")]"
    chm "$G" "$m0"
    verdict 34
fi

# FS-35: the new mode applies to the very next request. A zone goes to 0700 and back to 0775, and
# another caller is refused, then served, straight after each chmod.
P mkdir "$W/bench/zt" 0775
if is_ok; then
    P chmod "$W/bench/zt" 0700
    [ "$(mode_of "$W/bench/zt")" = 0700 ] || BAD="$BAD [stat after chmod 0700: $(mode_of "$W/bench/zt")]"
    if [ -n "$WFS_AS_USER" ]; then
        acc_errU EACCES "alex lists a 0700 zone" alex readdir "$W/bench/zt"
        P chmod "$W/bench/zt" 0775
        PU alex readdir "$W/bench/zt"; is_ok || BAD="$BAD [alex lists a 0775 zone: $R]"
    fi
    P rmdir "$W/bench/zt"
else BAD="$BAD [mkdir: $R]"; fi
verdict 35

# FS-36: a mode survives a restart. The testing.md table names a wfs-scene restart here; a
# wfs-tree restart is FS-118. NEEDS: WFS_PROC.
if need 36 WFS_PROC "restart wfs-scene"; then
    m0=$(mode_of "$SB"); nm=0660; [ "$m0" = 0660 ] && nm=0640
    if chm "$SB" "$nm"; then
        restart_proc wfs-scene
        m1=$(mode_of "$SB")
        chm "$SB" "$m0"
        if [ "$m1" = "$nm" ]; then t_pass 36; else t_fail 36 "mode set to $nm, '$m1' after wfs-scene restarted"; fi
    else t_fail 36 "chmod of sensor-box failed: $R"; fi
fi

# FS-37: chmod on a property file, a view or a control file is EPERM.
cls=$(cat "$G/.class" 2>/dev/null)
[ -n "$cls" ] || BAD="$BAD [gear has no .class to name its view]"
for p in shelf/upper/gear/.mass shelf/upper/gear/.class by-class "by-class/$cls" by-color .wfs/status .wfs/mode; do
    acc_err EPERM "chmod $p" chmod "$W/$p" 0600
done
verdict 37

# FS-38: chown is for operators (and root); the owner and everybody else get EPERM.
# NEEDS: WFS_AS_USER.
if need 38 WFS_AS_USER "alex, and ops as an operator"; then
    ou=$(st uid "$SB"); og=$(st gid "$SB"); au=$(uid_of alex); ag=$(gid_of alex)
    if isnum "$au" && isnum "$ag" && isnum "$ou" && isnum "$og"; then
        acc_errU EPERM "alex chown" alex chown "$SB" "$au" "$ag"
        PU ops chown "$SB" "$au" "$ag"; is_ok || BAD="$BAD [ops chown: $R]"
        [ "$(st uid "$SB")" = "$au" ] || BAD="$BAD [owner after the operator's chown: $(st uid "$SB")]"
        acc_errU EPERM "the new owner chown" alex chown "$SB" "$ou" "$og"
        own "$SB" "$ou" "$og"
    else BAD="$BAD [ids: alex $au:$ag, sensor-box $ou:$og]"; fi
    verdict 38
fi

# FS-39: ownership survives a restart (wfs-scene, as FS-36). NEEDS: WFS_PROC, WFS_AS_USER.
if need 39 WFS_PROC "restart wfs-scene" && need 39 WFS_AS_USER "an operator and a new owner"; then
    ou=$(st uid "$SB"); og=$(st gid "$SB"); au=$(uid_of alex); ag=$(gid_of alex)
    if isnum "$au" && isnum "$ag" && own "$SB" "$au" "$ag"; then
        restart_proc wfs-scene
        u1=$(st uid "$SB")
        own "$SB" "$ou" "$og"
        if [ "$u1" = "$au" ]; then t_pass 39; else t_fail 39 "owner set to $au, '$u1' after wfs-scene restarted"; fi
    else t_fail 39 "could not give sensor-box to alex ($au:$ag): $R"; fi
fi

# FS-40: utime asks for a fresh look at the object and returns after the next frame; the object's
# atime is then at least as new as the call. The bound is the stale limit: a frame is
# FRAME_MS ms (config.h WFS_CAM_FPS), so waiting longer than the limit means no frame came.
t0=$(now_s)
P utime "$G"; d=$(fld dur_ms)
a=$(st atime "$G")
if ! is_ok; then t_fail 40 "utime gave: $R"
elif ! isnum "$d" || [ "$d" -gt $((STALE_LIMIT_S * 1000)) ]; then t_fail 40 "utime took '$d' ms; one frame is $FRAME_MS ms, the limit $((STALE_LIMIT_S * 1000)) ms"
elif ! isnum "$a" || ! isnum "$t0" || [ "$a" -lt "$t0" ]; then t_fail 40 "atime $a is older than the call at $t0"
else t_pass 40; fi

# FS-41: a confirmed object gives 0 (FS-40); one the camera cannot see gives ESTALE. The only way
# to make an object unseen is to stop the frames. NEEDS: WFS_PLANT, WFS_RESET.
if need 41 WFS_PLANT "stop the frame stream (freeze_frames)" && need 41 WFS_RESET "restart it afterwards"; then
    P utime "$G"; seen=$R
    plant freeze_frames >/dev/null 2>&1
    nap 1
    bg_start utime "$G"; bg_wait "$MOVE_TIMEOUT_S"; unseen=$R
    reset_scene
    case $seen in OK*) ;; *) BAD="$BAD [utime on a visible object: $seen]" ;; esac
    [ "$unseen" = "ERR ESTALE" ] || BAD="$BAD [utime with no frames: $unseen]"
    verdict 41
fi

# FS-42: the times supplied are ignored: neither time becomes 1000 and mtime does not move.
m0=$(st mtime "$G")
P utime "$G" 1000 1000
if is_ok; then
    m1=$(st mtime "$G"); a1=$(st atime "$G")
    [ "$m1" = "$m0" ] || BAD="$BAD [mtime went from $m0 to $m1]"
    [ "$a1" != 1000 ] || BAD="$BAD [atime became the supplied 1000]"
else BAD="$BAD [utime with times: $R]"; fi
verdict 42

# The next four checks move the gear by hand as alex, so they need mode act and users. Each sets
# the modes it needs through ops and puts everything back.
chm_all() { chm "$G" "$1"; chm "$W/shelf/upper" "$2"; chm "$T1043" "$3"; }

# FS-43: a move needs w on the object, on the source parent and on the destination parent.
# One move with all three works; taking away any single one gives EACCES with nothing moved.
if need_act 43 && need 43 WFS_AS_USER "alex (mover) as the caller"; then
    mG=$(mode_of "$G"); mS=$(mode_of "$W/shelf/upper"); mD=$(mode_of "$T1043")
    chm_all 0777 0777 0777
    PU alex rename "$G" "$T1043/gear"
    m_re '^OK ' "$R" || BAD="$BAD [with w on all three the move gave: $R]"
    home_gear
    chm "$G" 0555; acc_errU EACCES "no w on the object" alex rename "$G" "$T1043/gear"; chm "$G" 0777; home_gear
    chm "$W/shelf/upper" 0555; acc_errU EACCES "no w on the source parent" alex rename "$G" "$T1043/gear"
    chm "$W/shelf/upper" 0777; home_gear
    chm "$T1043" 0555; acc_errU EACCES "no w on the destination parent" alex rename "$G" "$T1043/gear"
    chm "$T1043" 0777; home_gear
    chm_all "$mG" "$mS" "$mD"
    verdict 43
fi

# FS-44: with the sticky bit on the source parent the caller must also own the object or the
# parent, or be an operator. alex owns neither at first (EACCES, the permission errno of 8.1,
# not the EPERM a Unix sticky directory gives); ops may; alex may once he owns the object.
if need_act 44 && need 44 WFS_AS_USER "alex, ops and an owner change"; then
    mG=$(mode_of "$G"); mS=$(mode_of "$W/shelf/upper"); mD=$(mode_of "$T1043")
    ou=$(st uid "$G"); og=$(st gid "$G"); au=$(uid_of alex); ag=$(gid_of alex)
    chm_all 0777 1777 0777
    acc_errU EACCES "sticky parent, not the owner" alex rename "$G" "$T1043/gear"
    home_gear
    PU ops rename "$G" "$T1043/gear"; m_re '^OK ' "$R" || BAD="$BAD [an operator on a sticky parent: $R]"
    home_gear
    if isnum "$au" && own "$G" "$au" "$ag"; then
        PU alex rename "$G" "$T1043/gear"; m_re '^OK ' "$R" || BAD="$BAD [the owner on a sticky parent: $R]"
        home_gear
    else BAD="$BAD [could not give gear to alex: $R]"; fi
    own "$G" "$ou" "$og"
    chm_all "$mG" "$mS" "$mD"
    verdict 44
fi

# FS-45: a path may not go through a place the caller cannot enter. The bench holds the whole
# working area, so with its mode at 0000 there is no other way to the tote: EHOSTUNREACH.
if need_act 45 && need 45 WFS_AS_USER "alex (mover) as the caller"; then
    mG=$(mode_of "$G"); mS=$(mode_of "$W/shelf/upper"); mD=$(mode_of "$T1043"); mB=$(mode_of "$W/bench")
    chm_all 0777 0777 0777
    chm "$W/bench" 0000
    acc_errU EHOSTUNREACH "the bench has no x for alex" alex rename "$G" "$T1043/gear"
    chm "$W/bench" "$mB"
    home_gear
    chm_all "$mG" "$mS" "$mD"
    verdict 45
fi

# FS-46: the caller's own uid, gid and supplementary groups are used. A zone alex makes is his,
# with his gid; and sam's second group (supervisor) opens the solvent shelf that alex's does not.
if need 46 WFS_AS_USER "alex and sam"; then
    mB=$(mode_of "$W/bench"); au=$(uid_of alex); ag=$(gid_of alex)
    chm "$W/bench" 0777
    PU alex mkdir "$W/bench/zt" 0775
    if is_ok; then
        u=$(st uid "$W/bench/zt"); g=$(st gid "$W/bench/zt")
        [ "$u" = "$au" ] || BAD="$BAD [zone owner uid $u, alex is $au]"
        [ "$g" = "$ag" ] || BAD="$BAD [zone gid $g, alex is $ag]"
        PU alex rmdir "$W/bench/zt"
    else BAD="$BAD [alex mkdir: $R]"; fi
    chm "$W/bench" "$mB"
    acc_errU EACCES "alex (no supervisor) lists solvent" alex readdir "$W/shelf/lower/solvent"
    PU sam readdir "$W/shelf/lower/solvent"; is_ok || BAD="$BAD [sam (supervisor) lists solvent: $R]"
    verdict 46
fi

t_done
