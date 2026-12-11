# tests/fs/lib.sh -- helpers shared by the filesystem conformance scripts (docs/testing.md 5).
#
# Source it:   D=${0%/*}; [ "$D" = "$0" ] && D=.; . "$D/lib.sh"
# Strict POSIX sh, because /bin/sh on QNX is not bash: no arrays, [[ ]], local, function, echo -e,
# $'..', process substitution or pipefail. Tools: sh ls cat mv cp rm mkdir rmdir ln chmod echo
# printf test grep sed awk sleep kill wc sort head tail. Anything else is done by fsprobe.
#
# Every check prints exactly one line: PASS FS-n, FAIL FS-n <what happened> or SKIP FS-n <reason>.
# SKIP is ours: the check needs something a given run does not have. NOT RUN tonight: nothing in
# tests/fs has run on QNX, so no PASS here is a claim about the target.
#
# Environment (all optional). A check that needs a hook that is not set prints SKIP.
#   WFS_ROOT      the mount point (default /world)
#   FSPROBE       the probe built from tests/fs/fsprobe.c (default: fsprobe on PATH)
#   WFS_RESET     command: reload the warehouse scene (testing.md 12: lib/plant.py reset warehouse)
#   WFS_PLANT     command prefix of lib/plant.py: perturb <object> <dx> <dy>, drop, freeze_frames,
#                 joints
#   WFS_AS_USER   lib/as_user.sh: run as <user> "<command>". Users: alex (mover), sam (mover,
#                 supervisor), ops (operator) as in docs/walkthrough.md 1.3
#   WFS_PROC      command: <stop|start|restart> <process>, for example restart wfs-scene
#   WFS_FAR_PLACE a path of a place beyond the arm's reach (FS-99), if the scene has one
#   WFS_LOG_FAULT command taking on or off: make the audit log unwritable, then writable (FS-123)
#   WFS_NOBIN_RESET command: load a scene that has no bin place (FS-60); the warehouse scene has one
#   WFS_PLANT_REMOVE command: take one object out of the camera's view for good (FS-69), for
#                 example by moving it far away; testing.md 12 has no such helper yet
#   WFS_FS_SMOKE  any value: sleeps do nothing (the host smoke test; results mean nothing)

W=${WFS_ROOT:-/world}
FSPROBE=${FSPROBE:-fsprobe}
LC_ALL=C
export LC_ALL
MODE0=$(cat "$W/.wfs/mode" 2>/dev/null)     # FS-3 needs the mode before anything changes it

# ---- limits. Each is taken from qnx/common/config.h (the test checks that they still match) ---
STALE_LIMIT_S=2           # config.h WFS_STALE_LIMIT_NS x1e-9
MOVE_THRESH_M=0.01        # config.h WFS_MOVE_THRESH_M
VERIFY_TOL_M=0.02         # config.h WFS_VERIFY_TOL_M
NAMETABLE_SAVE_S=10       # config.h WFS_NAMETABLE_SAVE_S
REFEREE_TIMEOUT_MS=100    # config.h WFS_REFEREE_TIMEOUT_MS
PLAN_TIMEOUT_MS=2500      # config.h WFS_PLAN_TIMEOUT_MS
VERIFY_TIMEOUT_MS=1500    # config.h WFS_VERIFY_TIMEOUT_MS
TRACK_LOST_S=5            # config.h WFS_TRACK_LOST_S
CAM_FPS=15                # config.h WFS_CAM_FPS
FRAME_MS=$((1000 / CAM_FPS))
# Numbers from filesystem-spec that are not tunables, so not in config.h.
LISTING_MAX_US=1000       # spec FS-19: a listing of up to 64 entries in under 1 ms
STAT_MAX_US=50            # spec FS-33: stat in under 50 microseconds, median
# Bounds of this harness. One move is about 8 s (walkthrough.md scene 3); the budgets around the arm are
# PLAN_TIMEOUT_MS + VERIFY_TIMEOUT_MS, so a generous bound is used.
MOVE_TIMEOUT_S=60
MOVE_MIN_S=1                                   # a rename that was waiting for the arm takes longer
RELABEL_MAX_MS=$((REFEREE_TIMEOUT_MS * 10))    # relabel: no referee, no motion (FS-56)
READ_MAX_MS=$((REFEREE_TIMEOUT_MS * 5))        # a read during a move must not wait for it (FS-113)
STALE_WAIT_S=$((STALE_LIMIT_S + 1))            # c_stale_refuses: the limit plus a margin
RESTART_WAIT_S=30                              # bound for a process to come back
DROP_AFTER_S=4                                 # the gripper holds the part by then (walkthrough.md 3)
# The warehouse tote orders/1043 (tests/scenes/warehouse.yaml): origin 0.32 0.00, size 0.20 x 0.30 m.
TOTE_X_MIN=0.22; TOTE_X_MAX=0.42; TOTE_Y_MIN=-0.15; TOTE_Y_MAX=0.15

