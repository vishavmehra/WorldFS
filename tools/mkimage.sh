#!/bin/sh
# tools/mkimage.sh -- build the bootable QNX 8.0 QEMU image with the WorldFS processes in it.
#
# Runs on Linux or inside WSL2 (Ubuntu-24.04) with QNX SDP 8.0 installed. Not on Windows.
#
#   sh tools/mkimage.sh [--arch x86_64|aarch64le] [--dir DIR] [--no-build] [--require-all]
#
#   --arch         x86_64 (default; the QEMU target) or aarch64le (the CPU architecture of a
#                  Raspberry Pi 5; QEMU only, not the board). ARCH in the environment does the same.
#   --dir          where the image is built, default $HOME/qemu-wfs/wfs-<arch>. Never inside the
#                  repository: it is about 200 MB and holds no source.
#   --no-build     do not run make; use what is already in build/<arch>/
#   --require-all  fail when any of the nine wfs-* binaries is missing (the default is to warn and
#                  build the image anyway, so the boot path can be tested before every process
#                  compiles)
#
# What goes in (one list, here):
#   /system/bin/wfs-armdrv wfs-safety wfs-ctrl wfs-scene wfs-eyes wfs-referee wfs-plan wfs-tree
#              wfs-ask   from build/wfs-<name>   (the Makefile "all" target)
#   /system/bin/wfs  from build/wfs, /system/bin/pack.sh from qnx/tools/pack.sh
#   /system/bin/wfs-start  from tools/wfs-start.sh      /system/bin/qnx_smoke  from tools/qnx_smoke.c
#   /system/bin/plant_probe  from tools/plant_probe.c (UDP/TCP client of the plant)
#   /system/bin/wfs-export  from qnx/tools/wfs_export.c: the read-only window on /world that the host
#              dashboard reads (wfs-start runs it on port 8766; run_all.sh forwards it, see WFS_HOSTFWD)
#   /data/wfs/class_properties.csv site.rules orders.csv  from data/, wfs.conf from tools/wfs.conf
#   /data/wfs/tests/<name>  host unit tests built for the target (WFS_GUEST_TESTS lists them)
# and the image calls wfs-start at the end of its boot.
set -u
# The SDP environment script uses bash features (verified: sourcing it in dash aborts the shell),
# so run under bash unless the SDP is already on PATH.
if ! command -v mkqnximage >/dev/null 2>&1 && [ -z "${BASH_VERSION:-}" ]; then exec bash "$0" "$@"; fi
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
ARCH=${ARCH:-x86_64}
DIR=""
BUILD=1
STRICT=0

die() { echo "mkimage: $*" >&2; exit 1; }
# Seen in this SDP: for aarch64le the image script needs the host file startup-qemu-virt
# ("output/build/ifs.build:23 Host file 'startup-qemu-virt' not available"). It is in the package
# com.qnx.qnx800.target.qemuvirt, which the Software Center only serves to a signed-in myQNX user.
# This script never signs in for you.
arm_hint() {
    if [ "$ARCH" = aarch64le ] && [ ! -e "$QNX_TARGET/aarch64le/boot/sys/startup-qemu-virt" ]; then
        echo "mkimage: HINT startup-qemu-virt is not installed. Install the SDP package" >&2
        echo "mkimage:      com.qnx.qnx800.target.qemuvirt (about 138 KB) in QNX Software Center, signed in," >&2
        echo "mkimage:      then run this again. Details: results/qnx/qemu_bringup.md" >&2
    fi
}
while [ $# -gt 0 ]; do
    case $1 in
    --arch) ARCH=${2:-}; shift 2 ;;
    --dir) DIR=${2:-}; shift 2 ;;
    --no-build) BUILD=0; shift ;;
    --require-all) STRICT=1; shift ;;
    *) die "unknown option $1 (see the top of this file)" ;;
    esac
done
[ -n "$DIR" ] || DIR=${WFS_QEMU_DIR:-$HOME/qemu-wfs/wfs-$ARCH}

