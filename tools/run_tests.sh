#!/bin/sh
# tools/run_tests.sh — the test runner (`make test`, `make results-host`; docs/testing.md 1, 18b).
#
#   sh tools/run_tests.sh --host [--out DIR]   host mode: level 1 and the Python tests.
#                                              Writes DIR/unit.txt (tail of host-test), DIR/py.txt
#                                              (tail of py-test) and DIR/summary.md. DIR defaults to
#                                              results/; make results-host uses results/host.
#                                              PYTHON may be set, as for py-test.
#   sh tools/run_tests.sh                      the QNX test plan: not implemented here (exit 2).
#
# Every number in summary.md comes from this run. Rows that need QNX, QEMU or the scene and
# move sets say NOT RUN; they never show a number. Exit 0 only if host-test and py-test pass.
cd "$(dirname "$0")/.." || exit 2

mode=target
out=results
while [ $# -gt 0 ]; do
    case "$1" in
        --host) mode=host ;;
        --out)  shift; out="${1:-results}" ;;
        *)      echo "run_tests: unknown argument: $1"; exit 2 ;;
    esac
    shift
done

if [ "$mode" != host ]; then
    if [ "$(uname -s 2>/dev/null)" != "QNX" ] && [ -z "$QNX_TARGET" ]; then
        echo "NOT RUN: needs QNX"
        exit 2
    fi
    echo "run_tests: QNX test plan not implemented yet (docs/testing.md sections 5 to 10)"
    exit 2
fi

# ---------------------------------------------------------------- host mode
if command -v mingw32-make >/dev/null 2>&1; then MAKE_BIN=mingw32-make; else MAKE_BIN=make; fi
if [ -z "$PYTHON" ]; then
    if [ -f .venv/Scripts/python.exe ]; then PYTHON=.venv/Scripts/python.exe
    elif [ -f .venv/bin/python ]; then PYTHON=.venv/bin/python
    else PYTHON=python; fi
fi
commit=$(git rev-parse HEAD 2>/dev/null || echo unknown)
short=$(echo "$commit" | cut -c1-7)
# results/ is excluded: a run rewrites it, so it must not make the tree look changed.
if [ -n "$(git status --porcelain -- . ':(exclude)results' 2>/dev/null)" ]; then tree=dirty; else tree=clean; fi
cmd="tools/run_tests.sh --host --out $out"
mkdir -p "$out" || exit 2
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
[ -d build ] && cache=warm || cache="cold (no build/ directory)"

# WFS_HOST_CMD and WFS_PY_CMD replace the two commands; tests/contracts/c_tool_guards.sh uses
# them to check the parsing below in seconds. Real runs leave them unset.
run_host() { if [ -n "$WFS_HOST_CMD" ]; then (eval "$WFS_HOST_CMD"); else "$MAKE_BIN" host-test; fi; }
run_py()   { if [ -n "$WFS_PY_CMD" ]; then (eval "$WFS_PY_CMD"); else "$MAKE_BIN" py-test PYTHON="$PYTHON"; fi; }

stamp=$(date '+%Y-%m-%d %H:%M:%S %z')
t0=$(date +%s)
run_host > "$tmp/unit" 2>&1; rc_unit=$?
t1=$(date +%s)
run_py > "$tmp/py" 2>&1; rc_py=$?
t2=$(date +%s)
dur_unit=$((t1 - t0)); dur_py=$((t2 - t1))

# The raw tails: the last lines of each run, with a header that says how much was cut.
tails=60
for k in unit py; do
    n=$(wc -l < "$tmp/$k")
    { echo "# $cmd, commit $commit, last $tails of $n lines"; tail -n $tails "$tmp/$k"; } > "$out/$k.txt"
done

# Parse real counts from this run's output.
checks=$(grep -E '^[^ ]+: [0-9]+ checks, [0-9]+ failed$' "$tmp/unit" |
         sed -E 's/^.*: ([0-9]+) checks, ([0-9]+) failed$/\1 \2/' |
         awk '{c+=$1; f+=$2; n++} END {printf "%d %d %d", c+0, f+0, n+0}')
set -- $checks
c_checks=$1; c_failed=$2; c_files=$3
hostline=$(grep -E '^host-test: [0-9]+ passed, [0-9]+ failed' "$tmp/unit" | tail -1)
host_p=$(echo "$hostline" | sed -nE 's/^host-test: ([0-9]+) passed.*/\1/p')
host_f=$(echo "$hostline" | sed -nE 's/^host-test: [0-9]+ passed, ([0-9]+) failed.*/\1/p')
host_nr=$(grep -c 'NOT RUN' "$tmp/unit")
py_line=$(grep -E '[0-9]+ (passed|failed|skipped|errors?)' "$tmp/py" | tail -1)
if grep -q 'py-test: NOT RUN' "$tmp/py"; then
    py_result="NOT RUN (python missing)"; py_status="NOT RUN"
