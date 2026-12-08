#!/bin/sh
# tests/contracts/c_tool_guards.sh -- PROTECTED contract test (docs/testing.md section 3). Add only;
# never skip or loosen. Probes the safety behaviour of the build tools, each in a throwaway
# directory:
#   SEC-25  check_includes.sh sees "# include <x>" with space after the hash
#   SEC-26  demo_host.sh stop leaves a process that is not ours alone, and start removes its pidfile
#   SEC-27  fetch_models.sh checks out exactly the pinned commit, warns when unpinned, and fails
#           and cleans up when the checkout is not the pin
#   SEC-28  fake_world.sh builds in its own mktemp directory, not in /tmp/world
#   eol     the extensionless scripts are marked eol=lf in .gitattributes
# The groups run in parallel; each writes its complaints to $T/<group>.res.
cd "$(dirname "$0")/../.." || exit 2
ROOT=$(pwd)
T=$(mktemp -d) || exit 2
trap 'rm -rf "$T"' EXIT
GIT_ID="-c user.name=probe -c user.email=probe@example.invalid"

g25() {
    d="$T/g25"; mkdir -p "$d/qnx"; cd "$d" || return
    printf '#  include <sys/epoll.h>\n' > qnx/x.c
    out=$(sh "$ROOT/tools/check_includes.sh" 2>&1); rc=$?
    { [ $rc -ne 0 ] && echo "$out" | grep -q 'sys/epoll.h'; } || echo "g25: '#  include <sys/epoll.h>' was not reported"
    printf '#  include <stdio.h>\n#include "local.h"\n#include <devctl.h>\n' > qnx/x.c
    sh "$ROOT/tools/check_includes.sh" >/dev/null 2>&1 || echo "g25: an allowed header was reported"
    printf '#include <img/img.h>\n' > qnx/x.c
    out=$(sh "$ROOT/tools/check_includes.sh" 2>&1); rc=$?
    { [ $rc -ne 0 ] && echo "$out" | grep -q 'img/img.h'; } || echo "g25: img/img.h was not reported"
}

g26() {
    d="$T/g26"; mkdir -p "$d/tools" "$d/build" "$d/host/coproc"; cd "$d" || return
    cp "$ROOT/tools/demo_host.sh" tools/
    sleep 30 & other=$!                              # not ours: what a recycled pid looks like
    sh -c 'sleep 8; :' host/plant/plant.py & mine=$! # ours: its command line names a demo script
    printf '%s\n%s\n' "$other" "$mine" > build/demo_host.pids
    out=$(sh tools/demo_host.sh stop 2>&1); sleep 1
    kill -0 "$other" 2>/dev/null || echo "g26: stop killed a process that is not a demo process"
    kill -0 "$mine" 2>/dev/null && echo "g26: stop left a demo process running"
    echo "$out" | grep -q 'not a demo process' || echo "g26: no stale-pid message: $out"
    [ -e build/demo_host.pids ] && echo "g26: stop left the pidfile"
    kill "$other" "$mine" 2>/dev/null
    # start: the child exits at once, so start returns; the pidfile must not outlive it.
    printf 'exit 0\n' > host/coproc/server.py
    PYTHON=sh sh tools/demo_host.sh start >/dev/null 2>&1
    [ -e build/demo_host.pids ] && echo "g26: start left the pidfile after it exited"
}

g27() {
    d="$T/g27"; mkdir -p "$d/src/franka_emika_panda"; cd "$d/src" && git init -q . || return
    echo v1 > franka_emika_panda/panda.xml; git add . 2>/dev/null
    git $GIT_ID commit -q -m c1; c1=$(git rev-parse HEAD)
    echo v2 > franka_emika_panda/panda.xml; git add . 2>/dev/null
    git $GIT_ID commit -q -m c2; cd "$d" || return
    export WFS_MENAGERIE_URL="file://$d/src"
    out=$(WFS_MENAGERIE_PIN=$c1 WFS_MODELS_DIR="$d/pinned" sh "$ROOT/tools/fetch_models.sh" 2>&1)
    [ "$(cat "$d/pinned/franka_emika_panda/panda.xml" 2>/dev/null)" = v1 ] ||
        echo "g27: the pinned fetch did not land on the pinned commit: $(echo "$out" | tail -n 1)"
    echo "$out" | grep -q UNPINNED && echo "g27: a pinned fetch warned that it is unpinned"
    out=$(WFS_MENAGERIE_PIN= WFS_MODELS_DIR="$d/open" sh "$ROOT/tools/fetch_models.sh" 2>&1)
    echo "$out" | grep -q UNPINNED || echo "g27: an unpinned fetch did not warn"
    out=$(WFS_MENAGERIE_PIN=HEAD WFS_MODELS_DIR="$d/bad" sh "$ROOT/tools/fetch_models.sh" 2>&1); rc=$?
    { [ $rc -ne 0 ] && [ ! -e "$d/bad" ]; } || echo "g27: a checkout that is not the pin was kept (rc $rc)"
}

g28() {
    d="$T/g28"; mkdir "$d"; cd "$ROOT" || return
    grep -q '^W=/tmp' tools/fake_world.sh && echo "g28: fake_world.sh still builds in a fixed /tmp path"
    w1=$(sh -c '. tools/fake_world.sh >/dev/null; type wmv >/dev/null && echo "$W"')
    w2=$(sh -c '. tools/fake_world.sh >/dev/null; echo "$W"')
    { [ -n "$w1" ] && [ "$w1" != /tmp/world ] && [ -d "$w1/shelf/gear" ] && [ -d "$w1/.wfs" ]; } ||
        echo "g28: the tree was not built in its own directory with wmv defined (W='$w1')"
    [ "$w1" != "$w2" ] || echo "g28: two runs shared one directory"
    rm -rf "$w1" "$w2"
}

# Extensionless scripts (the hooks, the qnx/tools helpers) must check out with LF on every system.
g29() {
    cd "$ROOT" || return
    for f in tools/pre-commit tools/hooks-lane/pre-commit qnx/tools/wfs tools/demo_host.sh; do
        [ "$(git check-attr eol -- "$f" | sed 's/.*: //')" = lf ] || echo "g29: $f is not marked eol=lf"
    done
}

# The default pin must be a full SHA and must be the one recorded in docs/assets.md.
g30() {
    cd "$ROOT" || return
    pin=$(sed -n 's/^PIN="${WFS_MENAGERIE_PIN-\([0-9a-f]\{40\}\)}"$/\1/p' tools/fetch_models.sh)
    [ -n "$pin" ] || { echo "g30: tools/fetch_models.sh has no default 40-digit PIN"; return; }
    grep -q "$pin" docs/assets.md || echo "g30: docs/assets.md does not record the pin $pin"
}

for g in g25 g26 g27 g28 g29 g30; do ( $g ) > "$T/$g.res" 2>&1 & done
wait
failed=0
for r in "$T"/*.res; do
    [ -s "$r" ] && { cat "$r"; failed=$((failed + $(wc -l < "$r"))); }
done
echo "c_tool_guards: 21 checks, $failed failed"
[ "$failed" -eq 0 ]
