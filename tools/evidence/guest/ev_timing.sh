#!/bin/sh
# ev_timing.sh -- measure the 1 kHz loop's lateness ON the QNX guest: idle, then under load.
#
# Installed as /system/bin/ev_timing.sh in the evidence image (tools/evidence/build_image.sh); run by
# tools/evidence/run_timing.sh through the guest console. Plain POSIX sh for the ksh of QNX.
#
#   EV_HOST=10.0.2.2 EV_PORT=8143 EV_PHASE_S=60 sh /system/bin/ev_timing.sh
#
# What it does:
#   1. starts wfs-armdrv --loopback, wfs-safety and wfs-ctrl by hand (nothing else runs: no tree,
#      no scene, no plant), and waits for each to publish its name
#   2. waits EV_SETTLE_S, then takes snapshot 0 (wfs_timing_dump: the run-wide histogram)
#   3. phase idle    EV_PHASE_S seconds with nothing else running                        -> snapshot 1
#   4. phase load    EV_PHASE_S seconds with the load below                              -> snapshot 2
#   5. phase hiload  EV_PHASE_S seconds with busy loops at priority EV_HI_PRIO (below the loop's
#                    58, above the ordinary 10); skipped when EV_HIPRIO=0                -> snapshot 3
#   6. PUTs every snapshot and log to the host's recv.py (curl -T), then prints "ev_timing: done"
# A phase is the difference of two snapshots: the loop is never stopped or reset in between.
#
# The load ("L2-like", docs/performance.md 3, without the tree and the perception that are not
# running here): two busy loops at the shell's normal priority, a loop that lists and stats
# files, and a loop that reads the arm device (messages to wfs-armdrv).
#
# Every snapshot also needs the loop to have run: if wfs-ctrl is not up the script says so and
# stops. It never reports a number itself; the numbers are computed on the host from the raw
# snapshots (tools/evidence/timing_report.py).
# The script itself must outrank the high-priority load (priority 50), or its own sleep never
# wakes while two busy loops hold both CPUs. Re-run it at 55, once; the load it starts is put
# back to priority 10 (or 50) explicitly, and every WorldFS process sets its own.
if [ -z "$EV_REEXEC" ]; then
    EV_REEXEC=1 exec on -p 55 sh "$0" "$@"
fi
HOST=${EV_HOST:-10.0.2.2}
PORT=${EV_PORT:-8143}
PHASE_S=${EV_PHASE_S:-60}
SETTLE_S=${EV_SETTLE_S:-10}
HIPRIO=${EV_HIPRIO:-1}
HI_PRIO=${EV_HI_PRIO:-50}
OUT=${EV_OUT:-/tmp/ev}
UPLOAD=${EV_UPLOAD:-1}
PREFIX=${EV_PREFIX:-}
PROBE=${EV_PROBE:-1}
STALL_S=${EV_STALL_S:-30}
STACK=${EV_STACK:-1}
STACK_WAIT_S=${EV_STACK_WAIT_S:-30}
EVCONF=${EV_CONF:-/data/wfs/evidence.conf}
BUSY=/tmp/ev_busy

say() { echo "ev_timing: $*"; }
fail() { say "FAIL: $*"; exit 1; }

mkdir -p "$OUT" || fail "cannot make $OUT"
LOADPIDS=""

# The guest's own record of where it ran.
{
    echo "uname: $(uname -a)"
    echo "date: $(date 2>/dev/null)"
    echo "cpus: $(pidin info 2>/dev/null | head -n 3 | tr '\n' ' ')"
    echo "mono_start: $(cat /proc/uptime 2>/dev/null)"
} > "$OUT/guest_env.txt" 2>&1

stop_load() {
    for p in $LOADPIDS; do kill "$p" 2>/dev/null; done
    slay -f ev_busy >/dev/null 2>&1    # the busy loops are a copy of sh named ev_busy: kill by name
    LOADPIDS=""
    sleep 1
}
trap 'stop_load' EXIT