else
    num() { echo "$py_line" | grep -oE "[0-9]+ $1" | grep -oE '^[0-9]+'; }
    py_p=$(num passed); py_f=$(num failed); py_s=$(num skipped); py_e=$(num 'errors?')
    if [ -z "$py_line" ]; then py_result="no tests collected (py-test exit $rc_py)"
    else py_result="${py_p:-0} passed, ${py_f:-0} failed, ${py_s:-0} skipped, ${py_e:-0} errors"; fi
    if [ $rc_py -eq 0 ]; then py_status=PASS; else py_status=FAIL; fi
fi
if [ $rc_unit -eq 0 ]; then unit_status=PASS; else unit_status=FAIL; fi

# The machine, so a number can be told from one measured somewhere else.
os=$(uname -srm 2>/dev/null)
case "$(uname -s 2>/dev/null)" in
    MINGW*|MSYS*|CYGWIN*) winver=$(cmd.exe //c ver 2>/dev/null | tr -d '\r' | grep -v '^$') ;;
esac
gccv="$(${HOST_CC:-gcc} --version 2>&1 | head -1) [$(${HOST_CC:-gcc} -dumpmachine 2>&1)]"
pyv=$("$PYTHON" --version 2>&1 | head -1)
pytestv=$("$PYTHON" -m pytest --version 2>&1 | head -1)
makev=$("$MAKE_BIN" --version 2>&1 | head -1)

{
    echo "# Test results: measured on host, not QNX"
    echo
    echo "Every number here came from the run described below and is a host number. Rows for QNX,"
    echo "QEMU or the scene and move sets say NOT RUN and carry no number."
    echo
    echo "| Field | Value |"
    echo "| --- | --- |"
    echo "| Date and time | $stamp |"
    echo "| Command | \`$cmd\` |"
    echo "| Git commit | $commit (tree $tree, results/ excluded) |"
    echo "| Machine | ${winver:+$winver; }$os |"
    echo "| C compiler | $gccv |"
    echo "| Python | $pyv; $pytestv |"
    echo "| make | $makev; build jobs NPROC=${NPROC:-4} |"
    echo "| host-test duration | $dur_unit s wall, build/ $cache at start |"
    echo "| py-test duration | $dur_py s wall |"
    echo
    echo "Durations are wall-clock on a shared laptop and move with whatever else it is running."
    echo "host-test has no skip count: a script passes when its host half passes. Lines containing"
    echo "NOT RUN in the full host-test output (target halves that did not run): $host_nr."
    echo
    echo "| Metric | Target | Result | Pass/fail |"
    echo "| --- | --- | --- | --- |"
    echo "| Level 1 unit: C checks | Every check passes | $c_checks checks in $c_files files, $c_failed failed | $unit_status |"
    echo "| Host-test summary (unit, contract, include audit) | 0 failed | $host_p passed, $host_f failed | $unit_status |"
    echo "| Python tests (\`py-test\`) | 0 failed | $py_result | $py_status |"
    echo "| Level 2 contract tests (QNX side) | Pass on QNX | NOT RUN (needs QNX) | NOT RUN |"
    echo "| Level 3 filesystem conformance, FS-1 to FS-123 | Pass | NOT RUN (needs QNX) | NOT RUN |"
    echo "| Scene set: detection | 98% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: false objects | Under 2% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: position error, median | 5 mm | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: position error, 95th percentile | 12 mm | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: size error, median | 4 mm | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: shape | 90% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: parent | 98% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: name | 90% hosted | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Scene set: mass within 20% | 85% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: should-succeed that succeed and verify | 90% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: should-refuse with expected errno | 100% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: joint motion on refusals | Zero | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: tree matches truth after every entry | 100% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: identity preserved on success | 95% | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Move set: median move duration | Under 10 s | NOT RUN (needs scene set) | NOT RUN |"
    echo "| Level 6 resilience: kill each process | 0 unsafe motion | NOT RUN (needs QNX) | NOT RUN |"
    echo "| Level 7 timing: loop lateness, stop latency, round trips | Targets in performance.md | NOT RUN (needs QNX) | NOT RUN |"
} > "$out/summary.md"

echo "run_tests: wrote $out/unit.txt, $out/py.txt and $out/summary.md"
if [ $rc_unit -eq 0 ] && [ $rc_py -eq 0 ]; then exit 0; fi
exit 1
