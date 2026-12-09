#!/bin/sh
# tests/run.sh -- the target test runner of docs/testing.md 2 (levels 3 to 7). Run it ON the QNX
# target, with the hooks of tests/fs/lib.sh and the variables of tests/timing/lib.sh set.
#
#   sh tests/run.sh fs          filesystem conformance, FS-1 to FS-123      (tests/fs/run_fs.sh)
#   sh tests/run.sh contracts   the target halves of the eight protected contracts
#                               (tests/contracts/target/run.sh)
#   sh tests/run.sh kill        resilience, TR-eyes ... TR-safety           (tests/kill/run_kill.sh)
#   sh tests/run.sh timing      TT-5 to TT-8 and the loop lateness          (tests/timing/run_timing.sh)
#   sh tests/run.sh all         fs, contracts, kill, timing, then reports what it has no runner for
#   sh tests/run.sh scenes | moves     levels 4 and 5: no runner here yet; FAILS and says so
#
# Extra arguments go to the runner: `sh tests/run.sh timing tt6 tt7`. Nothing is skipped: a level
# with no runner, or one that could not run, is a failure and is named in the last line
#   run: <p> levels passed, <f> failed or missing
# Exit status 0 only if no level failed. The levels run in order and do not stop at the first failure.
D=${0%/*}; [ "$D" = "$0" ] && D=.
if [ $# -eq 0 ]; then echo "usage: sh tests/run.sh fs|contracts|kill|timing|scenes|moves|all [args]"; exit 2; fi
level=$1; shift
p=0; f=0; missing=
run_level() {                     # run_level NAME CMD...
    _n=$1; shift
    echo "##### $_n"
    if "$@"; then p=$((p + 1)); else f=$((f + 1)); missing="$missing $_n"; fi
}
no_runner() {
    echo "##### $1"
    echo "run: FAIL: $1 has no runner in tests/run.sh yet (docs/testing.md 2 level $2); it is not part of this script"
    f=$((f + 1)); missing="$missing $1"
}
case $level in
    fs) run_level fs sh "$D/fs/run_fs.sh" "$@" ;;
    contracts) run_level contracts sh "$D/contracts/target/run.sh" "$@" ;;
    kill) run_level kill sh "$D/kill/run_kill.sh" "$@" ;;
    timing) run_level timing sh "$D/timing/run_timing.sh" "$@" ;;
    scenes) no_runner scenes 4 ;;
    moves) no_runner moves 5 ;;
    all)
        run_level fs sh "$D/fs/run_fs.sh"
        run_level contracts sh "$D/contracts/target/run.sh"
        no_runner scenes 4
        no_runner moves 5
        run_level kill sh "$D/kill/run_kill.sh"
        run_level timing sh "$D/timing/run_timing.sh"
        ;;
    *) echo "run: unknown level '$level'"; exit 2 ;;
esac
echo "run: $p levels passed, $f failed or missing${missing:+ (}${missing# }${missing:+)}"
[ "$f" -eq 0 ]
