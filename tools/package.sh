#!/bin/sh
# tools/package.sh -- stage the built WorldFS binaries, scripts and data into one tarball (P1-28).
#
#   sh tools/package.sh [--arch x86_64|aarch64le] [--bin-dir DIR] [--out DIR] [--version V]
#                       [--require-all] [--with-host]
#   sh tools/package.sh pi-image          what a Raspberry Pi 5 image still needs (see the end)
#
#   --arch         x86_64 (default) or aarch64le. ARCH in the environment does the same.
#   --bin-dir      where the built wfs-* binaries are; default build/<arch>, the directory that
#                  `sh tools/mkimage.sh --arch <arch>` fills. This script builds nothing: it stages
#                  what exists, and says which of the nine processes are missing.
#   --out          where the tarball goes; default build/ (ignored by git: nothing built is kept)
#   --version      the name's version part; default $WFS_VERSION, else `git describe`, else "dev"
#   --require-all  fail when any of the nine wfs-* binaries is missing (default: warn and go on, so
#                  the scripts and data can be packaged before every process builds)
#   --with-host    also stage host/mount, host/rest and host/ros2 (the Python bridges, no tests)
#
# The tarball wfs-<version>-<arch>.tar.gz holds one directory of the same name:
#   bin/    wfs-<name> built for <arch> (each is checked to be an ELF file for that machine),
#           wfs, wfs-commit, wfs-lint, wfs-reconcile (the shell tools, line ends made LF)
#   data/   class_properties.csv rules.demo orders.csv stock_sheet.csv
#   etc/    wfs.conf          man/ and cookbook/ from qnx/tools     host/ with --with-host
#   install.sh PREFIX         checks MANIFEST.sha256, then copies the directories into PREFIX
#   MANIFEST.sha256           the SHA-256 of every other file, for `sha256sum -c`
# Same inputs give the same tarball: files are sorted, owners and times are fixed (the last commit's
# time, or SOURCE_DATE_EPOCH) when GNU tar is there to do it.
# VERIFY IN QNX 8.0: that install.sh runs under the target's /bin/sh with its cp and sha256sum.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
ARCH=${ARCH:-x86_64}
OUT=$root/build
BINDIR=""
VERSION=${WFS_VERSION:-}
STRICT=0
HOST=0
PROCS="armdrv safety ctrl scene eyes referee plan tree ask"
SCRIPTS="wfs wfs-commit wfs-lint wfs-reconcile"
DATA="class_properties.csv rules.demo orders.csv stock_sheet.csv"

die() { echo "package: $*" >&2; exit 1; }

# ---- the Raspberry Pi 5 image: a PLACEHOLDER ----------------------------------------------------
# PLACEHOLDER: nothing here has been run. A Pi image needs the Raspberry Pi 5 BSP, a QNX package
# that is not part of the base SDP and that the Software Center serves to a signed-in myQNX user.
# What was found on the machine this was written on (SDP 8.0 under ~/qnx800 in WSL): the mkqnximage
# types qemu, vmware, vbox, qvm; the board packages spi, i2c, i2c.utils and qemuvirt; no Pi BSP.
# The recipe, to be checked step by step once the BSP is installed:
#   1. Install the Raspberry Pi 5 BSP from the Software Center (package name not known here).
#   2. sh tools/mkimage.sh --arch aarch64le      builds build/aarch64le (needs startup-qemu-virt
#                                                 only for the QEMU image; the BSP has its own)
#   3. sh tools/package.sh --arch aarch64le      stages the tarball
#   4. Unpack the tarball into the BSP's image build, add the bin/ files to its boot or disk image
#      description, and build the SD card image with the BSP's own build steps (VERIFY IN QNX 8.0:
#      the BSP's file names, its build command and how it writes the card).
#   5. Boot the Pi, run wfs-start, then `wfs status`. Measure; claim nothing before it is measured.
pi_image() {
    found=""
    for d in "${QNX_PI_BSP:-}" "$HOME/qnx800/bsp" "${QNX_TARGET:-/nonexistent}/aarch64le/boot/sys"; do
        [ -n "$d" ] && [ -d "$d" ] || continue
        f=$(find "$d" -maxdepth 4 \( -iname '*rpi*' -o -iname '*raspberry*' -o -iname '*bcm2712*' \) \
            2>/dev/null | head -5)
        [ -n "$f" ] && found="$found $f"
    done
    if [ -z "$found" ]; then
        echo "pi-image: not built. No Raspberry Pi 5 BSP was found (looked in \$QNX_PI_BSP," >&2
        echo "pi-image: ~/qnx800/bsp and \$QNX_TARGET/aarch64le/boot/sys for *rpi*, *raspberry*," >&2
        echo "pi-image: *bcm2712*). Install it from the QNX Software Center, signed in, then follow" >&2
        echo "pi-image: the recipe at the top of $0; it has not been run." >&2
        exit 3
    fi
    echo "pi-image: found, but the recipe is unchecked (see the top of $0):" >&2
    for f in $found; do echo "pi-image:   $f" >&2; done
    exit 3
}

