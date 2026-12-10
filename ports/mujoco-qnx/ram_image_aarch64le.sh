#!/bin/bash
# ports/mujoco-qnx/ram_image_aarch64le.sh <bundle.tar> <result-dir> [steps ...]
#
# Runs mjtest in a QNX 8.0 aarch64le guest (QEMU "virt", full emulation, no KVM) and writes one
# file per step count to <result-dir>/aarch64le_<steps>.txt, in the format mjref.py compares.
#
# Why a RAM image: this SDP's aarch64le target has no disk driver (devb-virtio is not installed;
# mkqnximage warns "Host file 'sbin/devb-virtio' missing"), so mkqnximage's image cannot reach its
# system partition. Instead this script builds a boot image with mkifs that carries everything:
# the C library, libc++, libmujoco.so, mjtest, the scene bundle, a serial console and one script
# that runs mjtest and prints to the console. No network, no disk. The guest's output is the QEMU
# serial log, read back here.
#
# Needs: the SDP (QNX_SDP, default $HOME/qnx800), qemu-system-aarch64, and a finished
# `build.sh aarch64le` (WFS_PORTS_DIR, default $HOME/ports). Starts one QEMU and stops only it.
# Environment: WFS_RAM_TIMEOUT_S (default 1800) limits the wait for the guest to finish.
set -eu
BUNDLE=${1:?usage: ram_image_aarch64le.sh <bundle.tar> <result-dir> [steps ...]}
RESULT=${2:?usage: ram_image_aarch64le.sh <bundle.tar> <result-dir> [steps ...]}
shift 2
STEPS=${*:-"1 10 100 1000"}
PORTS=${WFS_PORTS_DIR:-$HOME/ports}
TIMEOUT=${WFS_RAM_TIMEOUT_S:-1800}
W=$PORTS/ram-aarch64le
OUT=$PORTS/out-aarch64le
die() { printf 'ram_image: %s\n' "$*" >&2; exit 1; }

[ -f "$OUT/lib/libmujoco.so.4.1.0" ] && [ -f "$OUT/bin/mjtest" ] ||
    die "run build.sh aarch64le first ($OUT)"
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
    for n in $STEPS; do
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
[type=link] waitfor=on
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
HDR
    (cd "$W/bundle" && find . -type f | sed 's#^\./##' | sort) |
        while read -r f; do echo "[perms=0444] /mj/$f=$W/bundle/$f"; done
} > "$W/ram.build"
(cd "$W" && mkifs ram.build "$W/ifs.bin" > "$W/mkifs.log" 2>&1) ||
    { tail -5 "$W/mkifs.log"; die "mkifs failed"; }
printf 'ram_image: boot image %s bytes\n' "$(wc -c < "$W/ifs.bin")"

# Boot. Machine and CPU are the presets of mkqnximage option --aarch64-version=8.
rm -f "$W/serial.log" "$W/qemu.pid"
setsid qemu-system-aarch64 -machine virt-4.2 -cpu cortex-a57 -smp 2 -m 1G -display none \
    -monitor none -serial "file:$W/serial.log" -kernel "$W/ifs.bin" -pidfile "$W/qemu.pid" \
    -no-reboot -daemonize < /dev/null > "$W/qemu.stdout" 2>&1
stop_qemu() { [ -r "$W/qemu.pid" ] && kill "$(cat "$W/qemu.pid")" 2> /dev/null || true; }
trap stop_qemu EXIT
waited=0
until grep -q '^MJ_DONE' "$W/serial.log" 2> /dev/null; do
    sleep 5; waited=$((waited + 5))
    [ "$waited" -lt "$TIMEOUT" ] || die "guest did not finish in ${TIMEOUT}s (log: $W/serial.log)"
done
printf 'ram_image: guest finished after about %s s of waiting (QEMU full emulation)\n' "$waited"

tr -d '\r' < "$W/serial.log" > "$RESULT/aarch64le_serial.txt"
for n in $STEPS; do
    awk -v n="$n" '$1=="MJ_RUN" && $2==n {on=1; next} $1=="MJ_END" && $2==n {on=0}
        on && ($1=="version"||$1=="model"||$1=="steps"||$1=="qpos"||$1=="qvel"||$1=="wall_s")' \
        "$RESULT/aarch64le_serial.txt" > "$RESULT/aarch64le_$n.txt"
    printf 'ram_image: steps %s -> %s lines\n' "$n" "$(wc -l < "$RESULT/aarch64le_$n.txt")"
done
grep -E '^(QNX|MJ_END)' "$RESULT/aarch64le_serial.txt"
