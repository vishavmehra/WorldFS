#!/bin/bash
# ports/mujoco-qnx/ram_image_aarch64le.sh [--plant CMDS | --arm N] <bundle.tar> <result-dir> [steps]
#
# Runs mjtest in a QNX 8.0 aarch64le guest (QEMU "virt", full emulation, no KVM) and writes one
# file per step count to <result-dir>/aarch64le_<steps>.txt, in the format mjref.py compares.
#
# With --plant CMDS (a command file from plant/plantcheck.py) it runs wfs-plant instead: the image
# also carries the network stack, the guest brings up a virtio-net device with the address that
# QEMU's user-mode network gives a guest (10.0.2.15), a host UDP port is forwarded to the plant,
# and plant/plantcheck.py drives the plant with CMDS from this host. The states it answers are
# written to <result-dir>/aarch64le_plant_states.txt (compare them with the host plant's). Names in
# WFS_RAM_POSE_OBJECTS (space separated, e.g. "gear") are asked for after the last command, through
# the plant's pose message (plant/pose_msg.h); their poses are appended to that file.
#
# With --arm N the image runs the plant and the real arm driver together, all in the guest and
# nothing on this host: io-sock with the loopback interface, wfs-plant bound to 127.0.0.1,
# wfs-armdrv (the repository's qnx/armdrv, resource manager /dev/arm0) started with
# WFS_HOST_ADDR=127.0.0.1, then armprobe (plant/armprobe.c) writes N hold-park-pose commands
# through /dev/arm0 and waits for each tick's state. Each command thus crosses the driver, the UDP
# link and one plant step. The guest's console output goes to <result-dir>/aarch64le_serial.txt.
#
# Why a RAM image: this SDP's aarch64le target has no disk driver (devb-virtio is not installed;
# mkqnximage warns "Host file 'sbin/devb-virtio' missing"), so mkqnximage's image cannot reach its
# system partition. Instead this script builds a boot image with mkifs that carries everything:
# the C library, libc++, libmujoco.so, the program, the scene bundle, a serial console and one
# script that runs it and prints to the console. No disk. The guest's output is the QEMU serial
# log, read back here.
#
# Needs: the SDP (QNX_SDP, default $HOME/qnx800), qemu-system-aarch64, and a finished
# `build.sh aarch64le` (WFS_PORTS_DIR, default $HOME/ports). Starts one QEMU and stops only it.
# Environment: WFS_RAM_TIMEOUT_S (default 1800) limits the wait for the guest to finish;
# WFS_RAM_FWD_PORT (47411) and WFS_RAM_STATE_PORT (47412) are the host ports --plant uses.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
USAGE="usage: ram_image_aarch64le.sh [--plant CMDS | --arm N] <bundle.tar> <result-dir> [steps]"
PLANT=
ARM=
if [ "${1:-}" = --plant ]; then PLANT=${2:?$USAGE}; shift 2; fi
if [ "${1:-}" = --arm ]; then ARM=${2:?$USAGE}; shift 2; fi
case "$ARM" in *[!0-9]*) echo "$USAGE" >&2; exit 2 ;; esac
[ -z "$PLANT" ] || [ -z "$ARM" ] || { echo "$USAGE" >&2; exit 2; }
NETMODE=$PLANT$ARM        # non-empty when the image needs the network stack
BUNDLE=${1:?$USAGE}
RESULT=${2:?$USAGE}
shift 2
STEPS=${*:-"1 10 100 1000"}
read -r -a OBJS <<< "${WFS_RAM_POSE_OBJECTS:-}"
PORTS=${WFS_PORTS_DIR:-$HOME/ports}
TIMEOUT=${WFS_RAM_TIMEOUT_S:-1800}
FWD=${WFS_RAM_FWD_PORT:-47411}
SPORT=${WFS_RAM_STATE_PORT:-47412}
W=$PORTS/ram-aarch64le
OUT=$PORTS/out-aarch64le
die() { printf 'ram_image: %s\n' "$*" >&2; exit 1; }

