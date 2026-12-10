#!/bin/sh
# qnx/tools/trace.sh -- timing evidence for the control loop. UNVERIFIED DRAFT.
#
# Two sources, strongest first (technical-doc 7.1, "Kernel tracing", fallback: our own ring):
#   kernel   a kernel event trace of the run, with the QNX tools tracelogger and traceprinter
#   timing   the lateness numbers wfs-ctrl keeps itself (/world/.wfs/timing)
# Numbers from either are MEASURED only for the run that produced them, in the environment it ran
# in (QEMU on a laptop). Nothing here is a guarantee.
#
# Usage: trace.sh timing
#        trace.sh kernel <seconds> [output-file]
#        trace.sh print <trace-file>

W=${WFS_ROOT:-/world}
OUT_DEFAULT=/tmp/worldfs.kev

die() { printf '%s\n' "$2" >&2; exit "$1"; }

cmd_timing() {
    [ -r "$W/.wfs/timing" ] || die 4 "trace.sh: WorldFS is not mounted at /world"
    cat "$W/.wfs/timing"
}

cmd_kernel() {
    secs=${1:-}
    out=${2:-$OUT_DEFAULT}
    case $secs in ''|*[!0-9]*) die 3 "usage: trace.sh kernel <seconds> [output-file]" ;; esac
    command -v tracelogger >/dev/null 2>&1 ||
        die 5 "trace.sh: tracelogger is not in this image; use: trace.sh timing"
    # VERIFY IN QNX 8.0: tracelogger exists in the free QNX Everywhere image and takes -f <file>
    # to name its output; the run is ended by killing it after the interval (no duration flag is
    # assumed). Also VERIFY the instrumented kernel is part of the image (needed for events).
    tracelogger -f "$out" &
    pid=$!
    sleep "$secs"
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    printf 'trace written to %s (%s s)\n' "$out" "$secs"
}

cmd_print() {
    [ -r "${1:-}" ] || die 3 "usage: trace.sh print <trace-file>"
    command -v traceprinter >/dev/null 2>&1 || die 5 "trace.sh: traceprinter is not in this image"
    # VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/t/traceprinter.html): traceprinter reads a trace file given with -f and prints text to stdout
    traceprinter -f "$1"
}

cmd=${1:-}
[ $# -gt 0 ] && shift
case $cmd in
    timing) cmd_timing ;;
    kernel) cmd_kernel "$@" ;;
    print)  cmd_print "$@" ;;
    *)      die 3 "usage: trace.sh timing | kernel <seconds> [file] | print <file>" ;;
esac
