#!/bin/sh
# tools/run_demo.sh -- boot the WorldFS QNX 8.0 image (built by tools/mkimage.sh) in QEMU.
#
# Runs on Linux or inside WSL2 (Ubuntu-24.04), not on Windows. QEMU only; nothing is certified.
#
#   tools/run_demo.sh              boot on this terminal; the guest console is this terminal.
#                                  Leave QEMU with: ctrl-a x    (the image's own banner says so)
#   tools/run_demo.sh --headless   boot in the background; console on <dir>/ser0.sock,
#                                  copy of everything it prints in <dir>/serial.log
#   tools/run_demo.sh --stop       stop the QEMU this script started (by its pid file only)
#   tools/run_demo.sh --status     is it running; the pid
#   tools/run_demo.sh --console [qemu_console.py args]   type into / read the headless console
#   add  --arch x86_64|aarch64le   to pick the image (ARCH in the environment does the same)
#
# Environment: ARCH           x86_64 (default) or aarch64le
#              WFS_QEMU_DIR   image directory (default $HOME/qemu-wfs/wfs-<arch>, made by mkimage.sh)
#              WFS_QEMU_RAM   guest RAM, default the image's own option (1G). Keep it at 2G or less.
#              WFS_QEMU_AARCH64  path of qemu-system-aarch64 when it is not on PATH
#              WFS_HOSTFWD    host-to-guest forwards for QEMU user networking, comma separated.
#                             Default udp::47002-:47002 (the plant's state replies). Empty = none.
#                             Another example: "tcp:127.0.0.1:8080-:8080"
set -u
here=$(cd "$(dirname "$0")" && pwd)
ARCH=${ARCH:-x86_64}
ACTION=run
HEADLESS=0
while [ $# -gt 0 ]; do
    case $1 in
    --arch) ARCH=${2:-}; shift 2 ;;
    --headless) HEADLESS=1; shift ;;
    --stop) ACTION=stop; shift ;;
    --status) ACTION=status; shift ;;
    --console) ACTION=console; shift; break ;;
    *) echo "run_demo: usage: run_demo.sh [--arch A] [--headless | --stop | --status | --console ARGS]" >&2
       exit 1 ;;
    esac
done
DIR=${WFS_QEMU_DIR:-$HOME/qemu-wfs/wfs-$ARCH}
PIDFILE=$DIR/qemu.pid
SOCK=$DIR/ser0.sock

die() { echo "run_demo: $*" >&2; exit 1; }

# Only ever signal the process this script started: the pid file must name a live process whose
# command line carries this image's kernel path. Other QEMUs on the machine are never touched.
our_pid() {
    [ -r "$PIDFILE" ] || return 1
    pid=$(cat "$PIDFILE" 2>/dev/null) || return 1
    [ -n "$pid" ] && [ -r "/proc/$pid/cmdline" ] || return 1
    tr '\0' ' ' < "/proc/$pid/cmdline" | grep -q -F "$DIR/output/ifs.bin" || return 1
    echo "$pid"
}

case $ACTION in
stop)
    pid=$(our_pid) || { echo "run_demo: no QEMU of ours is running (pid file $PIDFILE)"; exit 0; }
    kill "$pid" 2>/dev/null
    i=0
    while [ $i -lt 50 ] && [ -d "/proc/$pid" ]; do sleep 0.1; i=$((i + 1)); done
    [ -d "/proc/$pid" ] && die "pid $pid did not exit after SIGTERM; not escalating"
    rm -f "$PIDFILE" "$SOCK"
    echo "run_demo: stopped pid $pid"
    exit 0 ;;
status)
    if pid=$(our_pid); then echo "running pid=$pid dir=$DIR"; exit 0; fi
    echo "not running"; exit 1 ;;
console)
    t0=$(cat "$DIR/t0" 2>/dev/null || echo "")
    exec python3 "$here/qemu_console.py" "$SOCK" --log "$DIR/serial.log" ${t0:+--t0 "$t0"} "$@" ;;
esac

[ -r "$DIR/output/ifs.bin" ] && [ -r "$DIR/output/disk-qemu.vmdk" ] ||
    die "no $ARCH image in $DIR/output. Build it first: sh tools/mkimage.sh --arch $ARCH"
our_pid >/dev/null && die "already running (pid $(our_pid)); use --stop first"

# mkqnximage keeps its settings as shell assignments in local/options (RAM, CPUs, MAC address).
# Verified: <image dir>/local/options has OPT_RAM='1G' OPT_CPU='2' OPT_MACADDR='52:54:00:...'.
OPT_RAM=1G OPT_CPU=2 OPT_MACADDR=52:54:00:f4:67:74 OPT_AARCH64_VERSION=8
[ -r "$DIR/local/options" ] && . "$DIR/local/options"
# One virtual CPU by default. With two, the host can pause one virtual CPU on its own
# while the other runs, so wfs-ctrl, wfs-safety or wfs-armdrv looks silent to a peer that did not stop;
# measured 2026-12-11 (QEMU on the laptop, host at full load): spurious stops. With one, a stall stops
# every process together and wfs-safety credits the stalled time (WFS_SAFE_STALL_MS).
OPT_CPU=${WFS_QEMU_CPUS:-1}
RAM=${WFS_QEMU_RAM:-$OPT_RAM}

