#!/bin/sh
# tools/evidence/build_image.sh -- build the EVIDENCE image: the WorldFS image of tools/mkimage.sh
# plus the tools that measure it, with the instrumented kernel named explicitly.
#
# Runs on Linux or inside WSL2 (Ubuntu-24.04) with QNX SDP 8.0. Not on Windows.
#
#   sh tools/evidence/build_image.sh [--arch x86_64] [--dir DIR] [--no-build]
#
#   --arch      x86_64 (default). The tracing kernel procnto-smp-instr exists for x86_64 in this SDP;
#               nothing here has been tried for aarch64le.
#   --dir       where the image is built. Default $HOME/qemu-wfs/evidence-<arch>: its own directory,
#               so it never touches the image another lane boots from $HOME/qemu-wfs/wfs-<arch>.
#   --no-build  pass --no-build to tools/mkimage.sh (use what build/<arch>/ already holds)
#
# What it does, in order (it does not edit tools/mkimage.sh; it calls it, then adds to its output):
#   1. sh tools/mkimage.sh --arch A --dir DIR   the normal image: our processes, data, wfs-start
#   2. builds wfs_timing_dump (tools/evidence/timing_dump.c + qnx/ctrl/timing.c) with qcc
#   3. adds to the image: /system/bin/wfs_timing_dump, /system/bin/ev_timing.sh, ev_trace.sh,
#      and /data/wfs/evidence.conf (wfs.conf with wfs-armdrv started in --loopback mode: no plant)
#   4. makes the boot NOT start the processes by itself (post_start.custom is emptied): the
#      evidence scripts start them, so what runs during a measurement is known
#   5. mkqnximage --proc=procnto-smp-instr, then --build. procnto-smp-instr is what mkqnximage
#      uses for this image by default (its help text: "procnto-smp-instr for the standard build");
#      the option is set here so the kernel is named in the build and not left to a default.
#   6. checks the built boot script really starts procnto-smp-instr and prints that line
#
# Environment: WFS_EVIDENCE_DIR (same as --dir), ARCH, QNX_ENV, and everything mkimage.sh reads.
set -u
if ! command -v mkqnximage >/dev/null 2>&1 && [ -z "${BASH_VERSION:-}" ]; then exec bash "$0" "$@"; fi
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
ARCH=${ARCH:-x86_64}
DIR=${WFS_EVIDENCE_DIR:-}
NOBUILD=""
die() { echo "evidence-image: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
    case $1 in
    --arch) ARCH=${2:-}; shift 2 ;;
    --dir) DIR=${2:-}; shift 2 ;;
    --no-build) NOBUILD="--no-build"; shift ;;
    *) die "unknown option $1 (see the top of this file)" ;;
    esac
done
[ -n "$DIR" ] || DIR=$HOME/qemu-wfs/evidence-$ARCH
case $ARCH in
x86_64) QTARGET=gcc_ntox86_64 ;;
*) die "only x86_64 is supported here: procnto-smp-instr was looked for in the x86_64 SDP only" ;;
esac

if ! command -v mkqnximage >/dev/null 2>&1; then
    ENVSH=${QNX_ENV:-$HOME/qnx800/qnxsdp-env.sh}
    [ -r "$ENVSH" ] || die "mkqnximage not found and $ENVSH is missing: install QNX SDP 8.0"
    # shellcheck disable=SC1090
    . "$ENVSH" >/dev/null 2>&1
fi
command -v mkqnximage >/dev/null 2>&1 || die "mkqnximage not on PATH"
command -v qcc >/dev/null 2>&1 || die "qcc not on PATH"
[ -f "$QNX_TARGET/$ARCH/boot/sys/procnto-smp-instr" ] ||
    die "the SDK has no $QNX_TARGET/$ARCH/boot/sys/procnto-smp-instr (the tracing kernel)"

# ---- 1. the normal image ---------------------------------------------------------------------
# shellcheck disable=SC2086
sh "$root/tools/mkimage.sh" --arch "$ARCH" --dir "$DIR" $NOBUILD || die "tools/mkimage.sh failed"
STAGE=$DIR-stage
[ -d "$STAGE/bin" ] || die "$STAGE/bin is missing after mkimage.sh"

