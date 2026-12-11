#!/bin/sh
# fs_dir.sh -- FS-15 to FS-29 of docs/filesystem-spec.md: listing, lookup, mkdir, rmdir.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 15 29

DIRS="shelf/upper shelf/lower bench orders orders/1042 orders/1043 inbox"
join() { awk '{ printf "%s ", $0 }'; }

# FS-15: a listing returns the contained objects and zones sorted by name.
for p in $DIRS; do
    a=$(kids "$W/$p" | join); b=$(kids "$W/$p" | sort | join)
    [ "$a" = "$b" ] || BAD="$BAD [$p: '$a' is not sorted]"
done
case $(kids "$W/shelf/upper" | join) in
    "bracket gear gear.2 sensor-box ") ;;
    *) BAD="$BAD [shelf/upper holds '$(kids "$W/shelf/upper" | join)']" ;;
esac
verdict 15

# FS-16: . and .. are returned.
for p in $DIRS; do
    P readdir "$W/$p"
    case " $(rst names) " in *" . "*" .. "*) ;; *) BAD="$BAD [$p: no . or ..: $R]" ;; esac
done
verdict 16

# FS-17: property files are returned. Plain ls hides them, ls -a shows them. The seven names
# that filesystem-spec 5.2 and content.md 5 both define.
P readdir "$W/shelf/upper/gear"
for n in .class .color .fragile .mass .seen .size .state; do
    case " $(rst names) " in *" $n "*) ;; *) BAD="$BAD $n" ;; esac
done
[ -n "$BAD" ] && BAD="[gear lacks$BAD]"
[ -z "$(ls "$W/shelf/upper/gear" 2>/dev/null | grep '^\.')" ] || BAD="$BAD [plain ls shows dot-files]"
ls -a "$W/shelf/upper/gear" 2>/dev/null | grep -q '^\.mass$' || BAD="$BAD [ls -a does not show .mass]"
verdict 17

# FS-18, FS-21: a listing is one snapshot, and a path resolves against one snapshot, while the
# scene changes. A move runs in the background; the listings of its two directories must hold
# every object exactly once, and a path through a moving object is found or not found, nothing else.
if need_act 18; then
    full="bracket gear gear.2 sensor-box "; less="bracket gear.2 sensor-box "
    bad18=""; bad21=""; n=0
    mv_start "$W/shelf/upper/gear" "$W/orders/1043/gear"
    while [ "$n" -lt 300 ] && ! bg_has "$BGOUT" '^(OK|ERR) '; do
        l=$(kids "$W/shelf/upper" | join)
        [ "$l" = "$full" ] || [ "$l" = "$less" ] || bad18="$bad18 [shelf/upper: '$l']"
        l=$(kids "$W/orders/1043" | join)
        [ "$l" = "" ] || [ "$l" = "gear " ] || bad18="$bad18 [orders/1043: '$l']"
        for p in shelf/upper/gear/.mass orders/1043/gear/.mass; do
            P stat "$W/$p"; is_ok || [ "$R" = "ERR ENOENT" ] || bad21="$bad21 [$p: $R]"
        done
        n=$((n + 1))
    done
    bg_wait "$MOVE_TIMEOUT_S"; r=$R
    mv_wait "$W/orders/1043/gear" "$W/shelf/upper/gear"
    m_re '^OK ' "$r" || bad18="$bad18 [the move itself gave: $r]"
    if [ -z "$bad18" ]; then t_pass 18; else t_fail 18 "$bad18"; fi
    if [ -z "$bad21" ]; then t_pass 21; else t_fail 21 "$bad21"; fi
else
    t_skip 21 "needs a move running while paths are resolved (mode act)"
fi

# FS-19: a listing of up to 64 entries takes under 1 ms (spec FS-19). Median of 200 listings.
P bench readdir "$W/shelf/upper" 200
med=$(fld median_us)
if [ -n "$med" ] && lt "$med" "$LISTING_MAX_US"; then t_pass 19
else t_fail 19 "median listing $med us, limit $LISTING_MAX_US us: $R"; fi

# FS-20: listing needs read permission on the directory. solvent is 0770 stock:supervisor.
# NEEDS: WFS_AS_USER (alex is in mover only, so he is "other" for solvent)
if need 20 WFS_AS_USER "run as alex"; then
    acc_errU EACCES "alex lists solvent" alex readdir "$W/shelf/lower/solvent"
    verdict 20
fi

# FS-22: walking into a directory needs search (x) permission.
if need 22 WFS_AS_USER "run as alex"; then
    acc_errU EACCES "alex looks inside solvent" alex stat "$W/shelf/lower/solvent/.mass"
    verdict 22
