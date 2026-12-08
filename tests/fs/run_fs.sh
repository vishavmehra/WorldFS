#!/bin/sh
# run_fs.sh -- run the filesystem conformance scripts (docs/testing.md 5) and print a summary.
#
#   sh tests/fs/run_fs.sh                 all ten scripts, FS-1 to FS-123
#   sh tests/fs/run_fs.sh fs_stat fs_dir  only those, in the order given
#
# Environment: WFS_ROOT (default /world), FSPROBE (default fsprobe on PATH), and the hooks listed at
# the top of lib.sh. Each line is PASS FS-n, FAIL FS-n <what happened> or SKIP FS-n <reason>.
# An id with no line at all (a script that stopped early), or with more than one, is printed as FAIL. The exit status is 1
# if there is any FAIL, 0 if not. A SKIP is not a pass: the summary counts it separately.
# NOT RUN on QNX yet; nothing here is a claim about the target.
D=${0%/*}; [ "$D" = "$0" ] && D=.
ALL="fs_namespace:1:14 fs_dir:15:29 fs_stat:30:46 fs_rename:47:58 fs_create:59:66 fs_links:67:72 fs_props:73:80 fs_control:81:89 fs_errors:90:112 fs_concurrency:113:123"
TMPD=${TMPDIR:-/tmp}/wfs_fs_run.$$
mkdir -p "$TMPD" || exit 2
trap 'rm -rf "$TMPD"' EXIT
trap 'exit 1' INT TERM HUP

if [ $# -eq 0 ]; then
    set -- fs_namespace fs_dir fs_stat fs_rename fs_create fs_links fs_props fs_control fs_errors fs_concurrency
fi

npass=0; nfail=0; nskip=0
for name in "$@"; do
    range=""
    for e in $ALL; do
        case $e in "$name":*) range=${e#*:} ;; esac
    done
    if [ -z "$range" ]; then echo "FAIL FS-0 unknown script '$name'"; nfail=$((nfail + 1)); continue; fi
    lo=${range%%:*}; hi=${range#*:}
    out=$TMPD/$name
    : > "$out"
    sh "$D/$name.sh" 2>&1 | while IFS= read -r line; do
        printf '%s\n' "$line"
        printf '%s\n' "$line" >> "$out"
    done
    missing=$(awk -v lo="$lo" -v hi="$hi" '
        /^(PASS|FAIL|SKIP) FS-[0-9]+/ { split($2, a, "-"); seen[a[2] + 0] = 1 }
        END { for (i = lo; i <= hi; i++) if (!(i in seen)) printf "%d ", i }' "$out")
    for i in $missing; do
        echo "FAIL FS-$i no result line: $name.sh stopped before it"
        echo "FAIL FS-$i no result line" >> "$out"
    done
    dups=$(awk '/^(PASS|FAIL|SKIP) FS-[0-9]+/ { split($2, a, "-"); n[a[2] + 0]++ }
        END { for (i in n) if (n[i] > 1) printf "%d:%d ", i, n[i] }' "$out")
    for d in $dups; do
        echo "FAIL FS-${d%%:*} printed ${d#*:} result lines; each check prints exactly one"
        echo "FAIL FS-${d%%:*} duplicate result lines" >> "$out"
    done
    p=$(grep -c '^PASS FS-' "$out"); f=$(grep -c '^FAIL FS-' "$out"); s=$(grep -c '^SKIP FS-' "$out")
    npass=$((npass + p)); nfail=$((nfail + f)); nskip=$((nskip + s))
    echo "-- $name: pass=$p fail=$f skip=$s"
done
echo "SUMMARY pass=$npass fail=$nfail skip=$nskip (a SKIP is not a pass; a FAIL here is a claim only about this run)"
[ "$nfail" -eq 0 ]
