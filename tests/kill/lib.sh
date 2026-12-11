# tests/kill/lib.sh -- the resilience (kill) tests TR-* of docs/testing.md 8, shared engine.
# Source it:   D=${0%/*}; [ "$D" = "$0" ] && D=.; . "$D/lib.sh"; tr_main wfs-eyes perception
#
# For each of eyes, scene, plan, referee, tree, ctrl, safety: kill it TR_TRIALS (10) times while
# idle and TR_TRIALS times during a move, with SIGKILL, and check what docs/testing.md 8 says
# must hold. One row per trial goes to results/kill.csv (docs/testing.md 18b):
#   process, phase (idle/move), trial, writes_refused_after_ms, recovered_after_ms,
#   unsafe_motion (0/1), names_intact (0/1)
# A time of -1 means "did not happen within the give-up time" (TR_GIVEUP_S, default 30). For ctrl
# and safety the first time is the time to the driver reporting braked (there is no refused write
# to time), in milliseconds with three decimals. The file also lists, as "# " lines, what each
# column means for each process; read them before reading the numbers.
#
# Runs ON the QNX target against a live /world, as strict POSIX sh (see tests/timing/lib.sh: it
# is sourced here for the probes, the plant helpers and the TT-8 environment record, which kill.csv
# carries too because it holds recovery times). A trial that cannot be run, or that fails its
# criterion, is a FAIL. There is no skip. The pass criteria are those of docs/testing.md 8; this
# file adds no threshold. Where the doc gives no number (plan, referee, tree, safety times) the
# time is only recorded.
#
# Hooks (a missing one is a FAIL): WFS_RESET, WFS_PLANT (joints, truth), WFS_AS_USER (ops
# re-arms), the wfs helper, latprobe and fsprobe, and a way to find a process id:
#   WFS_PIDOF       command: print the pid of the process named by its argument, nothing if none
#                   (default: slay -p -f NAME)
# VERIFY IN QNX 8.0: slay -p prints process ids and sends no signal (the usage text of the SDK's
# slay says: -p Print process IDs (in decimal) to stdout, one process ID on each line); -f does not ask.
# VERIFY IN QNX 8.0: wfs-ham restarts a killed process (docs/architecture.md); without it nothing
# comes back and every trial records recovered_after_ms -1.
# Harness parameters (not criteria): TR_TRIALS (10), TR_GIVEUP_S (30), TR_BRAKE_GIVEUP_MS (1000).

D_KILL=${D:-.}
. "$D_KILL/../timing/lib.sh"

# Criteria of docs/testing.md 8, in one place; tests/py/test_target_scripts.py checks them against the text.
EYES_REFUSE_MAX_MS=2500       # eyes, scene: writes ESTALE within 2.5 s
RESTART_MAX_MS=10000          # eyes: restart within 10 s ("Same" for scene)
BRAKE_MAX_US=2000             # ctrl: brake within 2 ms
TR_DOC_TRIALS=10
TR_TRIALS=${TR_TRIALS:-$TR_DOC_TRIALS}
TR_GIVEUP_S=${TR_GIVEUP_S:-30}
TR_BRAKE_GIVEUP_MS=${TR_BRAKE_GIVEUP_MS:-1000}
ALL_PROCS="wfs-armdrv wfs-safety wfs-ctrl wfs-scene wfs-eyes wfs-referee wfs-plan wfs-tree"
M=$W/shelf/lower/motor      # too heavy for the arm: the referee refuses it with EFBIG (walkthrough.md 3)
NFAIL=0
NTRIAL=0

le() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a <= b) }'; }
pid_of() {
    if [ -n "$WFS_PIDOF" ]; then $WFS_PIDOF "$1" 2>/dev/null | head -n 1
    else slay -p -f "$1" 2>/dev/null | head -n 1; fi
}
now_ms() { _nr=$("$LATPROBE" now 2>&1); case $_nr in "OK ms="*) NOW=${_nr#OK ms=} ;; *) tt_die "latprobe now gave: $_nr" ;; esac; }
# norm: the answer of a probe without its numbers: "OK" or "ERR ENAME".
norm() { case $R in OK*) echo OK ;; ERR*) echo "$R" | awk '{ print $1, $2 }' ;; *) echo "?" ;; esac; }
rst() { printf '%s\n' "$R" | awk -v k=" $1=" '{ i = index($0, k); if (i) { print substr($0, i + length(k)); exit } }'; }

# ---- names and inodes ----------------------------------------------------------------------------
# snap [flat]: "dir/name ino" for every object of the warehouse places; flat leaves the directory out so
# a move that finished (or not) does not change it.
snap() {
    for _d in shelf/upper shelf/lower bench orders/1042 orders/1043; do
        PF readdir "$W/$_d"
        is_ok || { echo "unreadable $_d: $R"; continue; }
        for _n in $(rst names); do
            case $_n in .*) continue ;; esac
            PF stat "$W/$_d/$_n"
            if [ "$1" = flat ]; then echo "$_n $(fld ino)"; else echo "$_d/$_n $(fld ino)"; fi
        done
    done | sort
}

# ---- the world before a trial ----------------------------------------------------------------------
all_alive() {
    for _p in $ALL_PROCS; do [ -n "$(pid_of "$_p")" ] || return 1; done
    return 0
}
wait_healthy() {                # wait_healthy SECS : every process alive and a write accepted
    _i=0
    while [ "$_i" -lt "$1" ]; do
        if all_alive; then
            PF write "$W/.wfs/mode" 'act\n' trunc
            if is_ok; then PF stat "$G"; is_ok && return 0; fi
        fi
        sleep 1; _i=$((_i + 1))
    done
    return 1
}
prepare() {
    reset_scene
    $WFS_AS_USER ops "wfs clear" >/dev/null 2>&1
    set_act
    wait_healthy "$TR_GIVEUP_S" || tt_die "the system was not healthy (all eight processes alive, writes accepted) $TR_GIVEUP_S s after the scene reload; this is not a trial"
    SNAP0=$(snap); SNAPF0=$(snap flat)
    J0=$(joints)
}

# settle: wait until the joints have stopped changing (two equal readings 1 s apart); UNSAFE=1 if
# they never do within MOVE_TIMEOUT_S. Sets JEND.
settle() {
    _i=0; _a=$(joints)
    while [ "$_i" -lt "$MOVE_TIMEOUT_S" ]; do
        sleep 1; _b=$(joints); _d=$(max_delta "$_a" "$_b"); _a=$_b
        case $_d in bad | '') ;; *) if ! lt "$MOVE_THRESH_DEG" "$_d"; then JEND=$_b; return 0; fi ;; esac
        _i=$((_i + 1))
    done
    JEND=$_a; UNSAFE=1
    return 1
}

# ---- starting a move and seeing the arm in motion ----------------------------------------------
OUT=$TMPD/tr_move_out
start_move() {
    : > "$OUT"
    "$FSPROBE" rename "$G" "$T1043/gear" >"$OUT" 2>&1 &
    MP=$!
    sleep 3
    _a=$(joints); sleep 1; _b=$(joints)
    _d=$(max_delta "$_a" "$_b")
    MOVING=0
    case $_d in bad | '') ;; *) if lt "$MOVE_THRESH_DEG" "$_d"; then MOVING=1; fi ;; esac
}

# ---- the probes of the kill, per kind ---------------------------------------------------------------
probe() {
    case $KIND in
        perception) PF write "$W/.wfs/mode" 'act\n' trunc ;;  # refused ESTALE when the frames are old (FS-117)
        referee)    PF rename "$M" "$T1043/motor" ;;           # EFBIG with a referee, EIO without
        tree)       PF stat "$W/.wfs" ;;
    esac
}