start_proc() {                      # start_proc NAME READY_PATH ARGS...
    n=$1; r=$2; shift 2
    command -v "$n" >/dev/null 2>&1 || fail "$n is not in the image"
    "$n" "$@" > "$OUT/$n.log" 2>&1 &
    pid=$!
    waitfor "$r" 15 >/dev/null 2>&1 || {
        say "$n did not publish $r within 15 s; its log:"; cat "$OUT/$n.log"; fail "$n did not start"
    }
    kill -0 "$pid" 2>/dev/null || { cat "$OUT/$n.log"; fail "$n exited at once"; }
    say "$n up (pid $pid)"
}

snap() {                            # snap NAME [--ring]
    wfs_timing_dump $2 > "$OUT/$1.txt" 2> "$OUT/$1.err" || { cat "$OUT/$1.err"; fail "snapshot $1 failed"; }
    say "snapshot $1: $(grep -E '^(head|overruns) ' "$OUT/$1.txt" | tr '\n' ' ')"
}

start_load() {
    # This script runs at priority 55 (see the top); the load is at the ordinary 10.
    on -p 10 $BUSY -c 'while :; do :; done' & LOADPIDS="$LOADPIDS $!"
    on -p 10 $BUSY -c 'while :; do :; done' & LOADPIDS="$LOADPIDS $!"
    on -p 10 $BUSY -c 'while :; do ls -lR /system/bin /proc/boot > /dev/null 2>&1; done' & LOADPIDS="$LOADPIDS $!"
    on -p 10 $BUSY -c 'while :; do cat /dev/arm0 > /dev/null 2>&1; done' & LOADPIDS="$LOADPIDS $!"
    say "load started: $LOADPIDS"
}

start_hiload() {
    on -p "$HI_PRIO" $BUSY -c 'while :; do :; done' & LOADPIDS="$LOADPIDS $!"
    on -p "$HI_PRIO" $BUSY -c 'while :; do :; done' & LOADPIDS="$LOADPIDS $!"
    say "high-priority load started at priority $HI_PRIO: $LOADPIDS"
}

cp "$(command -v sh)" "$BUSY" 2>/dev/null && chmod +x "$BUSY" || fail "cannot make $BUSY"

# ---- 1. the three processes -----------------------------------------------------------------
say "starting wfs-armdrv --loopback, wfs-safety, wfs-ctrl"
start_proc wfs-armdrv /dev/arm0 --loopback
start_proc wfs-safety /dev/name/local/wfs/safety
start_proc wfs-ctrl /dev/name/local/wfs/ctrl
waitfor /dev/shmem/wfs_timing 10 >/dev/null 2>&1 || fail "no /dev/shmem/wfs_timing: wfs-ctrl is not recording"
pidin -F "%a %n %p %B" > "$OUT/pidin_all.txt" 2>&1
pidin -p wfs-ctrl > "$OUT/pidin_ctrl.txt" 2>&1
pidin -p wfs-safety > "$OUT/pidin_safety.txt" 2>&1
pidin -p wfs-armdrv > "$OUT/pidin_armdrv.txt" 2>&1

# ---- 2. settle, snapshot 0 ----------------------------------------------------------------------
say "settling $SETTLE_S s"
sleep "$SETTLE_S"
snap snap0

# ---- 3. idle -------------------------------------------------------------------------------------
say "phase idle: $PHASE_S s, nothing else running"
sleep "$PHASE_S"
snap snap1 --ring

# ---- 4. load -------------------------------------------------------------------------------------
say "phase load: $PHASE_S s"
start_load
sleep "$PHASE_S"
snap snap2 --ring
pidin -F "%a %n %p %B" > "$OUT/pidin_during_load.txt" 2>&1
stop_load
sleep 2

# ---- 5. high-priority load --------------------------------------------------------------------
if [ "$HIPRIO" = 1 ]; then
    snap snap2b
    say "phase hiload: $PHASE_S s"
    start_hiload
    sleep "$PHASE_S"
    snap snap3 --ring
    pidin -F "%a %n %p %B" > "$OUT/pidin_during_hiload.txt" 2>&1
    stop_load
