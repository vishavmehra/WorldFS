#!/bin/sh
# tools/versions.sh — prints the toolchain facts of docs/dependencies.md 8.1. `make versions` tees it.
# Anything not installed prints "not installed"; QNX-only facts say so instead of guessing.
PY="${PYTHON:-python}"
ver() { if command -v "$1" >/dev/null 2>&1; then "$@" 2>/dev/null | head -1; else echo "not installed"; fi; }
pyver() { "$PY" -c "import importlib.metadata as m; print(m.version('$1'))" 2>/dev/null || echo "not installed"; }

echo "commit        $(git rev-parse --short HEAD 2>/dev/null || echo unknown)"
echo "qnx sdp       NOT RUN: needs QNX (VERIFY IN QNX 8.0: how to query)"
echo "qcc           $(ver qcc -V)"
echo "qemu          $(ver qemu-system-x86_64 --version)"
echo "python        $("$PY" --version 2>&1 || echo 'not installed')"
echo "mujoco        $(pyver mujoco)"
echo "numpy         $(pyver numpy)"
echo "host os       $(uname -sr 2>/dev/null || echo unknown)"
echo "host cpu      $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2 | sed 's/^ //') , $(nproc 2>/dev/null || echo ?) cores"
echo "kvm/accel     NOT RUN: needs QNX host check (see docs/performance.md)"