fi

# FS-23: a path through a user symbolic link to an object resolves to the object's current place.
# The link lives inside /world, so it is kept by object ID (FS-68). NEEDS: a move (mode act).
if need_act 23; then
    P symlink "$W/shelf/upper/bracket" "$W/bench/left/br"
    is_ok || BAD="$BAD [symlink: $R]"
    a=$(cat "$W/bench/left/br/.mass" 2>/dev/null)
    mv_wait "$W/shelf/upper/bracket" "$W/orders/1043/bracket"; r=$R
    b=$(cat "$W/bench/left/br/.mass" 2>/dev/null)
    mv_wait "$W/orders/1043/bracket" "$W/shelf/upper/bracket"
    P unlink "$W/bench/left/br"
    m_re '^OK ' "$r" || BAD="$BAD [the move gave: $r]"
    [ -n "$a" ] || BAD="$BAD [.mass not readable through the link before the move]"
    [ -n "$b" ] && [ "$a" = "$b" ] || BAD="$BAD [after the move: '$b', before: '$a']"
    verdict 23
fi

# FS-24: mkdir in a surface place makes a zone, owned by the caller, mode masked by 0775.
P ids; me=$(fld uid)
P mkdir "$W/bench/zt" 0777
if is_ok; then
    m=$(mode_of "$W/bench/zt"); u=$(st uid "$W/bench/zt")
    [ "$m" = 0775 ] || BAD="$BAD [mode $m, asked 0777, expected 0775]"
    [ "$u" = "$me" ] || BAD="$BAD [owner uid $u, caller uid $me]"
    P rmdir "$W/bench/zt"
else BAD="$BAD [mkdir: $R]"; fi
verdict 24

# FS-25: mkdir inside an object, a container or lost+found, or in .wfs, is EPERM. (A view is
# EROFS by FS-89; the spec says EPERM here: see the report.)
acc_err EPERM "inside an object" mkdir "$W/shelf/upper/gear/z"
acc_err EPERM "inside a container" mkdir "$W/orders/1043/z"
acc_err EPERM "inside lost+found" mkdir "$W/lost+found/z"
acc_err EPERM "inside .wfs" mkdir "$W/.wfs/z"
verdict 25

# FS-26: mkdir needs write permission on the parent place. alex is not the owner of bench.
if need 26 WFS_AS_USER "run as alex"; then
    m=$(mode_of "$W/bench"); chm "$W/bench" 0555
    PU alex mkdir "$W/bench/zt" 0775; r=$R
    chm "$W/bench" "$m"
    if [ "$r" = "ERR EACCES" ]; then t_pass 26; else t_fail 26 "alex mkdir in a bench without w gave: $r"; fi
fi

# FS-27: rmdir removes an empty zone.
acc_ok "mkdir zone" mkdir "$W/bench/zt" 0775
acc_ok "rmdir zone" rmdir "$W/bench/zt"
P stat "$W/bench/zt"; [ "$R" = "ERR ENOENT" ] || BAD="$BAD [the zone is still there: $R]"
verdict 27

# FS-28: rmdir on a zone that holds an object is ENOTEMPTY. NEEDS: a move (mode act).
if need_act 28; then
    P mkdir "$W/bench/zt" 0775
    mv_wait "$W/bench/apple" "$W/bench/zt/apple"; r=$R
    P rmdir "$W/bench/zt"; r2=$R
    mv_wait "$W/bench/zt/apple" "$W/bench/apple"
    P rmdir "$W/bench/zt"
    if ! m_re '^OK ' "$r"; then t_skip 28 "could not put an object in the zone: $r"
    elif [ "$r2" = "ERR ENOTEMPTY" ]; then t_pass 28
    else t_fail 28 "rmdir of a zone holding apple gave: $r2"; fi
fi

# FS-29: rmdir on an object, a configured place, a view or a control directory is EPERM.
# (The note under FS-62 says an empty object may be discarded by rmdir; the spec text here says
# EPERM. This follows FS-29. If an object was discarded it is moved back.)
acc_err EPERM "object" rmdir "$W/shelf/upper/bracket"
acc_err EPERM "configured place" rmdir "$W/orders/1044"
acc_err EPERM "view directory" rmdir "$W/by-class"
acc_err EPERM "control directory" rmdir "$W/.wfs"
if [ ! -d "$W/shelf/upper/bracket" ] && [ -d "$W/bin/bracket" ]; then
    mv_wait "$W/bin/bracket" "$W/shelf/upper/bracket"
fi
verdict 29

t_done
