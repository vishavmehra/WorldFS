// SOURCES: qnx/tree/props.c qnx/tree/perm_logic.c qnx/eyes/color.c
/* tests/unit/test_tree_props_write.c -- who may write a property file: FS-76 (read-only files
 * refuse), SEC-03 (.class and .fragile are the operator's alone, so the owner is refused with a
 * sentence that says why), and FS-43 (every other write needs the node's w bit). */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props.h"
#include "ut.h"

#define OP_GID 100u

static wfs_cred_t cred(uint32_t uid, uint32_t gid, uint32_t g0) {
    wfs_cred_t c;
    memset(&c, 0, sizeof c);
    c.uid = uid;
    c.gid = gid;
    if (g0 != 0) {
        c.ngroups = 1;
        c.groups[0] = g0;
    }
    return c;
}

static int write_rc(prop_id_e id, const wfs_cred_t *c, const perm_owner_t *n, const char **why) {
    return props_check_write(id, c, n, OP_GID, why);
}

/* SEC-03: the owner of an object may not change its class or fragility. */
static void test_owner_refused(void) {
    perm_owner_t node = { 1001, 101, 0664 };            /* the owner holds w */
    wfs_cred_t owner = cred(1001, 101, 0);
    const char *why = "unset";

    CHECK_EQ_INT(write_rc(PROP_CLASS, &owner, &node, &why), EACCES);
    CHECK(why != NULL && strcmp(why, PROPS_WHY_OPERATOR_ONLY) == 0);
    why = "unset";
    CHECK_EQ_INT(write_rc(PROP_FRAGILE, &owner, &node, &why), EACCES);
    CHECK(why != NULL && strcmp(why, PROPS_WHY_OPERATOR_ONLY) == 0);

    /* the sentence says who and why */
    CHECK(strstr(PROPS_WHY_OPERATOR_ONLY, "operator") != NULL);
    CHECK(strstr(PROPS_WHY_OPERATOR_ONLY, "site rules") != NULL);
    CHECK(strstr(PROPS_WHY_OPERATOR_ONLY, "class") != NULL);
    CHECK(strstr(PROPS_WHY_OPERATOR_ONLY, "fragile") != NULL);
    CHECK(PROPS_WHY_OPERATOR_ONLY[strlen(PROPS_WHY_OPERATOR_ONLY) - 1] == '\n');

    /* the owner's other writable files are unchanged */
    why = "unset";
    CHECK_EQ_INT(write_rc(PROP_MASS, &owner, &node, &why), 0);
    CHECK(why == NULL);
    CHECK_EQ_INT(write_rc(PROP_PICKLIST, &owner, &node, &why), 0);
    CHECK_EQ_INT(write_rc(PROP_MIN, &owner, &node, &why), 0);

    /* a null why is fine */
    CHECK_EQ_INT(write_rc(PROP_CLASS, &owner, &node, NULL), EACCES);
    CHECK_EQ_INT(write_rc(PROP_MASS, &owner, &node, NULL), 0);
}

/* An operator passes: root, the operator group as primary or as a supplementary group. */
static void test_operator_passes(void) {
    perm_owner_t node = { 1001, OP_GID, 0664 };         /* group w: the operator group may write */
    const char *why = "unset";
    wfs_cred_t by_primary = cred(1002, OP_GID, 0);
    wfs_cred_t by_supp = cred(1003, 101, OP_GID);
    wfs_cred_t root = cred(0, 0, 0);
    perm_owner_t closed = { 1001, 101, 0000 };          /* nobody holds any bit */

    CHECK_EQ_INT(write_rc(PROP_CLASS, &by_primary, &node, &why), 0);
    CHECK(why == NULL);
    CHECK_EQ_INT(write_rc(PROP_FRAGILE, &by_primary, &node, &why), 0);
    CHECK_EQ_INT(write_rc(PROP_CLASS, &by_supp, &node, &why), 0);
    CHECK_EQ_INT(write_rc(PROP_FRAGILE, &by_supp, &node, &why), 0);
    CHECK_EQ_INT(write_rc(PROP_CLASS, &root, &node, &why), 0);
    CHECK_EQ_INT(write_rc(PROP_CLASS, &root, &closed, &why), 0);   /* root passes the w bit */
    CHECK_EQ_INT(write_rc(PROP_FRAGILE, &root, &closed, &why), 0);
    /* the owner who is also an operator is allowed */
    wfs_cred_t owner_op = cred(1001, OP_GID, 0);
    CHECK_EQ_INT(write_rc(PROP_CLASS, &owner_op, &node, &why), 0);
}

/* SEC-03 adds a gate. It does not grant: an operator still needs the w bit (FS-43), and a
 * caller who fails the operator rule is told that, whatever the mode bits are. */
static void test_gate_adds_no_grant(void) {
    perm_owner_t ro = { 1001, 101, 0444 };               /* nobody holds w */
    perm_owner_t other_w = { 1001, 101, 0666 };          /* everybody holds w */
    wfs_cred_t op = cred(1002, OP_GID, 0);
    wfs_cred_t stranger = cred(2000, 200, 0);
    const char *why = "unset";

    CHECK_EQ_INT(write_rc(PROP_CLASS, &op, &ro, &why), EACCES);   /* no w bit */
    CHECK(why == NULL);                                          /* so no operator sentence */
    CHECK_EQ_INT(write_rc(PROP_CLASS, &stranger, &other_w, &why), EACCES);   /* w, not operator */
    CHECK(why != NULL && strcmp(why, PROPS_WHY_OPERATOR_ONLY) == 0);
    CHECK_EQ_INT(write_rc(PROP_CLASS, &stranger, &ro, &why), EACCES);
    CHECK(why != NULL);
    CHECK_EQ_INT(write_rc(PROP_MASS, &stranger, &ro, &why), EACCES);     /* ordinary w check */
    CHECK(why == NULL);
    CHECK_EQ_INT(write_rc(PROP_MASS, &stranger, &other_w, &why), 0);
}

