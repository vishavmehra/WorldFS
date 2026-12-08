#!/bin/sh
# tools/demo_host.sh — the host side of the demo, with no QNX needed.
#
#   sh tools/demo_host.sh start [fake]   start the replay coprocessor, the dashboard and the plant
#   sh tools/demo_host.sh stop           stop only the processes this script started
#
# Everything binds 127.0.0.1. PIDs go to build/demo_host.pids; stop and the INT/TERM trap kill
# only those PIDs. The replay coprocessor needs no key. Without QNX there is no /world, so the
# dashboard shows "disconnected" with the camera image. "fake" passes --fake to the dashboard.
cd "$(dirname "$0")/.." || exit 2

PIDFILE="build/demo_host.pids"
CAMERA_PORT="${WFS_CAMERA_PORT:-47003}"
DASH_PORT="${WFS_DASH_PORT:-8765}"

if [ -n "$PYTHON" ]; then PY="$PYTHON"
elif [ -f .venv/Scripts/python.exe ]; then PY=.venv/Scripts/python.exe
elif [ -f .venv/bin/python ]; then PY=.venv/bin/python
else PY=python; fi

stop_all() {
    [ -f "$PIDFILE" ] || { echo "demo-host: nothing to stop"; return 0; }
    for pid in $(cat "$PIDFILE"); do
        kill "$pid" 2>/dev/null
    done
    # Give them a moment, then force any that ignored the request.
    n=0
    while [ $n -lt 10 ]; do
        alive=""
        for pid in $(cat "$PIDFILE"); do kill -0 "$pid" 2>/dev/null && alive="$alive $pid"; done
        [ -z "$alive" ] && break
        sleep 1; n=$((n + 1))
    done
    for pid in $alive; do kill -9 "$pid" 2>/dev/null; done
    rm -f "$PIDFILE"
    echo "demo-host: stopped"
}

start_demo() {
    if [ -f "$PIDFILE" ]; then
        for pid in $(cat "$PIDFILE"); do
            if kill -0 "$pid" 2>/dev/null; then
                echo "demo-host: already running (pid $pid); run: sh tools/demo_host.sh stop"
                return 1
            fi
        done
        rm -f "$PIDFILE"
    fi
    mkdir -p build
    : > "$PIDFILE"
    trap 'stop_all; exit 0' INT TERM

    "$PY" host/coproc/server.py --mode replay > build/demo_coproc.log 2>&1 &
    echo $! >> "$PIDFILE"
    echo "demo-host: coprocessor on 127.0.0.1 (replay, pid $!)"

    if [ -f host/dashboard/bridge.py ]; then
        fake=""
        [ "$1" = "fake" ] && fake="--fake"
        "$PY" host/dashboard/bridge.py --frames "127.0.0.1:$CAMERA_PORT" --port "$DASH_PORT" $fake > build/demo_dashboard.log 2>&1 &
        echo $! >> "$PIDFILE"
        echo "demo-host: dashboard on 127.0.0.1:$DASH_PORT (pid $!); no /world here, so it shows disconnected"
    else
        echo "demo-host: dashboard not on this branch yet"
    fi

    if [ -f host/plant/plant.py ]; then
        "$PY" host/plant/plant.py --realtime > build/demo_plant.log 2>&1 &
        echo $! >> "$PIDFILE"
        echo "demo-host: plant started (pid $!)"
    else
        echo "demo-host: plant not on this branch yet"
    fi

    # Wait for the children. INT or TERM runs stop_all through the trap.
    wait
}

case "$1" in
    start) shift; start_demo "$@" ;;
    stop)  stop_all ;;
    *)     echo "usage: sh tools/demo_host.sh start [fake] | stop"; exit 2 ;;
esac
