#!/bin/sh
# tools/clean_clone_check.sh -- `make check-clone`. Does what a judge does on a fresh machine, as
# far as is honest here: clone, `make models`, `make test-host`, `make py-test`, `make start-host`
# smoke. One PASS/FAIL/SKIP line per step with wall time and the last decisive output line.
# The clone goes to a NEW folder under $WFS_CLONE_PARENT (default $TMPDIR or /tmp), never inside
# a worktree of this repository, and is deleted at the end. Report: results/host/clean_clone.txt.
#
#   WFS_CLONE_SRC         repository to clone (default: the main checkout of this repository)
#   WFS_CLONE_PARENT      where the clone folder is made
#   WFS_MAIN_PYTHON       python with the host dependencies (default: .venv of the source repo);
#                         it stands in for "create a venv and pip install", which is never run here
#   WFS_MODEL_LIMIT_MB    skip the model download above this size and reuse the source repo's copy
#   WFS_CHECK_STEPS       steps to run, default "clone models test-host py-test start-host"
#   WFS_CHECK_OUT         report file (default results/host/clean_clone.txt)
unset MAKELEVEL MAKEFLAGS MFLAGS     # a sub-make would print "Entering directory" lines
ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 2
OUT="${WFS_CHECK_OUT:-$ROOT/results/host/clean_clone.txt}"
STEPS="${WFS_CHECK_STEPS:-clone models test-host py-test start-host}"
LIMIT_MB="${WFS_MODEL_LIMIT_MB:-200}"

common=$(git -C "$ROOT" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)
SRC="${WFS_CLONE_SRC:-$(dirname "$common")}"
PARENT="${WFS_CLONE_PARENT:-${TMPDIR:-/tmp}}"
u() { cygpath -u "$1" 2>/dev/null || echo "$1"; }