# qcc target names. Verified: `qcc -V` in SDP 8.0 lists gcc_ntox86_64 and gcc_ntoaarch64le.
case $ARCH in
x86_64) QTARGET=gcc_ntox86_64; ELFMACH="x86-64" ;;
aarch64le) QTARGET=gcc_ntoaarch64le; ELFMACH="aarch64" ;;
*) die "unknown architecture $ARCH (x86_64 or aarch64le)" ;;
esac

# The SDP environment script sets QNX_HOST, QNX_TARGET and PATH (mkqnximage, qcc).
if ! command -v mkqnximage >/dev/null 2>&1; then
    ENVSH=${QNX_ENV:-$HOME/qnx800/qnxsdp-env.sh}
    [ -r "$ENVSH" ] || die "mkqnximage not found and $ENVSH is missing: install QNX SDP 8.0"
    # shellcheck disable=SC1090
    . "$ENVSH" >/dev/null 2>&1
fi
command -v mkqnximage >/dev/null 2>&1 || die "mkqnximage still not on PATH after $ENVSH"
command -v qcc >/dev/null 2>&1 || die "qcc not on PATH"

PROCS="armdrv safety ctrl scene eyes referee plan tree ask"
BINDIR=$root/build/$ARCH
# With --no-build the binaries may sit in build/ (a hand-made `make QTARGET=...`, as the lane
# scripts do) and not in build/<arch>/. The ELF check below still refuses a wrong architecture.
if [ $BUILD -eq 0 ] && [ ! -f "$BINDIR/wfs-tree" ] && [ -f "$root/build/wfs-tree" ]; then BINDIR=$root/build; fi

# ---- 1. build the target binaries for this architecture --------------------------------------
if [ $BUILD -eq 1 ]; then
    # The shared Makefile writes build/wfs-*; clear them first so no binary of the other
    # architecture is picked up as up to date, then keep a per-architecture copy.
    rm -f "$root"/build/wfs-* "$root"/build/wfs
    # -k: build what builds, so one broken process does not hide the others.
    (cd "$root" && make -k all QCC=qcc QTARGET=$QTARGET) || echo "mkimage: WARNING make reported errors"
    rm -rf "$BINDIR"
    mkdir -p "$BINDIR"
    for f in "$root"/build/wfs-* "$root"/build/wfs; do
        [ -f "$f" ] && cp "$f" "$BINDIR/"
    done
fi
mkdir -p "$BINDIR"

# ---- 2. stage everything into a path without spaces ------------------------------------------
# The repository path may contain a space and the mkifs file syntax cannot take one.
STAGE=$DIR-stage    # beside the image directory: mkqnximage refuses a non-empty new one
rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/data" || die "cannot create $STAGE"
have=0
missing=""
for p in $PROCS; do
    f=$BINDIR/wfs-$p
    if [ -f "$f" ]; then
        if command -v file >/dev/null 2>&1 && ! file "$f" | grep -q "$ELFMACH"; then
            die "$f is not a $ARCH binary ($(file "$f" | cut -c1-100)); rebuild without --no-build"
        fi
        cp "$f" "$STAGE/bin/wfs-$p"
        have=$((have + 1))
    else
        missing="$missing wfs-$p"
    fi
done
if [ -f "$BINDIR/wfs" ]; then cp "$BINDIR/wfs" "$STAGE/bin/wfs"; else cp "$root/qnx/tools/wfs" "$STAGE/bin/wfs"; fi
# wfs is a shell script: strip CRs (a Windows checkout may have made it CRLF; see the data files
# below). wfs-supervisor is the tier-B restarter (qnx/supervisor); it is installed, wfs-start does
# not call it (the supervisor would start the same processes a second time).
tr -d '\r' < "$STAGE/bin/wfs" > "$STAGE/bin/wfs.lf" && mv "$STAGE/bin/wfs.lf" "$STAGE/bin/wfs"
[ -f "$BINDIR/wfs-supervisor" ] && cp "$BINDIR/wfs-supervisor" "$STAGE/bin/wfs-supervisor"
tr -d '\r' < "$root/qnx/tools/pack.sh" > "$STAGE/bin/pack.sh"
cp "$here/wfs-start.sh" "$STAGE/bin/wfs-start"
# The smoke program is built here, not by the Makefile, because it is a tool of this image and not
# a product process. Flags verified: see the header of tools/qnx_smoke.c.
qcc -V$QTARGET -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
    -o "$STAGE/bin/qnx_smoke" "$here/qnx_smoke.c" -lsocket || die "qnx_smoke did not build"