if [ "${1:-}" = pi-image ]; then pi_image; fi

while [ $# -gt 0 ]; do
    case $1 in
    --arch) ARCH=${2:-}; shift 2 ;;
    --bin-dir) BINDIR=${2:-}; shift 2 ;;
    --out) OUT=${2:-}; shift 2 ;;
    --version) VERSION=${2:-}; shift 2 ;;
    --require-all) STRICT=1; shift ;;
    --with-host) HOST=1; shift ;;
    *) die "unknown option $1 (see the top of this file)" ;;
    esac
done
case $ARCH in x86_64|aarch64le) ;; *) die "unknown architecture $ARCH (x86_64 or aarch64le)" ;; esac
[ -n "$BINDIR" ] || BINDIR=$root/build/$ARCH
if [ -z "$VERSION" ]; then
    VERSION=$(cd "$root" && git describe --tags --always 2>/dev/null) || VERSION=dev
    [ -n "$VERSION" ] || VERSION=dev
fi
case $VERSION in *[!A-Za-z0-9._+-]*|"") die "version '$VERSION' may hold only letters, digits and . _ + -" ;; esac
NAME=wfs-$VERSION-$ARCH

# The machine an ELF file is for: x86_64, aarch64le or machine-<hex>; nothing if it is not ELF.
elf_arch() {
    [ "$(od -An -tx1 -N4 "$1" | tr -d ' \n')" = 7f454c46 ] || return 1
    case $(od -An -tx1 -j18 -N2 "$1" | tr -d ' \n') in
    3e00) echo x86_64 ;;
    b700) echo aarch64le ;;
    *) echo "machine-$(od -An -tx1 -j18 -N2 "$1" | tr -d ' \n')" ;;
    esac
}

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi
}

WORK=$OUT/package
STAGE=$WORK/$NAME
rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/data" "$STAGE/etc" "$STAGE/man" "$STAGE/cookbook" || die "cannot create $STAGE"

# ---- binaries ------------------------------------------------------------------------------------
have=0
missing=""
for p in $PROCS; do
    f=$BINDIR/wfs-$p
    if [ -f "$f" ]; then
        got=$(elf_arch "$f") || die "$f is not an ELF file"
        [ "$got" = "$ARCH" ] || die "$f is for $got, not $ARCH; rebuild it for $ARCH"
        cp "$f" "$STAGE/bin/wfs-$p"
        have=$((have + 1))
    else
        missing="$missing wfs-$p"
    fi
done
if [ -n "$missing" ]; then
    echo "package: WARNING no binary for:$missing (looked in $BINDIR)" >&2
    echo "package: build them with: sh tools/mkimage.sh --arch $ARCH" >&2
    [ $STRICT -eq 0 ] || die "--require-all: $((9 - have)) of 9 processes are missing"