fi
snap snap_end

# ---- 5b. the same three conditions with the timer-pulse probe in place of wfs-ctrl ---------------
# Why: the loop's own lateness is measured against its start, so a lost pulse is counted as
# lateness for the rest of the run (results/timing/diagnosis.md). The probe times the pulses
# themselves: how often a 1000 us periodic timer is delivered and how long the gaps are.
# wfs-safety and wfs-armdrv stay up, as in the phases above; wfs-ctrl is stopped.
if [ "$PROBE" = 1 ] && command -v tick_probe >/dev/null 2>&1; then
    slay wfs-ctrl >/dev/null 2>&1
    sleep 1
    say "probe idle: $PHASE_S s"
    tick_probe "$PHASE_S" 58 pulse1000 > "$OUT/probe_idle.txt" 2>&1
    start_load
    say "probe load: $PHASE_S s"
    tick_probe "$PHASE_S" 58 pulse1000 > "$OUT/probe_load.txt" 2>&1
    stop_load
    if [ "$HIPRIO" = 1 ]; then
        start_hiload
        say "probe hiload: $PHASE_S s"
        tick_probe "$PHASE_S" 58 pulse1000 > "$OUT/probe_hiload.txt" 2>&1
        stop_load
    fi
    slay wfs-safety wfs-armdrv >/dev/null 2>&1
    sleep 1
    say "stall probe: $STALL_S s, no WorldFS process running"
    tick_probe "$STALL_S" 58 stall > "$OUT/probe_stall.txt" 2>&1
    for f in probe_idle probe_load probe_hiload probe_stall; do
        [ -s "$OUT/$f.txt" ] && say "$f: $(grep -E '^(TICK |STALL )' "$OUT/$f.txt" | head -n 1)"
    done
fi

# ---- 5c. the whole stack, and what /world/.wfs/timing says ------------------------------------
# After 5b nothing of ours is running. wfs-start brings up all nine (the evidence image's own
# settings: wfs-armdrv --loopback, no plant). The file is read twice, EV_STACK_WAIT_S apart.
if [ "$STACK" = 1 ] && [ -r "$EVCONF" ]; then
    say "starting the whole stack with $EVCONF"
    WFS_CONF="$EVCONF" sh /system/bin/wfs-start > "$OUT/wfs-start.txt" 2>&1
    if waitfor /world/.wfs/timing 15 >/dev/null 2>&1; then
        sleep 5
        { echo "--- t+5s"; cat /world/.wfs/timing; echo "--- status"; cat /world/.wfs/status; } > "$OUT/wfs_timing_file_1.txt" 2>&1
        sleep "$STACK_WAIT_S"
        { echo "--- t+$((5 + STACK_WAIT_S))s"; cat /world/.wfs/timing; echo "--- status"; cat /world/.wfs/status; } > "$OUT/wfs_timing_file_2.txt" 2>&1
        say "wfs_timing_file: $(sed -n 2,4p "$OUT/wfs_timing_file_2.txt" | tr '\n' '|')"
    else
        say "WARNING: /world/.wfs/timing did not appear; see $OUT/wfs-start.txt"
    fi
    slay -f wfs-tree wfs-plan wfs-referee wfs-eyes wfs-scene wfs-ctrl wfs-safety wfs-armdrv >/dev/null 2>&1
fi

for f in wfs-armdrv wfs-safety wfs-ctrl; do cp "$OUT/$f.log" "$OUT/$f.log.txt" 2>/dev/null; done

# ---- 6. upload -----------------------------------------------------------------------------------
if [ "$UPLOAD" = 1 ]; then
    command -v curl >/dev/null 2>&1 || fail "curl is not in the image: copy $OUT off by hand"
    for f in "$OUT"/*.txt; do
        b=${f##*/}
        curl -s -S -m 60 -T "$f" "http://$HOST:$PORT/$PREFIX$b" > /dev/null || fail "upload of $b failed"
    done
    say "uploaded $(ls "$OUT"/*.txt | wc -l) files to $HOST:$PORT"
fi
say "done"
