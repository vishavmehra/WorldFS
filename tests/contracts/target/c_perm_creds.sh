#!/bin/sh
# tests/contracts/target/c_perm_creds.sh -- target half of the PROTECTED contract c_perm_creds
# (I-13, docs/testing.md 3). Add only; never skip or loosen.
#
# Permissions are checked with the caller's own credentials from the message: two users, three
# permission patterns, the answers of the POSIX rule (owner, group, other), written out below
# and not read from the code. The same call by two users at the same moment gives two answers.
# Then the real thing: the solvent belongs to group supervisor, so alex is refused and sam moves it.
#
# Hooks (a missing one is a FAIL): WFS_AS_USER (alex, sam, ops), WFS_RESET, the wfs helper.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
tc_begin c_perm_creds
tc_need_var WFS_AS_USER "alex, sam and ops are three different callers"
tc_need_var WFS_RESET "put the modes back afterwards"
tc_need_cmd wfs "the helper qnx/tools/wfs: it sets the mode"
set_act

DIR=$W/bench
KID=$DIR/apple
[ -d "$KID" ] || tc_die "the warehouse scene is not loaded: $KID is not a directory"

PU alex ids; ALEX=$(fld uid)
PU sam ids; SAM=$(fld uid)
m_re '^[0-9]+$' "$ALEX" || tc_die "could not read alex's uid: $R"
m_re '^[0-9]+$' "$SAM" || tc_die "could not read sam's uid: $R"
[ "$ALEX" != "$SAM" ] || tc_die "alex and sam have the same uid ($ALEX): the contract needs two users"
# VERIFY: gid 65000 is in the group list of neither alex nor sam, so only owner and other apply.
NOGROUP=65000
as_ops() { PU ops "$@"; is_ok || tc_die "the operator could not run 'probe $*': $R"; }

# check_pattern MODE : alex owns the bench with this mode. Listing needs r on the directory (FS-20),
# reaching a child needs x (FS-22). The columns are the POSIX answers for owner and other.
check_pattern() {
    _mode=$1; _ol=$2; _ot=$3; _xl=$4; _xt=$5      # owner list/traverse, other list/traverse
    as_ops chown "$DIR" "$ALEX" "$NOGROUP"
    as_ops chmod "$DIR" "$_mode"
    for _u in alex sam; do
        if [ "$_u" = alex ]; then _l=$_ol; _t=$_ot; else _l=$_xl; _t=$_xt; fi
        PU "$_u" readdir "$DIR"
        if [ "$_l" = ok ]; then
            if is_ok; then tc_ok "mode $_mode: $_u lists the bench"; else tc_bad "mode $_mode: $_u cannot list: $R"; fi
        else
            if [ "$R" = "ERR EACCES" ]; then tc_ok "mode $_mode: $_u is refused a listing: ERR EACCES"; else tc_bad "mode $_mode: $_u listing gave: $R (want ERR EACCES)"; fi
        fi
        PU "$_u" stat "$KID"
        if [ "$_t" = ok ]; then
            if is_ok; then tc_ok "mode $_mode: $_u reaches the apple"; else tc_bad "mode $_mode: $_u cannot reach the apple: $R"; fi
        else
            if [ "$R" = "ERR EACCES" ]; then tc_ok "mode $_mode: $_u is refused the apple: ERR EACCES"; else tc_bad "mode $_mode: $_u reaching the apple gave: $R (want ERR EACCES)"; fi
        fi
    done
}
#              mode  owner:list traverse   other:list traverse
check_pattern 0700   ok   ok               no   no        # owner only
check_pattern 0744   ok   ok               ok   no        # others may read the listing, not enter
check_pattern 0711   ok   ok               no   ok        # others may enter, not list

# Chmod is for the owner or an operator (FS-34): the credentials decide again.
as_ops chmod "$DIR" 0775
want_err_u sam "chmod of alex's bench by sam, who is not the owner" EPERM chmod "$DIR" 0777
as_ops chown "$DIR" "$ALEX" "$NOGROUP"
PU alex chmod "$DIR" 0775
if is_ok; then tc_ok "alex, the owner, can chmod his bench"; else tc_bad "the owner's chmod gave: $R"; fi

# The solvent is group supervisor. alex is refused with no motion; sam moves it.
reset_scene
set_act
want_err_u alex "alex moves the solvent" EACCES rename "$S" "$T1043/solvent"
[ -d "$S" ] && tc_ok "the solvent did not move for alex" || tc_bad "the solvent moved for alex"
bg_rename_u sam "$S" "$T1043/solvent"
bg_wait "$MOVE_TIMEOUT_S"
if m_re '^OK ' "$R"; then tc_ok "sam, in group supervisor, moves the solvent"; else tc_bad "sam moving the solvent gave: $R"; fi
[ -d "$T1043/solvent" ] && tc_ok "the solvent is in tote 1043" || tc_bad "the solvent is not in tote 1043"

restore_world
tc_end
