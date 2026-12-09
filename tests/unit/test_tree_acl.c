// SOURCES: qnx/tree/acl.c qnx/tree/perm_logic.c
/* tests/unit/test_tree_acl.c -- per-user and per-group grants on top of the P0 permission check.
 *
 * The first test is the contract: with no entry that applies, acl_check_cred() gives the same
 * answer as perm_check_cred() for 60 000 pseudo-random callers, nodes and wanted bits, so the P0
 * rules (first matching class, root and the x bit) are untouched. Then the new behaviour: a user
 * grant, a group grant on the primary and on a supplementary group, grants that fill in only the
 * bits P0 withholds, entries that do not apply (other node, other user), revoke, replace, a
 * full table, moves, the sticky rule an ACL cannot get round, and the text form. Users follow
 * docs/env.template.md 4.3. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/acl.h"
#include "ut.h"

#define U_ROOT  0
#define U_STOCK 1001
#define U_VISH  1002
#define U_LEAD  1003
#define U_AGENT 1004
#define G_STOCK 100
#define G_SUPER 101
#define G_OPER  102
#define G_NONE  999

#define N_SOLVENT 18
#define N_SHELF   3
#define N_TOTE    5

static wfs_cred_t cred(uint32_t uid, uint32_t gid, uint32_t g0, uint32_t g1) {
    wfs_cred_t c;
    memset(&c, 0, sizeof c);
    c.uid = uid;
    c.gid = gid;
    c.ngroups = (g0 ? 1u : 0u) + (g1 ? 1u : 0u);
    c.groups[0] = g0;
    c.groups[1] = g1;
    return c;
}

/* xorshift: the same sequence on every machine. */
static uint32_t rnd(void) {
    static uint32_t s = 2463534242u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static void test_p0_contract_untouched(void) {
    acl_table_t t;
    acl_table_init(&t);
    /* Entries exist, but for nodes the checks never ask about. */
    CHECK_EQ_INT(acl_grant(&t, 77, ACL_USER, U_AGENT, PERM_R | PERM_W | PERM_X), 0);
    CHECK_EQ_INT(acl_grant(&t, 78, ACL_GROUP, G_NONE, PERM_R | PERM_W | PERM_X), 0);
    static const uint32_t IDS[] = {0, U_STOCK, U_VISH, U_LEAD, U_AGENT, 7};
    static const uint32_t GIDS[] = {G_STOCK, G_SUPER, G_OPER, G_NONE, 0};
    static const uint32_t MODES[] = {0000, 0640, 0660, 0664, 0770, 0775, 0007, 0070, 0700, 0711};
    int differ = 0;
    for (int i = 0; i < 60000; i++) {
        wfs_cred_t c = cred(IDS[rnd() % 6], GIDS[rnd() % 5], GIDS[rnd() % 5], GIDS[rnd() % 5]);
        perm_owner_t n = {IDS[rnd() % 6], GIDS[rnd() % 5], MODES[rnd() % 10]};
        unsigned want = rnd() % 8;
        int a = acl_check_cred(&t, 1 + rnd() % 70, &c, &n, want);   /* nodes 1..70: no entry */
        int b = perm_check_cred(&c, &n, want);
        differ += (a != b);
    }
    CHECK_EQ_INT(differ, 0);
    /* No table at all is the plain answer too. */
    wfs_cred_t c = cred(U_VISH, G_STOCK, 0, 0);
    perm_owner_t n = {U_STOCK, G_STOCK, 0640};
    CHECK_EQ_INT(acl_check_cred(NULL, N_SOLVENT, &c, &n, PERM_R), 0);
    CHECK_EQ_INT(acl_check_cred(NULL, N_SOLVENT, &c, &n, PERM_W), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, NULL, &n, PERM_R), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &c, NULL, PERM_R), EACCES);
}

