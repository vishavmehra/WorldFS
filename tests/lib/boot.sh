#!/bin/sh
# tests/lib/boot.sh -- DRAFT, UNVERIFIED. Never run on QNX. A starting point for lane L8, who may
# replace it with image/startup.sh.
#
# Brings the product up on the target in the fixed order of docs/architecture.md 11d (the tree
# mounts last, so /world existing means the system is ready), waits for /world, and runs the
# filesystem conformance scripts. The host half of docs/testing.md 12 (start QEMU with the test
# image, copy this tree in) is not here.
#
#   sh boot.sh [run] [SCRIPT...]    start, wait, run tests/fs/run_fs.sh (only the named scripts)
#   sh boot.sh start                start and wait, nothing else
#   sh boot.sh stop                 stop what start started, last started first
#   sh boot.sh proc ACTION NAME     ACTION is stop, start or restart. Use as WFS_PROC for the
#                                   scripts: WFS_PROC="sh /path/tests/lib/boot.sh proc"
#
# Environment (all optional):
#   WFS_ROOT        mount point (default /world)
#   WFS_BIN         directory of the wfs-* programs
#   WFS_ARM_DEV     the device wfs-armdrv serves, waited for before the next process starts
#   FSPROBE         the probe built from tests/fs/fsprobe.c for the target (default: on PATH)
#   BOOT_WAIT_S     seconds to wait for the device and for /world (default 30)
#   BOOT_SETTLE_S   seconds a new process gets before it is checked to be alive (default 1)
#   BOOT_RUN        directory for the pid files (default $TMPDIR or /tmp, wfs-boot)
#   BOOT_TEST_CMD   replaces "sh tests/fs/run_fs.sh" (for a host trial of this script)
#   BOOT_NO_ALIVE_CHECK  any value: do not check that a process is alive after it starts
#   BOOT_STOP_AFTER      any value: stop everything again after the tests
# Exit: 0 all passed; 1 a test failed; 2 bad use or a program missing; 3 a process did not start
# or died; 4 /world did not appear in time; 5 /world was there before wfs-tree was started.
D=${0%/*}; [ "$D" = "$0" ] && D=.
W=${WFS_ROOT:-/world}
BIN=${WFS_BIN:-/usr/bin}            # VERIFY IN QNX 8.0: where the image puts the wfs-* programs
ARM_DEV=${WFS_ARM_DEV:-/dev/arm0}   # VERIFY IN QNX 8.0: wfs-armdrv serves /dev/arm0 (CLAUDE.md 3)
WAIT_S=${BOOT_WAIT_S:-30}
SETTLE_S=${BOOT_SETTLE_S:-1}
RUN=${BOOT_RUN:-${TMPDIR:-/tmp}/wfs-boot}
# docs/architecture.md 11d. wfs-ask starts on demand and is not part of the tests.
ORDER="wfs-armdrv wfs-safety wfs-ctrl wfs-scene wfs-eyes wfs-referee wfs-plan wfs-tree"

die() { echo "boot: $2" >&2; exit "$1"; }

# wait_for PATH SECONDS: true when PATH exists, false when it did not appear in time.
wait_for() {
    _i=0
    while [ ! -e "$1" ]; do
        [ "$_i" -ge "$2" ] && return 1
        sleep 1; _i=$((_i + 1))
    done
    return 0
}

start_one() {
    _p=$BIN/$1
    [ -x "$_p" ] || die 2 "$_p is not an executable file"
    # VERIFY IN QNX 8.0: the programs take no arguments, and none turns itself into a daemon
    # (procmgr_daemon returns to the shell at once, so the pid saved here would be stale; then
    # set BOOT_NO_ALIVE_CHECK and rely on the waits below). Output goes to $BOOT_RUN/NAME.log.
    "$_p" </dev/null >>"$RUN/$1.log" 2>&1 &
    echo $! > "$RUN/$1.pid"
    sleep "$SETTLE_S"
    if [ -z "$BOOT_NO_ALIVE_CHECK" ] && ! kill -0 "$(cat "$RUN/$1.pid")" 2>/dev/null; then
        die 3 "$1 is not running $SETTLE_S s after it was started"
    fi
    echo "boot: started $1"
}

stop_one() {
    [ -f "$RUN/$1.pid" ] || return 0
    kill -TERM "$(cat "$RUN/$1.pid")" 2>/dev/null   # VERIFY IN QNX 8.0: SIGTERM is the orderly stop
    rm -f "$RUN/$1.pid"
    echo "boot: stopped $1"
}

start_all() {
    [ -d "$W/.wfs" ] && die 5 "$W is already there; stop the system first"
    mkdir -p "$RUN" || die 2 "cannot make $RUN"
    for _n in $ORDER; do
        start_one "$_n"
        # The mount must come from wfs-tree and from nothing earlier (FS-2).
        if [ "$_n" != wfs-tree ] && [ -d "$W/.wfs" ]; then die 5 "$W appeared before wfs-tree was started (after $_n)"; fi
        if [ "$_n" = wfs-armdrv ]; then wait_for "$ARM_DEV" "$WAIT_S" || die 3 "$ARM_DEV did not appear in $WAIT_S s"; fi
    done
    wait_for "$W/.wfs" "$WAIT_S" || die 4 "$W/.wfs did not appear in $WAIT_S s"
    echo "boot: $W is up"
}

stop_all() {
    _rev=""
    for _n in $ORDER; do _rev="$_n $_rev"; done
    for _n in $_rev; do stop_one "$_n"; done
}

cmd=${1:-run}
[ $# -gt 0 ] && shift
case $cmd in
start) start_all ;;
stop) stop_all ;;
proc)
    [ $# -eq 2 ] || die 2 "usage: boot.sh proc stop|start|restart NAME"
    mkdir -p "$RUN" || die 2 "cannot make $RUN"
    case $1 in
    stop) stop_one "$2" ;;
    start) start_one "$2" ;;
    restart) stop_one "$2"; sleep "$SETTLE_S"; start_one "$2" ;;
    *) die 2 "unknown action '$1'" ;;
    esac
    ;;
run)
    start_all
    FSPROBE=${FSPROBE:-fsprobe}
    command -v "$FSPROBE" >/dev/null 2>&1 || die 2 "no probe '$FSPROBE': build tests/fs/fsprobe.c for the target"
    export WFS_ROOT="$W" FSPROBE
    if [ -n "$BOOT_TEST_CMD" ]; then $BOOT_TEST_CMD "$@"; else sh "$D/../fs/run_fs.sh" "$@"; fi
    rc=$?
    [ -n "$BOOT_STOP_AFTER" ] && stop_all
    [ "$rc" -eq 0 ] || rc=1
    exit "$rc"
    ;;
*) die 2 "usage: boot.sh [run [SCRIPT...] | start | stop | proc ACTION NAME]" ;;
esac
