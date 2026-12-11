# tests/contracts/target/lib.sh -- shared by the target halves of the protected contract tests
# (docs/testing.md 3). Source it:   D=${0%/*}; [ "$D" = "$0" ] && D=.; . "$D/lib.sh"
#
# These scripts are the target half of a contract. They run ON the QNX target (or any machine
# that mounts wfs-tree) against a live /world. Strict POSIX sh, ksh-compatible: no arrays, [[ ]],
# local, function, echo -e, $'..', process substitution or pipefail. Tools: sh cat echo printf
# test grep sed awk sleep kill wc head tail. Everything else goes through fsprobe
# (tests/fs/fsprobe.c).
#
# THE RULE: A CONTRACT THAT CANNOT RUN IS A FAILURE. These scripts never print SKIP and never
# exit 0 without having checked something. A missing mount, probe or hook ends the script at
# once with a line "<name>: FAIL: <why>" and exit status 1. tests/py/test_target_scripts.py runs
# every script on a machine with no /world and requires exactly that.
#
# Environment (the same hooks as tests/fs/lib.sh; a hook a contract needs but cannot find is a FAIL):
#   WFS_ROOT      the mount point (default /world)
#   FSPROBE       the probe built from tests/fs/fsprobe.c (default: fsprobe on PATH)
#   WFS_RESET     command: reload the warehouse scene
#   WFS_PLANT     command prefix of the plant helper: joints, drop, freeze_frames, truth
#   WFS_AS_USER   command: run as <user> "<command>". Users: alex, sam, ops (docs/walkthrough.md 1.3)
#   WFS_PROC      command: <stop|start|restart> <process>
#   WFS_SMOKE     any value: sleeps do nothing (a host trial of the script; results mean nothing)

W=${WFS_ROOT:-/world}
FSPROBE=${FSPROBE:-fsprobe}
LC_ALL=C
export LC_ALL
CNAME=contract
NPASS=0
NFAIL=0
R=
TMPD=${TMPDIR:-/tmp}/wfs_ct.$$

# Warehouse scene names (docs/walkthrough.md 1.2, tests/scenes/warehouse.yaml).
G=$W/shelf/upper/gear
M=$W/shelf/lower/motor
S=$W/shelf/lower/solvent
T1042=$W/orders/1042
T1043=$W/orders/1043
# Limits from qnx/common/config.h (the same values tests/fs/lib.sh uses).
STALE_LIMIT_S=2           # WFS_STALE_LIMIT_NS
MOVE_THRESH_DEG=0.01      # docs/testing.md 3: c_refuse_no_motion, "under 0.01 degrees"
MOVE_TIMEOUT_S=60         # bound of this harness: one move is about 8 s (walkthrough.md scene 3)
DROP_AFTER_S=4            # the gripper holds the part by then (walkthrough.md scene 3)

tc_cleanup() { rm -rf "$TMPD"; }
trap tc_cleanup EXIT
trap 'exit 1' INT TERM HUP

nap() { if [ -z "$WFS_SMOKE" ]; then sleep "$1"; fi; }
have() { command -v "$1" >/dev/null 2>&1; }

tc_die() {                 # tc_die WHY : nothing could be checked
    echo "$CNAME: FAIL: $1"
    echo "$CNAME: ${TC_KIND:-target half} did NOT run to completion; this is a failure, not a skip"
    exit 1
}
tc_need_var() { eval "_v=\${$1:-}"; [ -n "$_v" ] || tc_die "needs $1 ($2); the hook is not set"; }
tc_need_cmd() { have "$1" || tc_die "needs $1 ($2); it is not on the path"; }

tc_begin() {               # tc_begin NAME
    CNAME=$1
    mkdir -p "$TMPD" || tc_die "cannot make $TMPD"
    [ -d "$W" ] || tc_die "$W is not a directory: wfs-tree is not mounted, so there is nothing to test (this contract runs against a live /world on QNX)"
    [ -d "$W/.wfs" ] || tc_die "$W/.wfs is missing: $W is not a WorldFS mount"
    tc_need_cmd "$FSPROBE" "build tests/fs/fsprobe.c for the target"
    echo "$CNAME: ${TC_KIND:-target half}, mount $W"
}
tc_ok() { NPASS=$((NPASS + 1)); echo "  ok   $1"; }
tc_bad() { NFAIL=$((NFAIL + 1)); echo "  FAIL $1"; }
tc_end() {
    echo "$CNAME: ${TC_KIND:-target half}: $NPASS passed, $NFAIL failed"
    if [ "$NPASS" -eq 0 ]; then echo "$CNAME: FAIL: no check ran"; exit 1; fi
    [ "$NFAIL" -eq 0 ]
    exit $?
}

