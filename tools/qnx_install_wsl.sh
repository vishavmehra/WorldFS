#!/bin/sh
# tools/qnx_install_wsl.sh <installer.run> <sha256> -- stage the QNX SDP installer in WSL (Git Bash).
# 1. Checks the installer's SHA-256 on the Windows side; refuses on a mismatch.
# 2. Copies it into the Ubuntu-24.04 home directory and makes it executable.
# 3. Prints the command for YOU to start it through WSLg. This script never runs the installer,
#    never uses sudo, never accepts a licence and never types credentials. You do those in the
#    installer window.
cd "$(dirname "$0")/.." || exit 2
DISTRO=Ubuntu-24.04
export MSYS_NO_PATHCONV=1

[ $# -eq 2 ] || { echo "usage: sh tools/qnx_install_wsl.sh <installer.run> <sha256>"; exit 2; }
src="$1"; want=$(echo "$2" | tr 'A-F' 'a-f')
[ -f "$src" ] || { echo "FAIL installer not found: $src"; exit 1; }

got=$(sha256sum "$src" | cut -d' ' -f1)
if [ "$got" != "$want" ]; then
    echo "FAIL sha256 mismatch for $src"
    echo "     expected $want"
    echo "     got      $got"
    echo "     refusing to copy. Get the installer again from the vendor's site."
    exit 1
fi
echo "PASS sha256 matches ($got)"

# Windows path C:/x/y.run -> WSL path /mnt/c/x/y.run (cygpath, because Git Bash maps Temp to /tmp)
win=$(cygpath -m "$src")
drive=$(echo "$win" | cut -c1 | tr "A-Z" "a-z"); mnt="/mnt/$drive$(echo "$win" | cut -c3-)"
name=$(basename "$src")

if ! wsl.exe -l -v 2>/dev/null | tr -d '\0\r' | grep -q "$DISTRO"; then
    echo "FAIL $DISTRO is not installed; run tools/setup_wsl.sh"
    exit 1
fi

# Inside WSL: copy, make executable, re-check the hash there.
wsl.exe -d "$DISTRO" --exec sh -c 'cp "$1" "$HOME/$2" && chmod +x "$HOME/$2" && sha256sum "$HOME/$2"' sh "$mnt" "$name" 2>&1 | tr -d '\0\r' > build/qnx_install_wsl.out
cat build/qnx_install_wsl.out
if ! grep -q "$got" build/qnx_install_wsl.out; then
    echo "FAIL copy inside $DISTRO did not verify"
    exit 1
fi
echo "PASS copied to the WSL home as ~/$name (executable)"
echo ""
echo "To start the installer yourself, open an Ubuntu-24.04 window (WSLg shows it on screen) and run:"
echo "    ./$name"
echo "Enter the licence and any credentials only in the installer window. No sudo is needed here."
exit 0
