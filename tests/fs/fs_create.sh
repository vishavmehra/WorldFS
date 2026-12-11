#!/bin/sh
# fs_create.sh -- FS-59 to FS-66 of docs/filesystem-spec.md: discard is a move to the bin, and
# matter cannot be created or copied.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# D-96 (docs/decisions.md on lane L10): inside a view every change is EROFS; the spec text of
# FS-62 and FS-63 still says EPERM there. These checks follow D-96 for the view cases.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 59 66

G=$W/shelf/upper/gear
B=$W/shelf/upper/bracket
T1043=$W/orders/1043
isnum() { m_re '^[0-9]+$' "$1"; }
cls=$(cat "$G/.class" 2>/dev/null)

# FS-59: unlink on an object is a move to /world/bin, with the checks and the blocking of a move:
# the bracket goes, the bin has it, the call took a move's time; the over-payload motor is refused
# with the errno a move gives (EFBIG) and stays where it is. (The note under FS-62 says only an
# empty object is discarded; the bracket holds nothing.)
if need_act 59; then
    P unlink "$B"; r=$R; d=$(fld dur_ms)
    [ ! -d "$B" ] || BAD="$BAD [the bracket is still on the shelf]"
    [ -d "$W/bin/bracket" ] || BAD="$BAD [the bracket is not in the bin]"
    m_re '^OK ' "$r" || BAD="$BAD [unlink gave: $r]"
    isnum "$d" && [ "$d" -ge $((MOVE_MIN_S * 1000)) ] || BAD="$BAD [unlink returned after '$d' ms, a move takes at least $MOVE_MIN_S s]"
    if [ -d "$W/bin/bracket" ]; then mv_wait "$W/bin/bracket" "$B"; fi
    acc_err EFBIG "unlink of the motor (over payload)" unlink "$W/shelf/lower/motor"
    [ -d "$W/shelf/lower/motor" ] || BAD="$BAD [the refused motor left the shelf]"
    # the helper's discard (D-116): "wfs rm" with no argument prints how it is used and exits 3
    u=$(wfs rm 2>&1); ur=$?
    [ "$ur" -eq 3 ] || BAD="$BAD [wfs rm with no argument exited $ur, want 3]"
    m_re '^usage: wfs rm <object>' "$u" || BAD="$BAD [wfs rm with no argument printed: $u]"
    verdict 59
fi

# FS-60: with no bin place, unlink is EROFS. The warehouse scene has a bin, so this needs a scene
# without one. NEEDS: WFS_NOBIN_RESET (a command that loads such a scene); the object tried is the
# first one on the bench.
if need 60 WFS_NOBIN_RESET "load a scene that has no bin"; then
    $WFS_NOBIN_RESET >/dev/null 2>&1; nap 2
    set_mode act || :
    obj=""
    for c in $(kids "$W/bench"); do
        if [ -f "$W/bench/$c/.mass" ]; then obj=$c; break; fi
    done
    if [ -d "$W/bin" ]; then t_skip 60 "the scene loaded by WFS_NOBIN_RESET still has a bin"
    elif [ -z "$obj" ]; then t_skip 60 "the scene loaded by WFS_NOBIN_RESET has no object on the bench to discard"
    else
        P unlink "$W/bench/$obj"
        if [ "$R" = "ERR EROFS" ]; then t_pass 60; else t_fail 60 "unlink of $obj with no bin gave: $R"; fi
    fi
    reset_scene || :
    set_mode act || :
fi

# FS-61: unlink on a user symbolic link removes the link and nothing else. The link goes in the
# zone bench/left, to the gear.
P symlink "$G" "$W/bench/left/lk"
if is_ok; then
    P unlink "$W/bench/left/lk"; is_ok || BAD="$BAD [unlink of the link: $R]"
    P stat "$W/bench/left/lk" nofollow; [ "$R" = "ERR ENOENT" ] || BAD="$BAD [the link is still there: $R]"
    [ -d "$G" ] || BAD="$BAD [the gear went with its link]"
else BAD="$BAD [symlink: $R]"; fi
verdict 61