fi

# ---- scripts and data: line ends made LF, as mkimage.sh does for the image ---------------------
# A Windows checkout with autocrlf on would otherwise ship scripts the target shell cannot read.
for s in $SCRIPTS; do
    [ -f "$root/qnx/tools/$s" ] || die "qnx/tools/$s is missing"
    tr -d '\r' < "$root/qnx/tools/$s" > "$STAGE/bin/$s"
done
for d in $DATA; do
    [ -f "$root/data/$d" ] || die "data/$d is missing"
    tr -d '\r' < "$root/data/$d" > "$STAGE/data/$d"
done
tr -d '\r' < "$here/wfs.conf" > "$STAGE/etc/wfs.conf"
for f in "$root"/qnx/tools/man/* ; do [ -f "$f" ] && tr -d '\r' < "$f" > "$STAGE/man/$(basename "$f")"; done
for f in "$root"/qnx/tools/cookbook/* ; do
    [ -f "$f" ] && tr -d '\r' < "$f" > "$STAGE/cookbook/$(basename "$f")"
done
if [ $HOST -eq 1 ]; then
    for m in mount rest ros2; do
        mkdir -p "$STAGE/host/$m"
        for f in "$root"/host/$m/*.py; do
            [ -f "$f" ] && tr -d '\r' < "$f" > "$STAGE/host/$m/$(basename "$f")"
        done
    done
fi

cat > "$STAGE/install.sh" <<'EOF'
#!/bin/sh
# install.sh [PREFIX] -- check MANIFEST.sha256, then copy this package into PREFIX (default /opt/wfs).
set -u
here=$(cd "$(dirname "$0")" && pwd)
prefix=${1:-/opt/wfs}
if command -v sha256sum >/dev/null 2>&1; then
    (cd "$here" && sha256sum -c MANIFEST.sha256 >/dev/null) || { echo "install: MANIFEST check failed" >&2; exit 1; }
else
    echo "install: sha256sum not found: the files were not checked" >&2
fi
for d in bin data etc man cookbook host; do
    [ -d "$here/$d" ] || continue
    mkdir -p "$prefix/$d" && cp -R "$here/$d/." "$prefix/$d/" || { echo "install: cannot copy $d" >&2; exit 1; }
done
echo "installed into $prefix"
EOF
chmod 755 "$STAGE/install.sh" "$STAGE"/bin/* 2>/dev/null
chmod 644 "$STAGE"/data/* "$STAGE"/etc/* 2>/dev/null
find "$STAGE" -type d -empty -exec rmdir {} + 2>/dev/null

# One sha256sum for all files (no name in the tree holds a space): fewer processes, same lines.
list=$(cd "$STAGE" && find . -type f ! -name MANIFEST.sha256 | sed 's|^\./||' | LC_ALL=C sort)
# shellcheck disable=SC2086
(cd "$STAGE" && sha256 $list > MANIFEST.sha256)

# ---- the tarball ---------------------------------------------------------------------------------
EPOCH=${SOURCE_DATE_EPOCH:-$(cd "$root" && git log -1 --format=%ct 2>/dev/null || echo 0)}
TAROPTS=""
if tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$EPOCH" -cf /dev/null -T /dev/null \
    2>/dev/null; then
    TAROPTS="--sort=name --owner=0 --group=0 --numeric-owner --mtime=@$EPOCH"
fi
mkdir -p "$OUT" || die "cannot create $OUT"
TARBALL=$OUT/$NAME.tar.gz
# shellcheck disable=SC2086
(cd "$WORK" && tar $TAROPTS -cf - "$NAME") | gzip -n > "$TARBALL" || die "tar failed"
files=$(find "$STAGE" -type f | wc -l | tr -d ' ')
echo "package: $TARBALL ($files files, $have of 9 processes, arch $ARCH)"
sha256 "$TARBALL"