# ---- 2. the evidence tools --------------------------------------------------------------------
(cd "$root" && qcc -V$QTARGET -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
    -Iqnx/common -Iqnx/ctrl -o "$STAGE/bin/wfs_timing_dump" tools/evidence/timing_dump.c \
    qnx/ctrl/timing.c) || die "wfs_timing_dump did not build"
(cd "$root" && qcc -V$QTARGET -std=c11 -D_QNX_SOURCE -Wall -Wextra -Werror -O2 \
    -o "$STAGE/bin/tick_probe" tools/evidence/tick_probe.c) || die "tick_probe did not build"
for s in ev_timing.sh ev_trace.sh; do
    tr -d '\r' < "$here/guest/$s" > "$STAGE/bin/$s" || die "cannot stage $s"
done
tr -d '\r' < "$root/tools/trace_mv.sh" > "$STAGE/bin/trace_mv.sh" || die "cannot stage trace_mv.sh"
# The same wfs.conf as the image's, but the arm driver runs against its own loopback arm.
sed 's|^WFS_ARGS_armdrv=.*|WFS_ARGS_armdrv=--loopback|' "$STAGE/data/wfs.conf" > "$STAGE/data/evidence.conf"
grep -q '^WFS_ARGS_armdrv=--loopback$' "$STAGE/data/evidence.conf" || die "could not set --loopback"
# wfs-scene reads its places from a file whose default path the image does not carry, so the
# evidence image carries data/worldfs.places and names it. Without it wfs-scene exits and /world
# is never mounted (wfs-tree: "a service behind /world is not ready; not mounting").
cp "$root/data/worldfs.places" "$STAGE/data/worldfs.places" || die "no data/worldfs.places"
grep -v '^WFS_ARGS_scene=' "$STAGE/data/evidence.conf" > "$STAGE/data/evidence.conf.new" &&
    echo 'WFS_ARGS_scene="--classes /data/wfs/class_properties.csv --places /data/wfs/worldfs.places"' \
        >> "$STAGE/data/evidence.conf.new" && mv "$STAGE/data/evidence.conf.new" "$STAGE/data/evidence.conf" ||
    die "could not set the scene arguments"

# ---- 3. snippets -----------------------------------------------------------------------------
cd "$DIR" || die "cannot enter $DIR"
for f in wfs_timing_dump tick_probe ev_timing.sh ev_trace.sh trace_mv.sh; do
    echo "[uid=0 gid=0 perms=0555] bin/$f=$STAGE/bin/$f" >> local/snippets/system_files.custom
done
echo "[uid=0 gid=0 perms=0644 dperms=0755] wfs/evidence.conf=$STAGE/data/evidence.conf" \
    >> local/snippets/data_files.custom
echo "[uid=0 gid=0 perms=0644 dperms=0755] wfs/worldfs.places=$STAGE/data/worldfs.places" \
    >> local/snippets/data_files.custom
# Boot to a prompt and stop: the measurement scripts start the processes.
echo "# evidence image: wfs-start is run by hand (ev_timing.sh, ev_trace.sh)" > local/snippets/post_start.custom

# ---- 4. the kernel, named -----------------------------------------------------------------------
mkqnximage --proc=procnto-smp-instr >/dev/null 2>&1 || die "mkqnximage rejected --proc=procnto-smp-instr"
mkqnximage --build || die "mkqnximage --build failed; read the message above"
[ -r output/ifs.bin ] && [ -r output/disk-qemu.vmdk ] || die "no image in $DIR/output"

# ---- 5. check what was built ---------------------------------------------------------------------
echo "evidence-image: kernel line in output/build/ifs.build:"
grep -n "procnto" output/build/ifs.build | sed 's/^/evidence-image:   /'
grep -q "procnto-smp-instr" output/build/ifs.build || die "the built boot script does not start procnto-smp-instr"
grep -q "ev_timing.sh" output/build/system.build || die "ev_timing.sh is not in the system partition"
grep -q "wfs_timing_dump" output/build/system.build || die "wfs_timing_dump is not in the system partition"
grep -q "tick_probe" output/build/system.build || die "tick_probe is not in the system partition"
echo "evidence-image: ready in $DIR/output (x86_64, instrumented kernel, wfs-start NOT run at boot)"
echo "evidence-image: boot it with: WFS_QEMU_DIR=$DIR WFS_HOSTFWD= sh tools/run_demo.sh --arch $ARCH --headless"