# Refuse to write inside any worktree of this repository (the main checkout included).
git -C "$ROOT" worktree list --porcelain | sed -n 's/^worktree //p' | while IFS= read -r wt; do
    case "$(u "$PARENT")/" in "$(u "$wt")"/*) echo "refusing: $PARENT is inside the worktree $wt"; exit 3 ;; esac
done
[ $? -eq 3 ] && exit 2
git -C "$SRC" rev-parse HEAD >/dev/null 2>&1 || { echo "not a git repository: $SRC"; exit 2; }

TS=$(date +%Y%m%d-%H%M%S)
CLONE="$PARENT/clone-$TS"
LOGS="$PARENT/clone-$TS.logs"
mkdir -p "$LOGS" "$(dirname "$OUT")" || exit 2
: > "$OUT"

if command -v make >/dev/null 2>&1; then MAKE=make
elif command -v mingw32-make >/dev/null 2>&1; then MAKE=mingw32-make
else echo "no make or mingw32-make on PATH"; exit 2; fi
PY="${WFS_MAIN_PYTHON:-}"
[ -z "$PY" ] && for p in "$SRC/.venv/Scripts/python.exe" "$SRC/.venv/bin/python"; do
    [ -f "$p" ] && PY=$p && break
done
MAIN_MODEL="$SRC/host/plant/models/menagerie/franka_emika_panda"

# The report file must not carry the user's profile path.
HOME_M=$(cygpath -m "$HOME" 2>/dev/null || echo "$HOME")
say() {
    printf '%s\n' "$*"
    printf '%s\n' "$*" | sed -e "s|$HOME_M|~|g" -e "s|$HOME|~|g" >> "$OUT"
}
now_ms() {
    n=$(date +%s%N 2>/dev/null)
    case "$n" in ""|*N) echo $(( $(date +%s) * 1000 )) ;; *) echo $(( n / 1000000 )) ;; esac
}
secs() { printf '%d.%ds' $(( $1 / 1000 )) $(( ($1 % 1000) / 100 )); }
last_line() { tr -d '\r' < "$1" | grep -v '^[[:space:]]*$' | tail -n 1 | cut -c1-100; }
NPASS=0; NFAIL=0; NSKIP=0; TOTAL_MS=0
report() {   # report PASS|FAIL|SKIP name ms text [logfile]
    case "$1" in PASS) NPASS=$((NPASS+1));; FAIL) NFAIL=$((NFAIL+1));; *) NSKIP=$((NSKIP+1));; esac
    TOTAL_MS=$((TOTAL_MS + $3))
    say "$(printf '%-5s %-10s %7s  %s' "$1" "$2" "$(secs "$3")" "$4")"
    if [ "$1" = FAIL ] && [ -n "$5" ]; then
        tr -d '\r' < "$5" | grep -v '^[[:space:]]*$' | tail -n 8 | while IFS= read -r l; do say "        | $l"; done
    fi
}
run() {      # run name cmd...: in the clone, output to $LOGS/name.log; sets RC and MS
    n=$1; shift; t0=$(now_ms)
    ( cd "$CLONE" && "$@" ) > "$LOGS/$n.log" 2>&1
    RC=$?; MS=$(( $(now_ms) - t0 ))
}
want() { case " $STEPS " in *" $1 "*) return 0;; esac; return 1; }

MANUAL=""; NMAN=0
manual() { NMAN=$((NMAN+1)); MANUAL="$MANUAL
  $NMAN. $1"; }
BYHAND=""

say "clean-clone check  $(date '+%Y-%m-%d %H:%M')"
say "source : $SRC  (HEAD $(git -C "$SRC" rev-parse --short HEAD), branch $(git -C "$SRC" rev-parse --abbrev-ref HEAD))"
say "clone  : $CLONE"
say "tools  : $MAKE, $(git --version), python $("$PY" -V 2>&1 | tr -d '\r') (the source repo's venv)"
say "limit  : the model download is skipped above $LIMIT_MB MB"
say "------------------------------------------------------------------------"

# ---- clone ----
if want clone; then
    t0=$(now_ms)
    git clone --quiet --no-hardlinks "$SRC" "$CLONE" > "$LOGS/clone.log" 2>&1; RC=$?
    MS=$(( $(now_ms) - t0 ))
    if [ $RC -eq 0 ]; then
        report PASS clone "$MS" "cloned $(git -C "$CLONE" rev-parse --short HEAD), $(git -C "$CLONE" ls-files | wc -l | tr -d ' ') files"
    else report FAIL clone "$MS" "git clone failed" "$LOGS/clone.log"; fi
fi
[ -d "$CLONE" ] || { say "no clone folder, stopping"; exit 1; }
[ -d "$CLONE/.venv" ] || {
    manual "create a Python venv: python -m venv .venv"
    if [ -f "$CLONE/host/requirements-dev.txt" ]; then
        manual "install the host dependencies: pip install -r host/requirements-dev.txt"
    else manual "install the host dependencies: the clone has no requirements file"; fi
    BYHAND="PYTHON (stands in for the two steps above; they are not run here)"
}
command -v make >/dev/null 2>&1 || manual "install make (this machine only has $MAKE)"

# ---- models: print the download size first ----
model_bytes() {   # bytes of the folder fetch_models.sh checks out, from the GitHub API; empty if unknown
    url=$(sed -n 's|^URL="\(.*\)"$|\1|p' "$CLONE/tools/fetch_models.sh")
    dir=$(sed -n 's|.*sparse-checkout set \([^ ]*\).*|\1|p' "$CLONE/tools/fetch_models.sh")
    slug=${url#https://github.com/}; slug=${slug%.git}
    [ -n "$dir" ] && [ -n "$slug" ] || return 1
    ref=$(sed -n 's/^PIN="${WFS_MENAGERIE_PIN-\([0-9a-f]\{40\}\)}"$/\1/p' "$CLONE/tools/fetch_models.sh")
    curl -sf -m 30 "https://api.github.com/repos/$slug/git/trees/${ref:-HEAD}?recursive=1" | tr -d '\r' | awk -v d="$dir/" '
        /"path":/ { p = $2; gsub(/[",]/, "", p) }
        /"size":/ { s = $2; gsub(/,/, "", s); if (index(p, d) == 1) { sum += s; n++ } }
        /"truncated": *true/ { bad = 1 }
        END { if (!bad && n > 0) print sum }'
}
if want models; then
    bytes=$(model_bytes)
    if [ -n "$bytes" ]; then
        size="$(( bytes * 10 / 1048576 ))"; size="$(( size / 10 )).$(( size % 10 )) MB"
        say "      model download: $size (payload of the arm folder, uncompressed, from the GitHub API)"
    else size="unknown"; say "      model download: size unknown (GitHub API unreachable or rate limited)"; fi
    if [ -z "$bytes" ] || [ $(( bytes / 1048576 )) -gt "$LIMIT_MB" ]; then
        if [ -f "$MAIN_MODEL/panda.xml" ]; then
            export WFS_ARM_MODEL_DIR="$MAIN_MODEL"
            report SKIP models 0 "SKIPPED download ($size), reused local model"
            BYHAND="$BYHAND${BYHAND:+, }WFS_ARM_MODEL_DIR (shortcut, a judge does not need it)"
        else report FAIL models 0 "download $size is over the limit and there is no local model to reuse"; fi
    else
        run models "$MAKE" models
        [ $RC -eq 0 ] && report PASS models "$MS" "$(last_line "$LOGS/models.log")" \
                      || report FAIL models "$MS" "make models failed" "$LOGS/models.log"
    fi
fi

# ---- host C tests ----
if want test-host; then
    run test-host "$MAKE" test-host
    if [ $RC -eq 0 ]; then report PASS test-host "$MS" "$(last_line "$LOGS/test-host.log")"
    else report FAIL test-host "$MS" "make test-host failed" "$LOGS/test-host.log"; fi
fi

# ---- Python tests ----
if want py-test; then
    run py-test "$MAKE" py-test PYTHON="$PY"
    if [ $RC -eq 0 ]; then report PASS py-test "$MS" "$(last_line "$LOGS/py-test.log")"
    else report FAIL py-test "$MS" "make py-test failed" "$LOGS/py-test.log"; fi
fi

# ---- start-host smoke ----
win_tree() {   # $1 = Windows pids; prints "pid:start" for them and every descendant (Windows only)
    WFS_ROOTS="$1" powershell.exe -NoProfile -Command '
$set = @{}; foreach ($r in ($env:WFS_ROOTS -split " ")) { if ($r) { $set[[int]$r] = 1 } }
$all = Get-CimInstance Win32_Process
do { $n = 0
  foreach ($p in $all) { if ($set.ContainsKey([int]$p.ParentProcessId) -and -not $set.ContainsKey([int]$p.ProcessId)) { $set[[int]$p.ProcessId] = 1; $n++ } }
} while ($n -gt 0)
$all | Where-Object { $set.ContainsKey([int]$_.ProcessId) } | ForEach-Object { "{0}:{1}" -f $_.ProcessId, $_.CreationDate.Ticks }' 2>/dev/null | tr -d '\r'
}
# The start time is compared too: Windows reuses a pid within seconds, and a new process that
# took the number of a finished one must not count as a survivor.
win_alive() {  # $1 = "pid:start" pairs from win_tree; prints "pid name" for each still running
    [ -n "$1" ] || return 0
    WFS_PIDS="$1" powershell.exe -NoProfile -Command '
$cur = @{}; Get-CimInstance Win32_Process | ForEach-Object { $cur[[int]$_.ProcessId] = $_ }
foreach ($e in ($env:WFS_PIDS -split " ")) {
  if (-not $e) { continue }
  $id, $t = $e -split ":"; $p = $cur[[int]$id]
  if ($p -and $p.CreationDate.Ticks -eq [int64]$t) { "{0} {1}" -f $id, $p.Name } }' 2>/dev/null | tr -d '\r'
}
smoke_start() {
    set -- $("$PY" -c "import socket
s = [socket.socket() for _ in range(5)]
[x.bind(('127.0.0.1', 0)) for x in s]
print(*[x.getsockname()[1] for x in s])")
    [ $# -eq 5 ] || { report FAIL start-host 0 "could not pick free ports (is PYTHON usable?)"; return; }
    DP=$1
    t0=$(now_ms)
    ( cd "$CLONE" && export WFS_DASH_PORT=$1 WFS_CAMERA_PORT=$2 WFS_COPROC_PORT=$3 \
          WFS_PLANT_CMD_PORT=$4 WFS_PLANT_STATE_PORT=$5 && exec "$MAKE" start-host PYTHON="$PY" ) \
        > "$LOGS/start-host.log" 2>&1 &
    launcher=$!
    end=$(( $(date +%s) + 60 )); code=000
    while [ "$(date +%s)" -lt $end ]; do
        code=$(curl -s -m 2 -o /dev/null -w '%{http_code}' "http://127.0.0.1:$DP/api/state" 2>/dev/null)
        [ "$code" = 200 ] && break
        kill -0 "$launcher" 2>/dev/null || break
        sleep 1
    done
    MS=$(( $(now_ms) - t0 ))
    keys=""
    if [ "$code" = 200 ]; then
        curl -s -m 5 "http://127.0.0.1:$DP/api/state" > "$LOGS/state.json"
        keys=$("$PY" -c "import json,sys; d = json.load(open(sys.argv[1])); print('keys: ' + ','.join(sorted(d))[:70])" "$LOGS/state.json" 2>&1 | tail -n 1)
        report PASS start-host "$MS" "GET /api/state 200 on port $DP after $(secs "$MS"); $keys"
    else
        cat "$CLONE"/build/walkthrough_*.log >> "$LOGS/start-host.log" 2>/dev/null
        report FAIL start-host "$MS" "/api/state gave HTTP $code within 60 s" "$LOGS/start-host.log"
    fi
    # Stop only what this run started: the official stop, then prove nothing is left.
    wp=$(cat "/proc/$launcher/winpid" 2>/dev/null)
    tree=""; [ -n "$wp" ] && command -v powershell.exe >/dev/null 2>&1 && tree=$(win_tree "$wp" | tr '\n' ' ')
    t0=$(now_ms)
    ( cd "$CLONE" && sh tools/start_host.sh stop ) > "$LOGS/stop-host.log" 2>&1
    n=0; while kill -0 "$launcher" 2>/dev/null && [ $n -lt 10 ]; do sleep 1; n=$((n+1)); done
    kill -0 "$launcher" 2>/dev/null && kill -9 "$launcher" 2>/dev/null
    sleep 1
    left=$(win_alive "$tree")
    gone=$(curl -s -m 2 -o /dev/null -w '%{http_code}' "http://127.0.0.1:$DP/api/state" 2>/dev/null)
    MS=$(( $(now_ms) - t0 ))
    if [ -n "$left" ]; then
        report FAIL stop-host "$MS" "$(echo "$left" | wc -l | tr -d ' ') process(es) outlived start_host.sh stop: $(echo "$left" | tr '\n' ';')"
        for pid in $(echo "$left" | cut -d' ' -f1); do
            WFS_PIDS="$pid" powershell.exe -NoProfile -Command 'Stop-Process -Id ([int]$env:WFS_PIDS) -Force' 2>/dev/null
        done
    elif [ "$gone" = 200 ]; then
        report FAIL stop-host "$MS" "the dashboard still answers on port $DP after stop"
    else
        report PASS stop-host "$MS" "stopped; port $DP closed; $(echo "$tree" | wc -w | tr -d ' ') processes checked gone"
    fi
}
want start-host && smoke_start

# ---- summary ----
say "------------------------------------------------------------------------"
say "Summary: $NPASS pass, $NSKIP skip, $NFAIL fail, $(secs "$TOTAL_MS") in the steps"
say "Manual steps a judge needs on a machine like this one: $NMAN$MANUAL"
say "Set by hand in this run: ${BYHAND:-nothing}"
say "Not measured: venv creation and pip install (installing is not allowed here), the download"
say "on a slow link, any non-Windows host. The clone came from a local path, not from GitHub."
say "clone folder, deleting now: $CLONE"
case "$CLONE" in "$PARENT"/clone-*) rm -rf "$CLONE" ;; esac
[ -e "$CLONE" ] && say "WARNING: could not delete $CLONE"
if [ "$NFAIL" -eq 0 ]; then rm -rf "$LOGS"; else say "logs kept: $LOGS"; fi
[ "$NFAIL" -eq 0 ]