# ---- one line per check -----------------------------------------------------------------------
NPASS=0; NFAIL=0; NSKIP=0
_one_line() { printf '%s\n' "$1" | awk '{ s = s (NR > 1 ? " " : "") $0 } END { print substr(s, 1, 240) }'; }
t_pass() { NPASS=$((NPASS + 1)); echo "PASS FS-$1"; }
t_fail() { NFAIL=$((NFAIL + 1)); _tn=$1; shift; printf 'FAIL FS-%s ' "$_tn"; _one_line "$*"; }
t_skip() { NSKIP=$((NSKIP + 1)); _tn=$1; shift; printf 'SKIP FS-%s ' "$_tn"; _one_line "$*"; }
t_done() { if [ "$NFAIL" -gt 0 ]; then exit 1; fi; exit 0; }

TMP=${TMPDIR:-/tmp}/wfs_fs.$$
mkdir -p "$TMP" || exit 2
BGPIDS=""
cleanup() { for _p in $BGPIDS; do kill -s KILL "$_p" 2>/dev/null; done; rm -rf "$TMP"; }
trap cleanup EXIT
trap 'exit 1' INT TERM HUP

nap() { if [ -z "$WFS_FS_SMOKE" ]; then sleep "$1"; fi; }
have() { command -v "$1" >/dev/null 2>&1; }

# ---- the probe: R holds its one line ----------------------------------------------------------
P() { R=$("$FSPROBE" "$@" 2>&1); }
PU() { _u=$1; shift; R=$("$WFS_AS_USER" "$_u" "$FSPROBE $*" 2>&1); }      # as another user
UC() { _u=$1; shift; R=$("$WFS_AS_USER" "$_u" "$*" 2>&1); }               # any command, as a user
is_ok() { case $R in OK*) return 0 ;; esac; return 1; }
fld() { printf '%s\n' "$R" | awk -v k="$1=" '{ for (i = 2; i <= NF; i++) if (index($i, k) == 1) { print substr($i, length(k) + 1); exit } }'; }
rst() { printf '%s\n' "$R" | awk -v k=" $1=" '{ i = index($0, k); if (i) { print substr($0, i + length(k)); exit } }'; }
st() { P stat "$2"; fld "$1"; }                       # st FIELD PATH
kids() { P readdir "$1"; rst names | awk '{ for (i = 1; i <= NF; i++) if (substr($i, 1, 1) != ".") print $i }'; }
# Does a line match an extended regular expression? m_re 'regex' text
m_re() { printf '%s\n' "$2" | grep -Eq "$1"; }
near() { awk -v a="$1" -v b="$2" -v t="$3" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= t) }'; }   # |a-b| <= t
# Change a mode the way the caller who may: an operator (ops) when users are available.
chm() { if [ -n "$WFS_AS_USER" ]; then PU ops chmod "$1" "$2"; else P chmod "$1" "$2"; fi; is_ok; }
own() { if [ -n "$WFS_AS_USER" ]; then PU ops chown "$1" "$2" "$3"; else P chown "$1" "$2" "$3"; fi; is_ok; }
uid_of() { PU "$1" ids; fld uid; }
gid_of() { PU "$1" ids; fld gid; }
lt() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a < b) }'; }                  # a < b, as numbers

