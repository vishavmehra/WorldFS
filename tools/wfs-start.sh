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
WFS_SITE=${WFS_SITE:-/data/wfs}
WFS_ARM_TRIES=${WFS_ARM_TRIES:-15}
mkdir -p "$WFS_LOG_DIR" 2>/dev/null
# wfs-scene keeps its name table in /var/worldfs and wfs-tree appends the audit log in /var/log.
# /var is a link into the writable /data partition in this image (checked with ls -l).
mkdir -p /var/worldfs /var/log 2>/dev/null
# wfs-tree reads the site rules from here and pushes them to the referee at start.
WFS_RULES_FILE=${WFS_RULES_FILE:-$WFS_SITE/site.rules}
export WFS_RULES_FILE
# wfs-armdrv reads the plant's address and ports from these variables (qnx/armdrv/main.c open_link).
# A port variable that is set but empty would read as port 0, so only a non-empty one is exported.
WFS_HOST_ADDR=${WFS_HOST_ADDR:-$WFS_HOST_IP}
export WFS_HOST_IP WFS_HOST_ADDR
[ -n "${WFS_PLANT_CMD_PORT:-}" ] && export WFS_PLANT_CMD_PORT
[ -n "${WFS_PLANT_STATE_PORT:-}" ] && export WFS_PLANT_STATE_PORT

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
# Start-up gap: the plant sends states only to a peer it has heard a command from, and until a
# state arrives nothing in the image sends one. wfs-armdrv now greets the plant itself
# (sim_backend_hello); WFS_PRIME_PLANT=yes sends three hold-at-park commands from plant_probe
# first, for an image whose wfs-armdrv does not. The probe exits before wfs-armdrv binds the
# state port.
if [ "${WFS_PRIME_PLANT:-no}" = yes ] && command -v plant_probe >/dev/null 2>&1; then
    plant_probe "$WFS_HOST_IP" -n 3 -f 0 -c "${WFS_PLANT_CMD_PORT:-47001}" -s "${WFS_PLANT_STATE_PORT:-47002}" \
        > "$WFS_LOG_DIR/plant_prime.log" 2>&1
    echo "wfs-start: plant primed (see plant_prime.log)"
fi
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

# Arm the workspace. wfs-safety starts with the stop latched and the tree in observe mode; the
# design leaves the release to an operator (technical-doc 7.3 step 8). With WFS_AUTO_ARM=yes this
# script asks for it: wfs-safety still decides, and refuses while the arm is out of limits or the
# controller is silent. Bounded retries, because the first states take a moment.
if [ "${WFS_AUTO_ARM:-no}" = yes ] && command -v wfs >/dev/null 2>&1 && [ -e /world/.wfs/estop ]; then
    n=0
    while [ "$n" -lt "$WFS_ARM_TRIES" ]; do
        if wfs clear >/dev/null 2>&1; then break; fi
        sleep 1
        n=$((n + 1))
    done
    wfs mode act >/dev/null 2>&1
    echo "wfs-start: stop file reads $(cat /world/.wfs/estop 2>/dev/null) after $n retries (0 = released), mode $(cat /world/.wfs/mode 2>/dev/null)"
fi

echo "wfs-start: started:${started:- none} skipped:${skipped:- none} failed:${failed:- none}"
[ -z "$failed" ]