# ---- the probe: R holds its one line ("OK key=value ..." or "ERR ENAME") -------------------------
P() { R=$("$FSPROBE" "$@" 2>&1); }
PU() { _u=$1; shift; R=$("$WFS_AS_USER" "$_u" "$FSPROBE $*" 2>&1); }
is_ok() { case $R in OK*) return 0 ;; esac; return 1; }
fld() { printf '%s\n' "$R" | awk -v k="$1=" '{ for (i = 2; i <= NF; i++) if (index($i, k) == 1) { print substr($i, length(k) + 1); exit } }'; }
rst() { printf '%s\n' "$R" | awk -v k=" $1=" '{ i = index($0, k); if (i) { print substr($0, i + length(k)); exit } }'; }
kids() { P readdir "$1"; rst names | awk '{ for (i = 1; i <= NF; i++) if (substr($i, 1, 1) != ".") print $i }'; }
m_re() { printf '%s\n' "$2" | grep -Eq "$1"; }

# want_err DESC ENAME probe-args... : the probe must fail with exactly that errno name.
want_err() {
    _d=$1; _e=$2; shift 2
    P "$@"
    if [ "$R" = "ERR $_e" ]; then tc_ok "$_d: ERR $_e"; else tc_bad "$_d: want ERR $_e, got: $R"; fi
}
want_err_u() {             # want_err_u USER DESC ENAME probe-args...
    _w=$1; _d=$2; _e=$3; shift 3
    PU "$_w" "$@"
    if [ "$R" = "ERR $_e" ]; then tc_ok "$_d: ERR $_e"; else tc_bad "$_d: want ERR $_e, got: $R"; fi
}
want_ok() {
    _d=$1; shift
    P "$@"
    if is_ok; then tc_ok "$_d"; else tc_bad "$_d: want OK, got: $R"; fi
}

# ---- hooks a contract may need -------------------------------------------------------------
plant() { $WFS_PLANT "$@"; }
reset_scene() {
    tc_need_var WFS_RESET "reload the warehouse scene"
    $WFS_RESET >/dev/null 2>&1 || tc_die "WFS_RESET failed: $WFS_RESET"
    nap 2
}
get_mode() { cat "$W/.wfs/mode" 2>/dev/null; }
set_act() {
    tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
    wfs mode act >/dev/null 2>&1
    [ "$(get_mode)" = act ] || tc_die "could not set mode act (wfs mode act); mode reads '$(get_mode)'"
}
# Put the world back: reload the scene (it starts the frames again), clear a stop as the operator,
# arm. The scene comes first because a write of 0 to estop is refused while the frames are stale.
restore_world() {
    reset_scene
    if [ -n "$WFS_AS_USER" ]; then PU ops write "$W/.wfs/estop" "'0\n'" trunc; else P write "$W/.wfs/estop" '0\n' trunc; fi
    if have wfs; then
        if [ -n "$WFS_AS_USER" ]; then "$WFS_AS_USER" ops "wfs clear" >/dev/null 2>&1; else wfs clear >/dev/null 2>&1; fi
    fi
    set_act
}
# The numbers of one line of the plant's joint positions, one per joint, in degrees.
# VERIFY: the plant helper's "joints" command prints one number per joint in degrees; the line
# is compared as a list of numbers, so a change of format fails the check instead of passing it.
joints() { plant joints 2>/dev/null; }
# max_delta A B : the largest absolute difference between two lists of numbers, or "bad" if the
# lists have different lengths or hold no number.
max_delta() {
    awk -v a="$1" -v b="$2" 'BEGIN {
        na = split(a, x, /[^0-9.eE+-]+/); nb = split(b, y, /[^0-9.eE+-]+/)
        if (na != nb || na < 1 || x[1] == "") { print "bad"; exit }
        m = 0
        for (i = 1; i <= na; i++) { d = x[i] - y[i]; if (d < 0) d = -d; if (d > m) m = d }
        print m }'
}
lt() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a < b) }'; }

# ---- a move in the background: a probe whose last line is OK or ERR has finished ----------------
BGPID=
BGOUT=
SEQ=0
bg_rename() {              # bg_rename SRC DST : starts the move, sets BGPID and BGOUT
    SEQ=$((SEQ + 1)); BGOUT="$TMPD/bg.$SEQ"
    "$FSPROBE" rename "$1" "$2" >"$BGOUT" 2>&1 &
    BGPID=$!
}
bg_wait() {                # bg_wait SECS : R = the final line, or ERR TIMEOUT after SECS
    _n=0
    while [ "$_n" -lt "$1" ]; do
        if awk '/^(OK|ERR) / { f = 1 } END { exit !f }' "$BGOUT" 2>/dev/null; then
            R=$(awk '/^(OK|ERR) / { l = $0 } END { print l }' "$BGOUT")
            wait "$BGPID" 2>/dev/null
            return 0
        fi
        nap 1; _n=$((_n + 1))
    done
    kill -s KILL "$BGPID" 2>/dev/null
    R="ERR TIMEOUT"
    return 1
}
mv_wait() { bg_rename "$1" "$2"; bg_wait "$MOVE_TIMEOUT_S"; }
bg_rename_u() {            # bg_rename_u USER SRC DST : the same move, as another user
    SEQ=$((SEQ + 1)); BGOUT="$TMPD/bg.$SEQ"
    "$WFS_AS_USER" "$1" "$FSPROBE rename $2 $3" >"$BGOUT" 2>&1 &
    BGPID=$!
}
