#!/bin/sh
# wfs-start -- start the WorldFS processes on the QNX target, in the order of
# docs/technical-doc.md section 7.3. Installed as /system/bin/wfs-start by tools/mkimage.sh and
# called at the end of the image's boot (local/snippets/post_start.custom).
#
# Plain POSIX sh for the ksh that is /bin/sh on QNX: no arrays, no [[ ]], no local.
# Everything comes up stopped: wfs-safety latches stopped and wfs-tree starts in mode observe, so
# nothing here can move the arm. An operator switches to act and re-arms by hand (7.3 step 8).
#
# A process whose binary is not in the image is skipped with a message, so a half-built image
# still boots to a prompt. Nothing here blocks for more than WFS_START_WAIT_S per process.
#
# Verified in a stock SDP 8.0 guest on 2026-12-09: kill -0, pidin -p NAME, `waitfor PATH SECONDS`
# (exit 1 and "Unable to access" after the time), /data is writable, PATH=/proc/boot:/system/bin.
# VERIFY IN QNX 8.0: that the name_attach() paths below (/dev/name/local/wfs/...) are what the
# processes publish; until a real wfs-* binary runs, those waits just time out and warn.

CONF=${WFS_CONF:-/data/wfs/wfs.conf}
[ -r "$CONF" ] && . "$CONF"

WFS_START_WAIT_S=${WFS_START_WAIT_S:-5}
WFS_NET_IF=${WFS_NET_IF:-vtnet0}
WFS_NET_WAIT_S=${WFS_NET_WAIT_S:-20}
WFS_LOG_DIR=${WFS_LOG_DIR:-/data/wfs/log}
mkdir -p "$WFS_LOG_DIR" 2>/dev/null
# The draft wfs-armdrv reads the plant's address from WFS_HOST_ADDR (qnx/armdrv/main.c on
# draft/qnx-unverified, line 61); the ports it reads are WFS_PLANT_CMD_PORT and WFS_PLANT_STATE_PORT.
WFS_HOST_ADDR=${WFS_HOST_ADDR:-$WFS_HOST_IP}
export WFS_HOST_IP WFS_HOST_ADDR

started=""
skipped=""
failed=""

# w_up NAME [READY_PATH]: start wfs-NAME in the background with the arguments in WFS_ARGS_NAME.
w_up() {
    name=$1
    ready=$2
    bin=wfs-$name
    if ! command -v "$bin" >/dev/null 2>&1; then
        echo "wfs-start: $bin is not in this image, skipped"
        skipped="$skipped $name"
        return 1
    fi
    eval args=\$WFS_ARGS_$name
    # $args is split on purpose: it is a list of options.
    $bin $args >> "$WFS_LOG_DIR/$bin.log" 2>&1 &
    pid=$!
    if [ -n "$ready" ] && ! waitfor "$ready" "$WFS_START_WAIT_S" >/dev/null 2>&1; then
        echo "wfs-start: WARNING $bin did not publish $ready within $WFS_START_WAIT_S s"
    fi
    sleep 1
    if kill -0 "$pid" 2>/dev/null; then
        echo "wfs-start: $bin up (pid $pid)"
        started="$started $name"
    else
        echo "wfs-start: $bin EXITED at once; see $WFS_LOG_DIR/$bin.log"
        failed="$failed $name"
        return 1
    fi
}

# The processes talk to the plant over the network, and the image starts dhcpcd with -bq, so the
# address arrives a few seconds after boot. Verified: commands typed right after "Startup complete"
# in a stock guest failed with "Network is unreachable". Wait for an IPv4 address, then go on
# whether or not it came (the wait is bounded).
w_net() {
    n=0
    while [ "$n" -lt "$WFS_NET_WAIT_S" ]; do
        if ifconfig "$WFS_NET_IF" 2>/dev/null | grep -q 'inet [0-9]'; then
            echo "wfs-start: $WFS_NET_IF has an address after $n s"
            return 0
        fi
        sleep 1
        n=$((n + 1))
    done
    echo "wfs-start: WARNING no IPv4 address on $WFS_NET_IF after $WFS_NET_WAIT_S s"
    return 1
}

echo "wfs-start: host $WFS_HOST_IP, logs in $WFS_LOG_DIR"
w_net
w_up armdrv /dev/arm0
w_up safety /dev/name/local/wfs/safety
w_up ctrl /dev/name/local/wfs/ctrl
w_up scene /dev/name/local/wfs/scene
w_up eyes
w_up referee /dev/name/local/wfs/referee
w_up plan /dev/name/local/wfs/plan
w_up tree /world
# The read-only window on /world that the host dashboard reads. It only reads; it is not one of the
# nine processes and nothing waits for it.
w_up export
if [ "$WFS_START_ASK" = yes ]; then w_up ask; fi

echo "wfs-start: started:${started:- none} skipped:${skipped:- none} failed:${failed:- none}"
[ -z "$failed" ]
