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

# mkqnximage: SDP 8.0 utility, used with --type qemu.
# Source: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html
img=$(command -v mkqnximage 2>/dev/null)
[ -z "$img" ] && [ -n "$QNX_HOST" ] && [ -x "$QNX_HOST/usr/bin/mkqnximage" ] && img="$QNX_HOST/usr/bin/mkqnximage"
if [ -n "$img" ]; then
    line PASS "mkqnximage" "$img"
else
    line MISSING "mkqnximage" "not on PATH or under QNX_HOST"
fi

# KVM is checked inside the Ubuntu-24.04 WSL2 distro, through wsl.exe (read-only; no wsl --install).
if command -v wsl.exe >/dev/null 2>&1 &&
   wsl.exe -l -v 2>/dev/null | tr -d '\000\r' | grep -q 'Ubuntu-24.04'; then
    if MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -u root -- test -c /dev/kvm 2>/dev/null; then
        line PASS "/dev/kvm (Ubuntu-24.04)" "present"
    else
        line MISSING "/dev/kvm (Ubuntu-24.04)" "absent; QEMU will be slow (performance.md)"
    fi
    qemu_in=$(MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- sh -c 'command -v qemu-system-x86_64' 2>/dev/null | tr -d '\000\r')
    if [ -n "$qemu_in" ]; then
        line PASS "qemu in Ubuntu-24.04" "$qemu_in"
    else
        line MISSING "qemu in Ubuntu-24.04" "not installed yet (informational)"
    fi
else
    line SKIP "/dev/kvm" "Ubuntu-24.04 WSL distro not found"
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
