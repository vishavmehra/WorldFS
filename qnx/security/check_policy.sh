#!/bin/sh
# qnx/security/check_policy.sh -- compile the WorldFS security policy with the SDK's own compiler.
#
# What it proves: the grammar of worldfs.secpol and worldfs-image.secpol is accepted by
# secpolcompile (exit 0, no warning). It does NOT prove the policy is enough to boot a system:
# only a run under the policy generator does that (README.md).
#
# Needs secpolcompile on the PATH (source ~/qnx800/qnxsdp-env.sh first; it is a host tool, so it
# runs in WSL or Linux). Without it the script says NOT RUN and exits 2. Writes only to a temporary
# directory.
#
# Usage: sh qnx/security/check_policy.sh [path/to/secpolcompile]
cd "$(dirname "$0")" || exit 2

COMPILER=${1:-secpolcompile}
if ! command -v "$COMPILER" >/dev/null 2>&1; then
    echo "check_policy: NOT RUN: $COMPILER not found (source the SDP environment first)"
    exit 2
fi
T=$(mktemp -d) || exit 2
trap 'rm -rf "$T"' EXIT

fail=0
run() {   # run LABEL FILE...
    label=$1; shift
    if out=$("$COMPILER" -o "$T/policy.bin" "$@" 2>&1) && [ -s "$T/policy.bin" ] \
        && ! printf '%s\n' "$out" | grep -qi 'warning: '; then
        echo "check_policy: PASS $label"
    else
        printf '%s\n' "$out"
        echo "check_policy: FAIL $label"
        fail=1
    fi
}

# 1. WorldFS's own types and rules compile on their own.
run "worldfs.secpol" worldfs.secpol

# 2. The rules that name the image's types need those types declared. The image declares them in
#    its own policy text; here a throw-away file stands in for it.
cat > "$T/image-types.secpol" <<'EOF'
type io_sock_t;
type devb_t;
type slogger_t;
type console_t;
type console2_t;
type console3_t;
type console4_t;
EOF
run "worldfs.secpol + worldfs-image.secpol" "$T/image-types.secpol" \
    worldfs.secpol worldfs-image.secpol

# 3. The checker must be able to fail: a rule naming a type nobody declared has to be refused.
printf 'allow wfs_nobody_t self:ability { nonroot };\n' > "$T/bad.secpol"
if "$COMPILER" "$T/bad.secpol" >/dev/null 2>&1; then
    echo "check_policy: FAIL the compiler accepted a rule for an undeclared type"
    fail=1
else
    echo "check_policy: PASS an undeclared type is refused"
fi

[ "$fail" -eq 0 ] && echo "check_policy: PASS" || echo "check_policy: FAIL"
exit "$fail"
