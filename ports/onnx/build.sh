#!/bin/bash
# ports/onnx/build.sh -- try to build ONNX Runtime 1.32.0 (CPU only) for QNX SDP 8.0, and a C test.
#
#   ports/onnx/build.sh [x86_64|aarch64le] [fetch|configure|build|stage|all]     default x86_64 all
#
# Feature P1-17 (on-target vision), feasibility only. Runs on Linux or in WSL2 (Ubuntu-24.04), not
# on Windows. Everything is fetched and built under $WFS_ONNX_DIR (default $HOME/ports-onnx),
# outside the repository: no source, archive or binary is committed. README.md lists every
# deviation from upstream and what built.
#
# Environment (all optional):
#   QNX_SDP          SDP root to source qnxsdp-env.sh from         default $HOME/qnx800
#   WFS_ONNX_DIR     work directory                                 default $HOME/ports-onnx
#   WFS_JOBS         parallel compile jobs                          default 2 (shared laptop)
#   WFS_CXXLIB       cxx (libc++) or gpp (libstdc++)                default cxx
#   WFS_DL_LIMIT_MB  stop when the downloads reach this many MB     default 100
set -eu

ARCH=${1:-x86_64}
STAGE=${2:-all}
case "$ARCH" in x86_64 | aarch64le) ;; *) echo "usage: $0 [x86_64|aarch64le] [stage]" >&2; exit 2 ;; esac
case "$STAGE" in fetch | configure | build | stage | all) ;; *) echo "unknown stage $STAGE" >&2; exit 2 ;; esac

HERE=$(cd "$(dirname "$0")" && pwd)
W=${WFS_ONNX_DIR:-$HOME/ports-onnx}
JOBS=${WFS_JOBS:-2}
CXXLIB=${WFS_CXXLIB:-cxx}
LIMIT_MB=${WFS_DL_LIMIT_MB:-100}

# Pins. ORT_COMMIT is what tag v1.32.0 pointed at on 2026-12-10.
ORT_TAG=v1.32.0
ORT_COMMIT=fab30a46491a40f5e4c968b80e8a59acbbb91b53
CMAKE_VER=4.5.1
CMAKE_SHA256=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d

SRC=$W/ort
MIRROR=$W/mirror              # ORT's CMake looks here before the network (onnxruntime_CMAKE_DEPS_MIRROR_DIR)
BUILD=$W/build-$ARCH
OUT=$W/out-$ARCH

# The archives a CPU-only build needs, by the names in ORT's own cmake/deps.txt. Everything else
# in deps.txt (CUDA, WebGPU, XNNPACK, CoreML, tests, python, telemetry, cpuinfo, KleidiAI) is for
# a feature that is switched off below, so it is never fetched.
DEPS="abseil_cpp re2 protobuf protoc_linux_x64 date mp11 json microsoft_gsl safeint flatbuffers onnx eigen"

bytes() { if [ -e "$1" ]; then du -sb "$1" | cut -f1; else echo 0; fi; }
say() { printf 'onnx-qnx: %s\n' "$*"; }
die() { printf 'onnx-qnx: %s\n' "$*" >&2; exit 1; }

mkdir -p "$W"

# ---- 1. QNX environment ----------------------------------------------------------------------
if [ -z "${QNX_HOST:-}" ]; then
    SDP=${QNX_SDP:-$HOME/qnx800}
    [ -r "$SDP/qnxsdp-env.sh" ] || die "no QNX SDP at $SDP (set QNX_SDP)"
    # shellcheck disable=SC1091
    . "$SDP/qnxsdp-env.sh" > /dev/null 2>&1
fi
[ -n "${QNX_HOST:-}" ] && [ -n "${QNX_TARGET:-}" ] || die "QNX_HOST / QNX_TARGET not set"
command -v git > /dev/null || die "git is required"
command -v patch > /dev/null || die "patch is required (ORT applies patches to its dependencies; without it they are skipped)"

# ---- 2. CMake: one on PATH, else the MuJoCo port's copy, else Kitware's binary ----------------
cmake_ok() { command -v cmake > /dev/null && cmake --version | head -1 | grep -q -E ' (3\.(2[6-9]|[3-9][0-9])|[4-9]\.)'; }
if ! cmake_ok; then
    for d in "$HOME"/ports/tools/cmake-*/bin "$W"/tools/cmake-*/bin; do
        [ -x "$d/cmake" ] && PATH=$d:$PATH && break
    done
