#!/bin/sh
# tests/timing/tt8_env_record.sh -- TT-8, the record that goes with every timing result
# (docs/testing.md 9: "host CPU, cores given to QEMU, QEMU version, whether hardware
# virtualisation was on, the commit"; performance.md 2.5 and 9.2 rule 1 add the load).
#
# Writes results/timing_env.txt: the five values from the environment (the host side knows them;
# tests/timing/host_env.sh prints them) plus what only the target can say: uname, the clock's
# resolution and read cost, the loop period and where the timing numbers come from (D-124), the
# mode. It FAILS if any of the five values is missing or malformed: a number without its
# conditions is not a result. Every other TT script checks the same values (tests/timing/lib.sh)
# and copies them into every row of timing.csv, and refuses to add a row to a results directory
# written under a different environment.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tt_begin tt8_env_record
OUTF=$RES/timing_env.txt
ENVL=$(tt_env_line)
if [ -s "$OUTF" ]; then
    grep -qxF "# env: $ENVL" "$OUTF" || tt_die "$OUTF was written under another environment (its '# env:' line differs); use a fresh WFS_RESULTS"
fi
CLK=$("$LATPROBE" clock 2>&1)
case $CLK in OK*) ;; *) tt_die "latprobe clock gave: $CLK" ;; esac
TIM=$TMPD/timing
cat "$W/.wfs/timing" > "$TIM" 2>/dev/null || tt_die "cannot read $W/.wfs/timing"
PERIOD=$(awk '$1 == "period_us" { print $2 }' "$TIM")
WHERE=$(awk '$1 == "where" { print $2 }' "$TIM")
[ -n "$PERIOD" ] || tt_die "$W/.wfs/timing has no period_us line"
{
    echo "# command: ${TT_CMD:-$0}"
    echo "# commit: $TT_COMMIT"
    echo "# env: $ENVL"
    echo "host_cpu=$TT_HOST_CPU"
    echo "qemu_cores=$TT_QEMU_CORES"
    echo "qemu_version=$TT_QEMU_VERSION"
    echo "kvm=$TT_KVM"
    echo "commit=$TT_COMMIT"
    echo "load=$TT_LOAD"
    echo "recorded=$STAMP"
    echo "target_uname=$(uname -a 2>/dev/null)"
    echo "target_clock=${CLK#OK }"
    echo "loop_period_us=$PERIOD"
    echo "timing_where=${WHERE:-not stated}"
    echo "mode=$(get_mode)"
    # VERIFY IN QNX 8.0: `pidin info` prints the CPU, release and free memory lines (pidin is in the SDK).
    if have pidin; then echo "target_pidin_info=$(pidin info 2>/dev/null | head -n 2 | tr '\n' '|')"; else echo "target_pidin_info=pidin not on the path"; fi
} > "$OUTF" || tt_die "cannot write $OUTF"
echo "$TNAME: wrote $OUTF"
cat "$OUTF"
if [ -z "$WHERE" ]; then
    echo "$TNAME: NOTE: $W/.wfs/timing has no 'where' line, so the origin of the loop numbers is not stated (D-124)"
fi
echo "$TNAME: done"
