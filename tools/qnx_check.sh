#!/bin/sh
# tools/qnx_check.sh -- QNX bring-up check (make qnx-check). Read-only; informational, exit 0.
# Prints one PASS, MISSING or SKIP line per item. Calls no QNX tool beyond a version query.
# Names marked "(name to verify)" are guesses to confirm against the SDP 8.0 install.
cd "$(dirname "$0")/.." || exit 2

line() { printf '%-8s %-28s %s\n' "$1" "$2" "$3"; }
[ -z "$QNX_HOST" ] && echo "SDP not installed: QNX_HOST is unset, so no QNX tool can be checked by path."

if [ -n "$QNX_HOST" ] && [ -d "$QNX_HOST" ]; then
    line PASS "QNX_HOST" "$QNX_HOST"
else
    line MISSING "QNX_HOST" "SDP not installed (or its environment script not sourced)"
fi
if [ -n "$QNX_TARGET" ] && [ -d "$QNX_TARGET" ]; then
    line PASS "QNX_TARGET" "$QNX_TARGET"
else
    line MISSING "QNX_TARGET" "SDP not installed (or its environment script not sourced)"
fi

if command -v qcc >/dev/null 2>&1; then
    line PASS "qcc -V" "$(qcc -V 2>&1 | head -1)"
else
    line MISSING "qcc" "not on PATH; SDP not installed"
fi

img=$(command -v mkqnximage 2>/dev/null)
[ -z "$img" ] && [ -n "$QNX_HOST" ] && [ -x "$QNX_HOST/usr/bin/mkqnximage" ] && img="$QNX_HOST/usr/bin/mkqnximage"
if [ -n "$img" ]; then
    line PASS "mkqnximage (name to verify)" "$img"
else
    line MISSING "mkqnximage (name to verify)" "not on PATH or under QNX_HOST"
fi

if grep -qi microsoft /proc/version 2>/dev/null; then
    if [ -e /dev/kvm ]; then line PASS "/dev/kvm (WSL)" "present"
    else line MISSING "/dev/kvm (WSL)" "absent; QEMU will be slow (performance.md)"; fi
else
    line SKIP "/dev/kvm" "not running under WSL"
fi

if command -v qemu-system-x86_64 >/dev/null 2>&1; then
    line PASS "qemu-system-x86_64" "$(qemu-system-x86_64 --version 2>&1 | head -1)"
else
    line MISSING "qemu-system-x86_64" "not on PATH"
fi

if command -v wsl.exe >/dev/null 2>&1; then
    distros=$(wsl.exe -l -v 2>/dev/null | tr -d '\000\r' | sed '/^[[:space:]]*$/d')
    if [ -n "$distros" ]; then
        line PASS "WSL distros (wsl -l -v)" ""
        echo "$distros" | sed 's/^/         /'
    else
        line MISSING "WSL distros" "wsl.exe reports none"
    fi
else
    line SKIP "WSL distros" "wsl.exe not on PATH (not Windows)"
fi
exit 0