[ -f "$OUT/lib/libmujoco.so.4.1.0" ] && [ -f "$OUT/bin/mjtest" ] && [ -f "$OUT/bin/wfs-plant" ] ||
    die "run build.sh aarch64le first ($OUT)"
[ -z "$ARM" ] || { [ -f "$OUT/bin/wfs-armdrv" ] && [ -f "$OUT/bin/armprobe" ]; } ||
    die "run build.sh aarch64le first: wfs-armdrv and armprobe are missing ($OUT/bin)"
[ -z "$PLANT" ] || [ -f "$PLANT" ] || die "no command file $PLANT"
command -v qemu-system-aarch64 > /dev/null || die "qemu-system-aarch64 not found"
if [ -z "${QNX_HOST:-}" ]; then
    # shellcheck disable=SC1091
    . "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" > /dev/null 2>&1
fi
[ -n "${QNX_TARGET:-}" ] || die "QNX_TARGET not set"
T=$QNX_TARGET/aarch64le
for f in boot/sys/startup-qemu-virt boot/sys/procnto-smp-instr; do
    [ -e "$T/$f" ] || die "$T/$f is missing (SDP package com.qnx.qnx800.target.qemuvirt)"
done

rm -rf "$W"; mkdir -p "$W/bundle" "$RESULT"
tar -xmf "$BUNDLE" -C "$W/bundle"

# The script the guest runs on its serial console.
{
    echo '#!/bin/sh'
    echo 'echo MJ_START'
    echo 'uname -a'
    echo 'cd /mj'
    echo 'export LD_LIBRARY_PATH=/proc/boot:/mj/lib'
    if [ -n "$NETMODE" ]; then
        # What the SDP's own start-up does for this board (slogger2 first, which io-sock needs;
        # then io-sock with the virtio-net MMIO driver, if_up, ifconfig), with the fixed address
        # instead of dhcp.
        echo 'slogger2'
        echo 'waitfor /dev/slog 20'
        echo 'random'              # io-sock exits without /dev/random
        echo 'waitfor /dev/random 20'
        echo 'io-sock -m fdt -d vtnet_mmio'
        echo 'pidin arg'
        echo 'slog2info'
        echo 'if_up -p -r 20 vtnet0'
        echo 'ifconfig vtnet0 inet 10.0.2.15 netmask 255.255.255.0 up'
        echo 'ifconfig vtnet0'
    fi
    if [ -n "$PLANT" ]; then
        echo "/mj/bin/wfs-plant --scene /mj/data/scene.xml --bind 0.0.0.0 --state-port $SPORT" \
            "--exit-after $(($(wc -l < "$PLANT") + ${#OBJS[@]}))"
        echo 'echo MJ_END plant rc=$?'
    fi
    if [ -n "$ARM" ]; then
        # Plant and driver talk over the loopback interface. The plant's banner goes to a file in
        # /dev/shmem; the script waits for it, so the first command is not sent before the plant
        # listens (UDP would drop it). Plant and driver are stopped with kill when armprobe ends.
        # No command substitution or pipe here: this image has no pipe service, and ksh stops with
        # "can't create pipe - try again" at the first one.
        echo 'ifconfig lo0 inet 127.0.0.1 netmask 255.0.0.0 up'
        echo 'ifconfig lo0'
        echo '/mj/bin/wfs-plant --scene /mj/data/scene.xml --bind 127.0.0.1 2> /dev/shmem/plant.log &'
        echo 'PLANT_PID=$!'
        echo 'i=0'
        echo 'while [ ! -s /dev/shmem/plant.log ] && [ $i -lt 600 ]; do sleep 1; i=$((i + 1)); done'
        echo 'echo "MJ_PLANT_UP after ${i}s"'
        echo 'while read l; do echo "$l"; done < /dev/shmem/plant.log'
        echo 'WFS_HOST_ADDR=127.0.0.1 /mj/bin/wfs-armdrv &'
        echo 'ARMDRV_PID=$!'
        echo 'waitfor /dev/arm0 60'
        echo 'echo MJ_ARMDRV_UP'
        echo 'pidin arg'
        echo "/mj/bin/armprobe $ARM"
        echo 'echo MJ_END armprobe rc=$?'
        echo 'kill $ARMDRV_PID $PLANT_PID'
        echo 'echo MJ_END armdrv-and-plant stopped'
    fi
    for n in $([ -n "$NETMODE" ] || echo "$STEPS"); do
        echo "echo MJ_RUN $n"
        echo "LD_LIBRARY_PATH=/proc/boot:/mj/lib /mj/bin/mjtest /mj/data/scene.xml $n"
        echo "echo MJ_END $n rc=\$?"
    done
    echo 'echo MJ_DONE'
} > "$W/run.sh"