BAD=""
# acc_err ENAME DESC probe-args : records a mismatch in BAD, prints nothing. verdict N prints.
acc_err() { _w=$1; _d=$2; shift 2; P "$@"; [ "$R" = "ERR $_w" ] || BAD="$BAD [$_d: want ERR $_w, got: $R]"; }
acc_errU() { _w=$1; _d=$2; _uu=$3; shift 3; PU "$_uu" "$@"; [ "$R" = "ERR $_w" ] || BAD="$BAD [$_d: want ERR $_w, got: $R]"; }
acc_ok() { _d=$1; shift; P "$@"; is_ok || BAD="$BAD [$_d: want OK, got: $R]"; }
verdict() { if [ -z "$BAD" ]; then t_pass "$1"; else t_fail "$1" "${BAD# }"; fi; BAD=""; }
expect_err() { _en=$1; shift; acc_err "$@"; verdict "$_en"; }      # expect_err N ENAME DESC args

# ---- hooks ------------------------------------------------------------------------------------
need() { eval "_nv=\${$2:-}"; if [ -n "$_nv" ]; then return 0; fi; t_skip "$1" "needs $2 ($3)"; return 1; }
need_wfs() { if have wfs; then return 0; fi; t_skip "$1" "needs the wfs helper (qnx/tools/wfs)"; return 1; }
plant() { $WFS_PLANT "$@"; }
reset_scene() { if [ -z "$WFS_RESET" ]; then return 1; fi; $WFS_RESET >/dev/null 2>&1; nap 2; return 0; }
proc_do() { $WFS_PROC "$@" >/dev/null 2>&1; }
get_mode() { cat "$W/.wfs/mode" 2>/dev/null; }
set_mode() { have wfs || return 1; wfs mode "$1" >/dev/null 2>&1; [ "$(get_mode)" = "$1" ]; }
rearm() { have wfs && wfs clear >/dev/null 2>&1; }
need_act() {                                  # moves need mode act
    need_wfs "$1" || return 1
    if set_mode act; then return 0; fi
    t_skip "$1" "could not set mode act (wfs mode act)"; return 1
}
wait_dir() { _i=0; while [ "$_i" -lt "$2" ]; do [ -d "$1" ] && return 0; nap 1; _i=$((_i + 1)); done; [ -d "$1" ]; }
wait_gone() { _i=0; while [ "$_i" -lt "$2" ]; do [ -d "$1" ] || return 0; nap 1; _i=$((_i + 1)); done; [ ! -d "$1" ]; }
restart_proc() { proc_do restart "$1"; nap 1; wait_dir "$W/.wfs" "$RESTART_WAIT_S"; }

# ---- background commands: a probe whose last line is OK or ERR has finished -------------------
SEQ=0
bg_start() {                                   # bg_start probe-args : sets BGPID and BGOUT
    SEQ=$((SEQ + 1)); BGOUT="$TMP/bg.$SEQ"
    "$FSPROBE" "$@" >"$BGOUT" 2>&1 &
    BGPID=$!; BGPIDS="$BGPIDS $BGPID"
}
bg_has() { awk -v p="$2" '$0 ~ p { f = 1 } END { exit !f }' "$1" 2>/dev/null; }
bg_line() {                                    # bg_line REGEX SECS : wait for a line in BGOUT
    _n=0
    until bg_has "$BGOUT" "$1"; do
        if [ "$_n" -ge "$2" ]; then return 1; fi
        nap 1; _n=$((_n + 1))
    done
}
bg_wait() {                                    # bg_wait SECS : sets R to the final line
    if bg_line '^(OK|ERR) ' "$1"; then
        R=$(awk '/^(OK|ERR) /' "$BGOUT" | tail -n 1); wait "$BGPID" 2>/dev/null; return 0
    fi
    kill -s KILL "$BGPID" 2>/dev/null; R="ERR TIMEOUT"; return 1
}
mv_start() { bg_start rename "$1" "$2"; }
mv_wait() { mv_start "$1" "$2"; bg_wait "$MOVE_TIMEOUT_S"; }     # a rename that cannot hang a run
lock_hold() { bg_start lock "$1" "$2" "$3"; bg_line '^(LOCKED|ERR) ?' 10; }   # PATH ex|sh SECS