qcc -V$QTARGET -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -I"$root/qnx/common" \
    -o "$STAGE/bin/plant_probe" "$here/plant_probe.c" -lsocket || die "plant_probe did not build"
qcc -V$QTARGET -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
    -o "$STAGE/bin/wfs-export" "$root/qnx/tools/wfs_export.c" -lsocket || die "wfs-export did not build"
# arm_status prints the status record of /dev/arm0 (tools/arm_status.c). It reads arm_dcmd.h of the
# tree being imaged, so it is built only when that header exists.
if [ -f "$root/qnx/armdrv/arm_dcmd.h" ]; then
    qcc -V$QTARGET -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
        -I"$root/qnx/armdrv" -I"$root/qnx/common" -o "$STAGE/bin/arm_status" "$here/arm_status.c" \
        || die "arm_status did not build"
fi
# Carriage returns are stripped from the text files copied in: a Windows checkout with autocrlf on
# turns these files into CRLF, and the guest shell would read "vtnet0<CR>" as a value.
# worldfs.places is the site's place list that wfs-scene reads at start.
for f in class_properties.csv site.rules orders.csv worldfs.places; do
    [ -f "$root/data/$f" ] || die "data/$f is missing"
    tr -d '\r' < "$root/data/$f" > "$STAGE/data/$f"
done
# Where the plant and the coprocessor run, as the guest must address them. Under WSL2 they run on
# Windows, i.e. the WSL default gateway (QEMU's 10.0.2.2 is the WSL machine itself); elsewhere
# 10.0.2.2. Verified: results/qnx/qemu_bringup.md sections 5.2 and 12.
HOST_IP=${WFS_HOST_IP:-}
if [ -z "$HOST_IP" ] && [ -n "${WSL_DISTRO_NAME:-}" ]; then
    HOST_IP=$(ip route 2>/dev/null | awk '/^default/ {print $3; exit}')
fi
[ -n "$HOST_IP" ] || HOST_IP=10.0.2.2
tr -d '\r' < "$here/wfs.conf" | sed "s|^WFS_HOST_IP=.*|WFS_HOST_IP=$HOST_IP|" > "$STAGE/data/wfs.conf"
grep -q "^WFS_HOST_IP=$HOST_IP$" "$STAGE/data/wfs.conf" || die "could not set WFS_HOST_IP in wfs.conf"
# Ports of the plant and the coprocessor: a value in this script's environment replaces the default
# in wfs.conf, so a second plant on a shared machine can use ports of its own. The plant's own
# options are --cmd-port, --state-port and --camera-port; the coprocessor's is --port.
for v in WFS_PLANT_CMD_PORT WFS_PLANT_STATE_PORT WFS_CAMERA_PORT WFS_COPROC_PORT; do
    eval val=\${$v:-}
    [ -n "$val" ] || continue
    case $val in *[!0-9]*) die "$v must be a number" ;; esac
    sed -i "s|^$v=.*|$v=$val|" "$STAGE/data/wfs.conf"
    grep -q "^$v=$val$" "$STAGE/data/wfs.conf" || die "could not set $v in wfs.conf"
done
echo "mkimage: guest will address the plant host as $HOST_IP"

# A few of the pure-logic host unit tests are built for the target too, so the guest runs our own
# code even while the QNX processes do not all compile yet. Same recipe as the Makefile: the test
# file names its sources on a "// SOURCES:" line. Flags verified with qcc in SDP 8.0 (the
# _POSIX_C_SOURCE define is needed for the POSIX names under a strict -std). A test that does not
# build for the target is skipped with a message, never silently.
GUEST_TESTS=${WFS_GUEST_TESTS:-"test_math3d_basic test_kin_fk test_mass_prior test_referee_errmap"}
mkdir -p "$STAGE/tests"
ntests=0
for t in $GUEST_TESTS; do
    src=$root/tests/unit/$t.c
    [ -f "$src" ] || { echo "mkimage: no such test $t"; continue; }
    srcs=$(sed -n 's|^// SOURCES:||p' "$src" | tr -d '\r')
    # shellcheck disable=SC2086  # $srcs is a word list on purpose
    if (cd "$root" && qcc -V$QTARGET -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
            -Iqnx/common -Itests/unit -o "$STAGE/tests/$t" "$src" $srcs -lm); then
        ntests=$((ntests + 1))
    else
        echo "mkimage: WARNING $t did not build for $ARCH; left out of the image"
    fi
