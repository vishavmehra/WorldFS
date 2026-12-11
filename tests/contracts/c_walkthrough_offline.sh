#!/bin/sh
# tests/contracts/c_walkthrough_offline.sh -- PROTECTED contract test (docs/testing.md section 3).
# Add only; never skip or loosen.
#
# I-16: the product runs with no model reachable. `make start` is replay mode.
# Host half (decides the exit code): the coprocessor, started as the walkthrough starts it, with no key and
# an offline guard, answers PING, every cached LABEL and every cached ASK from data/cache/ and tries
# to reach nothing but this machine. tests/contracts/walkthrough_offline_check.py does the work and proves
# its own guard first.
# Target half (QNX, `make start` and the first move with the network off): NOT RUN here. It is
# tests/contracts/target/c_walkthrough_offline.sh and fails loudly until the walkthrough exists on the target.
cd "$(dirname "$0")/../.." || exit 2

PY=""
for cand in "$PYTHON" .venv/Scripts/python.exe .venv/bin/python python3 python; do
    [ -n "$cand" ] || continue
    if "$cand" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)' >/dev/null 2>&1
    then PY="$cand"; break; fi
done
if [ -z "$PY" ]; then
    # A contract that cannot run is a failure, never a pass: I-16 would go unchecked.
    echo "c_walkthrough_offline: FAIL: no Python 3.10 or newer found (set PYTHON); the offline check did not run"
    exit 1
fi

if "$PY" tests/contracts/walkthrough_offline_check.py check; then
    echo "c_walkthrough_offline: PASS (host half); target half NOT RUN (needs QNX)"
    exit 0
fi
echo "c_walkthrough_offline: FAIL"
exit 1