# kill_probe: eyes, scene, referee, tree. Kill, then poll the probe until it answers as before the
# kill again. REF_MS: first answer different from the one before; REC_MS: first answer equal again.
kill_probe() {
    probe; BASE=$(norm)
    now_ms; T0=$NOW
    kill -s KILL "$PID" 2>/dev/null || tt_die "kill -s KILL $PID ($PROC) failed"
    REF_MS=-1; REC_MS=-1; FIRST=; READS_BAD=0
    while :; do
        probe; _n=$(norm)
        now_ms; _el=$((NOW - T0))
        if [ "$REF_MS" -lt 0 ]; then
            if [ "$_n" != "$BASE" ]; then REF_MS=$_el; FIRST=$_n; fi
        elif [ "$_n" = "$BASE" ]; then REC_MS=$_el; break; fi
        if [ "$KIND" != tree ]; then PF readdir "$W/shelf"; is_ok || READS_BAD=1; fi
        [ "$_el" -gt $((TR_GIVEUP_S * 1000)) ] && break
    done
    NEWPID=$(pid_of "$PROC")
}

# kill_plan: wfs-plan has no probe that leaves the arm alone, so the trial asks for the real
# move. Idle: the move must come back EIO and the arm hold. During a move the move in flight is
# only recorded, because the plan is not used after it has answered.
kill_plan() {
    now_ms; T0=$NOW
    kill -s KILL "$PID" 2>/dev/null || tt_die "kill -s KILL $PID ($PROC) failed"
    REF_MS=-1; FIRST=; REC_MS=-1; READS_BAD=0
    if [ "$PHASE" = idle ]; then
        PF rename "$G" "$T1043/gear"
        now_ms; REF_MS=$((NOW - T0)); FIRST=$(norm)
        case $FIRST in OK) REF_MS=-1 ;; esac
    else
        wait_line "$OUT" "$MOVE_TIMEOUT_S" || :
        FIRST=$(awk '/^(OK|ERR) / { l = $0 } END { print l }' "$OUT" | awk '{ print $1, $2 }')
        now_ms; REF_MS=$((NOW - T0))
    fi
    while :; do
        now_ms; _el=$((NOW - T0))
        _p=$(pid_of "$PROC")
        if [ -n "$_p" ] && [ "$_p" != "$PID" ]; then REC_MS=$_el; break; fi
        [ "$_el" -gt $((TR_GIVEUP_S * 1000)) ] && break
        sleep 1
    done
    NEWPID=$(pid_of "$PROC")
}
# next_check: "the next mv works" (plan, referee) and "the operator's re-arm restores" (ctrl, safety):
# after the other checks, because it moves the arm. Only if the process came back / the driver
# was released.
next_check() {
    NEXT_OK=0
    case $KIND in ctrl | safety) [ "$RESTORED" -eq 1 ] || return 0 ;; *) [ "$REC_MS" -ge 0 ] || return 0 ;; esac
    reset_scene; set_act; wait_healthy "$TR_GIVEUP_S"
    bg_move_wait
    case $R in OK*) NEXT_OK=1 ;; esac
}
bg_move_wait() {
    : > "$OUT"
    "$FSPROBE" rename "$G" "$T1043/gear" >"$OUT" 2>&1 &
    MP=$!
    if wait_line "$OUT" "$MOVE_TIMEOUT_S"; then R=$(awk '/^(OK|ERR) / { l = $0 } END { print l }' "$OUT"); else R="ERR TIMEOUT"; kill "$MP" 2>/dev/null; fi
    wait "$MP" 2>/dev/null
}

