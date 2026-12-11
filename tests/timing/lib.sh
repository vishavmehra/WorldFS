# tests/timing/lib.sh -- shared by the timing tests TT-5 to TT-8 (docs/testing.md 9, performance.md 9).
# Source it:   D=${0%/*}; [ "$D" = "$0" ] && D=.; . "$D/lib.sh"
#
# These scripts run ON the QNX target (or any machine that mounts wfs-tree) against a live /world.
# Strict POSIX sh, ksh-compatible: no arrays, [[ ]], local, function, echo -e, $'..', process
# substitution or pipefail. Tools: sh cat echo printf test grep sed awk sleep date id uname mkdir
# rm wc head tail; the measuring is done by latprobe (tests/timing/latprobe.c), the file work by
# fsprobe (tests/fs/fsprobe.c).
#
# THE RULES (docs/testing.md 9, 19; performance.md 9.2, 16):
#   * A timing test never passes by assertion. Every number is printed and recorded as measured.
#     The targets of performance.md 1 are printed next to it; a missed target stays visible and
#     does not change the exit status. The exit status says only whether the measurement ran to
#     the end with every sample taken.
#   * A test that cannot run is a failure, not a skip: a missing mount, probe, hook or environment
#     record ends it at once with "<name>: FAIL: <why>" and exit status 1.
#   * Every result carries host CPU, cores given to QEMU, QEMU version, whether hardware
#     virtualisation was on, and the commit (TT-8), and the load (L0 to L3) it was taken under.
#   * A run with fewer samples than docs/testing.md 9 asks for is labelled "short" in its
#     condition column. It is a trial of the script, not a TT result.
#
# Environment:
#   WFS_ROOT        the mount point (default /world)
#   LATPROBE, FSPROBE   the probes for the target (default: on PATH)
#   WFS_RESULTS     where timing.csv, timing_detail.csv, timing_env.txt and raw/ go (default results)
#   WFS_AS_USER     command: run as <user> "<command>". Users: alex, sam, ops (docs/walkthrough.md 1.3)
#   WFS_RESET, WFS_PLANT   as in tests/fs/lib.sh (TT-5 moving phase, TT-7 scene)
#   TT_LOAD         L0, L1, L2 or L3 (performance.md 3): what runs beside the test. You start the
#                   load; the script only records what you say. Required.
#   TT_HOST_CPU, TT_QEMU_CORES, TT_QEMU_VERSION, TT_KVM (0|1), TT_COMMIT   Required (TT-8).
#                   tests/timing/host_env.sh prints them on the host. TT_ENV_FILE names a file of
#                   such lines to source first.
#   TT_CMD          the command line that produced the results, for the comment line (the runner sets it)
#   TT5_SAMPLES (1000), TT6_SAMPLES (100000), TT7_SAMPLES (10000)   sample counts; other values
#                   make a "short" run

W=${WFS_ROOT:-/world}
LATPROBE=${LATPROBE:-latprobe}
FSPROBE=${FSPROBE:-fsprobe}
RES=${WFS_RESULTS:-results}
LC_ALL=C
export LC_ALL
TNAME=timing
TMPD=${TMPDIR:-/tmp}/wfs_tt.$$
STAMP=$(date +%Y%m%d-%H%M%S 2>/dev/null)
R=
SHORT=

# The documented sample counts (docs/testing.md 9) and goals (docs/performance.md 1, P-7 and P-14).
TT5_DOC=1000
TT6_DOC=100000
TT7_DOC=10000
P7_TARGET_US=200
P7_LIMIT_US=2000
P14_TARGET_US=5000
P14_LIMIT_US=10000
P4_TARGET_US=200          # P-4: loop lateness, worst over 10 min under load
P4_LIMIT_US=1000
# The loop's ring, qnx/common/config.h WFS_CTRL_TIMING_RING; tests/py/test_target_scripts.py checks it.
RING_TICKS=65536

# Warehouse scene names (docs/walkthrough.md 1.2).
G=$W/shelf/upper/gear
S=$W/shelf/lower/solvent
T1043=$W/orders/1043
MOVE_THRESH_DEG=0.01      # docs/testing.md 3: joint motion is "more than 0.01 degrees"
MOVE_TIMEOUT_S=60         # bound of this harness: one move is about 8 s (walkthrough.md scene 3)

tt_cleanup() { rm -rf "$TMPD"; }
trap tt_cleanup EXIT
trap 'exit 1' INT TERM HUP

have() { command -v "$1" >/dev/null 2>&1; }
tt_die() {
    echo "$TNAME: FAIL: $1"
    echo "$TNAME: did NOT run to completion; this is a failure, not a skip"
    exit 1
}
tt_need_var() { eval "_v=\${$1:-}"; [ -n "$_v" ] || tt_die "needs $1 ($2); it is not set"; }
tt_need_cmd() { have "$1" || tt_die "needs $1 ($2); it is not on the path"; }

