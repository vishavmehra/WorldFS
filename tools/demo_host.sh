#!/bin/sh
# tools/demo_host.sh — the host side of the demo, with no QNX needed.
#
#   sh tools/demo_host.sh start [scripted]  start the replay coprocessor, the dashboard and the plant
#   sh tools/demo_host.sh stop              stop only the processes this script started
#
# Everything binds 127.0.0.1. PIDs go to build/demo_host.pids; stop and the INT/TERM trap kill
# only those PIDs. The replay coprocessor needs no key and no network. Without QNX there is no
# /world, so the dashboard page says "no connection"; the camera picture of the simulated bench is at
# http://127.0.0.1:$DASH_PORT/api/frame.jpg.
# "scripted" makes the dashboard play its scripted scene instead, to show the page
# working; every number on it is then scripted, not measured, and the page says so.
cd "$(dirname "$0")/.." || exit 2

PIDFILE="build/demo_host.pids"
CAMERA_PORT="${WFS_CAMERA_PORT:-47003}"
DASH_PORT="${WFS_DASH_PORT:-8765}"

if [ -n "$PYTHON" ]; then PY="$PYTHON"
elif [ -f .venv/Scripts/python.exe ]; then PY=.venv/Scripts/python.exe
elif [ -f .venv/bin/python ]; then PY=.venv/bin/python
else PY=python; fi

# Is this pid one of the processes this script starts? A pidfile can outlive its processes and
# the number can then belong to something else: never signal a process that is not ours.
ours() {
    args=$(ps -p "$1" -o args= 2>/dev/null)
    [ -n "$args" ] || args=$(tr '\0' ' ' < "/proc/$1/cmdline" 2>/dev/null)
    case "$args" in
        *host/coproc/server.py*|*host/dashboard/bridge.py*|*host/plant/plant.py*|*host/plant/imagine_link.py*) return 0 ;;
    esac
    return 1
}

stop_all() {
    [ -f "$PIDFILE" ] || { echo "demo-host: nothing to stop"; return 0; }
    pids=""
    for pid in $(cat "$PIDFILE"); do
        if ours "$pid"; then pids="$pids $pid"
        elif kill -0 "$pid" 2>/dev/null; then
            echo "demo-host: pid $pid is not a demo process (stale pidfile entry); leaving it alone"
        fi
    done
    for pid in $pids; do
        kill "$pid" 2>/dev/null
    done
    # Give them a moment, then force any that ignored the request.
    n=0
    while [ $n -lt 10 ]; do
        alive=""
        for pid in $pids; do kill -0 "$pid" 2>/dev/null && alive="$alive $pid"; done
        [ -z "$alive" ] && break
        sleep 1; n=$((n + 1))
    done
    for pid in $alive; do ours "$pid" && kill -9 "$pid" 2>/dev/null; done
    rm -f "$PIDFILE"
    echo "demo-host: stopped"
}

start_demo() {
    if [ -f "$PIDFILE" ]; then
        for pid in $(cat "$PIDFILE"); do
            if ours "$pid"; then
                echo "demo-host: already running (pid $pid); run: sh tools/demo_host.sh stop"
                return 1
            fi
        done
        rm -f "$PIDFILE"
    fi
    mkdir -p build
    : > "$PIDFILE"
    trap 'stop_all; exit 0' INT TERM
    trap 'rm -f "$PIDFILE"' EXIT      # the pidfile never outlives this script

    "$PY" host/coproc/server.py --mode replay > build/demo_coproc.log 2>&1 &
    echo $! >> "$PIDFILE"
    echo "demo-host: coprocessor on 127.0.0.1 (replay, pid $!)"

    if [ -f host/dashboard/bridge.py ]; then
        flag=""
        [ "$1" = "scripted" ] && flag="--fake"   # the dashboard's own flag for its scripted scene
        "$PY" host/dashboard/bridge.py --frames "127.0.0.1:$CAMERA_PORT" --camera simulated --port "$DASH_PORT" $flag > build/demo_dashboard.log 2>&1 &
        echo $! >> "$PIDFILE"
        if [ -n "$flag" ]; then
            echo "demo-host: dashboard on 127.0.0.1:$DASH_PORT (pid $!), playing its scripted scene"
        else
            echo "demo-host: dashboard on 127.0.0.1:$DASH_PORT (pid $!); no /world here, so the page says no connection; the simulated bench is at /api/frame.jpg"
        fi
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

    if [ -f host/plant/imagine_link.py ]; then
        "$PY" host/plant/imagine_link.py > build/imagine_link.log 2>&1 &
        echo $! >> "$PIDFILE"
        echo "imagine-link: rollouts on 127.0.0.1 (pid $!)"
    fi

    echo "demo-host: open http://127.0.0.1:$DASH_PORT in a browser (the first answer can take up to a minute on a slow machine)"
    echo "demo-host: Ctrl+C stops everything, or from another terminal: sh tools/demo_host.sh stop"
    # Wait for the children. INT or TERM runs stop_all through the trap.
    wait
}

case "$1" in
    start) shift; start_demo "$@" ;;
    stop)  stop_all ;;
    *)     echo "usage: sh tools/demo_host.sh start [scripted] | stop"; exit 2 ;;
esac
