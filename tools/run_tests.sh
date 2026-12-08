#!/bin/sh
# tools/run_tests.sh — the QNX test plan (`make test`, docs/testing.md 16). Needs QNX and QEMU.
# Exit 2 = not run on this host (no QNX); never a pass.
if [ "$(uname -s 2>/dev/null)" != "QNX" ] && [ -z "$QNX_TARGET" ]; then
    echo "NOT RUN: needs QNX"
    exit 2
fi
echo "run_tests: QNX test plan not implemented yet (docs/testing.md sections 5 to 10)"
exit 2