# The boot image. Same boot section and serial driver line as mkqnximage's own ifs.build for this
# target (startup-qemu-virt, procnto-smp-instr, devc-serpl011 at 0x9000000 irq 33). Files with an
# absolute destination (/mj/...) are visible at that path in the guest.
{
    cat << HDR
[search=$T:$T/boot/sys:$QNX_TARGET:.]
[+dupignore]
[+optional]
[uid=0 gid=0 dperms=0555 perms=0555]
[image=0x40080000]
[virtual=aarch64le,raw ] boot = {
    startup-qemu-virt
    PATH=/proc/boot
    LD_LIBRARY_PATH=/proc/boot:/mj/lib
    [+keeplinked uid=0 gid=0 perms=0700 ] LDQNX=/proc/boot/ldqnx-64.so.2 CONFIG_PATH=/proc/boot procnto-smp-instr -mr -d 0777 -u 0777
}
[+script] startup-script = {
    TERM=qansi
    HOME=/
    devc-serpl011 -e -F 0x9000000,33
    waitfor /dev/ser1
    display_msg "RAM image up"
    on -d -t /dev/ser1 ksh /proc/boot/run.sh
}
run.sh=$W/run.sh
bin/on
bin/waitfor
bin/ksh
[type=link] sh=ksh
sbin/devc-serpl011
usr/bin/toybox
[type=link] echo=toybox
[type=link] uname=toybox
[-autolink]
lib/libc.so.6
usr/lib/ldqnx-64.so.2
lib/libgcc_s.so.1
lib/libm.so.3
lib/libsecpol.so.1
lib/libfsnotify.so.1
usr/lib/libz.so.2
usr/lib/libc++.so.2.0
[type=link] libc++.so.2=libc++.so.2.0
[type=link] /bin/ksh=/proc/boot/ksh
[type=link] /bin/sh=/proc/boot/ksh
[perms=0555] /mj/lib/libmujoco.so.4.1.0=$OUT/lib/libmujoco.so.4.1.0
[perms=0555] /mj/bin/mjtest=$OUT/bin/mjtest
[perms=0555] /mj/bin/wfs-plant=$OUT/bin/wfs-plant
HDR
    [ -z "$ARM" ] || cat << ARMFILES
[perms=0555] /mj/bin/wfs-armdrv=$OUT/bin/wfs-armdrv
[perms=0555] /mj/bin/armprobe=$OUT/bin/armprobe
[type=link] sleep=toybox
ARMFILES
    # Network stack (what the SDP's own image uses for this board, minus dhcp and the PCI parts).
    [ -z "$NETMODE" ] || cat << NET
usr/sbin/random
usr/lib/libqcrypto.so.1.0
usr/lib/libcrypto.so.3
lib/dll/qcrypto-openssl-3.so
lib/libqh.so.1
lib/libregex.so.1
[uid=0 gid=0 perms=0444] /etc/qcrypto.conf = {
openssl-3 tags=*
}
bin/slogger2
bin/slog2info
bin/pidin
lib/libslog2parse.so.1
sbin/io-sock
sbin/ifconfig
usr/sbin/if_up
lib/libsocket.so.4
lib/libslog2.so.1
lib/libjail.so.1
usr/lib/libexpat.so.2
usr/lib/libfdt.so.1
lib/dll/mods-fdt.so
lib/dll/devs-vtnet_mmio.so
NET
    (cd "$W/bundle" && find . -type f | sed 's#^\./##' | sort) |
        while read -r f; do echo "[perms=0444] /mj/$f=$W/bundle/$f"; done
} > "$W/ram.build"
(cd "$W" && mkifs ram.build "$W/ifs.bin" > "$W/mkifs.log" 2>&1) ||
    { tail -5 "$W/mkifs.log"; die "mkifs failed"; }
