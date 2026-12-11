#!/bin/sh
# tests/contracts/c_secret_guard.sh -- PROTECTED contract test (docs/testing.md section 3). Add only;
# never skip or loosen. Probes BOTH pre-commit hooks:
#   SEC-23  the secret regex blocks every key shape in the list (and not a clean line), and the
#           hook as a whole blocks a staged key and a staged service-account JSON file
#   SEC-24  a protected file that is only renamed away is still reported
# Every test secret is built here at run time from a prefix and filler, so no key-shaped literal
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

# ---- regex level: every secret pattern line is taken from the hook itself, one grep per test secret ----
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
block|k=nvap$(echo i)-$(rep 24 a)
block|t=gh$(echo o)_$(rep 36 a)
block|t=gh$(echo s)_$(rep 36 a)
block|t=github_pat_$(rep 30 a)
block|id=ASIA$(rep 16 A)
block|id=AROA$(rep 16 A)
block|AWS_SECRET_ACCESS_KEY=$(rep 40 a)
block|aws_secret_access_key = "$(rep 40 B)"
block|{"type": "service_$(echo account)",
block|"private_key_id": "$(rep 40 a)",
block|from ci@proj.iam.gservice$(echo account.com)
block|-----BEGIN PGP PRIVATE KEY$(printf ' ')BLOCK-----
block|-----BEGIN SSH2 ENCRYPTED PRIVATE KEY$(printf -- '-----')
block|hook=xox$(echo b)-$(rep 24 a)
block|u=https://hooks.slack.com/services/T$(rep 9 A)/B$(rep 9 A)/$(rep 24 a)
block|k=sk_live_$(rep 24 a)
block|k=rk_test_$(rep 24 a)
block|k=whsec_$(rep 30 a)
block|k=hf_$(rep 34 a)
block|k=gsk_$(rep 30 a)
block|k=SG.$(rep 20 a).$(rep 20 a)
block|k=npm_$(rep 36 a)
block|k=glpat-$(rep 24 a)
block|t=ya29.$(rep 40 a)
block|t=1//$(rep 40 a)
block|t=eyJ$(rep 14 a).eyJ$(rep 14 a).$(rep 14 a)
block|u=https://admin:$(rep 12 a)@host.invalid/x
block|appId: "1:123456789012:web:$(rep 14 a)"
pass|short=gh$(echo o)_$(rep 5 a) and github_pat_$(rep 5 a) and ASIA$(rep 5 A) and xox$(echo b)-$(rep 3 a)
pass|set AWS_SECRET_ACCESS_KEY=$(printf '%s' '$VALUE') from the environment
pass|"type": "service" and the iam.gserviceaccount.com domain without an address
pass|see http://localhost:8080/path and https://example.invalid/a@b and https://user@host.invalid/x
pass|the arm_risk_test_$(rep 20 a) name must not look like a Stripe key
pass|appId 1:12:web:abcdef and eyJ$(rep 3 a).eyJ$(rep 3 a).$(rep 3 a)
pass|Authorization: Bearer $(rep 30 a) and someone@example.invalid and client_secret = "$(rep 30 a)"
EOF
done

# ---- whole hook, in a fresh repository per probe; results land in $T/<n>.res ----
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
         git -c user.name=probe -c user.email=probe@example.invalid commit -q -m probe;
         git mv qnx/ctrl/loop.c docs/loop_moved.txt" ) &
done
wait
checks=$((checks + n))
for r in "$T"/*.res; do [ -s "$r" ] && bad "$(cat "$r")"; done

# ---- L18 additions (2026-12-09): the whole hook never prints a secret, reads text it would skip, blocks
# secret-looking file names, only warns on the weak patterns, and the same scan guards a push ----
PUSH=tools/hooks-lane/pre-push
mkdir "$T/nohooks"                      # an empty hooks dir, so the probe repos' own commits run no hook
probe2() {   # probe2 <n> <hook> <want block|pass> <regex the output must match> <text it must not hold> <setup>
    n=$1; hook=$2; want=$3; must=$4; nomust=$5; setup=$6
    d="$T/r$n"; mkdir "$d" && cd "$d" && git init -q . || { echo "no repo" > "$T/x$n.res"; return; }
    cm() { git -c core.hooksPath="$T/nohooks" -c user.name=probe -c user.email=probe@example.invalid commit -q -m probe; }
    eval "$setup"
    out=$(printf '%s\n' "${IN:-}" | sh "$ROOT/$hook" origin url 2>&1); rc=$?
    {
        case "$want:$rc" in
            block:0) echo "$hook let it through: $must" ;;
            pass:[1-9]*) echo "$hook blocked a clean change: $(echo "$out" | head -n 2 | tr '\n' ' ')" ;;
        esac
        [ -z "$must" ] || echo "$out" | grep -q "$must" || echo "$hook output lacks '$must'"
        [ -z "$nomust" ] || ! echo "$out" | grep -qF "$nomust" || echo "$hook printed text it must not print"
    } > "$T/x$n.res"
}
FILL=$(rep 36 q)                       # the secret-shaped filler; no probe output may hold it
for hook in $HOOKS; do
    # the output names the kind, file and line, and never the secret
    n=$((n + 1)); ( probe2 $n "$hook" block 'vendor-token a\.txt:2' "$FILL" \
        "printf 'first\nk=%s\n' \"ghp_$FILL\" > a.txt; stage a.txt" ) &
    # a UTF-16-style text file (a NUL after every character) is read as text, not skipped as binary
    n=$((n + 1)); ( probe2 $n "$hook" block 'vendor-token u\.txt:1' "$FILL" \
        "printf '%s\n' \"k=ghp_$FILL\" | fold -w1 | while IFS= read -r ch; do printf '%s\000' \"\$ch\"; done > u.txt;
         printf '\n' >> u.txt; stage u.txt" ) &
    # file names: .env is blocked, .env.example is not
    n=$((n + 1)); ( probe2 $n "$hook" block 'SECRET-LOOKING FILE: \.env$' "FILE: .env.example" \
        "printf 'A=1\n' > .env; printf 'A=\n' > .env.example; stage -f .env .env.example" ) &
    n=$((n + 1)); ( probe2 $n "$hook" block 'SECRET-LOOKING FILE: keys/server\.pem$' "" \
        "mkdir keys; printf 'x\n' > keys/server.pem; stage -f keys/server.pem" ) &
    n=$((n + 1)); ( probe2 $n "$hook" pass "" "SECRET-LOOKING" \
        "printf 'A=\n' > .env.example; stage .env.example" ) &
    # the weak patterns warn but do not block, and the warning does not hold the value either
    n=$((n + 1)); ( probe2 $n "$hook" pass 'WARN' "$FILL" \
        "printf 'Authorization: Bearer %s\nsecret = \"%s\"\nwho@example.invalid\n' \"$FILL\" \"$FILL\" > w.txt; stage w.txt" ) &
done
# pre-push: a secret in a middle commit of the pushed range blocks, for an updated and a new ref; a
# clean range and a ref delete pass
ZERO=0000000000000000000000000000000000000000
HIST="printf 'one\n' > a.txt; stage a.txt; cm; C1=\$(git rev-parse HEAD);
      printf 'k=%s\n' \"ghp_$FILL\" > a.txt; stage a.txt; cm;
      printf 'two\n' > a.txt; stage a.txt; cm; C3=\$(git rev-parse HEAD)"
n=$((n + 1)); ( probe2 $n "$PUSH" block 'vendor-token [0-9a-f]* a\.txt:1' "$FILL" \
    "$HIST; IN=\"refs/heads/main \$C3 refs/heads/main \$C1\"" ) &
n=$((n + 1)); ( probe2 $n "$PUSH" block 'vendor-token [0-9a-f]* a\.txt:1' "$FILL" \
    "$HIST; IN=\"refs/heads/new \$C3 refs/heads/new $ZERO\"" ) &
n=$((n + 1)); ( probe2 $n "$PUSH" pass "" "" \
    "printf 'one\n' > a.txt; stage a.txt; cm; C1=\$(git rev-parse HEAD);
     printf 'two\n' > a.txt; stage a.txt; cm; C2=\$(git rev-parse HEAD);
     IN=\"refs/heads/main \$C2 refs/heads/main \$C1\"" ) &
n=$((n + 1)); ( probe2 $n "$PUSH" pass "" "" \
    "printf 'one\n' > a.txt; stage a.txt; cm; C1=\$(git rev-parse HEAD);
     IN=\"(delete) $ZERO refs/heads/main \$C1\"" ) &
wait
checks=$((checks + 6 * 2 + 4))
for r in "$T"/x*.res; do [ -s "$r" ] && bad "$(cat "$r")"; done

# the three copies of the secret scan are one text, and the push hook can run
scan() { sed -n '/^# --- SECRET SCAN begin/,/^# --- SECRET SCAN end/p' "$1"; }
for hook in tools/hooks-lane/pre-commit $PUSH; do
    checks=$((checks + 1))
    [ -n "$(scan tools/pre-commit)" ] && [ "$(scan tools/pre-commit)" = "$(scan "$hook")" ] ||
        bad "the secret scan in $hook differs from tools/pre-commit"
done
checks=$((checks + 1))
git ls-files -s "$PUSH" | grep -q '^100755' || bad "$PUSH is not tracked as executable"

echo "c_secret_guard: $checks checks, $failed failed"
[ "$failed" -eq 0 ]