# mkimage.sh bakes the address of the plant's machine into the image (under WSL2 that is Windows, the
# WSL default gateway, which changes at every WSL boot). Say so when it no longer matches.
if [ -r "$DIR/local/host_ip" ] && [ -n "${WSL_DISTRO_NAME:-}" ]; then
    now_gw=$(ip route 2>/dev/null | awk '/^default/ {print $3; exit}')
    img_gw=$(cat "$DIR/local/host_ip")
    [ -z "$now_gw" ] || [ "$now_gw" = "$img_gw" ] || {
        echo "run_demo: WARNING the image addresses the plant at $img_gw but Windows is now $now_gw."
        echo "run_demo:   rebuild:  sh tools/mkimage.sh --arch $ARCH --no-build   (about 90 s)"
        echo "run_demo:   or edit WFS_HOST_IP in /data/wfs/wfs.conf on the target."
    } >&2
fi

# QEMU user-mode networking, so no root and no bridge is needed. The guest gets 10.0.2.15 by DHCP
# from QEMU and reaches the machine QEMU runs on as 10.0.2.2 (verified in a booted guest: ifconfig,
# netstat -rn, ping 10.0.2.2). mkqnximage's runimage uses a bridge netdev instead, which needs root
# set-up; that is why this script starts QEMU itself.
netdev="user,id=net0"
# The plant answers a command datagram to the sender's address at the fixed state port, not to the
# sender's own port (host/plant/bridges.py ArmLink.send_state). Behind QEMU's NAT that reply has
# nowhere to go unless the state port is forwarded to the guest. Measured: without this forward 0
# of 20 replies came back (the plant had received all 20); with it 4000 of 4000 did
# (results/qnx/qemu_bringup.md section 12). Set
# WFS_HOSTFWD to something else, or to an empty string for none. "udp::47002-:47002" listens on every
# address of the WSL machine, so only a plant on this virtual network can reach it.
WFS_HOSTFWD=${WFS_HOSTFWD-udp::${WFS_PLANT_STATE_PORT:-47002}-:${WFS_PLANT_STATE_PORT:-47002}}
for f in $(echo "$WFS_HOSTFWD" | tr ',' ' '); do netdev="$netdev,hostfwd=$f"; done

# The device lines below are copied from mkqnximage's own qemu/runimage script in the SDP
# ($QNX_HOST/../../common/mkqnximage/qemu/runimage), minus its bridge netdev.
case $ARCH in
x86_64)
    QEMU=qemu-system-x86_64
    # KVM when /dev/kvm is writable, as runimage decides: "--enable-kvm --cpu host" else "--cpu max".
    if [ -w /dev/kvm ]; then accel="--enable-kvm --cpu host"; else accel="--cpu max"; fi
    # virtio-net-pci because the image starts "io-sock ... -d vtnet_pci" (verified in
    # <image dir>/output/build/startup.sh, written by mkqnximage for --type=qemu --arch=x86_64).
    set -- -smp "$OPT_CPU" $accel -m "$RAM" \
        -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
        -netdev "$netdev" -device virtio-net-pci,netdev=net0,mac="$OPT_MACADDR" \
        -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 ;;
aarch64le)
    QEMU=${WFS_QEMU_AARCH64:-qemu-system-aarch64}
    command -v "$QEMU" >/dev/null 2>&1 || [ -x "$QEMU" ] ||
        die "qemu-system-aarch64 not found: install the qemu-system-arm package, or set WFS_QEMU_AARCH64"
    # Presets of mkqnximage option --aarch64-version, from its --help text.
    case $OPT_AARCH64_VERSION in
    8) mach="virt-4.2"; cpu=cortex-a57 ;;
    8.2) mach="virt-7.2"; cpu=cortex-a76 ;;
    9) mach="virt-8.2"; cpu=cortex-a710 ;;
    *) die "unknown OPT_AARCH64_VERSION $OPT_AARCH64_VERSION" ;;
    esac
    # No KVM: the host is x86, so this is full emulation and slower than the x86_64 image.
    # VERIFY IN QNX 8.0: the image starts "io-sock ... -m fdt -d vtnet_mmio" (startup.sh) and the
    # virtio MMIO devices are the ones in mkqnximage's runimage; this boots only once the package
    # com.qnx.qnx800.target.qemuvirt (startup-qemu-virt) is installed in the SDP.
    set -- -machine "$mach" -cpu "$cpu" -smp "$OPT_CPU" -m "$RAM" \
        -drive file=output/disk-qemu.vmdk,if=none,id=drv0 -device virtio-blk-device,drive=drv0 \
        -netdev "$netdev" -device virtio-net-device,netdev=net0,mac="$OPT_MACADDR" \
        -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-device,rng=rng0 ;;
*) die "unknown architecture $ARCH (x86_64 or aarch64le)" ;;
esac
command -v "$QEMU" >/dev/null 2>&1 || [ -x "$QEMU" ] || die "$QEMU is not installed"
set -- "$@" -kernel "$DIR/output/ifs.bin" -pidfile "$PIDFILE"

cd "$DIR" || die "cannot enter $DIR"
if [ $HEADLESS -eq 0 ]; then
    echo "run_demo: booting $DIR; leave QEMU with ctrl-a x"
    exec "$QEMU" "$@" -nographic -serial mon:stdio
fi

rm -f "$SOCK" "$DIR/serial.log"
date +%s.%N > "$DIR/t0"
# -daemonize returns once QEMU is set up; the console is a unix socket plus a log file of
# everything the guest prints, so a boot can be read back later.
"$QEMU" "$@" -daemonize -display none -monitor none \
    -chardev "socket,id=ser0,path=$SOCK,server=on,wait=off,logfile=$DIR/serial.log" \
    -serial chardev:ser0 > "$DIR/qemu.stdout" 2>&1 || { cat "$DIR/qemu.stdout" >&2; die "QEMU did not start"; }
echo "run_demo: started pid $(cat "$PIDFILE"), $ARCH, RAM $RAM, console socket $SOCK"
echo "run_demo: watch it boot with: sh tools/run_demo.sh --arch $ARCH --console --cmd 'pidin'"