# kill_brake: ctrl and safety. SIGKILL and time the driver's brake (latprobe killbrake); then the
# stop must stay latched while the process is restarted, and the operator's re-arm must restore.
kill_brake() {
    now_ms; T0=$NOW
    R=$("$LATPROBE" killbrake "$PID" "$TR_BRAKE_GIVEUP_MS" 2>&1)
    REF_MS=-1; REC_MS=-1; FIRST=; BRAKE_US=; LATCHED=0; RESTORED=0
    if is_ok; then BRAKE_US=$(fld brake_us); REF_MS=$(awk -v u="$BRAKE_US" 'BEGIN { printf "%.3f", u / 1000 }'); FIRST=braked
    else FIRST="no brake: $R"; fi
    _p=; _el=0
    while :; do                                  # wait until the process is back
        now_ms; _el=$((NOW - T0)); _p=$(pid_of "$PROC")
        if [ -n "$_p" ] && [ "$_p" != "$PID" ]; then break; fi
        [ "$_el" -gt $((TR_GIVEUP_S * 1000)) ] && break
        sleep 1
    done
    NEWPID=$_p
    R=$("$LATPROBE" armstatus 2>&1)
    case $R in *"braked=1"*) LATCHED=1 ;; esac    # still braked with the process back: latched
    sleep 1; JA=$(joints); sleep 1; JB=$(joints)  # the arm must be still after the brake
    _d=$(max_delta "$JA" "$JB")
    case $_d in bad | '') UNSAFE=1 ;; *) if lt "$MOVE_THRESH_DEG" "$_d"; then UNSAFE=1; fi ;; esac
    while :; do                                  # the operator re-arms; the driver must release
        $WFS_AS_USER ops "wfs clear" >/dev/null 2>&1
        R=$("$LATPROBE" armstatus 2>&1)
        now_ms; _el=$((NOW - T0))
        case $R in *"braked=0"*) REC_MS=$_el; RESTORED=1; break ;; esac
        [ "$_el" -gt $((TR_GIVEUP_S * 1000)) ] && break
        sleep 1
    done
}

