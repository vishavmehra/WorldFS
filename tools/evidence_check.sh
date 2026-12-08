#!/bin/sh
# tools/evidence_check.sh [evidence-file] — checks qnx-evidence.md before tagging (qnx-evidence.md 10.2).
# Exit 0 when all three checks pass; exit 1 on a failed check.
EV="${1:-qnx-evidence.md}"
[ -f "$EV" ] || { echo "evidence_check: no such file: $EV"; exit 1; }
status=0

# 1. no "pending" left
if grep -n "pending" "$EV"; then echo "pending rows remain"; status=1; fi

# 2. every cited file exists and the cited line is inside it
# (a for loop, not a pipe into while: exit inside a pipeline would not stop the script)
for cite in $(grep -oE 'qnx/[a-z_/]+\.[ch]:[0-9]+' "$EV" | sort -u); do
    f=${cite%:*}; n=${cite##*:}
    if [ ! -f "$f" ]; then echo "missing file: $f"; status=1; continue; fi
    if [ "$(wc -l < "$f")" -lt "$n" ]; then echo "line out of range: $f:$n"; status=1; fi
done

# 3. no unresolved VERIFY markers in cited files (a warning, not a failure)
files=$(grep -oE 'qnx/[a-z_/]+\.[ch]' "$EV" | sort -u)
if [ -n "$files" ]; then
    # shellcheck disable=SC2086
    for f in $files; do
        [ -f "$f" ] && grep -n "VERIFY IN QNX 8.0" "$f" && echo "warning: unresolved VERIFY markers in evidence files"
    done
fi

[ $status -eq 0 ] && echo "evidence_check: ok ($EV)"
exit $status