done

if [ -n "$missing" ]; then
    echo "mkimage: WARNING $have of 9 wfs-* binaries built; missing:$missing"
    [ $STRICT -eq 1 ] && die "--require-all and binaries are missing"
fi

# ---- 3. the mkqnximage directory --------------------------------------------------------------
mkdir -p "$DIR" || die "cannot create $DIR"
cd "$DIR" || die "cannot enter $DIR"
if [ ! -e local/options ]; then
    # Option names are from `mkqnximage --help` (SDP 8.0): --type --arch --ssh-ident --hostname
    # --ram --cpu --users --noprompt. --ssh-ident=none because there is no key to install, and
    # --users=root so the image carries no guessable extra accounts. QEMU user networking is set
    # up by tools/run_all.sh, not here.
    mkqnximage --type=qemu --arch=$ARCH --ssh-ident=none --noprompt --hostname=worldfs \
        --ram=1G --cpu=2 --users=root || { arm_hint; die "mkqnximage could not set the options"; }
fi
grep -q "^OPT_ARCH='$ARCH'" local/options || die "$DIR was made for another architecture; use --dir"

# Snippet mechanism, verified in $QNX_HOST/../../common/mkqnximage/inputs/*.custom: files named
# local/snippets/<group>.custom add to the image. Syntax is the mkifs one: [attributes] dest=source,
# with dest relative to the partition root, as in output/build/system.build and data.build.
{
    for p in $PROCS; do
        [ -f "$STAGE/bin/wfs-$p" ] && echo "[uid=0 gid=0 perms=0555] bin/wfs-$p=$STAGE/bin/wfs-$p"
    done
    for f in wfs wfs-supervisor pack.sh wfs-start qnx_smoke plant_probe wfs-export arm_status; do
        [ -f "$STAGE/bin/$f" ] || continue
        echo "[uid=0 gid=0 perms=0555] bin/$f=$STAGE/bin/$f"
    done
} > local/snippets/system_files.custom
{
    for f in class_properties.csv site.rules orders.csv worldfs.places wfs.conf; do
        echo "[uid=0 gid=0 perms=0644 dperms=0755] wfs/$f=$STAGE/data/$f"
    done
    # test_mass_prior opens data/class_properties.csv relative to its working directory (it expects
    # the repository root), so a copy sits at /data/wfs/data/ and the tests are run from /data/wfs.
    echo "[uid=0 gid=0 perms=0644 dperms=0755] wfs/data/class_properties.csv=$STAGE/data/class_properties.csv"
    for f in "$STAGE"/tests/*; do
        [ -f "$f" ] && echo "[uid=0 gid=0 perms=0555 dperms=0755] wfs/tests/$(basename "$f")=$f"
    done
} > local/snippets/data_files.custom
# Run at the end of post_startup.sh (header of inputs/post_start.custom). PATH has /system/bin.
echo "wfs-start" > local/snippets/post_start.custom
echo "$HOST_IP" > local/host_ip    # read by run_all.sh to warn about a stale address

# ---- 4. build ---------------------------------------------------------------------------------
# mkqnximage does not notice that a file named in a snippet changed (measured: a rebuilt wfs-safety
# was not in the next image, the boot image still held the old one), so the boot image and the
# data disk are made again every time.
rm -f output/ifs.bin output/disk-qemu output/disk-qemu.vmdk
mkqnximage --build || { arm_hint; die "mkqnximage failed; read the message above"; }
[ -r output/ifs.bin ] && [ -r output/disk-qemu.vmdk ] || die "no image was produced in $DIR/output"
echo "mkimage: image ready in $DIR/output ($ARCH, $have of 9 wfs-* binaries, $ntests guest unit tests)"
echo "mkimage: boot it with: make run ARCH=$ARCH   (or sh tools/run_all.sh --arch $ARCH)"
