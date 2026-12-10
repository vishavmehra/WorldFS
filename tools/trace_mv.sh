#!/bin/sh
# tools/trace_mv.sh -- capture one full `mv` under the QNX kernel tracer, on the target.
#
#   trace_mv.sh [SRC DST]      default: /world/shelf/gear /world/orders/1042/
#
# Run it as root on the QNX target (tracelogger needs root) with the world already up. It starts
# tracelogger, runs the one mv, stops tracelogger, and turns the trace into text with traceprinter.
# Copy the files out of the guest, then on the host:
#
#   python3 tools/trace_summary.py <name>.txt      which process ran when, who sent what to whom
#
# Environment (all optional):
#   WFS_TRACE_DIR       where the files go. Default /dev/shmem: it is RAM, so copy before shutdown
#   WFS_TRACE_NAME      file name stem. Default wfs_mv
#   WFS_TRACE_MAX_S     hard stop for tracelogger, seconds. Default 60: a hung mv cannot fill RAM
#   WFS_TRACE_SETTLE_S  wait after tracelogger starts, before the mv. Default 1
#   WFS_TRACE_TAIL_S    wait after the mv, so the last buffers flush. Default 1
#   WFS_TRACE_STOP_S    how long to wait for tracelogger to end after each stop signal. Default 3
#   WFS_TRACE_FILTERS   classes to leave out, as tracelogger -F numbers. Default "1 2": Kernel
#                       calls and Interrupt, which are most of the volume and not needed to see
#                       who ran when. Set to "0" to leave nothing out
#   WFS_TRACE_WIDE      set to 1 for wide events (tracelogger -w; bigger files, more fields)
#
# Needs the instrumented kernel: the image must boot procnto-smp-instr (the SDK ships it under
# target/qnx/x86_64/boot/sys; the other kernels cannot trace). With a plain kernel tracelogger
# exits at once and this script prints its message.
#
# Exit code: 0 the trace was captured (the mv's own status is printed, not returned: a refused
# move is a trace worth keeping), 1 tracelogger failed or left no file, 2 cannot start.
#
# Every tracelogger flag below was checked against the usage text inside the SDP 8.0 x86_64
# tracelogger binary and against its utilities-reference page. What the SDK text does not say is
# marked VERIFY IN QNX 8.0 and listed in docs/handover.md under unknowns.

SRC=${1:-/world/shelf/gear}
DST=${2:-/world/orders/1042/}
DIR=${WFS_TRACE_DIR:-/dev/shmem}
NAME=${WFS_TRACE_NAME:-wfs_mv}
MAX_S=${WFS_TRACE_MAX_S:-60}
SETTLE_S=${WFS_TRACE_SETTLE_S:-1}
TAIL_S=${WFS_TRACE_TAIL_S:-1}
STOP_S=${WFS_TRACE_STOP_S:-3}
FILTERS=${WFS_TRACE_FILTERS:-"1 2"}
KEV="$DIR/$NAME.kev"
TXT="$DIR/$NAME.txt"
LOG="$DIR/$NAME.log"

die() { echo "trace_mv: $*" >&2; exit "${RC:-2}"; }

case "$1" in -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;; esac

# VERIFY IN QNX 8.0: id -u exists in the image's /bin (it is a standard utility).
[ "$(id -u)" = 0 ] || die "tracelogger needs root"
command -v tracelogger >/dev/null 2>&1 || die "tracelogger is not in the image (usr/sbin)"
[ -d "$DIR" ] || die "$DIR is not a directory"
[ -e "$SRC" ] || die "$SRC does not exist: is /world up, and is the object there?"
case "$MAX_S" in ''|*[!0-9]*) die "WFS_TRACE_MAX_S must be whole seconds" ;; esac

rm -f "$KEV" "$TXT" "$LOG"

FOPTS=""
for f in $FILTERS; do FOPTS="$FOPTS -F$f"; done
WOPT=""
[ "$WFS_TRACE_WIDE" = 1 ] && WOPT="-w"

# -c   continuous mode: no stop after 32 buffers (the default iterations mode)
# -s N stop by itself after N seconds, whatever happens to the mv
# -f   the event file; -F  classes to leave out; -A  an attribute stored in the file header
# VERIFY IN QNX 8.0: -c together with -s (the usage text lists both; it does not say whether the
# time limit still applies in continuous mode).
# shellcheck disable=SC2086
tracelogger -c -s "$MAX_S" -f "$KEV" $FOPTS $WOPT -A WFS_SCENARIO=mv >"$LOG" 2>&1 &
TL=$!

# VERIFY IN QNX 8.0: tracelogger prints nothing when it is ready, so wait a fixed time. If it
# is already gone, the kernel is not instrumented or another tracer is running.
sleep "$SETTLE_S"
if ! kill -0 "$TL" 2>/dev/null; then
    echo "trace_mv: tracelogger exited before the mv; its output:" >&2
    cat "$LOG" >&2
    RC=1 die "no trace (is the kernel procnto-smp-instr? is qconn or another tracelogger running?)"
fi

echo "trace_mv: mv $SRC $DST"
mv "$SRC" "$DST"
MV_RC=$?
echo "trace_mv: mv exit status $MV_RC"

sleep "$TAIL_S"

# Stop it by signal and wait for the file to be closed. VERIFY IN QNX 8.0: which signal ends a
# continuous run cleanly. The docs name SIGINT for ring mode; the binary prints "Caught signal".
# A script's background job starts with SIGINT ignored, so go on to SIGTERM; the -s limit above
# ends it in the worst case.
stopped=0
for sig in INT TERM; do
    kill -$sig "$TL" 2>/dev/null || { stopped=1; break; }
    n=0
    while [ $n -lt "$STOP_S" ]; do
        kill -0 "$TL" 2>/dev/null || { stopped=1; break; }
        sleep 1
        n=$((n + 1))
    done
    [ $stopped = 1 ] && break
    echo "trace_mv: tracelogger ignored SIG$sig" >&2
done
if [ $stopped = 0 ]; then
    echo "trace_mv: tracelogger still running; it ends by itself within ${MAX_S}s" >&2
fi
wait "$TL" 2>/dev/null

[ -s "$KEV" ] || { cat "$LOG" >&2; RC=1 die "no trace file at $KEV"; }
echo "trace_mv: wrote $KEV"

# Default traceprinter format: it is the one tools/trace_summary.py reads.
# VERIFY IN QNX 8.0: traceprinter is in the image (it is in the SDK target tree, usr/bin). When
# it is not, run traceprinter on the host, where the SDK has it, or pass the .kev to
# tools/trace_summary.py, which runs it.
if command -v traceprinter >/dev/null 2>&1; then
    if traceprinter -f "$KEV" -o "$TXT" >>"$LOG" 2>&1 && [ -s "$TXT" ]; then
        echo "trace_mv: wrote $TXT"
    else
        echo "trace_mv: traceprinter failed (see $LOG); use the .kev on the host" >&2
    fi
else
    echo "trace_mv: no traceprinter here; run it on the host on $NAME.kev" >&2
fi

echo "trace_mv: copy $DIR/$NAME.* off the guest, then: python3 tools/trace_summary.py $NAME.txt"
exit 0