/* FS-76: a read-only property refuses everyone, root included. */
static void test_read_only_refuses_everyone(void) {
    perm_owner_t node = { 1001, OP_GID, 0777 };
    wfs_cred_t who[] = { cred(0, 0, 0), cred(1001, 101, 0), cred(1002, OP_GID, 0),
                         cred(3, 4, OP_GID) };
    const char *why;

    for (int id = PROP_NONE; id <= PROP_COUNT + 1; id++) {
        const prop_info_t *info = props_info((prop_id_e)id);
        for (size_t i = 0; i < sizeof who / sizeof who[0]; i++) {
            why = "unset";
            if (info == NULL || !info->writable) {
                CHECK_EQ_INT(write_rc((prop_id_e)id, &who[i], &node, &why), EACCES);
                CHECK(why == NULL);
            }
        }
    }
    /* named, so the table cannot drift unseen */
    static const prop_id_e ro[] = { PROP_POS, PROP_SIZE, PROP_COLOR, PROP_CONF, PROP_STATE,
                                    PROP_SEEN, PROP_POSE, PROP_SHAPE, PROP_CONFIDENCE,
                                    PROP_HISTORY, PROP_IMAGE, PROP_STATUS };
    for (size_t k = 0; k < sizeof ro / sizeof ro[0]; k++) {
        CHECK_EQ_INT(write_rc(ro[k], &who[0], &node, NULL), EACCES);
    }
}

/* Exactly .class and .fragile are operator-only. */
static void test_table(void) {
    for (int id = PROP_NONE + 1; id < PROP_COUNT; id++) {
        const prop_info_t *info = props_info((prop_id_e)id);
        CHECK(info != NULL);
        CHECK_EQ_INT(info->operator_only, id == PROP_CLASS || id == PROP_FRAGILE);
        CHECK(!info->operator_only || info->writable);       /* never operator-only AND closed */
    }
    CHECK_EQ_INT(props_find(".class", 6)->operator_only, 1);
    CHECK_EQ_INT(props_find(".fragile", 8)->operator_only, 1);
    CHECK_EQ_INT(props_find(".mass", 5)->operator_only, 0);
}

/* A model of the rule, swept over callers, nodes and properties. */
static void test_sweep(void) {
    static const uint32_t modes[] = { 0000, 0200, 0020, 0002, 0664, 0666, 0444, 0777 };
    wfs_cred_t who[] = { cred(0, 0, 0), cred(1001, 101, 0), cred(1002, OP_GID, 0),
                         cred(1003, 101, OP_GID), cred(2000, 200, 0), cred(1001, OP_GID, 0),
                         cred(1004, 101, 101) };

    for (int id = PROP_NONE; id < PROP_COUNT; id++) {
        for (size_t m = 0; m < sizeof modes / sizeof modes[0]; m++) {
            for (size_t i = 0; i < sizeof who / sizeof who[0]; i++) {
                perm_owner_t node = { 1001, 101, modes[m] };
                const wfs_cred_t *c = &who[i];
                const prop_info_t *info = props_info((prop_id_e)id);
                const char *why = "unset";
                int is_op = c->uid == 0 || c->gid == OP_GID
                            || (c->ngroups > 0 && c->groups[0] == OP_GID);
                int has_w;
                int want;

                if (c->uid == 0) {
                    has_w = 1;
                } else if (c->uid == node.uid) {
                    has_w = (node.mode & 0200) != 0;
                } else if (c->gid == node.gid || (c->ngroups > 0 && c->groups[0] == node.gid)) {
                    has_w = (node.mode & 0020) != 0;
                } else {
                    has_w = (node.mode & 0002) != 0;
                }
                if (info == NULL || !info->writable) {
                    want = EACCES;
                } else if ((id == PROP_CLASS || id == PROP_FRAGILE) && !is_op) {
                    want = EACCES;
                } else {
                    want = has_w ? 0 : EACCES;
                }
                CHECK_EQ_INT(write_rc((prop_id_e)id, c, &node, &why), want);
                CHECK((why != NULL) == ((id == PROP_CLASS || id == PROP_FRAGILE) && !is_op
                                        && info != NULL && info->writable));
            }
        }
    }
}

/* No caller, no node: no. */
static void test_null_arguments(void) {
    perm_owner_t node = { 1, 1, 0777 };
    wfs_cred_t root = cred(0, 0, 0);
    const char *why = "unset";

    CHECK_EQ_INT(props_check_write(PROP_MASS, NULL, &node, OP_GID, &why), EACCES);
    CHECK(why == NULL);
    CHECK_EQ_INT(props_check_write(PROP_MASS, &root, NULL, OP_GID, &why), EACCES);
    CHECK_EQ_INT(props_check_write(PROP_CLASS, NULL, NULL, OP_GID, NULL), EACCES);
}

int main(void) {
    test_owner_refused();
    test_operator_passes();
    test_gate_adds_no_grant();
    test_read_only_refuses_everyone();
    test_table();
    test_sweep();
    test_null_arguments();
    return UT_DONE();
}