# ---- TT-8: the record that goes with every number ------------------------------------------------
tt_load_env() {
    if [ -n "$TT_ENV_FILE" ]; then
        [ -f "$TT_ENV_FILE" ] || tt_die "TT_ENV_FILE=$TT_ENV_FILE is not a file"
        . "$TT_ENV_FILE"
    fi
}
tt_need_env() {
    tt_load_env
    tt_need_var TT_HOST_CPU "TT-8: the host CPU; run tests/timing/host_env.sh on the host"
    tt_need_var TT_QEMU_CORES "TT-8: cores given to QEMU (-smp)"
    tt_need_var TT_QEMU_VERSION "TT-8: the QEMU version"
    tt_need_var TT_KVM "TT-8: 1 if hardware virtualisation (KVM) was on, else 0"
    tt_need_var TT_COMMIT "TT-8: the commit under test"
    tt_need_var TT_LOAD "performance.md 3: L0 idle, L1 normal, L2 hostile, L3 host stress"
    case $TT_KVM in 0 | 1) ;; *) tt_die "TT_KVM must be 0 or 1, it is '$TT_KVM'" ;; esac
    case $TT_QEMU_CORES in
        '' | *[!0-9]* | 0) tt_die "TT_QEMU_CORES must be a whole number above 0, it is '$TT_QEMU_CORES'" ;;
    esac
    case $TT_LOAD in L0 | L1 | L2 | L3) ;; *) tt_die "TT_LOAD must be L0, L1, L2 or L3, it is '$TT_LOAD'" ;; esac
    printf '%s\n' "$TT_COMMIT" | grep -Eq '^[0-9a-f]{7,40}(-dirty)?$' || tt_die "TT_COMMIT must be a git hash (optionally with -dirty), it is '$TT_COMMIT'"
}
tt_env_line() {
    printf 'host_cpu=%s; qemu_cores=%s; qemu_version=%s; kvm=%s; commit=%s' \
        "$TT_HOST_CPU" "$TT_QEMU_CORES" "$TT_QEMU_VERSION" "$TT_KVM" "$TT_COMMIT"
}

tt_begin() {                # tt_begin NAME
    TNAME=$1
    mkdir -p "$TMPD" || tt_die "cannot make $TMPD"
    tt_need_env
    [ -d "$W" ] || tt_die "$W is not a directory: wfs-tree is not mounted, so there is nothing to measure (these tests run against a live /world on QNX)"
    [ -d "$W/.wfs" ] || tt_die "$W/.wfs is missing: $W is not a WorldFS mount"
    tt_need_cmd "$LATPROBE" "build tests/timing/latprobe.c for the target"
    tt_need_cmd "$FSPROBE" "build tests/fs/fsprobe.c for the target"
    mkdir -p "$RES/raw" || tt_die "cannot make $RES/raw"
    echo "$TNAME: mount $W, load $TT_LOAD, results in $RES"
}

# ---- the probe and its one-line answers ----------------------------------------------------------
fld() { printf '%s\n' "$R" | awk -v k="$1=" '{ for (i = 2; i <= NF; i++) if (index($i, k) == 1) { print substr($i, length(k) + 1); exit } }'; }
is_ok() { case $R in OK*) return 0 ;; esac; return 1; }
PF() { R=$("$FSPROBE" "$@" 2>&1); }
PFU() { _u=$1; shift; R=$("$WFS_AS_USER" "$_u" "$FSPROBE $*" 2>&1); }
nap() { sleep "$1"; }
get_mode() { cat "$W/.wfs/mode" 2>/dev/null; }
set_act() {
    tt_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
    wfs mode act >/dev/null 2>&1
    [ "$(get_mode)" = act ] || tt_die "could not set mode act (wfs mode act); mode reads '$(get_mode)'"
}
reset_scene() {
    tt_need_var WFS_RESET "reload the warehouse scene"
    $WFS_RESET >/dev/null 2>&1 || tt_die "WFS_RESET failed: $WFS_RESET"
    sleep 2
}
lt() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a < b) }'; }

# tt_samples VAR DOC : the sample count to use. SHORT is set if it is not the documented one.
tt_samples() {
    eval "_n=\${$1:-$2}"
    case $_n in '' | *[!0-9]* | 0) tt_die "$1 must be a whole number above 0, it is '$_n'" ;; esac
    NSAMP=$_n
    SHORT=
    if [ "$_n" != "$2" ]; then
        SHORT=" (short run: $_n of $2 samples; a trial, not a TT result)"
        echo "$TNAME: NOTE: $1=$_n, docs/testing.md 9 asks for $2; this run is labelled short"
    fi
}