printf 'ram_image: boot image %s bytes\n' "$(wc -c < "$W/ifs.bin")"

# Boot. Machine and CPU are the presets of mkqnximage option --aarch64-version=8.
rm -f "$W/serial.log" "$W/qemu.pid"
NET=()
[ -z "$PLANT" ] || NET=(-netdev "user,id=net0,hostfwd=udp:127.0.0.1:$FWD-:47001"
                        -device virtio-net-device,netdev=net0)
[ -z "$ARM" ] || NET=(-netdev user,id=net0 -device virtio-net-device,netdev=net0)
setsid qemu-system-aarch64 -machine virt-4.2 -cpu cortex-a57 -smp 2 -m 1G -display none \
    -monitor none -serial "file:$W/serial.log" -kernel "$W/ifs.bin" -pidfile "$W/qemu.pid" \
    ${NET[@]+"${NET[@]}"} -no-reboot -daemonize < /dev/null > "$W/qemu.stdout" 2>&1
stop_qemu() { [ -r "$W/qemu.pid" ] && kill "$(cat "$W/qemu.pid")" 2> /dev/null || true; }
trap stop_qemu EXIT
waited=0
wait_for() {   # wait_for <pattern>: until the serial log has it (or TIMEOUT)
    until grep -q "$1" "$W/serial.log" 2> /dev/null; do
        sleep 5; waited=$((waited + 5))
        [ "$waited" -lt "$TIMEOUT" ] ||
            die "guest did not reach '$1' in ${TIMEOUT}s (log: $W/serial.log)"
    done
}
if [ -n "$PLANT" ]; then
    wait_for 'lockstep'      # the plant's banner: it is listening
    printf 'ram_image: plant is up after about %s s; driving it with %s\n' "$waited" "$PLANT"
    python3 -I "$HERE/plant/plantcheck.py" drive "$PLANT" 127.0.0.1 "$FWD" "$SPORT" \
        ${OBJS[@]+"${OBJS[@]}"} > "$RESULT/aarch64le_plant_states.txt" || { tr -d '\r' < "$W/serial.log" |
        tail -20; die "driving the plant failed"; }
fi
wait_for '^MJ_DONE'
printf 'ram_image: guest finished after about %s s of waiting (QEMU full emulation)\n' "$waited"

tr -d '\r' < "$W/serial.log" > "$RESULT/aarch64le_serial.txt"
for n in $([ -n "$NETMODE" ] || echo "$STEPS"); do
    awk -v n="$n" '$1=="MJ_RUN" && $2==n {on=1; next} $1=="MJ_END" && $2==n {on=0}
        on && ($1=="version"||$1=="model"||$1=="steps"||$1=="qpos"||$1=="qvel"||$1=="wall_s")' \
        "$RESULT/aarch64le_serial.txt" > "$RESULT/aarch64le_$n.txt"
    printf 'ram_image: steps %s -> %s lines\n' "$n" "$(wc -l < "$RESULT/aarch64le_$n.txt")"
done
grep -E '^(QNX|MJ_|plant:|armprobe:|wfs-armdrv:)|inet ' "$RESULT/aarch64le_serial.txt"
