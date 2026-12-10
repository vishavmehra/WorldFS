#!/bin/sh
# tests/kill/tr_referee.sh -- TR-referee: kill wfs-referee ten times idle and ten times during a move
# (docs/testing.md 8, the row for wfs-referee). The engine, the probes, the criteria and the
# meaning of every column of results/kill.csv are in tests/kill/lib.sh; read its header first.
# A failed criterion in any trial is a FAIL; a missing hook or a system that is not up is a FAIL,
# never a skip.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tr_main wfs-referee referee
