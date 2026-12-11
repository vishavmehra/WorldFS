#!/bin/sh
# tests/load_l2.sh — the hostile load L2, ten minutes, run ON QNX (docs/performance.md).
# Off QNX it prints NOT RUN and exits 2; it never stubs a result.
if [ "$(uname -s 2>/dev/null)" != "QNX" ]; then
    echo "NOT RUN: needs QNX"
    exit 2
fi
( while :; do ls -lR /world > /dev/null; done ) &
( while :; do stat /world/shelf/gear > /dev/null; done ) &
( while :; do :; done ) &          # busy loop, normal priority
( while :; do :; done ) &
sleep 600
kill %1 %2 %3 %4
cat /world/.wfs/timing