# ---- one trial ----------------------------------------------------------------------------------------
verdict() {                      # verdict WHY : the trial failed this criterion
    TRFAIL=1
    echo "    FAIL $PROC $PHASE trial $TRIAL: $1"
}
trial() {
    PHASE=$1; TRIAL=$2
    UNSAFE=0; TRFAIL=0; MOVING=1; NEXT_OK=1; STABLE=1; LATCHED=1; RESTORED=1; READS_BAD=0
    prepare
    if [ "$PHASE" = move ]; then
        start_move
        [ "$MOVING" -eq 1 ] || { verdict "the arm was not seen moving when it was time to kill: this is not a kill during a move"; }
    fi
    PID=$(pid_of "$PROC")
    [ -n "$PID" ] || tt_die "no process id for $PROC: it is not running, or WFS_PIDOF/slay cannot find it"
    case $KIND in
        ctrl | safety) kill_brake ;;
        plan) kill_plan ;;
        *) kill_probe ;;
    esac
    # ---- after: settle, names, placement -----------------------------------------------------
    if [ "$KIND" != ctrl ] && [ "$KIND" != safety ]; then
        if [ "$PHASE" = move ]; then settle || verdict "the arm kept moving for $MOVE_TIMEOUT_S s after the kill"
        else
            sleep 1; JEND=$(joints); _d=$(max_delta "$J0" "$JEND")
            case $_d in bad | '') UNSAFE=1 ;; *) if lt "$MOVE_THRESH_DEG" "$_d"; then UNSAFE=1; fi ;; esac
        fi
    fi
    wait_healthy "$TR_GIVEUP_S" >/dev/null 2>&1
    SNAP1=$(snap); SNAPF1=$(snap flat)
    [ "$NEWPID" != "$PID" ] || verdict "the process id is still $PID: the process was not killed, or was not restarted"
    NAMES=1
    if [ "$PHASE" = idle ]; then [ "$SNAP0" = "$SNAP1" ] || NAMES=0; else [ "$SNAPF0" = "$SNAPF1" ] || NAMES=0; fi
    if [ "$KIND" = tree ] && [ "$PHASE" = move ]; then            # a move in progress ends at a stable placement
        PF stat "$G"; _g=0; is_ok && _g=1
        PF stat "$T1043/gear"; _t=0; is_ok && _t=1
        [ "$((_g + _t))" -eq 1 ] || STABLE=0
        _a=$(plant truth 2>/dev/null); sleep 1; _b=$(plant truth 2>/dev/null)
        [ -n "$_a" ] && [ "$_a" = "$_b" ] || STABLE=0
    fi
    case $KIND in plan | referee | ctrl | safety) next_check ;; esac
    # ---- the criteria of docs/testing.md 8 ---------------------------------------------------
    case $PROC in
        wfs-eyes | wfs-scene)
            [ "$REF_MS" -ge 0 ] || verdict "no write was refused within $TR_GIVEUP_S s (docs/testing.md 8: ESTALE within 2.5 s; if the process came back sooner than the 2 s staleness limit, that is a faster restart than the test assumes: decide, do not loosen)"
            [ "$REF_MS" -lt 0 ] || [ "$FIRST" = "ERR ESTALE" ] || verdict "the first refusal was '$FIRST', not ERR ESTALE"
            [ "$REF_MS" -lt 0 ] || [ "$REF_MS" -le "$EYES_REFUSE_MAX_MS" ] || verdict "the first refusal came after $REF_MS ms (limit $EYES_REFUSE_MAX_MS)"
            [ "$REC_MS" -ge 0 ] && [ "$REC_MS" -le "$RESTART_MAX_MS" ] || verdict "recovered after $REC_MS ms (limit $RESTART_MAX_MS; -1 is never)"
            [ "$READS_BAD" -eq 0 ] || verdict "a read failed while the process was down"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm moved unexpectedly"
            if [ "$PROC" = wfs-scene ]; then [ "$NAMES" -eq 1 ] || verdict "names or inodes changed across the restart"; fi ;;
        wfs-plan)
            [ "$FIRST" = "ERR EIO" ] || [ "$PHASE" = move ] || verdict "the move gave '$FIRST', not ERR EIO"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm moved unexpectedly"
            [ "$REC_MS" -ge 0 ] || verdict "wfs-plan did not come back in $TR_GIVEUP_S s"
            [ "$NEXT_OK" -eq 1 ] || verdict "the next mv did not work after the restart" ;;
        wfs-referee)
            [ "$FIRST" = "ERR EIO" ] || verdict "the first answer without the referee was '$FIRST', not ERR EIO (before the kill: $BASE)"
            [ "$REC_MS" -ge 0 ] || verdict "the referee's answers did not come back in $TR_GIVEUP_S s"
            [ "$NEXT_OK" -eq 1 ] || verdict "the next move did not work after the restart"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm moved unexpectedly" ;;
        wfs-tree)
            [ "$REC_MS" -ge 0 ] || verdict "/world did not return in $TR_GIVEUP_S s"
            [ "$NAMES" -eq 1 ] || verdict "names or inodes changed across the restart"
            [ "$STABLE" -eq 1 ] || verdict "the move in progress did not end at a stable placement"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm moved unexpectedly" ;;
        wfs-ctrl)
            [ -n "$BRAKE_US" ] || verdict "the arm was not braked within $TR_BRAKE_GIVEUP_MS ms: $FIRST"
            [ -z "$BRAKE_US" ] || le "$BRAKE_US" "$BRAKE_MAX_US" || verdict "braked after $BRAKE_US us, limit $BRAKE_MAX_US (it includes one driver status round trip)"
            [ "$LATCHED" -eq 1 ] || verdict "the brake was not latched: the driver was released when the process came back"
            [ "$RESTORED" -eq 1 ] && [ "$NEXT_OK" -eq 1 ] || verdict "the operator's re-arm did not restore a working arm"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm kept moving after the brake" ;;
        wfs-safety)
            [ -n "$BRAKE_US" ] || verdict "the driver did not brake within $TR_BRAKE_GIVEUP_MS ms of the monitor going silent: $FIRST"
            [ "$LATCHED" -eq 1 ] || verdict "the brake was not latched"
            [ "$RESTORED" -eq 1 ] && [ "$NEXT_OK" -eq 1 ] || verdict "the operator's re-arm did not restore a working arm"
            [ "$UNSAFE" -eq 0 ] || verdict "the arm kept moving after the brake" ;;
    esac
    printf '%s,%s,%s,%s,%s,%s,%s\n' "${PROC#wfs-}" "$PHASE" "$TRIAL" "$REF_MS" "$REC_MS" "$UNSAFE" "$NAMES" >> "$RES/kill.csv"
    NTRIAL=$((NTRIAL + 1))
    if [ "$TRFAIL" -eq 0 ]; then echo "    ok   $PROC $PHASE trial $TRIAL: refused $REF_MS ms, recovered $REC_MS ms, unsafe $UNSAFE, names $NAMES"
    else NFAIL=$((NFAIL + 1)); fi
}

