#!/bin/sh
# tools/setup_wsl.sh -- checks the WSL2 Ubuntu-24.04 side for QEMU and KVM. Run from Git Bash.
# Read-only: installs nothing. Prints one PASS or FAIL line per check, and for each FAIL the
# command for you to run yourself inside Ubuntu-24.04. Exit 0 only if every check passes.
cd "$(dirname "$0")/.." || exit 2
DISTRO=Ubuntu-24.04
export MSYS_NO_PATHCONV=1

if ! command -v wsl.exe >/dev/null 2>&1; then
    echo "FAIL wsl.exe not found (not Windows, or WSL is not installed)"
    exit 1
fi
if ! wsl.exe -l -v 2>/dev/null | tr -d '\0\r' | grep -q "$DISTRO"; then
    echo "FAIL $DISTRO is not installed; install it yourself (wsl --install -d $DISTRO), then rerun"
    exit 1
fi

# Runs inside the distro. Plain POSIX sh, double quotes only (the whole script travels in one argument).
REMOTE="
dpkg -s qemu-system-x86 >/dev/null 2>&1 && echo 'PASS qemu-system-x86 installed' || echo 'FAIL qemu-system-x86 not installed'
dpkg -s qemu-utils >/dev/null 2>&1 && echo 'PASS qemu-utils installed' || echo 'FAIL qemu-utils not installed'
test -c /dev/kvm && echo 'PASS /dev/kvm exists' || echo 'FAIL /dev/kvm missing'
test -r /dev/kvm && test -w /dev/kvm && echo 'PASS /dev/kvm readable and writable' || echo \"FAIL /dev/kvm not readable and writable for \$(id -un)\"
if [ \"\$(id -u)\" = 0 ]; then echo 'PASS running as root (kvm group not needed)'
elif id -nG | tr ' ' '\n' | grep -qx kvm; then echo 'PASS user is in the kvm group'
else echo 'FAIL user is not in the kvm group'; fi
"
out=$(wsl.exe -d "$DISTRO" --exec sh -c "$REMOTE" 2>&1 | tr -d '\0\r')
echo "$out"

status=0
echo "$out" | grep -q '^FAIL' && status=1
if echo "$out" | grep -q 'qemu-system-x86 not installed\|qemu-utils not installed'; then
    echo ""
    echo "To install QEMU, run this yourself inside $DISTRO (this script does not install it):"
    echo "    sudo apt-get install -y qemu-system-x86 qemu-utils"
fi
if echo "$out" | grep -q 'not in the kvm group'; then
    echo ""
    echo "To join the kvm group, run this yourself inside $DISTRO, then restart the distro:"
    echo "    sudo usermod -aG kvm \$USER"
    echo "    (from Windows PowerShell) wsl.exe --terminate $DISTRO"
fi
exit $status