# ---- small helpers ----------------------------------------------------------------------------
mode_of() { st mode "$1"; }
now_s() { : > "$TMP/clock"; st mtime "$TMP/clock"; }          # the target's own clock
mass_g() { awk '{ if ($2 == "kg") printf "%d\n", $1 * 1000 + 0.5; else printf "%d\n", $1 }' "$1" 2>/dev/null; }
posefile() { if [ -f "$1/.pose" ]; then echo .pose; else echo .pos; fi; }
obj_xy() { if [ -f "$1/.pos" ]; then awk '{ print $1, $2 }' "$1/.pos"; else awk '{ sub(/^x=/, "", $1); sub(/^y=/, "", $2); print $1, $2 }' "$1/.pose"; fi; }
in_rect() { awk -v x="$1" -v y="$2" -v a="$3" -v b="$4" -v c="$5" -v d="$6" -v t="$7" 'BEGIN { exit !(x >= a - t && x <= b + t && y >= c - t && y <= d + t) }'; }
# The log is 0440 operator:supervisor (spec 6), so read it as ops when users are available.
logcat() { if [ -n "$WFS_AS_USER" ]; then "$WFS_AS_USER" ops "cat $W/.wfs/log" 2>/dev/null; else cat "$W/.wfs/log" 2>/dev/null; fi; }
log_lines() { logcat | wc -l | awk '{ print $1 }'; }
log_new() { logcat | tail -n +$(($1 + 1)); }      # log_new LINES_BEFORE
# Does a new log line match the extended regex? log_has 'regex' "$new"
log_has() { printf '%s\n' "$2" | grep -Eq "$1"; }
joints() { plant joints 2>/dev/null; }
# Same numbers within 0.01 (the unit of c_refuse_no_motion). PLACEHOLDER: assumes plant.py joints
# prints one number per joint, in degrees.
same_joints() { awk -v a="$1" -v b="$2" 'BEGIN { na = split(a, x, /[^0-9.eE+-]+/); nb = split(b, y, /[^0-9.eE+-]+/); if (na != nb) exit 1; for (i = 1; i <= na; i++) { d = x[i] - y[i]; if (d < 0) d = -d; if (d > 0.01) exit 1 } exit 0 }'; }

# ---- streaming reads and locks, used by more than one script ---------------------------------
streaming_ready() { bg_line '^(WAITING|ERR) ?' 10 && bg_has "$BGOUT" '^WAITING'; }
# follow_until FILE CMD...: a blocking read at the end of FILE has to wait, and has to answer after
# CMD has changed the value. FDATA is the answer; FWHY says what went wrong.
follow_until() {
    _ff=$1; shift
    bg_start follow "$_ff"
    if ! streaming_ready; then FWHY="follow did not start: $(tail -n 1 "$BGOUT")"; return 1; fi
    nap 1
    if bg_has "$BGOUT" '^(OK|ERR) '; then FWHY="the read at the end returned at once: $(tail -n 1 "$BGOUT")"; return 1; fi
    "$@"
    if ! bg_wait 10; then FWHY="no answer within 10 s of the change"; return 1; fi
    case $R in OK*) ;; *) FWHY="the blocked read gave: $R"; return 1 ;; esac
    FDATA=$(rst data)
    if [ -z "$FDATA" ]; then FWHY="the answer was empty"; return 1; fi
    return 0
}
# A lock that has been taken: lock_hold put the probe in the background and waited for its
# first line. take_lock PATH ex|sh leaves its pid in LP, or returns 1 and says why in LWHY.
take_lock() {
    lock_hold "$1" "$2" 60; LP=$BGPID
    if bg_has "$BGOUT" '^LOCKED'; then return 0; fi
    LWHY=$(cat "$BGOUT" 2>/dev/null); return 1
}
# Let go by asking the holder to stop (it closes the file), then wait for it.
drop_lock() { kill -s TERM "$LP" 2>/dev/null; BGPID=$LP; bg_wait 5 || :; }

# ---- start of a script: the mount must be there, the scene fresh, the world armed --------------
t_begin() {                                    # t_begin FIRST_ID LAST_ID
    if [ ! -d "$W" ]; then
        _i=$1
        while [ "$_i" -le "$2" ]; do t_fail "$_i" "mount missing: $W is not a directory"; _i=$((_i + 1)); done
        exit 1
    fi
    reset_scene || :
    rearm || :
    set_mode act || :
}
