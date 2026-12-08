#!/bin/sh
# tools/worktrees.sh -- read-only summary of every git worktree (no fetch, no checkout, no writes).
# For each worktree: path and branch; commits ahead and behind main; last commit time and subject;
# dirty file count. Ahead and behind are against the local main branch.
cd "$(dirname "$0")/.." || exit 2

git worktree list --porcelain | awk '
    /^worktree /  { if (path != "") print path "\t" branch; path = substr($0, 10); branch = "(detached)" }
    /^branch /    { branch = substr($0, 8); sub(/^refs\/heads\//, "", branch) }
    END           { if (path != "") print path "\t" branch }
' | while IFS='	' read -r path branch; do
    ref="$branch"
    [ "$branch" = "(detached)" ] && ref=HEAD
    counts=$(git -C "$path" rev-list --left-right --count "main...$ref" 2>/dev/null)
    behind=$(echo "$counts" | awk '{print $1}')
    ahead=$(echo "$counts" | awk '{print $2}')
    last=$(git -C "$path" log -1 --format='%ci  %s' 2>/dev/null)
    dirty=$(git -C "$path" status --porcelain 2>/dev/null | wc -l | tr -d ' ')
    echo "$path"
    echo "  branch:  $branch"
    echo "  vs main: ahead $ahead, behind $behind"
    echo "  last:    $last"
    echo "  dirty:   $dirty file(s)"
done