static void test_user_grant(void) {
    acl_table_t t;
    acl_table_init(&t);
    perm_owner_t solvent = {U_STOCK, G_SUPER, 0770};
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);       /* stock only: P0 refuses everything */
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_R), EACCES);
    CHECK_EQ_INT(acl_grant(&t, N_SOLVENT, ACL_USER, U_VISH, PERM_R | PERM_W), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_R), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_W), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_R | PERM_W), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_X), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &vish, &solvent, PERM_R | PERM_X), EACCES);
    /* Only that user, only that node. */
    wfs_cred_t agent = cred(U_AGENT, G_NONE, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &agent, &solvent, PERM_R), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT + 1, &vish, &solvent, PERM_R), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, 0, &vish, &solvent, PERM_R), EACCES);
    /* A user entry never matches a group with the same number, nor the reverse. */
    wfs_cred_t odd = cred(U_AGENT, U_VISH, 0, 0);        /* gid 1002 == the granted uid */
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &odd, &solvent, PERM_R), EACCES);
    CHECK_EQ_INT(acl_grant(&t, N_SOLVENT, ACL_GROUP, G_OPER, PERM_R), 0);
    wfs_cred_t uid102 = cred(G_OPER, G_NONE, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SOLVENT, &uid102, &solvent, PERM_R), EACCES);
}

static void test_group_grant(void) {
    acl_table_t t;
    acl_table_init(&t);
    perm_owner_t tote = {U_STOCK, G_STOCK, 0750};
    wfs_cred_t agent = cred(U_AGENT, G_NONE, G_OPER, 0);    /* operator is a supplementary group */
    CHECK_EQ_INT(acl_check_cred(&t, N_TOTE, &agent, &tote, PERM_W), EACCES);
    CHECK_EQ_INT(acl_grant(&t, N_TOTE, ACL_GROUP, G_OPER, PERM_W), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_TOTE, &agent, &tote, PERM_W), 0);
    wfs_cred_t prim = cred(U_LEAD, G_OPER, 0, 0);           /* the primary group counts too */
    CHECK_EQ_INT(acl_check_cred(&t, N_TOTE, &prim, &tote, PERM_W), 0);
    wfs_cred_t last = cred(U_LEAD, G_NONE, G_STOCK, G_OPER);   /* the last supplementary group */
    CHECK_EQ_INT(acl_check_cred(&t, N_TOTE, &last, &tote, PERM_W), 0);
    wfs_cred_t out = cred(U_LEAD, G_NONE, G_STOCK, G_SUPER);
    CHECK_EQ_INT(acl_check_cred(&t, N_TOTE, &out, &tote, PERM_W), EACCES);
}

/* P0 gives some bits and the ACL the others: both are needed for the request to pass. */
static void test_acl_fills_in_only_what_p0_withholds(void) {
    acl_table_t t;
    acl_table_init(&t);
    perm_owner_t shelf = {U_STOCK, G_STOCK, 0640};          /* the group may read */
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &vish, &shelf, PERM_R), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &vish, &shelf, PERM_R | PERM_W), EACCES);
    CHECK_EQ_INT(acl_grant(&t, N_SHELF, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &vish, &shelf, PERM_R | PERM_W), 0);   /* r + w */
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &vish, &shelf, PERM_R | PERM_W | PERM_X), EACCES);
    /* An owner whose class has fewer bits than the group is still helped by an ACL entry. */
    perm_owner_t odd = {U_STOCK, G_STOCK, 0070};
    wfs_cred_t owner = cred(U_STOCK, G_STOCK, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &owner, &odd, PERM_R), EACCES);
    CHECK_EQ_INT(acl_grant(&t, N_SHELF, ACL_USER, U_STOCK, PERM_R), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &owner, &odd, PERM_R), 0);
}

static void test_root_and_x(void) {
    acl_table_t t;
    acl_table_init(&t);
    perm_owner_t keepout = {U_STOCK, G_STOCK, 0660};        /* no x bit anywhere */
    wfs_cred_t root = cred(U_ROOT, 0, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &root, &keepout, PERM_X), EACCES);   /* as in P0 */
    CHECK_EQ_INT(acl_grant(&t, N_SHELF, ACL_USER, U_ROOT, PERM_X), 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &root, &keepout, PERM_X), 0);        /* explicit */
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);
    CHECK_EQ_INT(acl_check_cred(&t, N_SHELF, &vish, &keepout, PERM_X), EACCES);
}

