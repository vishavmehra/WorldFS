#!/bin/bash
# ports/mujoco-qnx/build.sh -- fetch, patch and build MuJoCo 4.1.0 for QNX SDP 8.0, plus mjtest,
# wfs-plant, armprobe and wfs-armdrv.
#
#   ports/mujoco-qnx/build.sh [x86_64|aarch64le]        default x86_64
#
# Runs on Linux or in WSL2 (Ubuntu-24.04), not on Windows. Everything is fetched and built under
# $WFS_PORTS_DIR (default $HOME/ports), outside the repository. Nothing here is committed: no
# source, no archive, no binary. It builds only the core library (no simulate, no studio, no
# Python bindings, no plugins, no tests). See README.md for every deviation from upstream.
#
# Environment (all optional):
#   QNX_SDP         SDP root to source qnxsdp-env.sh from      default $HOME/qnx800
#   WFS_PORTS_DIR   work directory                              default $HOME/ports
#   WFS_JOBS        parallel compile jobs                       default 2 (shared laptop: keep low)
#   WFS_CXXLIB      cxx (libc++) or gpp (libstdc++)             default cxx
set -eu

ARCH=${1:-x86_64}
case "$ARCH" in x86_64 | aarch64le) ;; *) echo "usage: $0 [x86_64|aarch64le]" >&2; exit 2 ;; esac

HERE=$(cd "$(dirname "$0")" && pwd)
PORTS=${WFS_PORTS_DIR:-$HOME/ports}
JOBS=${WFS_JOBS:-2}
CXXLIB=${WFS_CXXLIB:-cxx}

# Pins. MJ_TAG matches `mujoco==4.1.0` in host/requirements.txt (mj_versionString() says 4.1.0).
MJ_TAG=4.1.0
MJ_COMMIT=86d5b4407bb22242dfed458c1be8d7e0997ed492
CMAKE_VER=4.5.1
CMAKE_SHA256=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d

# A stalled git transfer once hung a dependency fetch for ten minutes. Abort one that moves under
# 1 kB/s for 30 s; CMake's own retry script (3 attempts) then tries again.
export GIT_HTTP_LOW_SPEED_LIMIT=1000 GIT_HTTP_LOW_SPEED_TIME=30

SRC=$PORTS/mujoco-$MJ_TAG
BUILD=$PORTS/build-$ARCH
OUT=$PORTS/out-$ARCH

say() { printf 'mujoco-qnx: %s\n' "$*"; }
die() { printf 'mujoco-qnx: %s\n' "$*" >&2; exit 1; }

# 1. QNX environment.
if [ -z "${QNX_HOST:-}" ]; then
    SDP=${QNX_SDP:-$HOME/qnx800}
    [ -r "$SDP/qnxsdp-env.sh" ] || die "no QNX SDP at $SDP (set QNX_SDP)"
    # shellcheck disable=SC1091
    . "$SDP/qnxsdp-env.sh" > /dev/null 2>&1
fi
[ -n "${QNX_HOST:-}" ] && [ -n "${QNX_TARGET:-}" ] || die "QNX_HOST / QNX_TARGET not set"
command -v git > /dev/null || die "git is required"

# 2. CMake. Use one on PATH when it is new enough, otherwise fetch Kitware's binary (BSD-3-Clause).
cmake_ok() { command -v cmake > /dev/null && cmake --version | head -1 | grep -q -E ' (3\.(1[6-9]|[2-9][0-9])|[4-9]\.)'; }
if ! cmake_ok; then
    TOOLS=$PORTS/tools/cmake-$CMAKE_VER-linux-x86_64
    if [ ! -x "$TOOLS/bin/cmake" ]; then
        say "fetching CMake $CMAKE_VER (about 67 MB download, 215 MB unpacked)"
        mkdir -p "$PORTS/dl" "$PORTS/tools"
        tgz=cmake-$CMAKE_VER-linux-x86_64.tar.gz
        curl -fsSL -m 900 -o "$PORTS/dl/$tgz" "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/$tgz"
        echo "$CMAKE_SHA256  $PORTS/dl/$tgz" | sha256sum -c - || die "CMake checksum mismatch"
        tar -xzf "$PORTS/dl/$tgz" -C "$PORTS/tools"
        rm -f "$PORTS/dl/$tgz"
    fi
    export PATH=$TOOLS/bin:$PATH
fi
cmake_ok || die "no usable cmake"

# 3. MuJoCo source: sparse, blob-less clone of the pinned tag (about 27 MB on disk; the full tree
#    is 124 MB, mostly doc/, mjx/ and test/). Checked out files are only what the library needs.
if [ ! -d "$SRC/.git" ]; then
    say "cloning MuJoCo $MJ_TAG (sparse)"
    mkdir -p "$PORTS"
    git clone -q --depth 1 --branch "$MJ_TAG" --filter=blob:none --sparse \
        https://github.com/google-deepmind/mujoco.git "$SRC"
    git -C "$SRC" sparse-checkout set --no-cone '/CMakeLists.txt' '/LICENSE' '/cmake/' '/include/' \
        '/src/' '/plugin/' '/model/' '/dist/' '/mujoco.lds' '/mujoco.unexported_symbols' \
        '/sample/' '/simulate/' '/test/CMakeLists.txt'
