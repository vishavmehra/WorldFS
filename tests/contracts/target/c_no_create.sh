#!/bin/sh
# tests/contracts/target/c_no_create.sh -- target half of the PROTECTED contract c_no_create
# (I-3, docs/testing.md 3). Add only; never skip or loosen.
#
# cp, touch, mkdir in an object, mknod and a hard link are each refused with the spec's errno
# (FS-63 EPERM, FS-64 EPERM, FS-65 EMLINK, FS-25 EPERM, views EROFS by D-96), and the number of
# objects in the world is the same afterwards. Needs a live /world on the target. Fails, never
# skips, when it cannot run: see lib.sh. The handlers it tests are qnx/tree/connect.c, which is
# on the draft branch only, so on main this script can only fail.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_no_create

# How many entries the world holds, counted over every place of the warehouse scene.
census() {
    _n=0
    for _p in shelf/upper shelf/lower bench orders/1042 orders/1043 orders/1044 bin inbox; do
        _c=$(kids "$W/$_p" | wc -l | awk '{ print $1 }')
        _n=$((_n + _c))
    done
    echo "$_n"
}
[ -d "$G" ] || tc_die "the warehouse scene is not loaded: $G is not a directory (set WFS_RESET and reload it)"
n0=$(census)
[ "$n0" -gt 0 ] || tc_die "the census counted no object in the warehouse scene places"
cls=$(cat "$G/.class" 2>/dev/null)
[ -n "$cls" ] || tc_die "$G/.class is empty, so its view directory is unknown"

# FS-63: open with O_CREAT on a name that does not exist.
want_err "create in a place" EPERM open "$W/bench/newfile" wronly creat
want_err "create in a container" EPERM open "$T1043/newfile" wronly creat
want_err "create in an object" EPERM open "$G/newprop" wronly creat
want_err "create at the top" EPERM open "$W/newfile" wronly creat
want_err "create in a view (D-96)" EROFS open "$W/by-class/$cls/newfile" wronly creat
# cp and touch are the same refusal seen from the shell.
: > "$TMPD/seed"
if cp "$TMPD/seed" "$W/bench/cpfile" >/dev/null 2>&1; then tc_bad "cp into the bench exited 0"; else tc_ok "cp into the bench fails"; fi
if cp -r "$G" "$T1043/" >/dev/null 2>&1; then tc_bad "cp -r of the gear into a tote exited 0"; else tc_ok "cp -r of an object into a tote fails"; fi
if touch "$W/bench/touched" >/dev/null 2>&1; then tc_bad "touch of a new name exited 0"; else tc_ok "touch of a new name fails"; fi
for n in "$W/bench/cpfile" "$W/bench/touched" "$T1043/gear"; do
    if [ -e "$n" ]; then tc_bad "$n exists after a refused create"; fi
done

# FS-25: mkdir inside an object, a container, lost+found and .wfs is EPERM; inside a view EROFS.
want_err "mkdir in an object" EPERM mkdir "$G/sub"
want_err "mkdir in a container" EPERM mkdir "$T1043/sub"
want_err "mkdir in lost+found" EPERM mkdir "$W/lost+found/sub"
want_err "mkdir in .wfs" EPERM mkdir "$W/.wfs/sub"
want_err "mkdir in a view (D-96)" EROFS mkdir "$W/by-class/$cls/sub"

# FS-64: mknod for anything but a zone directory is EPERM (a FIFO is a mknod).
want_err "mknod in a place" EPERM mkfifo "$W/bench/ff"
want_err "mknod in a container" EPERM mkfifo "$T1043/ff"

# FS-65, FS-93: a hard link is EMLINK, whatever it points at, in a place and in a view.
want_err "hard link to a property file" EMLINK link "$G/.mass" "$W/bench/ln"
want_err "hard link to an object" EMLINK link "$G" "$W/bench/ln"
want_err "hard link into a view" EMLINK link "$G/.mass" "$W/by-class/$cls/ln"

# The world is the same size, and the gear is where it was.
n1=$(census)
if [ "$n0" = "$n1" ]; then tc_ok "the world holds $n1 objects, as before"; else tc_bad "the world held $n0 entries and now holds $n1"; fi
[ -d "$G" ] && tc_ok "the gear is still on the shelf" || tc_bad "the gear left the shelf"
tc_end