static void test_revoke_replace_full(void) {
    acl_table_t t;
    acl_table_init(&t);
    perm_owner_t n = {U_STOCK, G_SUPER, 0700};
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_USER, U_VISH, PERM_R | PERM_W), 0);
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_USER, U_VISH, PERM_R), 0);          /* replaces */
    CHECK_EQ_INT(t.n, 1);
    CHECK_EQ_INT(acl_check_cred(&t, 4, &vish, &n, PERM_W), EACCES);
    CHECK_EQ_INT(acl_check_cred(&t, 4, &vish, &n, PERM_R), 0);
    CHECK_EQ_INT(acl_revoke(&t, 4, ACL_USER, U_VISH), 0);
    CHECK_EQ_INT(t.n, 0);
    CHECK_EQ_INT(acl_check_cred(&t, 4, &vish, &n, PERM_R), EACCES);
    CHECK_EQ_INT(acl_revoke(&t, 4, ACL_USER, U_VISH), -1);                 /* already gone */
    /* Bad grants. */
    CHECK_EQ_INT(acl_grant(NULL, 4, ACL_USER, 1, PERM_R), -1);
    CHECK_EQ_INT(acl_grant(&t, 0, ACL_USER, 1, PERM_R), -1);
    CHECK_EQ_INT(acl_grant(&t, 4, (acl_kind_e)0, 1, PERM_R), -1);
    CHECK_EQ_INT(acl_grant(&t, 4, (acl_kind_e)3, 1, PERM_R), -1);
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_USER, 1, 0), -1);
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_USER, 1, 0x38), -1);                 /* no r, w, x left */
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_USER, 1, 0x39), 0);   /* x kept, the rest dropped */
    CHECK_EQ_INT(t.e[0].perms, PERM_X);
    /* A full table refuses a new entry but still replaces an old one. */
    acl_table_init(&t);
    for (uint32_t i = 0; i < WFS_ACL_MAX_ENTRIES; i++) {
        CHECK_EQ_INT(acl_grant(&t, 1 + i, ACL_USER, 7, PERM_R), 0);
    }
    CHECK_EQ_INT(acl_grant(&t, 999, ACL_USER, 7, PERM_R), -1);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_USER, 7, PERM_W), 0);
    CHECK_EQ_INT(t.n, WFS_ACL_MAX_ENTRIES);
    /* acl_drop_node takes every entry of one node and no other. */
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_GROUP, 7, PERM_R), -1);              /* still full */
    CHECK_EQ_INT(acl_revoke(&t, 6, ACL_USER, 7), 0);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_GROUP, 7, PERM_R), 0);
    CHECK_EQ_INT(acl_drop_node(&t, 5), 2);
    CHECK_EQ_INT(acl_drop_node(&t, 5), 0);
    CHECK_EQ_INT(t.n, WFS_ACL_MAX_ENTRIES - 2);
}

static void test_move(void) {
    acl_table_t t;
    acl_table_init(&t);
    /* vishav owns nothing here; the object and both parents are stock's and closed to him. */
    perm_owner_t obj = {U_STOCK, G_SUPER, 0770};
    perm_owner_t src = {U_STOCK, G_SUPER, 0770};
    perm_owner_t dst = {U_STOCK, G_SUPER, 0770};
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER), EACCES);
    CHECK_EQ_INT(acl_grant(&t, 20, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER), EACCES);
    CHECK_EQ_INT(acl_grant(&t, 3, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER), EACCES);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER), 0);
    /* A grant for the destination alone is not a move permission. */
    acl_table_init(&t);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER), EACCES);
    /* The sticky bit on the source parent is not something an ACL can waive (FS-44). */
    acl_table_init(&t);
    perm_owner_t sticky = {U_LEAD, G_STOCK, 01777};
    perm_owner_t mine = {U_STOCK, G_STOCK, 0666};
    CHECK_EQ_INT(acl_grant(&t, 20, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_grant(&t, 3, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_USER, U_VISH, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &vish, 20, &mine, 3, &sticky, 5, &dst, G_OPER), EACCES);
    wfs_cred_t lead = cred(U_LEAD, G_STOCK, 0, 0);          /* owns the sticky parent */
    CHECK_EQ_INT(acl_check_move(&t, &lead, 20, &mine, 3, &sticky, 5, &dst, G_OPER), EACCES);
    CHECK_EQ_INT(acl_grant(&t, 5, ACL_USER, U_LEAD, PERM_W), 0);
    CHECK_EQ_INT(acl_check_move(&t, &lead, 20, &mine, 3, &sticky, 5, &dst, G_OPER), 0);
    /* Without a table it is exactly perm_check_move(). */
    perm_owner_t open = {U_STOCK, G_STOCK, 0777};
    CHECK_EQ_INT(acl_check_move(NULL, &vish, 20, &open, 3, &open, 5, &open, G_OPER),
                 perm_check_move(&vish, &open, &open, &open, G_OPER));
    CHECK_EQ_INT(acl_check_move(NULL, &vish, 20, &obj, 3, &src, 5, &dst, G_OPER),
                 perm_check_move(&vish, &obj, &src, &dst, G_OPER));
}

