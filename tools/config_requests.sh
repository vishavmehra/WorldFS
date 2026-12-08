#!/bin/sh
# tools/config_requests.sh [DIR...] -- lists CONFIG-REQUEST defines under DIR/qnx (read-only).
#
# A CONFIG-REQUEST is a module-level #define that asks for a tunable to be moved to config.h
# (CLAUDE.md 4.2):   #define WFS_<AREA>_<NAME> <value>  /* CONFIG-REQUEST: move to config.h */
# Flags:
#   (a) the same name has different values across the DIRs given       -> exit 1
#   (b) the name is already defined in that DIR's qnx/common/config.h    -> exit 1
#   (c) the name does not match WFS_<AREA>_<NAME>                        -> reported only
# DIR defaults to the current repository root. Nothing under DIR is written.
cd "$(dirname "$0")/.." || exit 2
[ $# -eq 0 ] && set -- .

mkdir -p build
ROWS="build/config_requests.rows.$$"
CFGN="build/config_requests.cfg.$$"
trap 'rm -f "$ROWS" "$CFGN"' EXIT
: > "$ROWS"
: > "$CFGN"

for d in "$@"; do
    if [ ! -d "$d/qnx" ]; then
        echo "skip: $d/qnx is not a directory"
        continue
    fi
    # Rows: name, value, file:line, dir (tab separated)
    grep -rn --include='*.h' --include='*.c' -E '#define[[:space:]]+[A-Za-z0-9_]+.*CONFIG-REQUEST' "$d/qnx" |
    sed -E 's|^(.*):([0-9]+):(.*)$|\1\t\2\t\3|' |
    awk -F'\t' -v dir="$d" '{
        t = $3
        sub(/^[ \t]*#[ \t]*define[ \t]+/, "", t)
        name = t; sub(/[ \t].*$/, "", name)
        val = substr(t, length(name) + 1)
        sub(/\/\*.*$/, "", val)
        gsub(/^[ \t]+|[ \t]+$/, "", val)
        printf "%s\t%s\t%s:%s\t%s\n", name, val, $1, $2, dir
    }' >> "$ROWS"

    cfg="$d/qnx/common/config.h"
    if [ -f "$cfg" ]; then
        grep -oE '#define[[:space:]]+[A-Za-z0-9_]+' "$cfg" |
        sed -E 's/^#define[[:space:]]+//' |
        sed "s|^|$d	|" >> "$CFGN"
    fi
done

awk -F'\t' '
    FILENAME == ARGV[1] { cfg[$1 SUBSEP $2] = 1; next }
    {
        n++; name[n] = $1; val[n] = $2; loc[n] = $3; dir[n] = $4
        if (!($1 in seen)) { seen[$1] = 1 }
        vals[$1] = vals[$1] "\n" $2
    }
    END {
        print "CONFIG-REQUEST defines (" n "):"
        print "name\tvalue\tfile:line"
        for (i = 1; i <= n; i++) printf "%s\t%s\t%s\n", name[i], val[i], loc[i]
        bad = 0
        for (i = 1; i <= n; i++) {
            if ((dir[i] SUBSEP name[i]) in cfg) {
                print "(b) " name[i] " is already defined in " dir[i] "/qnx/common/config.h (" loc[i] ")"
                bad = 1
            }
        }
        for (nm in seen) {
            k = split(vals[nm], distinct, "\n")
            delete uniq; m = 0
            for (j = 1; j <= k; j++) if (distinct[j] != "" && !(distinct[j] in uniq)) { uniq[distinct[j]] = 1; m++ }
            if (m > 1) {
                print "(a) " nm " has different values:"
                for (i = 1; i <= n; i++) if (name[i] == nm) print "      " val[i] "  at " loc[i]
                bad = 1
            }
        }
        for (i = 1; i <= n; i++)
            if (name[i] !~ /^WFS_[A-Z0-9]+_[A-Z0-9_]+$/)
                print "(c) " name[i] " does not match WFS_<AREA>_<NAME> (" loc[i] ")"
        if (n == 0) print "no CONFIG-REQUEST defines found"
        exit bad
    }' "$CFGN" "$ROWS"