fi
if ! cmake_ok; then
    TOOLS=$W/tools/cmake-$CMAKE_VER-linux-x86_64
    say "fetching CMake $CMAKE_VER (67 MB download, 215 MB unpacked)"
    mkdir -p "$W/dl" "$W/tools"
    tgz=cmake-$CMAKE_VER-linux-x86_64.tar.gz
    curl -fsSL -m 900 -o "$W/dl/$tgz" "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/$tgz"
    echo "$CMAKE_SHA256  $W/dl/$tgz" | sha256sum -c - || die "CMake checksum mismatch"
    tar -xzf "$W/dl/$tgz" -C "$W/tools" && rm -f "$W/dl/$tgz"
    PATH=$TOOLS/bin:$PATH
fi
cmake_ok || die "no usable cmake (ONNX Runtime needs 3.26 or newer)"
command -v make > /dev/null || die "make not found (the SDP's is on PATH after qnxsdp-env.sh)"

# ---- 3. fetch: source, dependency archives, host protoc ----------------------------------------
fetch_all() {
    if [ ! -d "$SRC/.git" ]; then
        say "cloning ONNX Runtime $ORT_TAG (sparse, no blobs for folders the build does not use)"
        git clone -q --depth 1 --branch "$ORT_TAG" --filter=blob:none --sparse \
            https://github.com/microsoft/onnxruntime.git "$SRC"
    fi
    # Not fetched: onnxruntime/test, onnxruntime/python, orttraining, js, java, csharp, docs.
    # Run every time: it is cheap, and it adds a folder that an earlier run left out.
    git -C "$SRC" sparse-checkout set --no-cone /VERSION_NUMBER /LICENSE /ThirdPartyNotices.txt \
        /cmake/ /include/ /model_package/ /onnxruntime/core/ /onnxruntime/contrib_ops/ /onnxruntime/lora/ \
        /tools/ci_build/
    [ "$(git -C "$SRC" rev-parse HEAD)" = "$ORT_COMMIT" ] || die "$SRC is not at pinned commit $ORT_COMMIT"

    for name in $DEPS; do
        line=$(grep -E "^$name;" "$SRC/cmake/deps.txt") || die "$name is not in cmake/deps.txt"
        url=$(echo "$line" | cut -d';' -f2)
        sha1=$(echo "$line" | cut -d';' -f3)
        dest=$MIRROR/${url#https://}
        if [ -f "$dest" ] && [ "$(sha1sum "$dest" | cut -d' ' -f1)" = "$sha1" ]; then
            continue
        fi
        used=$(( ( $(bytes "$SRC/.git") + $(bytes "$MIRROR") ) / 1048576 ))
        [ "$used" -lt "$LIMIT_MB" ] || die "download limit: $used MB already fetched (limit $LIMIT_MB MB); next is $url"
        say "fetching $name ($used MB so far)"
        mkdir -p "$(dirname "$dest")"
        # A stalled transfer once sat 10 minutes at 10 kB: give up after 30 s under 1 kB/s, retry 3 times.
        curl -fsSL --retry 3 --retry-all-errors --speed-limit 1000 --speed-time 30 -m 600 -o "$dest.part" "$url"
        [ "$(sha1sum "$dest.part" | cut -d' ' -f1)" = "$sha1" ] || die "$name: SHA-1 differs from deps.txt"
        mv "$dest.part" "$dest"
    done

    PROTOC_DIR=$W/tools/protoc
    if [ ! -x "$PROTOC_DIR/bin/protoc" ]; then
        zip=$MIRROR/$(grep -E '^protoc_linux_x64;' "$SRC/cmake/deps.txt" | cut -d';' -f2 | sed 's#^https://##')
        mkdir -p "$PROTOC_DIR"
        (cd "$PROTOC_DIR" && cmake -E tar xf "$zip")       # cmake reads zip; the host has no unzip
        chmod +x "$PROTOC_DIR/bin/protoc"
    fi
    say "downloads: git objects $(( $(bytes "$SRC/.git") / 1048576 )) MB, archives $(( $(bytes "$MIRROR") / 1048576 )) MB"
}

# ---- 4. patches to ORT itself (git format), applied once ---------------------------------------
patch_src() {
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
}

# ---- 5. configure ---------------------------------------------------------------------------------
configure() {
    OFFLINE=
    [ -d "$BUILD/_deps/onnx-src" ] && OFFLINE=-DFETCHCONTENT_FULLY_DISCONNECTED=ON
    say "configure $ARCH ($CXXLIB)"
    # Switched off, and why:
    #   cpuinfo      pytorch/cpuinfo has no QNX back end; MLAS falls back to compile-time features
    #   KleidiAI, XNNPACK, mimalloc, telemetry, python, tests, training: not needed for inference
    #   contrib ops, ML ops: smaller library; a nano detector uses only the standard ops
    #   device discovery: probes Linux sysfs / PCI; only the CPU device is wanted
    #   -Werror     ORT sets COMPILE_WARNING_AS_ERROR on every target; qcc's GCC 12.2 with libc++ raises
    #               false array-bounds, alloc-size-larger-than and maybe-uninitialized errors (in
    #               libc++ and avx512fintrin.h, not in ORT). Warnings stay on; they just do not stop it.
    cmake --compile-no-warning-as-error -S "$SRC/cmake" -B "$BUILD" -G "Unix Makefiles" \
        -DCMAKE_TOOLCHAIN_FILE="$HERE/qnx-toolchain.cmake" -DWFS_QNX_ARCH="$ARCH" -DWFS_QNX_CXXLIB="$CXXLIB" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$OUT" \
        -Donnxruntime_CMAKE_DEPS_MIRROR_DIR="$MIRROR" \
        -DONNX_CUSTOM_PROTOC_EXECUTABLE="$W/tools/protoc/bin/protoc" \
        -Donnxruntime_BUILD_SHARED_LIB=ON -Donnxruntime_BUILD_UNIT_TESTS=OFF \
        -Donnxruntime_ENABLE_PYTHON=OFF -Donnxruntime_ENABLE_TRAINING=OFF -Donnxruntime_ENABLE_LTO=OFF \
        -Donnxruntime_ENABLE_CPUINFO=OFF -Donnxruntime_USE_KLEIDIAI=OFF -Donnxruntime_USE_XNNPACK=OFF \
        -Donnxruntime_USE_MIMALLOC=OFF -Donnxruntime_ENABLE_TELEMETRY=OFF \
        -Donnxruntime_DISABLE_CONTRIB_OPS=ON -Donnxruntime_DISABLE_ML_OPS=ON \
        -Donnxruntime_DISABLE_DEVICE_DISCOVERY=ON -Donnxruntime_USE_FULL_PROTOBUF=OFF \
        ${OFFLINE:+"$OFFLINE"} > "$W/configure-$ARCH.log" 2>&1 || {
            grep -E 'CMake Error|Error' -A4 "$W/configure-$ARCH.log" | head -40
            die "configure failed (log: $W/configure-$ARCH.log)"; }
    say "configured: $W/configure-$ARCH.log"
}