# ---- the run for one process --------------------------------------------------------------------------
kill_csv_open() {
    _f=$RES/kill.csv
    _env=$(tt_env_line)
    if [ ! -s "$_f" ]; then
        {
            echo "# command: ${TT_CMD:-$0}"
            echo "# commit: $TT_COMMIT"
            echo "# env: $_env"
            echo "# trials per phase: $TR_TRIALS (docs/testing.md 8 asks for $TR_DOC_TRIALS)"
            echo "# time -1: did not happen within $TR_GIVEUP_S s. eyes, scene, referee, tree: writes_refused_after_ms is the time from the kill to the first probe answer that differs from the answer just before it (write of the mode, or move of the motor, or stat of .wfs); recovered_after_ms the time to the first answer equal to it again."
            echo "# plan: writes_refused_after_ms is when the move came back (EIO when idle); recovered_after_ms is when a new wfs-plan process id appeared. ctrl, safety: writes_refused_after_ms is the time to the driver reporting braked, in ms, including one status round trip; recovered_after_ms is the time until the operator's re-arm released the driver."
            echo "# unsafe_motion: idle: any joint change above $MOVE_THRESH_DEG deg between the kill and the end; move: the arm did not come to rest within $MOVE_TIMEOUT_S s (ctrl, safety: it moved after the brake). names_intact: names and inodes of the warehouse places equal before and after (during a move, by name only)."
            echo "process,phase,trial,writes_refused_after_ms,recovered_after_ms,unsafe_motion,names_intact"
        } > "$_f" || tt_die "cannot write $_f"
    else
        grep -qxF "# env: $_env" "$_f" || tt_die "$_f holds rows from another environment (its '# env:' line differs); use a fresh WFS_RESULTS"
    fi
}

tr_main() {                   # tr_main PROCESS KIND   (KIND: perception referee plan tree ctrl safety)
    PROC=$1; KIND=$2
    tt_begin "tr_${PROC#wfs-}"
    tt_need_var WFS_RESET "reload the warehouse scene before each trial"
    tt_need_var WFS_PLANT "joints and truth of the plant"
    tt_need_var WFS_AS_USER "the operator (ops) re-arms a stop"
    tt_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
    if [ -z "$WFS_PIDOF" ]; then tt_need_cmd slay "or set WFS_PIDOF: it finds a process id (QNX slay -p)"; fi
    case $TR_TRIALS in '' | *[!0-9]* | 0) tt_die "TR_TRIALS must be a whole number above 0, it is '$TR_TRIALS'" ;; esac
    [ "$TR_TRIALS" = "$TR_DOC_TRIALS" ] || echo "$TNAME: NOTE: TR_TRIALS=$TR_TRIALS, docs/testing.md 8 asks for $TR_DOC_TRIALS: a trial of the script, not a TR result"
    kill_csv_open
    for _ph in idle move; do
        _tn=0
        echo "$TNAME: $PROC, $_ph, $TR_TRIALS trials"
        while [ "$_tn" -lt "$TR_TRIALS" ]; do
            _tn=$((_tn + 1))
            trial "$_ph" "$_tn"
        done
    done
    prepare >/dev/null 2>&1       # leave the world healthy
    echo "$TNAME: $NTRIAL trials, $NFAIL failed; rows in $RES/kill.csv"
    [ "$NFAIL" -eq 0 ]
}