# ---- results -------------------------------------------------------------------------------------
# timing.csv has the columns of docs/testing.md 18b. A results directory belongs to one environment:
# a second environment appended to the same file would hide which row came from where.
tt_csv_open() {
    _f=$RES/timing.csv
    _env=$(tt_env_line)
    if [ ! -s "$_f" ]; then
        {
            echo "# command: ${TT_CMD:-$0}"
            echo "# commit: $TT_COMMIT"
            echo "# env: $_env"
            echo "measure,condition,samples,median_us,p999_us,max_us,overruns,host_cpu,qemu_cores,kvm,commit"
        } > "$_f" || tt_die "cannot write $_f"
    else
        grep -qxF "# env: $_env" "$_f" || tt_die "$_f holds rows from another environment (its '# env:' line differs); use a fresh WFS_RESULTS so no row is mislabelled"
    fi
    _d=$RES/timing_detail.csv
    if [ ! -s "$_d" ]; then
        {
            echo "# command: ${TT_CMD:-$0}"
            echo "# commit: $TT_COMMIT"
            echo "# env: $_env"
            echo "measure,condition,samples,min_us,median_us,p99_us,p999_us,max_us,clock_ns,extra,stamp"
        } > "$_d" || tt_die "cannot write $_d"
    fi
}
csvq() { printf '"%s"' "$(printf '%s' "$1" | tr '"' "'")"; }

# tt_record MEASURE CONDITION OVERRUNS EXTRA : R holds latprobe's "OK samples=... " line.
tt_record() {
    is_ok || tt_die "the probe gave no statistics for $1: $R"
    tt_csv_open
    _s=$(fld samples); _min=$(fld min_us); _med=$(fld median_us); _p99=$(fld p99_us)
    _p999=$(fld p999_us); _max=$(fld max_us); _clk=$(fld clock_ns)
    [ -n "$_s" ] && [ -n "$_med" ] && [ -n "$_max" ] || tt_die "cannot read the statistics of: $R"
    _cond="$2$SHORT"
    printf '%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' "$1" "$(csvq "$_cond")" "$_s" "$_med" "$_p999" "$_max" "$3" \
        "$(csvq "$TT_HOST_CPU")" "$TT_QEMU_CORES" "$TT_KVM" "$TT_COMMIT" >> "$RES/timing.csv"
    printf '%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' "$1" "$(csvq "$_cond")" "$_s" "$_min" "$_med" "$_p99" "$_p999" "$_max" \
        "$_clk" "$(csvq "$4")" "$STAMP" >> "$RES/timing_detail.csv"
    echo "$TNAME: $_cond: samples $_s, min $_min, median $_med, p99 $_p99, p99.9 $_p999, max $_max (microseconds; clock read costs $_clk ns)"
}

# tt_goal LABEL VALUE_US TARGET_US LIMIT_US : print a measured value next to its goal. Information
# only; it never changes the exit status (docs/testing.md 9: "The targets are goals").
tt_goal() {
    awk -v l="$1" -v v="$2" -v t="$3" -v m="$4" 'BEGIN {
        printf "  goal %s: %s us against target under %s us (%s) and limit %s us (%s)\n", l, v, t,
            (v < t ? "met" : "MISSED"), m, (v < m ? "met" : "MISSED") }'
}

# ---- the plant, for the tests that need an arm in motion ----------------------------------------
plant() { $WFS_PLANT "$@"; }
# The numbers of one line of the plant's joint positions, in degrees.
# VERIFY: the plant helper's "joints" command prints one number per joint in degrees (the same
# assumption as tests/contracts/target/lib.sh); the lists are compared as numbers, so a change of
# format gives "bad" and the sample is not counted as moving.
joints() { plant joints 2>/dev/null; }
max_delta() {
    awk -v a="$1" -v b="$2" 'BEGIN {
        na = split(a, x, /[^0-9.eE+-]+/); nb = split(b, y, /[^0-9.eE+-]+/)
        if (na != nb || na < 1 || x[1] == "") { print "bad"; exit }
        m = 0
        for (i = 1; i <= na; i++) { d = x[i] - y[i]; if (d < 0) d = -d; if (d > m) m = d }
        print m }'
}
# wait_line FILE SECS : true once FILE holds a line starting OK or ERR (a probe that has finished).
wait_line() {
    _n=0
    while [ "$_n" -lt "$2" ]; do
        if awk '/^(OK|ERR) / { f = 1 } END { exit !f }' "$1" 2>/dev/null; then return 0; fi
        sleep 1; _n=$((_n + 1))
    done
    return 1
}
