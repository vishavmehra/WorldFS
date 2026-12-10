#!/bin/sh
# tools/evidence/run_timing.sh -- R2: run the loop-timing measurement in QEMU and collect the raw files.
#
# Runs inside WSL2 (Ubuntu-24.04) or on Linux, from anywhere. Needs the evidence image from
# tools/evidence/build_image.sh and python3 on the host.
#
#   sh tools/evidence/run_timing.sh [--out DIR] [--phase-s N] [--no-hiprio] [--prefix P]
#
#   --out DIR     where the raw files go (default results/timing/raw under the repository)
#   --phase-s N   seconds per phase (default 60: idle, load, high-priority load)
#   --no-hiprio   skip the third phase
#
# What it does: records the host (CPU, KVM, load average, the other QEMUs), starts recv.py on
# 127.0.0.1, boots the evidence image with QEMU (only one of ours at a time), types the guest
# script ev_timing.sh into the console, waits for it to finish, records the QEMU command line and
# the serial log, and stops the QEMU it started and nothing else. The numbers are made from the raw
# files by tools/evidence/timing_report.py: this script computes none.
#
# Environment: WFS_EVIDENCE_DIR (image directory, default $HOME/qemu-wfs/evidence-x86_64),
#              EV_PORT (receiver port, default: the first free one from 8143).
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
DIR=${WFS_EVIDENCE_DIR:-$HOME/qemu-wfs/evidence-x86_64}
OUT=$root/results/timing/raw
PHASE_S=${EV_PHASE_S:-60}
HIPRIO=1
PREFIX=""
die() { echo "run_timing: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
    case $1 in
    --out) OUT=${2:-}; shift 2 ;;
    --phase-s) PHASE_S=${2:-}; shift 2 ;;
    --no-hiprio) HIPRIO=0; shift ;;
    --prefix) PREFIX=${2:-}; shift 2 ;;
    *) die "unknown option $1 (see the top of this file)" ;;
    esac
done
case $PHASE_S in ''|*[!0-9]*) die "--phase-s must be whole seconds" ;; esac
[ -r "$DIR/output/ifs.bin" ] || die "no image in $DIR/output: run tools/evidence/build_image.sh"
export WFS_QEMU_DIR=$DIR
export WFS_HOSTFWD=
if sh "$root/tools/run_demo.sh" --status >/dev/null 2>&1; then die "a QEMU of ours is already running on $DIR; stop it first"; fi
mkdir -p "$OUT" || die "cannot make $OUT"

PORT=${EV_PORT:-}
if [ -z "$PORT" ]; then
    PORT=8143
    while ss -ltn 2>/dev/null | grep -q ":$PORT "; do PORT=$((PORT + 1)); done
fi

RECV_PID=""
SAMPLER_PID=""
cleanup() {
    sh "$root/tools/run_demo.sh" --stop >/dev/null 2>&1
    [ -n "$SAMPLER_PID" ] && kill "$SAMPLER_PID" 2>/dev/null
    [ -n "$RECV_PID" ] && kill "$RECV_PID" 2>/dev/null
}
trap cleanup EXIT INT TERM

