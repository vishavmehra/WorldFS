#!/bin/sh
# ev_trace.sh -- trace one `mv` under the QNX kernel tracer, with the whole WorldFS stack up.
#
# Installed as /system/bin/ev_trace.sh in the evidence image (tools/evidence/build_image.sh) and
# run by tools/evidence/run_trace.sh through the guest console. Plain POSIX sh for the ksh of QNX.
#
#   EV_HOST=10.0.2.2 EV_PORT=8143 sh /system/bin/ev_trace.sh
#
# What it does:
#   1. starts the nine processes with wfs-start and the evidence image's own settings
#      (/data/wfs/evidence.conf: wfs-armdrv --loopback, so no plant), and waits for /world
#   2. writes down what the guest says about itself: the kernel, the processes, /world/.wfs/status
#      and /world/.wfs/timing
#   3. runs tools/trace_mv.sh on one mv. EV_SRC and EV_DST name it. By default it is the shelf-to-tote
#      mv /world/shelf/gear /world/orders/1042/ when /world/shelf/gear exists; when it does not
#      (nothing puts objects into /world here: no plant, no camera), it is a mv that wfs-tree
#      REFUSES: /world/by-class into /world/lost+found/. Which one it was is written to
#      mv_choice.txt, and the files say so, so a refused mv is never presented as a move.
#   4. writes down /world/.wfs/why and the tail of /world/.wfs/events, then uploads every file of
#      $OUT to the host's recv.py with curl -T.
# Needs the instrumented kernel (procnto-smp-instr): with another kernel tracelogger exits at once
# and trace_mv.sh says so.
HOST=${EV_HOST:-10.0.2.2}
PORT=${EV_PORT:-8143}
OUT=${EV_OUT:-/tmp/evt}
PREFIX=${EV_PREFIX:-}
UPLOAD=${EV_UPLOAD:-1}
CONF=${EV_CONF:-/data/wfs/evidence.conf}

say() { echo "ev_trace: $*"; }
fail() { say "FAIL: $*"; exit 1; }

mkdir -p "$OUT" || fail "cannot make $OUT"

{
    echo "uname: $(uname -a)"
    echo "date: $(date 2>/dev/null)"
    echo "kernel_process: $(pidin -p 1 -F '%n' 2>/dev/null | head -n 2 | tr '\n' ' ')"
    echo "tracelogger: $(command -v tracelogger)"
    echo "traceprinter: $(command -v traceprinter)"
} > "$OUT/guest_env.txt" 2>&1

# ---- 1. the stack -----------------------------------------------------------------------------
say "wfs-start with $CONF"
WFS_CONF="$CONF" sh /system/bin/wfs-start > "$OUT/wfs-start.txt" 2>&1
cat "$OUT/wfs-start.txt"
waitfor /world/.wfs/mode 15 > /dev/null 2>&1 || fail "/world/.wfs/mode did not appear: wfs-tree is not serving /world"
sleep 2

# ---- 2. what the guest says about itself ------------------------------------------------------
pidin -F "%a %n %p %B" > "$OUT/pidin_all.txt" 2>&1
for f in status timing mode version; do
    cat "/world/.wfs/$f" > "$OUT/wfs_$f.txt" 2>&1
done
say "status: $(head -n 2 "$OUT/wfs_status.txt" | tr '\n' '|')"

# ---- 3. the mv ----------------------------------------------------------------------------------
SRC=${EV_SRC:-}
DST=${EV_DST:-}
if [ -z "$SRC" ]; then
    if [ -e /world/shelf/gear ]; then
        SRC=/world/shelf/gear; DST=/world/orders/1042/; KIND="the shelf-to-tote mv (the object exists)"
    else
        SRC=/world/by-class; DST=/world/lost+found/
        KIND="a REFUSED mv: /world/shelf/gear does not exist here (no plant, no camera), so the mv traced is one wfs-tree refuses"
    fi
else
    KIND="chosen by EV_SRC and EV_DST"
fi
{ echo "src: $SRC"; echo "dst: $DST"; echo "kind: $KIND"; } > "$OUT/mv_choice.txt"
say "mv $SRC $DST ($KIND)"
WFS_TRACE_DIR="$OUT" WFS_TRACE_NAME=wfs_mv WFS_TRACE_SETTLE_S=2 WFS_TRACE_TAIL_S=2 \
    sh /system/bin/trace_mv.sh "$SRC" "$DST" > "$OUT/trace_mv_out.txt" 2>&1
TRC=$?
cat "$OUT/trace_mv_out.txt"
echo "trace_mv_exit: $TRC" >> "$OUT/mv_choice.txt"

# ---- 4. what the tree said ---------------------------------------------------------------------
cat /world/.wfs/why > "$OUT/wfs_why.txt" 2>&1
tail -n 20 /world/.wfs/events > "$OUT/wfs_events.txt" 2>&1
ls -l "$OUT" > "$OUT/files.txt" 2>&1

# ---- 5. upload -----------------------------------------------------------------------------------
if [ "$UPLOAD" = 1 ]; then
    command -v curl > /dev/null 2>&1 || fail "curl is not in the image: copy $OUT off by hand"
    for f in "$OUT"/*; do
        b=${f##*/}
        curl -s -S -m 120 -T "$f" "http://$HOST:$PORT/$PREFIX$b" > /dev/null || fail "upload of $b failed"
    done
    say "uploaded $(ls "$OUT" | wc -l) files to $HOST:$PORT"
fi
say "done"
