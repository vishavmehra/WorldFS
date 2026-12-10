#!/bin/sh
# tests/timing/host_env.sh -- run on the HOST (Linux or WSL) where QEMU runs. Prints the five
# values of TT-8 (docs/testing.md 9) as lines the timing scripts source, to stdout:
#
#   sh tests/timing/host_env.sh > results/timing_env.sh        then on the target: TT_ENV_FILE=...
#
# It reads what is true now: the CPU model of this machine, and the command line of the QEMU that
# is running (its -smp, its accelerator, its binary's version). It guesses nothing: a value it
# cannot read is a FAIL (exit 1, the reason on stderr), so a result is never filed under invented
# conditions. Any value already in the environment (TT_HOST_CPU, TT_QEMU_CORES, TT_QEMU_VERSION,
# TT_KVM, TT_COMMIT) is used as given and not looked up. Tools: awk grep ps sed head git.
D=${0%/*}; [ "$D" = "$0" ] && D=.
ROOT=$(cd "$D/../.." 2>/dev/null && pwd)
bad=0
miss() { echo "host_env: cannot determine $1: $2" >&2; bad=1; }

QALL=$(ps -eo args 2>/dev/null | grep "[q]emu-system")
QN=$(printf '%s\n' "$QALL" | grep -c .)
QCMD=$(printf '%s\n' "$QALL" | head -n 1)
# Which QEMU is meant is not a guess: with two running, the values must be given.
if [ "$QN" -gt 1 ]; then QCMD=; QAMBIG="$QN QEMU processes are running"; fi

if [ -z "$TT_HOST_CPU" ]; then
    TT_HOST_CPU=$(awk -F': *' '/^model name/ { print $2; exit }' /proc/cpuinfo 2>/dev/null)
    [ -n "$TT_HOST_CPU" ] || miss TT_HOST_CPU "no 'model name' in /proc/cpuinfo; set TT_HOST_CPU"
fi
if [ -z "$TT_QEMU_CORES" ]; then
    if [ -n "$QCMD" ]; then
        # -smp 2   or   -smp cpus=2,sockets=1   or   -smp 4,maxcpus=8
        TT_QEMU_CORES=$(printf '%s\n' "$QCMD" | sed -n 's/.* -smp \(cpus=\)\{0,1\}\([0-9][0-9]*\).*/\2/p')
    fi
    [ -n "$TT_QEMU_CORES" ] || miss TT_QEMU_CORES "${QAMBIG:-no running QEMU with -smp on its command line}; start it first or set TT_QEMU_CORES"
fi
if [ -z "$TT_QEMU_VERSION" ]; then
    QBIN=$(printf '%s\n' "$QCMD" | awk '{ print $1 }')
    QBIN=$(command -v "$QBIN" 2>/dev/null || command -v qemu-system-x86_64 2>/dev/null)
    if [ -n "$QBIN" ] && [ -x "$QBIN" ]; then
        TT_QEMU_VERSION=$("$QBIN" --version 2>/dev/null | head -n 1)
    fi
    [ -n "$TT_QEMU_VERSION" ] || miss TT_QEMU_VERSION "no QEMU binary answered --version; set TT_QEMU_VERSION"
fi
if [ -z "$TT_KVM" ]; then
    if [ -n "$QCMD" ]; then
        # QEMU's default accelerator is TCG (software). It is KVM only if asked for.
        if printf '%s\n' "$QCMD" | grep -Eq -- '-enable-kvm|-accel[ =]kvm|accel=kvm'; then
            [ -e /dev/kvm ] && TT_KVM=1 || miss TT_KVM "QEMU asks for KVM but /dev/kvm is not there"
        else
            TT_KVM=0
        fi
    else
        miss TT_KVM "${QAMBIG:-no running QEMU to read the accelerator from}; start it first or set TT_KVM"
    fi
fi
if [ -z "$TT_COMMIT" ]; then
    TT_COMMIT=$(git -c safe.directory="*" -C "$ROOT" rev-parse --short=12 HEAD 2>/dev/null)
    if [ -n "$TT_COMMIT" ] && [ -n "$(git -c safe.directory="*" -C "$ROOT" status --porcelain 2>/dev/null | grep -v ' results/' | head -n 1)" ]; then
        TT_COMMIT=$TT_COMMIT-dirty
    fi
    [ -n "$TT_COMMIT" ] || miss TT_COMMIT "git did not give a commit; set TT_COMMIT"
fi
[ "$bad" -eq 0 ] || exit 1
q() { printf "%s" "$1" | tr -d "'"; }
echo "TT_HOST_CPU='$(q "$TT_HOST_CPU")'"
echo "TT_QEMU_CORES='$(q "$TT_QEMU_CORES")'"
echo "TT_QEMU_VERSION='$(q "$TT_QEMU_VERSION")'"
echo "TT_KVM='$(q "$TT_KVM")'"
echo "TT_COMMIT='$(q "$TT_COMMIT")'"