# ---- the host, as it is now ---------------------------------------------------------------------
{
    echo "date: $(date -Is)"
    echo "wsl_kernel: $(uname -r)"
    echo "host_cpu: $(awk -F': *' '/^model name/ { print $2; exit }' /proc/cpuinfo)"
    echo "wsl_cpus: $(nproc)"
    echo "wsl_mem: $(free -m | awk '/^Mem:/ { print $2 " MB total" }')"
    echo "kvm_device: $(ls -l /dev/kvm 2>&1)"
    echo "qemu_version: $(qemu-system-x86_64 --version | head -n 1)"
    # A worktree's .git file may point at a Windows path that WSL cannot follow; WFS_EV_COMMIT then names it.
    echo "commit: ${WFS_EV_COMMIT:-$(git -c safe.directory='*' -C "$root" rev-parse HEAD 2>/dev/null)}"
    echo "commit_dirty_files: $(git -c safe.directory='*' -C "$root" status --porcelain 2>/dev/null | grep -v ' results/' | wc -l)"
    echo "loadavg_before: $(cat /proc/loadavg)"
    echo "other_qemu_processes: $(ps -eo args | grep -c '[q]emu-system')"
    echo "top_cpu_before:"
    ps -eo pcpu,pid,args --sort=-pcpu | head -n 8 | cut -c1-160
    if command -v powershell.exe >/dev/null 2>&1; then
        echo "windows_cpu_percent_before: $(powershell.exe -NoProfile -Command \
            "(Get-Counter '\\Processor(_Total)\\% Processor Time' -SampleInterval 1 -MaxSamples 3).CounterSamples | ForEach-Object { [math]::Round(\$_.CookedValue,1) }" 2>&1 | tr -d '\r' | tr '\n' ' ')"
    fi
} > "$OUT/host_env.txt" 2>&1

# One line every 5 s while the run lasts: wall clock, load average, how many QEMUs are running.
(
    while :; do
        echo "$(date +%s) $(cat /proc/loadavg | cut -d' ' -f1-3) qemu=$(ps -eo args | grep -c '[q]emu-system')"
        sleep 5
    done
) > "$OUT/host_load.txt" 2>&1 &
SAMPLER_PID=$!

python3 "$here/recv.py" --port "$PORT" --out "$OUT" --serve "$here" 2> "$OUT/recv.log" &
RECV_PID=$!
sleep 1
kill -0 "$RECV_PID" 2>/dev/null || { cat "$OUT/recv.log"; die "recv.py did not start on port $PORT"; }

# ---- boot, run, collect ---------------------------------------------------------------------------
sh "$root/tools/run_demo.sh" --arch x86_64 --headless || die "QEMU did not start"
ps -o args= -p "$(cat "$DIR/qemu.pid")" > "$OUT/qemu_cmdline.txt" 2>&1
TOTAL=$((PHASE_S * 7 + 400))
# The script is fetched from this repository's copy (recv.py serves tools/evidence/guest/), so the
# run always uses the version next to this file, not the one baked into the image.
GUEST="curl -s -m 10 -o /tmp/ev_timing.sh http://10.0.2.2:$PORT/guest/ev_timing.sh && EV_HOST=10.0.2.2 EV_PORT=$PORT EV_PHASE_S=$PHASE_S EV_HIPRIO=$HIPRIO EV_PREFIX=$PREFIX sh /tmp/ev_timing.sh"
# The guest's address comes from DHCP a few seconds after the prompt (a curl typed right after boot
# fails with no route), so wait for it before anything is fetched.
NETWAIT='n=0; while [ $n -lt 30 ] && ! ifconfig vtnet0 2>/dev/null | grep -q "inet [0-9]"; do sleep 1; n=$((n + 1)); done; echo net_wait_s=$n'
sh "$root/tools/run_demo.sh" --arch x86_64 --console --cmd-timeout "$TOTAL" \
    --cmd "uname -a" \
    --cmd "$NETWAIT" \
    --cmd "curl -s -m 5 http://10.0.2.2:$PORT/ping" \
    --cmd "$GUEST" > "$OUT/console.txt" 2>&1
RC=$?
cp "$DIR/serial.log" "$OUT/serial.log" 2>/dev/null
{
    echo "loadavg_after: $(cat /proc/loadavg)"
    echo "top_cpu_after:"
    ps -eo pcpu,pid,args --sort=-pcpu | head -n 8 | cut -c1-160
} >> "$OUT/host_env.txt"
echo "run_timing: console exit $RC; raw files in $OUT:"
ls "$OUT" | tr '\n' ' '; echo
[ "$RC" -eq 0 ] || die "the guest script did not finish (console exit $RC); read $OUT/console.txt"
grep -q "ev_timing: done" "$OUT/console.txt" || die "no 'ev_timing: done' in $OUT/console.txt"
echo "run_timing: done; now: python3 tools/evidence/timing_report.py $OUT"
