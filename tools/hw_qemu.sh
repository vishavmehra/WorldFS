#!/bin/sh
# tools/hw_qemu.sh -- run wfs-armdrv --hw in a QNX QEMU guest on the EMULATED servo board.
#
# Linux or WSL2 only. Nothing here touches a real servo, a real serial port or a real arm: the
# board is host/hwemu/servo_emu.py, served over TCP by host/hwemu/serve.py, and QEMU connects the
# guest's SECOND serial port to it (/dev/ser2; /dev/ser1 is the console of the image, so the driver
# must not be pointed at it). The numbers it prints are QEMU numbers, not QNX guarantees.
#
#   sh tools/mkimage.sh --arch x86_64 --arm-link hw --dir "$HOME/qemu-wfs/hw-x86_64"   (once)
#   sh tools/hw_qemu.sh up       start serve.py, boot the image with -serial to it
#   sh tools/hw_qemu.sh test     sync, a goal and the fault latch, typed into the guest
#   sh tools/hw_qemu.sh serve-restart   a fresh board (the guest stays up; its port reconnects)
#   sh tools/hw_qemu.sh fault   make servo 4 of the board report an overload (SIGUSR1 to serve.py)
#   sh tools/hw_qemu.sh rtt      ping the board from the guest and time the replies (stops the driver)
#   sh tools/hw_qemu.sh down     stop the QEMU and the serve.py this script started, nothing else
#   sh tools/hw_qemu.sh con ARGS...   qemu_console.py arguments, for example --attach --cmd 'pidin'
#
# Environment: WFS_QEMU_DIR  the image directory (default $HOME/qemu-wfs/hw-x86_64)
#              WFS_HW_PORT   TCP port of serve.py on 127.0.0.1 (default 47010)
# Logs: <dir>/hwemu.log (what the board saw, one line every 2 s), <dir>/serial.log (the console).
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
DIR=${WFS_QEMU_DIR:-$HOME/qemu-wfs/hw-x86_64}
PORT=${WFS_HW_PORT:-47010}
ARCH=x86_64
PIDFILE=$DIR/hwemu.pid
die() { echo "hw_qemu: $*" >&2; exit 1; }

serve_pid() {
    [ -r "$PIDFILE" ] || return 1
    p=$(cat "$PIDFILE" 2>/dev/null) || return 1
    [ -n "$p" ] && [ -r "/proc/$p/cmdline" ] || return 1
    tr '\0' ' ' < "/proc/$p/cmdline" | grep -q -F "hwemu/serve.py" || return 1
    echo "$p"
}

con() { WFS_QEMU_DIR=$DIR sh "$here/run_demo.sh" --arch $ARCH --console "$@"; }
step() { echo; echo "hw_qemu: ---- $* ----"; }

# The board. A fresh one every time: servos parked, torque off, no error. QEMU's chardev reconnects.
serve_up() {
    serve_pid >/dev/null && die "serve.py is already running (pid $(serve_pid)); use serve-restart"
    mkdir -p "$DIR"
    # nohup: serve.py must outlive the shell that started it.
    nohup python3 "$root/host/hwemu/serve.py" --listen 127.0.0.1:"$PORT" --report-s 2 \
        > "$DIR/hwemu.log" 2>&1 < /dev/null &
    echo $! > "$PIDFILE"
    sleep 1
    serve_pid >/dev/null || { cat "$DIR/hwemu.log" >&2; die "serve.py did not start"; }
}

serve_down() {
    if p=$(serve_pid); then kill "$p" && echo "hw_qemu: stopped serve.py pid $p"; sleep 1; fi
    rm -f "$PIDFILE"
}

