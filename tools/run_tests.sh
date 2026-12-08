#!/bin/sh
# tools/run_tests.sh — the test runner (`make test`, `make results-host`; docs/testing.md 1, 18b).
#
#   sh tools/run_tests.sh --host [--out DIR]   host mode: level 1 and the Python tests.
#                                              Writes DIR/unit.txt and DIR/summary.md (DIR defaults
#                                              to results/). PYTHON may be set, as for py-test.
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
commit=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
cmd="tools/run_tests.sh --host --out $out"
mkdir -p "$out" || exit 2

# Level 1 and the contract tests run inside host-test; py-test is the Python suite.
{
    echo "# $cmd (commit $commit)"
    echo "## host-test"
    "$MAKE_BIN" host-test
} > "$out/unit.txt" 2>&1
rc_unit=$?
{
    echo "## py-test"
    "$MAKE_BIN" py-test PYTHON="$PYTHON"
} >> "$out/unit.txt" 2>&1
rc_py=$?

# Parse real counts from this run's output.
checks=$(grep -E '^[^ ]+: [0-9]+ checks, [0-9]+ failed$' "$out/unit.txt" |
         sed -E 's/^.*: ([0-9]+) checks, ([0-9]+) failed$/\1 \2/' |
         awk '{c+=$1; f+=$2; n++} END {printf "%d %d %d", c+0, f+0, n+0}')
set -- $checks
c_checks=$1; c_failed=$2; c_files=$3
hostline=$(grep -E '^host-test: [0-9]+ passed, [0-9]+ failed' "$out/unit.txt" | tail -1)
host_p=$(echo "$hostline" | sed -nE 's/^host-test: ([0-9]+) passed.*/\1/p')
host_f=$(echo "$hostline" | sed -nE 's/^host-test: [0-9]+ passed, ([0-9]+) failed.*/\1/p')
py_line=$(sed -n '/^## py-test/,$p' "$out/unit.txt" | grep -E '[0-9]+ (passed|failed)' | tail -1)
if grep -q 'py-test: NOT RUN' "$out/unit.txt"; then
    py_result="NOT RUN (python missing)"; py_status="NOT RUN"
else
    py_p=$(echo "$py_line" | grep -oE '[0-9]+ passed' | grep -oE '[0-9]+'); py_p=${py_p:-0}
    py_f=$(echo "$py_line" | grep -oE '[0-9]+ failed' | grep -oE '[0-9]+'); py_f=${py_f:-0}
    if [ -z "$py_line" ]; then py_result="no tests collected (py-test exit $rc_py)"
    else py_result="$py_p passed, $py_f failed"; fi
    if [ $rc_py -eq 0 ]; then py_status=PASS; else py_status=FAIL; fi
fi
if [ $rc_unit -eq 0 ]; then unit_status=PASS; else unit_status=FAIL; fi

{
    echo "<!-- $cmd (commit $commit) -->"
    echo "# Test results: host mode"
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

echo "run_tests: wrote $out/unit.txt and $out/summary.md"
if [ $rc_unit -eq 0 ] && [ $rc_py -eq 0 ]; then exit 0; fi
exit 1
