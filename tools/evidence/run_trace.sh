#!/bin/sh
# tools/evidence/run_trace.sh -- R3: trace one `mv` under the QNX kernel tracer in QEMU and
# turn the trace into text and a summary.
#
# Runs inside WSL2 (Ubuntu-24.04) or on Linux, from anywhere. Needs the evidence image from
# tools/evidence/build_image.sh (it boots procnto-smp-instr and carries tracelogger and
# tools/trace_mv.sh), the QNX SDP environment for traceprinter, and python3.
#
#   sh tools/evidence/run_trace.sh [--out DIR] [--src PATH --dst PATH]
#
#   --out DIR       where everything goes (default results/trace/raw under the repository)
#   --src/--dst     the mv to trace (default: the shelf-to-tote mv when /world/shelf/gear exists in the
#                   guest, otherwise a mv wfs-tree refuses; the guest script says which in
#                   mv_choice.txt)
#
# What it does: starts recv.py on 127.0.0.1, boots the evidence image (only one QEMU of ours at a
# time), types tools/evidence/guest/ev_trace.sh into the console (the guest starts the nine
# processes, traces the mv with tools/trace_mv.sh, PUTs the files here), stops the QEMU it
# started, then on the host runs traceprinter on the .kev and tools/trace_summary.py on the text.
#
# tools/trace_summary.py reads a header line such as "TRACE_CYCLES_PER_SEC:: 2304241964" at the
# start of the line, but the traceprinter of SDP 8.0 (version 1.02) pads the names to the right,
# so the line starts with spaces and the summary stops with "no TRACE_CYCLES_PER_SEC in the
# header". This script strips those spaces before it hands the text over; it does not edit
# tools/trace_summary.py.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
DIR=${WFS_EVIDENCE_DIR:-$HOME/qemu-wfs/evidence-x86_64}
OUT=$root/results/trace/raw
SRC=""
DST=""
die() { echo "run_trace: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
    case $1 in
    --out) OUT=${2:-}; shift 2 ;;
    --src) SRC=${2:-}; shift 2 ;;
    --dst) DST=${2:-}; shift 2 ;;
    *) die "unknown option $1 (see the top of this file)" ;;
    esac
done
[ -r "$DIR/output/ifs.bin" ] || die "no image in $DIR/output: run tools/evidence/build_image.sh"
export WFS_QEMU_DIR=$DIR
export WFS_HOSTFWD=
if sh "$root/tools/run_demo.sh" --status >/dev/null 2>&1; then die "a QEMU of ours is already running on $DIR; stop it first"; fi
mkdir -p "$OUT" || die "cannot make $OUT"
if ! command -v traceprinter >/dev/null 2>&1; then
    # qnxsdp-env.sh is a bash script: a POSIX sh that sources it can stop silently, so let bash read
    # it and hand back the three variables the tools need.
    ENVSH=${QNX_ENV:-$HOME/qnx800/qnxsdp-env.sh}
    if [ -r "$ENVSH" ]; then
        eval "$(bash -c '. "$1" >/dev/null 2>&1; printf "PATH=\"%s\"; QNX_HOST=\"%s\"; QNX_TARGET=\"%s\"; export PATH QNX_HOST QNX_TARGET" "$PATH" "${QNX_HOST:-}" "${QNX_TARGET:-}"' _ "$ENVSH")"
    fi
fi
command -v traceprinter >/dev/null 2>&1 || die "traceprinter not on PATH (source qnxsdp-env.sh)"

PORT=${EV_PORT:-}
if [ -z "$PORT" ]; then
    PORT=8143
    while ss -ltn 2>/dev/null | grep -q ":$PORT "; do PORT=$((PORT + 1)); done
fi
RECV_PID=""
cleanup() {
    sh "$root/tools/run_demo.sh" --stop >/dev/null 2>&1
    [ -n "$RECV_PID" ] && kill "$RECV_PID" 2>/dev/null
}
trap cleanup EXIT INT TERM

{
    echo "date: $(date -Is)"
    echo "wsl_kernel: $(uname -r)"
    echo "host_cpu: $(awk -F': *' '/^model name/ { print $2; exit }' /proc/cpuinfo)"
    echo "qemu_version: $(qemu-system-x86_64 --version | head -n 1)"
    # A worktree's .git file may point at a Windows path that WSL cannot follow; WFS_EV_COMMIT then names it.
    echo "commit: ${WFS_EV_COMMIT:-$(git -c safe.directory='*' -C "$root" rev-parse HEAD 2>/dev/null)}"
    echo "loadavg_before: $(cat /proc/loadavg)"
    echo "traceprinter: $(command -v traceprinter)"
} > "$OUT/host_env.txt" 2>&1

python3 "$here/recv.py" --port "$PORT" --out "$OUT" --serve "$here" 2> "$OUT/recv.log" &
RECV_PID=$!
sleep 1
kill -0 "$RECV_PID" 2>/dev/null || { cat "$OUT/recv.log"; die "recv.py did not start on port $PORT"; }

sh "$root/tools/run_demo.sh" --arch x86_64 --headless || die "QEMU did not start"
ps -o args= -p "$(cat "$DIR/qemu.pid")" > "$OUT/qemu_cmdline.txt" 2>&1
GUEST="curl -s -m 10 -o /tmp/ev_trace.sh http://10.0.2.2:$PORT/guest/ev_trace.sh && EV_HOST=10.0.2.2 EV_PORT=$PORT${SRC:+ EV_SRC=$SRC EV_DST=$DST} sh /tmp/ev_trace.sh"
# The guest's address comes from DHCP a few seconds after the prompt (a curl typed right after boot
# fails with no route), so wait for it before anything is fetched.
NETWAIT='n=0; while [ $n -lt 30 ] && ! ifconfig vtnet0 2>/dev/null | grep -q "inet [0-9]"; do sleep 1; n=$((n + 1)); done; echo net_wait_s=$n'
sh "$root/tools/run_demo.sh" --arch x86_64 --console --cmd-timeout 400 \
    --cmd "uname -a" \
    --cmd "$NETWAIT" \
    --cmd "curl -s -m 5 http://10.0.2.2:$PORT/ping" \
    --cmd "$GUEST" > "$OUT/console.txt" 2>&1
RC=$?
cp "$DIR/serial.log" "$OUT/serial.log" 2>/dev/null
echo "loadavg_after: $(cat /proc/loadavg)" >> "$OUT/host_env.txt"
sh "$root/tools/run_demo.sh" --stop >/dev/null 2>&1
echo "run_trace: console exit $RC; raw files in $OUT:"; ls "$OUT" | tr '\n' ' '; echo
[ "$RC" -eq 0 ] || die "the guest script did not finish (console exit $RC); read $OUT/console.txt"
grep -q "ev_trace: done" "$OUT/console.txt" || die "no 'ev_trace: done' in $OUT/console.txt"
[ -s "$OUT/wfs_mv.kev" ] || die "no wfs_mv.kev arrived"

# ---- host side: text and summary ---------------------------------------------------------------
traceprinter -f "$OUT/wfs_mv.kev" -o "$OUT/wfs_mv.txt" > "$OUT/traceprinter.log" 2>&1 || die "traceprinter failed: $OUT/traceprinter.log"
sed 's/^ *TRACE_/TRACE_/' "$OUT/wfs_mv.txt" | python3 "$root/tools/trace_summary.py" - > "$OUT/summary.txt" 2>&1
echo "run_trace: summary:"; cat "$OUT/summary.txt"
echo "run_trace: done"