fi
[ "$(git -C "$SRC" rev-parse HEAD)" = "$MJ_COMMIT" ] || die "$SRC is not at pinned commit $MJ_COMMIT"

# 4. Patches (git format), applied once. Each is explained in README.md.
for p in "$HERE"/patches/*.patch; do
    [ -e "$p" ] || continue
    if git -C "$SRC" apply --reverse --check "$p" > /dev/null 2>&1; then
        say "patch already applied: $(basename "$p")"
    else
        git -C "$SRC" apply --check "$p" || die "patch does not apply: $p"
        git -C "$SRC" apply "$p"
        say "applied $(basename "$p")"
    fi
done

# 5. Configure. After the first configure the dependency sources exist, so later runs go offline
#    (CMake would otherwise re-fetch all seven dependencies on every re-configure).
OFFLINE=
[ -d "$BUILD/_deps/miniz-src" ] && OFFLINE=-DFETCHCONTENT_FULLY_DISCONNECTED=ON
say "configure $ARCH ($CXXLIB)"
cmake -S "$SRC" -B "$BUILD" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$HERE/qnx-toolchain.cmake" -DWFS_QNX_ARCH="$ARCH" -DWFS_QNX_CXXLIB="$CXXLIB" \
    -DCMAKE_BUILD_TYPE=Release \
    -DMUJOCO_BUILD_EXAMPLES=OFF -DMUJOCO_BUILD_SIMULATE=OFF -DMUJOCO_BUILD_STUDIO=OFF \
    -DMUJOCO_BUILD_TESTS=OFF -DMUJOCO_TEST_PYTHON_UTIL=OFF -DMUJOCO_BUILD_RENDER=OFF \
    -DMUJOCO_ENABLE_AVX=OFF -DMUJOCO_ENABLE_AVX_INTRINSICS=OFF -DMUJOCO_ENABLE_LTO=OFF \
    ${OFFLINE:+"$OFFLINE"} > "$PORTS/configure-$ARCH.log" 2>&1 || {
        tail -30 "$PORTS/configure-$ARCH.log"; die "configure failed (log: $PORTS/configure-$ARCH.log)"; }

# 6. Build the core library only.
say "build libmujoco -j$JOBS"
cmake --build "$BUILD" --target mujoco -j"$JOBS" > "$PORTS/build-$ARCH.log" 2>&1 || {
    grep -E 'error|Error' "$PORTS/build-$ARCH.log" | head -30; die "build failed (log: $PORTS/build-$ARCH.log)"; }

# 7. Stage the library, headers, the test program and the plant prototype (plant/plant.c).
mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/include"
cp -a "$BUILD"/lib/libmujoco.so* "$OUT/lib/"
cp -a "$SRC/include/mujoco" "$OUT/include/"
case "$ARCH" in x86_64) V=gcc_ntox86_64 ;; aarch64le) V=gcc_ntoaarch64le ;; esac
qcc -V"$V" -std=gnu11 -Wall -Wextra -Werror -O2 -I"$OUT/include" -o "$OUT/bin/mjtest" \
    "$HERE/test/mjtest.c" -L"$OUT/lib" -lmujoco -lm
# -ffp-contract=off: no fused multiply-add, so the plant's own arithmetic rounds like plant.py's on
# aarch64, where gcc would otherwise fuse by default. The records come from qnx/common/ipc.h.
qcc -V"$V" -std=gnu11 -Wall -Wextra -Werror -O2 -ffp-contract=off -I"$OUT/include" \
    -I"$HERE/../../qnx/common" -o "$OUT/bin/wfs-plant" "$HERE/plant/plant.c" -L"$OUT/lib" \
    -lmujoco -lm -lsocket
# The probe that stands where wfs-ctrl would: a client of /dev/arm0 (no libmujoco).
qcc -V"$V" -std=gnu11 -Wall -Wextra -Werror -O2 -I"$HERE/../../qnx/common" \
    -I"$HERE/../../qnx/armdrv" -o "$OUT/bin/armprobe" "$HERE/plant/armprobe.c" -lm
# wfs-armdrv itself, from the repository's own sources with the flags of the root Makefile (rule
# build/wfs-armdrv), so the RAM image recipe (ram_image_aarch64le.sh --arm) has it.
qcc -V"$V" -std=c11 -D_QNX_SOURCE -Wall -Wextra -Werror -O2 -g -I"$HERE/../../qnx/common" \
    -o "$OUT/bin/wfs-armdrv" "$HERE"/../../qnx/armdrv/*.c "$HERE"/../../qnx/common/*.c -lm -lsocket
say "done: $OUT"
ls -l "$OUT/bin" "$OUT/lib"
( cd "$OUT" && sha256sum bin/mjtest bin/wfs-plant bin/armprobe bin/wfs-armdrv lib/libmujoco.so.* 2> /dev/null |
    sed 's/^/sha256 /' )
