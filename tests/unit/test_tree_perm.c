// SOURCES: qnx/tree/perm_logic.c
/* tests/unit/test_tree_perm.c -- table-driven permission checks (FS-20, 22, 34, 38, 43, 44, 46).
 * Users follow docs/env.template.md 4.3: stock, vishav (stock), lead (stock, supervisor). */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/perm_logic.h"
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

typedef struct {
    const char *what;
    uint32_t uid;
    uint32_t gids[4];
    size_t ng;
    uint32_t owner_uid, owner_gid, mode;
    unsigned want;
    int expect;
} row_t;

static const row_t rows[] = {
    /* what                    uid       groups                  ng owner     ogid    mode   want  */
 { "owner reads", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_R, 0 },
 { "owner writes", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_W, 0 },
 { "owner cannot x 0640", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_X, EACCES },
 { "owner rw", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_R | PERM_W, 0 },
 { "owner rwx on 0640", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_R | PERM_W | PERM_X, EACCES },
 { "group reads", U_VISH, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_R, 0 },
 { "group cannot write", U_VISH, { G_STOCK }, 1, U_STOCK, G_STOCK, 0640, PERM_W, EACCES },
 { "group writes 0660", U_VISH, { G_STOCK }, 1, U_STOCK, G_STOCK, 0660, PERM_W, 0 },
 { "supplementary group", U_LEAD, { G_STOCK, G_SUPER }, 2, U_STOCK, G_SUPER, 0660, PERM_W, 0 },
 { "last supp. group", U_LEAD, { 1, 2, G_SUPER }, 3, U_STOCK, G_SUPER, 0660, PERM_W, 0 },
 { "not in group", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0660, PERM_R, EACCES },
 { "other reads 0664", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0664, PERM_R, 0 },
 { "other cannot write", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0664, PERM_W, EACCES },
 { "other x 0775", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0775, PERM_X, 0 },
 { "other r+x 0775", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0775, PERM_R | PERM_X, 0 },
 { "other w+x 0775", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0775, PERM_W | PERM_X, EACCES },
 { "owner class wins", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0070, PERM_R, EACCES },
 { "group class beats other", U_VISH, { G_STOCK }, 1, U_STOCK, G_STOCK, 0007, PERM_R, EACCES },
 { "mode 0 owner", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 0000, PERM_R, EACCES },
 { "mode 0 other", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0000, PERM_R, EACCES },
 { "solvent 0770 for stock", U_VISH, { G_STOCK }, 1, U_STOCK, G_SUPER, 0770, PERM_R, EACCES },
 { "solvent 0770 for lead", U_LEAD, { G_STOCK, G_SUPER }, 2, U_STOCK, G_SUPER, 0770, PERM_W, 0 },
 { "no groups at all", U_AGENT, { 0 }, 0, U_STOCK, G_STOCK, 0770, PERM_R, EACCES },
 { "want nothing", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 0000, 0, 0 },
 { "root reads 0000", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0000, PERM_R, 0 },
 { "root writes 0000", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0000, PERM_W, 0 },
 { "root x needs an x bit", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0660, PERM_X, EACCES },
 { "root x with one x bit", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0710, PERM_X, 0 },
 { "root x other bit", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0001, PERM_X, 0 },
 { "root rwx 0775", U_ROOT, { 0 }, 1, U_STOCK, G_STOCK, 0775, PERM_R | PERM_W | PERM_X, 0 },
 { "stray high bits", U_STOCK, { G_STOCK }, 1, U_STOCK, G_STOCK, 07640, PERM_R, 0 },
 { "sticky bit does not grant", U_AGENT, { G_NONE }, 1, U_STOCK, G_STOCK, 01000, PERM_R, EACCES },
};

static void test_table(void) {
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        const row_t *r = &rows[i];
        int rc = perm_check_access(r->uid, r->gids, r->ng, r->owner_uid, r->owner_gid, r->mode,
                                   r->want);
        if (rc != r->expect) {
            fprintf(stderr, "row \"%s\": got %d want %d\n", r->what, rc, r->expect);
        }
        CHECK_EQ_INT(rc, r->expect);
    }
}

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

static void test_cred_wrapper(void) {
    perm_owner_t n = { U_STOCK, G_SUPER, 0660 };
    wfs_cred_t lead = cred(U_LEAD, G_STOCK, G_SUPER, 0);   /* supervisor is supplementary */
    wfs_cred_t prim = cred(U_LEAD, G_SUPER, 0, 0);         /* supervisor is the primary group */
    wfs_cred_t agent = cred(U_AGENT, G_STOCK, 0, 0);

    CHECK_EQ_INT(perm_check_cred(&lead, &n, PERM_W), 0);
    CHECK_EQ_INT(perm_check_cred(&prim, &n, PERM_W), 0);
    CHECK_EQ_INT(perm_check_cred(&agent, &n, PERM_R), EACCES);
    CHECK_EQ_INT(perm_check_cred(NULL, &n, PERM_R), EACCES);
    CHECK_EQ_INT(perm_check_cred(&agent, NULL, PERM_R), EACCES);
    /* A cred that claims more groups than the record holds must not read past the array. */
    lead.ngroups = 1000;
    CHECK_EQ_INT(perm_check_cred(&lead, &n, PERM_W), 0);
}