# FS-62: unlink on a property file or a control file is EPERM. A view entry is EROFS (D-96; the
# text of FS-62 says EPERM, FS-89 and 8.1 say EROFS for views).
acc_err EPERM "a property file" unlink "$G/.mass"
acc_err EPERM "a control file" unlink "$W/.wfs/status"
acc_err EROFS "a view entry" unlink "$W/by-class/$cls/gear"
# "wfs rm" on a property file fails too (it turns the path away before it asks the tree), and the
# file stays. NEEDS: the wfs helper, for this part only.
if have wfs; then
    wfs rm "$G/.mass" >/dev/null 2>&1 && BAD="$BAD [wfs rm of a property file exited 0]"
else
    echo "  SKIP FS-62 wfs part: wfs not on PATH"      # indented: a note, not a second result line
fi
[ -n "$cls" ] || BAD="$BAD [gear has no .class to name its view]"
[ -f "$G/.mass" ] || BAD="$BAD [the .mass file went]"
verdict 62

# FS-63: open with O_CREAT on a name that does not exist is EPERM, in a place, in a container, in
# an object and at the top; in a view it is EROFS (D-96). cp makes the same refusal, and a
# whole object cannot be copied into a tote (walkthrough.md scene 5).
n0=$(log_lines)
acc_err EPERM "in a place" open "$W/bench/newfile" wronly creat
acc_err EPERM "in a container" open "$T1043/newfile" wronly creat
acc_err EPERM "in an object" open "$G/newprop" wronly creat
acc_err EPERM "at the top" open "$W/newfile" wronly creat
acc_err EROFS "in a view" open "$W/by-class/$cls/newfile" wronly creat
: > "$TMP/seed"
if cp "$TMP/seed" "$W/bench/cpfile" >/dev/null 2>&1; then BAD="$BAD [cp into the bench succeeded]"; fi
if cp -r "$B" "$T1043/" >/dev/null 2>&1; then BAD="$BAD [cp -r of the bracket into the tote succeeded]"; fi
[ -e "$W/bench/cpfile" ] && BAD="$BAD [bench/cpfile exists]"
[ -e "$T1043/bracket" ] && BAD="$BAD [orders/1043/bracket exists]"
verdict 63

# FS-64: mknod for anything but a zone directory is EPERM. A FIFO is a mknod; a zone is a mkdir
# (FS-24).
acc_err EPERM "a FIFO in a place" mkfifo "$W/bench/ff"
acc_err EPERM "a FIFO in a container" mkfifo "$T1043/ff"
verdict 64

# FS-65: a hard link is EMLINK, to a property file, to an object, and inside a view (D-96 keeps
# EMLINK for link everywhere).
acc_err EMLINK "to a property file" link "$G/.mass" "$W/bench/ln"
acc_err EMLINK "to an object" link "$G" "$W/bench/ln"
acc_err EMLINK "into a view" link "$G/.mass" "$W/by-class/$cls/ln"
verdict 65

# FS-66: the refusals of FS-63 to FS-65 are in the audit log: a line for each, showing "refused",
# the path and the errno name (content.md 7.2; the spec's FS-121 line differs, see the report).
# The log is read as ops when WFS_AS_USER is set (0440 operator).
nap 1
n1=$(log_lines)
if [ "$n1" = 0 ] && [ -z "$WFS_AS_USER" ] && [ ! -r "$W/.wfs/log" ]; then
    t_skip 66 "cannot read .wfs/log (it is 0440 operator:supervisor); set WFS_AS_USER"
else
    new=$(log_new "$n0")
    log_has 'refused +[A-Za-z]+ +bench/newfile( .*)? EPERM *$' "$new" || BAD="$BAD [no refused/EPERM line for bench/newfile]"
    log_has 'refused +[A-Za-z]+ +orders/1043/newfile( .*)? EPERM *$' "$new" || BAD="$BAD [no refused/EPERM line for orders/1043/newfile]"
    log_has 'refused +[A-Za-z]+ +bench/ff( .*)? EPERM *$' "$new" || BAD="$BAD [no refused/EPERM line for bench/ff]"
    log_has 'refused +[A-Za-z]+ .*bench/ln( .*)? EMLINK *$' "$new" || BAD="$BAD [no refused/EMLINK line for bench/ln]"
    verdict 66
fi

t_done