static void test_text_form(void) {
    acl_table_t t, u;
    char buf[4096];
    uint32_t bad = 99;
    acl_table_init(&t);
    CHECK_EQ_INT(acl_table_format(&t, buf, sizeof buf), 0);
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(acl_grant(&t, 18, ACL_USER, 1002, PERM_R | PERM_W), 0);
    CHECK_EQ_INT(acl_grant(&t, 4, ACL_GROUP, 101, PERM_R | PERM_X), 0);
    CHECK_EQ_INT(acl_grant(&t, 4294967295u, ACL_USER, 4294967295u, PERM_X), 0);
    int n = acl_table_format(&t, buf, sizeof buf);
    CHECK_STR_EQ(buf, "18 user 1002 rw-\n4 group 101 r-x\n4294967295 user 4294967295 --x\n");
    CHECK_EQ_INT(n, (int)strlen(buf));
    CHECK_EQ_INT(acl_table_parse(buf, (size_t)n, &u, &bad), 0);
    CHECK_EQ_INT(bad, 0);
    CHECK_EQ_INT(u.n, 3);
    CHECK(memcmp(&t, &u, sizeof t) == 0);                   /* the round trip is exact */
    CHECK_EQ_INT(acl_table_format(&t, buf, (size_t)n), -1); /* one byte short */
    CHECK_EQ_INT(acl_table_format(&t, buf, (size_t)n + 1), n);
    /* Comments, blanks, tabs, CRLF, no final newline. */
    const char *ok = "# grants\n\n  18\tuser 1002 rw-   # vishav\r\n4 group 101 r-x";
    CHECK_EQ_INT(acl_table_parse(ok, strlen(ok), &u, &bad), 0);
    CHECK_EQ_INT(u.n, 2);
    /* Each bad line is named, and nothing is kept. */
    static const char *const BAD[] = {
        "18 user 1002 rw- extra\n", "18 user 1002\n", "18 users 1002 rw-\n", "0 user 1 r--\n",
        "18 user 1002 ---\n", "18 user 1002 rwz\n", "18 user 1002 wr-\n", "18 user -1 r--\n",
        "18 user 4294967296 r--\n", "x user 1 r--\n", "18 user 1002 rw-\n99 group 1 rwx-\n"};
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        bad = 0;
        CHECK_EQ_INT(acl_table_parse(BAD[i], strlen(BAD[i]), &u, &bad), -1);
        CHECK_EQ_INT(bad, i == 10 ? 2 : 1);
        CHECK_EQ_INT(u.n, 0);
    }
    CHECK_EQ_INT(acl_table_parse(NULL, 5, &u, &bad), -1);
    CHECK_EQ_INT(acl_table_parse(NULL, 0, &u, &bad), 0);
    /* More lines than the table holds: refused at the first one that does not fit. */
    char big[WFS_ACL_MAX_ENTRIES * 24 + 24];
    size_t used = 0;
    for (uint32_t i = 0; i <= WFS_ACL_MAX_ENTRIES; i++) {
        used += (size_t)snprintf(big + used, sizeof big - used, "%u user 5 r--\n",
                                 (unsigned)(i + 1));
    }
    CHECK_EQ_INT(acl_table_parse(big, used, &u, &bad), -1);
    CHECK_EQ_INT(bad, WFS_ACL_MAX_ENTRIES + 1);
}

int main(void) {
    test_p0_contract_untouched();
    test_user_grant();
    test_group_grant();
    test_acl_fills_in_only_what_p0_withholds();
    test_root_and_x();
    test_revoke_replace_full();
    test_move();
    test_text_form();
    return UT_DONE();
}