static void test_operator(void) {
    wfs_cred_t vish = cred(U_VISH, G_STOCK, G_OPER, 0);
    wfs_cred_t agent = cred(U_AGENT, G_STOCK, 0, 0);
    wfs_cred_t root = cred(U_ROOT, 0, 0, 0);
    perm_owner_t n = { U_STOCK, G_STOCK, 0664 };

    CHECK(perm_is_operator(&vish, G_OPER));
    CHECK(perm_is_operator(&root, G_OPER));
    CHECK(!perm_is_operator(&agent, G_OPER));
    CHECK(!perm_is_operator(NULL, G_OPER));

    CHECK_EQ_INT(perm_check_chmod(&vish, &n, G_OPER), 0);            /* operator */
    CHECK_EQ_INT(perm_check_chmod(&root, &n, G_OPER), 0);
    CHECK_EQ_INT(perm_check_chmod(&agent, &n, G_OPER), EPERM);
    wfs_cred_t owner = cred(U_STOCK, G_STOCK, 0, 0);
    CHECK_EQ_INT(perm_check_chmod(&owner, &n, G_OPER), 0);           /* owner */
    CHECK_EQ_INT(perm_check_chown(&owner, G_OPER), EPERM);           /* owner may not chown */
    CHECK_EQ_INT(perm_check_chown(&vish, G_OPER), 0);
    CHECK_EQ_INT(perm_check_chown(&root, G_OPER), 0);
}

static void test_move(void) {
    perm_owner_t obj = { U_STOCK, G_STOCK, 0664 };
    perm_owner_t shelf = { U_STOCK, G_STOCK, 0775 };
    perm_owner_t tote = { U_LEAD, G_STOCK, 0775 };
    perm_owner_t locked = { U_LEAD, G_SUPER, 0770 };
    perm_owner_t sticky = { U_LEAD, G_STOCK, 01775 };
    wfs_cred_t vish = cred(U_VISH, G_STOCK, 0, 0);
    wfs_cred_t agent = cred(U_AGENT, G_NONE, 0, 0);
    wfs_cred_t owner = cred(U_STOCK, G_STOCK, 0, 0);
    wfs_cred_t oper = cred(U_VISH, G_STOCK, G_OPER, 0);

    CHECK_EQ_INT(perm_check_move(&vish, &obj, &shelf, &tote, G_OPER), 0);        /* FS-43 */
    CHECK_EQ_INT(perm_check_move(&agent, &obj, &shelf, &tote, G_OPER), EACCES);  /* object */
    perm_owner_t ro_obj = { U_STOCK, G_STOCK, 0444 };
    CHECK_EQ_INT(perm_check_move(&vish, &ro_obj, &shelf, &tote, G_OPER), EACCES);
    perm_owner_t ro_src = { U_STOCK, G_STOCK, 0755 };
    CHECK_EQ_INT(perm_check_move(&vish, &obj, &ro_src, &tote, G_OPER), EACCES);  /* source */
    CHECK_EQ_INT(perm_check_move(&vish, &obj, &shelf, &locked, G_OPER), EACCES); /* dest */

    /* FS-44: sticky source parent. vish has w through the group but owns neither. */
    CHECK_EQ_INT(perm_check_move(&vish, &obj, &sticky, &tote, G_OPER), EACCES);
    CHECK_EQ_INT(perm_check_move(&owner, &obj, &sticky, &tote, G_OPER), 0);      /* owns object */
    wfs_cred_t pown = cred(U_LEAD, G_STOCK, 0, 0);
    CHECK_EQ_INT(perm_check_move(&pown, &obj, &sticky, &tote, G_OPER), 0);       /* owns parent */
    CHECK_EQ_INT(perm_check_move(&oper, &obj, &sticky, &tote, G_OPER), 0);       /* operator */
    CHECK_EQ_INT(perm_check_move(NULL, &obj, &shelf, &tote, G_OPER), EACCES);
    /* Not sticky: ownership does not matter. */
    CHECK_EQ_INT(perm_check_sticky(&vish, &obj, &shelf, G_OPER), 0);
}

int main(void) {
    test_table();
    test_cred_wrapper();
    test_operator();
    test_move();
    return UT_DONE();
}
