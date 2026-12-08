#!/bin/sh
# tests/contracts/c_secret_guard.sh -- PROTECTED contract test (docs/testing.md section 3). Add only;
# never skip or loosen. Probes BOTH pre-commit hooks:
#   SEC-23  the secret regex blocks every key shape in the list (and not a clean line), and the
#           hook as a whole blocks a staged key and a staged service-account JSON file
#   SEC-24  a protected file that is only renamed away is still reported
# Every fake secret is built here at run time from a prefix and filler, so no key-shaped literal
# is ever committed. A hook run costs about 15 s on the Windows laptop (a dozen process spawns),
# so the whole-hook probes run in parallel in throwaway repositories.
cd "$(dirname "$0")/../.." || exit 2
ROOT=$(pwd)
T=$(mktemp -d) || exit 2
trap 'rm -rf "$T"' EXIT
HOOKS="tools/pre-commit tools/hooks-lane/pre-commit"
checks=0; failed=0
bad() { echo "FAIL $*"; failed=$((failed + 1)); }

rep() { i=0; s=""; while [ "$i" -lt "$1" ]; do s="$s$2"; i=$((i + 1)); done; printf '%s' "$s"; }
stage() { git add "$@" 2>/dev/null; }          # the line-ending warning is noise here

# ---- regex level: every secret pattern line is taken from the hook itself, one grep per fake ----
for hook in $HOOKS; do
    regexes=""
    while IFS= read -r line; do
        case "$line" in *"grep -nE '"*) r=${line#*grep -nE \'}; r=${r%\'*}; regexes="$regexes
$r" ;; esac
    done <<EOF
$(grep -B1 'POSSIBLE SECRET' "$hook")
EOF
    if [ -z "$regexes" ]; then bad "no secret regex found in $hook"; continue; fi
    while IFS='|' read -r want text; do
        checks=$((checks + 1)); hit=1
        while IFS= read -r r; do
            [ -n "$r" ] && printf '+%s\n' "$text" | grep -qE -e "$r" && hit=0
        done <<EOR
$regexes
EOR
        { [ "$want" = block ] && [ $hit -eq 0 ]; } || { [ "$want" = pass ] && [ $hit -ne 0 ]; } ||
            bad "regex of $hook, want $want: $(printf '%s' "$text" | cut -c1-12)..."
    done <<EOF
block|k=sk-ant-$(rep 30 x)
block|k=sk-ant-api03-$(rep 12 a)-$(rep 12 B)_$(rep 8 9)
block|-----BEGIN $(echo RSA) PRIVATE KEY-----
block|-----BEGIN$(printf ' ')PRIVATE KEY-----
block|token=ghp_$(rep 36 a)
block|id=AKIA$(rep 16 A)
pass|the arm limit is 3.0 kg
pass|short=sk-ant-$(rep 5 x) and AKIA$(rep 5 A) and ghp_$(rep 5 a)
EOF
done

# ---- whole hook, in a fresh repository per probe; results land in $T/<n>.res ----
nohooks="$T/nohooks"; mkdir "$nohooks"
probe() {   # probe <n> <hook> <want block|pass> <text the output must contain> <setup commands>
    n=$1; hook=$2; want=$3; must=$4; setup=$5
    d="$T/r$n"; mkdir "$d" && cd "$d" && git init -q . || { echo "no repo" > "$T/$n.res"; return; }
    eval "$setup"
    out=$(sh "$ROOT/$hook" 2>&1); rc=$?
    case "$want:$rc" in
        block:0) echo "$hook let it through: $must" ;;
        pass:[1-9]*) echo "$hook blocked a clean change: $(echo "$out" | head -n 2 | tr '\n' ' ')" ;;
        block:*) echo "$out" | grep -q "$must" || echo "$hook blocked for another reason, wanted '$must'" ;;
    esac > "$T/$n.res"
}
n=0
for hook in $HOOKS; do
    n=$((n + 1)); ( probe $n "$hook" pass "" \
        "printf 'the arm limit is 3.0 kg\n' > ok.txt; stage ok.txt" ) &
    n=$((n + 1)); ( probe $n "$hook" block "POSSIBLE SECRET" \
        "printf 'k=%s\n' \"sk-ant-\$(rep 30 x)\" > a.txt; stage a.txt" ) &
    n=$((n + 1)); ( probe $n "$hook" block "SERVICE-ACCOUNT" \
        "printf '{\"client_email\": \"x\", \"private_key\": \"y\"}\n' > sa.json; stage sa.json" ) &
    n=$((n + 1)); ( probe $n "$hook" pass "" \
        "printf '{\"client_email\": \"x\"}\n' > sa.json; stage sa.json" ) &
    # SEC-24: commit a protected file, then only move it; rename detection must not hide it.
    n=$((n + 1)); ( probe $n "$hook" block "PROTECTED: qnx/ctrl/loop.c" \
        "mkdir -p qnx/ctrl docs; printf 'int f(void) { return 0; }\n' > qnx/ctrl/loop.c; stage qnx/ctrl/loop.c;
         git -c core.hooksPath='$nohooks' -c user.name=probe -c user.email=probe@example.invalid commit -q -m probe;
         git mv qnx/ctrl/loop.c docs/loop_moved.txt" ) &
done
wait
checks=$((checks + n))
for r in "$T"/*.res; do [ -s "$r" ] && bad "$(cat "$r")"; done

echo "c_secret_guard: $checks checks, $failed failed"
[ "$failed" -eq 0 ]
