#!/bin/sh
# tools/diff_entry.sh <start-hash> "<title>"
start="$1"; title="$2"
now=$(TZ=Asia/Kolkata date "+%Y-%m-%d %H:%M IST")
count=$(git rev-list --count "$start"..HEAD)
first=$(git rev-list --reverse "$start"..HEAD | head -1 | cut -c1-7)
last=$(git rev-parse --short HEAD)
cat <<EOF
## $now — $title

| Field | Value |
| --- | --- |
| Session | ? |
| Models | Opus: ? · Sonnet: ? · Haiku: this entry |
| Milestone | ? |
| Commits | $first..$last ($count) |
| Tests | ? |

**Goal.** ?

**Changed.**
| File | Kind | What | Why |
| --- | --- | --- | --- |
EOF
git diff --name-status "$start"..HEAD | awk '{
  k=$1; f=$2;
  kind=(k=="A")?"add":(k=="D")?"delete":(k ~ /^R/)?"move":"edit";
  printf "| `%s` | %s | ? | ? |\n", f, kind }'
cat <<EOF

**Protected files touched.** $(git diff --name-only "$start"..HEAD | grep -E 'qnx/(ctrl/loop\.c|armdrv/|safety/|common/(ipc|shm|config)\.h|tree/(connect|queue|perm)\.c)' | tr '\n' ' ')

**Verified.** ?

**Not verified.** ?

**Left open.** ?

**Docs updated.** ? · **Docs that now need updating.** ?

**Bugs.** ? · **Decisions.** ?
EOF