up() {
    [ -r "$DIR/output/ifs.bin" ] || die "no image in $DIR/output: sh tools/mkimage.sh --arch $ARCH --arm-link hw --dir $DIR"
    grep -q '^WFS_ARM_LINK=hw$' "$DIR-stage/data/wfs.conf" 2>/dev/null ||
        echo "hw_qemu: note: the staged wfs.conf does not say WFS_ARM_LINK=hw; was the image built with --arm-link hw?"
    serve_up
    # run_demo.sh looks the QEMU binary up by name on PATH. A shim ahead of it adds the second
    # serial port as one more -serial option, which comes after the console's, so it is COM2.
    # nodelay: do not let Nagle hold a few-byte reply; reconnect: survive a serve.py restart.
    mkdir -p "$DIR/shim"
    real=$(command -v qemu-system-x86_64) || die "qemu-system-x86_64 is not installed"
    cat > "$DIR/shim/qemu-system-x86_64" <<EOF
#!/bin/sh
exec "$real" "\$@" -chardev socket,id=hwser,host=127.0.0.1,port=$PORT,reconnect=1,nodelay=on -serial chardev:hwser
EOF
    chmod +x "$DIR/shim/qemu-system-x86_64"
    PATH="$DIR/shim:$PATH" WFS_QEMU_DIR=$DIR sh "$here/run_demo.sh" --arch $ARCH --headless || die "QEMU did not start"
}

down() {
    WFS_QEMU_DIR=$DIR sh "$here/run_demo.sh" --arch $ARCH --stop
    serve_down
}

fault() {
    p=$(serve_pid) || die "serve.py is not running"
    kill -USR1 "$p"
    sleep 1
    tail -n 2 "$DIR/hwemu.log"
}

# The boot is over when the console says so. (qemu_console.py would wait for this too, but it looks
# for the prompt at the start of a line, which the start-up messages interleave with.)
wait_boot() {
    i=0
    while [ $i -lt 180 ]; do
        grep -q 'Startup complete' "$DIR/serial.log" 2>/dev/null && { sleep 1; return 0; }
        sleep 1
        i=$((i + 1))
    done
    die "the guest did not finish booting in 180 s (see $DIR/serial.log)"
}

# How long after the last byte of a request the board's reply starts to arrive, in the guest.
# Stops the driver first: two readers of one serial port would steal each other's bytes.
rtt() {
    step "serial round trip: ping the board from the guest"
    con --attach --cmd 'slay wfs-armdrv' --cmd 'ser_rtt /dev/ser2 -n 300'
    tail -n 1 "$DIR/hwemu.log"
}

test_run() {
    serve_pid >/dev/null || die "serve.py is not running: sh tools/hw_qemu.sh up"
    wait_boot
    step "what the guest started (wfs-start, from the image's wfs.conf)"
    con --attach --cmd 'cat /data/wfs/log/wfs-armdrv.log' --cmd 'pidin -p wfs-armdrv' \
        --cmd 'ls -l /dev/arm0 /dev/ser1 /dev/ser2' --cmd 'stty -a < /dev/ser2 | grep -E "icanon|echo|baud"' \
        --cmd 'head -3 /etc/worldfs-hw.cal'
    step "sync: restart the driver and time it, then the state it publishes"
    con --attach --cmd 'slay wfs-armdrv' --cmd 'sleep 1' \
        --cmd 'WFS_ARM_TTY=/dev/ser2 wfs-armdrv --hw > /data/wfs/log/hw-run.log 2>&1 &' \
        --cmd 'time waitfor /dev/arm0 30' --cmd 'cat /data/wfs/log/hw-run.log' --cmd 'arm_probe status' \
        --cmd 'arm_probe state' --cmd 'arm_probe watch 5'
    tail -n 2 "$DIR/hwemu.log"
    step "a goal: enable, then joint 2 up 0.05 rad and back, through the arm device"
    con --attach --cmd 'arm_probe enable' --cmd 'arm_probe nudge 2 0.05 1' --cmd 'arm_probe nudge 2 -0.05 1'
    tail -n 2 "$DIR/hwemu.log"
    step "the fault latch: servo 4 reports an overload"
    fault
    con --attach --cmd 'arm_probe watch 2' --cmd 'arm_probe state' --cmd 'arm_probe nudge 2 0.02 0.5' \
        --cmd 'arm_probe status'
    tail -n 3 "$DIR/hwemu.log"
}

case ${1:-} in
up) up ;;
test) test_run ;;
fault) fault ;;
rtt) rtt ;;
serve-restart) serve_down; serve_up ;;
down) down ;;
con) shift; con "$@" ;;
*) sed -n '2,22p' "$0"; exit 2 ;;
esac