# ---- 6. build -------------------------------------------------------------------------------------
build() {
    say "build onnxruntime -j$JOBS (log: $W/build-$ARCH.log)"
    cmake --build "$BUILD" --target onnxruntime -j"$JOBS" -- -k > "$W/build-$ARCH.log" 2>&1 || {
        grep -E 'error|Error' "$W/build-$ARCH.log" | head -30; die "build failed (log: $W/build-$ARCH.log)"; }
}

# ---- 7. stage the library and build the C test against it -----------------------------------------
stage() {
    mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/include"
    cp -a "$BUILD"/libonnxruntime.so* "$OUT/lib/"
    cp -a "$SRC"/include/onnxruntime/core/session/*.h "$OUT/include/"
    case "$ARCH" in x86_64) V=gcc_ntox86_64 ;; aarch64le) V=gcc_ntoaarch64le ;; esac
    qcc -V"$V" -std=gnu11 -Wall -Wextra -Werror -O2 -I"$OUT/include" -o "$OUT/bin/ortcheck" \
        "$HERE/test/ortcheck.c" -L"$OUT/lib" -lonnxruntime -lm
    python3 "$HERE/test/make_model.py" "$OUT/bin/add_relu.onnx"
    say "done: $OUT"
    ls -l "$OUT/bin" "$OUT/lib"
    ( cd "$OUT" && sha256sum bin/ortcheck bin/add_relu.onnx lib/libonnxruntime.so.* 2> /dev/null | sed 's/^/sha256 /' )
}

case "$STAGE" in
    fetch) fetch_all ;;
    configure) fetch_all; patch_src; configure ;;
    build) fetch_all; patch_src; configure; build ;;
    stage) stage ;;
    all) fetch_all; patch_src; configure; build; stage ;;
esac
