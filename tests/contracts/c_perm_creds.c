// SOURCES: qnx/tree/perm_logic.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/payload.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
/* tests/contracts/c_perm_creds.c -- PROTECTED contract test (I-13, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * Permissions are decided from the caller's real uid, gid and supplementary groups as they
 * arrive in the message (FS-46), and from nothing else. The testing.md recipe is "two users,
 * three permission patterns, matches the spec table". Every expected answer below is written out
 * by hand from the Unix rule of filesystem-spec section 3 (owner class, else group class, else
 * other class; the first class that matches decides) and FS-34, FS-38, FS-43, FS-44. None is
 * computed by calling the code under test.
 *
 *   1. read, write, search on a node in three patterns (0700, 0750, 0666), for an owner, a member
 *      of the node's group by primary gid, a member by a supplementary group of the message, an
 *      outsider, and root. Plus 0470, where the owner has less than the group and stays limited.
 *   2. move (w on the object, on the source parent, on the destination parent, then the sticky
 *      rule), chmod and chown.
 *   3. a caller who is not known (no credentials) gets nothing; gid 0 is not uid 0.
 *   4. the referee reads the same credentials from the request message: a site rule
 *      "unless group=<g>" lets a caller through by primary or supplementary group, never by a
 *      group the message does not carry, and a hostile ngroups is clamped, not trusted.
 * Real code: qnx/tree/perm_logic.c and qnx/referee/checks.c + rules. The target half (two real
 * users on a live /world) is tests/contracts/target/c_perm_creds.sh. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/tree/perm_logic.h"
#include "config.h"
#include "ut.h"
#include "ref_world.h"

#define NODE_GID 500u
#define OPGID    700u

/* name, credentials. The node is owned by alex (uid 1001) and belongs to group 500. */
typedef struct { const char *name; wfs_cred_t c; } user_t;
static const user_t USERS[] = {
    { "alex",  { 1001, 200, 0, { 0 } } },                 /* the owner */
    { "sam",   { 1002, NODE_GID, 0, { 0 } } },            /* group 500 by primary gid */
    { "gwen",  { 1003, 300, 1, { NODE_GID } } },          /* group 500 by a supplementary group */
    { "eve",   { 1004, 300, 1, { 301 } } },               /* outsider */
    { "root",  { 0, 0, 0, { 0 } } },
    { "gid0",  { 1005, 0, 0, { 0 } } },                   /* gid 0 is not uid 0: an outsider */
};
#define NU ((int)(sizeof USERS / sizeof USERS[0]))

/* Expected, per pattern and user: bit 4 = read ok, 2 = write ok, 1 = search ok (hand-written). */
typedef struct { const char *what; uint32_t mode; unsigned ok[NU]; } pattern_t;
static const pattern_t PATTERNS[] = {
    /* owner only: rwx for alex; root too (a search bit exists); nobody else */
    { "0700", 0700, { 7, 0, 0, 0, 7, 0 } },
    /* owner rwx, group r-x, others nothing: sam and gwen read and search, never write */
    { "0750", 0750, { 7, 5, 5, 0, 7, 0 } },
    /* everyone rw-, nobody x: not even root may search it (a place nobody may enter) */
    { "0666", 0666, { 6, 6, 6, 6, 6, 6 } },
    /* owner r--, group rwx: the owner is limited by the owner class even if in the group */
    { "0470", 0470, { 4, 7, 7, 0, 7, 0 } },
};

static void test_access_table(void) {
    for (size_t p = 0; p < sizeof PATTERNS / sizeof PATTERNS[0]; p++) {
        perm_owner_t node = { 1001, NODE_GID, PATTERNS[p].mode };
        for (int u = 0; u < NU; u++) {
            static const unsigned WANT[3] = { PERM_R, PERM_W, PERM_X };
            static const unsigned BIT[3] = { 4, 2, 1 };
            for (int k = 0; k < 3; k++) {
                int rc = perm_check_cred(&USERS[u].c, &node, WANT[k]);
                int want = (PATTERNS[p].ok[u] & BIT[k]) ? 0 : EACCES;
                if (rc != want) {
                    fprintf(stderr, "mode %s user %s want %u: got %d, expected %d\n",
                            PATTERNS[p].what, USERS[u].name, WANT[k], rc, want);
                }
                CHECK_EQ_INT(rc, want);
            }
        }
    }
    /* The owner who is also in the node's group is still judged as the owner (0470). */
    wfs_cred_t alex_in_group = { 1001, 200, 1, { NODE_GID } };
    perm_owner_t n470 = { 1001, NODE_GID, 0470 };
    CHECK_EQ_INT(perm_check_cred(&alex_in_group, &n470, PERM_R), 0);
    CHECK_EQ_INT(perm_check_cred(&alex_in_group, &n470, PERM_W), EACCES);
    /* A group the message carries beyond the list the protocol allows is not read. */
    wfs_cred_t hostile = { 1004, 300, 0xFFFFFFFFu, { 301, 302, 303, 304, 305, 306, 307, 308 } };
    perm_owner_t n750 = { 1001, NODE_GID, 0750 };
    CHECK_EQ_INT(perm_check_cred(&hostile, &n750, PERM_R), EACCES);
    CHECK_EQ_INT(perm_is_operator(&hostile, OPGID), 0);
    /* Several wants at once need all of them. */
    CHECK_EQ_INT(perm_check_cred(&USERS[1].c, &n750, PERM_R | PERM_X), 0);
    CHECK_EQ_INT(perm_check_cred(&USERS[1].c, &n750, PERM_R | PERM_W), EACCES);
}

/* Nobody known, nothing granted. */
static void test_unknown_caller(void) {
    perm_owner_t open = { 1001, NODE_GID, 0777 };
    CHECK_EQ_INT(perm_check_cred(NULL, &open, PERM_R), EACCES);
    CHECK_EQ_INT(perm_check_cred(&USERS[0].c, NULL, PERM_R), EACCES);
    CHECK_EQ_INT(perm_is_operator(NULL, OPGID), 0);
    CHECK_EQ_INT(perm_check_chmod(NULL, &open, OPGID), EPERM);
    CHECK_EQ_INT(perm_check_chown(NULL, OPGID), EPERM);
}

/* FS-43 and FS-44: w on the object, w on the source parent, w on the destination parent, then
 * the sticky rule on the source parent. The object belongs to alex (0664, group 100); the
 * shelf is stock's (uid 1000), sticky, 01775; the tote is 0775 or, in the last cases, 0755. */
static void test_move_table(void) {
    const wfs_cred_t alex = { 1001, 100, 0, { 0 } };            /* owns the object, in stock */
    const wfs_cred_t sam = { 1002, 100, 0, { 0 } };             /* in stock, owns nothing here */
    const wfs_cred_t sam_op = { 1002, 100, 1, { OPGID } };      /* the same, and an operator */
    const wfs_cred_t eve = { 1004, 300, 0, { 0 } };             /* not in stock */
    const wfs_cred_t root = { 0, 0, 0, { 0 } };
    perm_owner_t obj = { 1001, 100, 0664 };
    perm_owner_t shelf = { 1000, 100, 01775 };
    perm_owner_t tote = { 1000, 100, 0775 };
    perm_owner_t tote_ro = { 1000, 100, 0755 };

    CHECK_EQ_INT(perm_check_move(&alex, &obj, &shelf, &tote, OPGID), 0);
    CHECK_EQ_INT(perm_check_move(&sam, &obj, &shelf, &tote, OPGID), EACCES);      /* sticky */
    CHECK_EQ_INT(perm_check_move(&sam_op, &obj, &shelf, &tote, OPGID), 0);        /* operator */
    CHECK_EQ_INT(perm_check_move(&eve, &obj, &shelf, &tote, OPGID), EACCES);      /* no w on obj */
    CHECK_EQ_INT(perm_check_move(&root, &obj, &shelf, &tote, OPGID), 0);
    CHECK_EQ_INT(perm_check_move(&alex, &obj, &shelf, &tote_ro, OPGID), EACCES);  /* tote closed */
    CHECK_EQ_INT(perm_check_move(&root, &obj, &shelf, &tote_ro, OPGID), 0);       /* root: w always */
    shelf.mode = 0775;                                           /* not sticky: sam may move it */
    CHECK_EQ_INT(perm_check_move(&sam, &obj, &shelf, &tote, OPGID), 0);
    shelf.mode = 0755;                                           /* no w on the source parent */
    CHECK_EQ_INT(perm_check_move(&alex, &obj, &shelf, &tote, OPGID), EACCES);
    CHECK_EQ_INT(perm_check_move(&alex, &obj, &shelf, &tote, OPGID), EACCES);

    /* FS-34 chmod: owner or operator. FS-38 chown: operator only (the owner is not enough). */
    CHECK_EQ_INT(perm_check_chmod(&alex, &obj, OPGID), 0);
    CHECK_EQ_INT(perm_check_chmod(&sam, &obj, OPGID), EPERM);
    CHECK_EQ_INT(perm_check_chmod(&sam_op, &obj, OPGID), 0);
    CHECK_EQ_INT(perm_check_chmod(&root, &obj, OPGID), 0);
    CHECK_EQ_INT(perm_check_chown(&alex, OPGID), EPERM);
    CHECK_EQ_INT(perm_check_chown(&sam_op, OPGID), 0);
    CHECK_EQ_INT(perm_check_chown(&root, OPGID), 0);
    CHECK_EQ_INT(perm_check_chown(&eve, OPGID), EPERM);
}

/* The referee reads the caller from the request message (the same fields perm_logic uses). */
static int named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return gid == 101 && strcmp(name, "supervisor") == 0;
}

static void load_rule(const char *text) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &rw_rules, &e), 0);
}

static int judge_as(uint32_t uid, uint32_t gid, uint32_t ngroups, const uint32_t *groups) {
    int rc = rw_judge_move(uid, gid, ngroups, groups, 0, RW_NOW_NS);
    return rc;
}

static void test_referee_reads_message_creds(void) {
    static const uint32_t SUP[] = { 101 }, PACK[] = { 20 }, JUNK[] = { 21, 22, 23 };
    static const uint32_t HOSTILE[WFS_IPC_MAX_GROUPS] = { 21, 22, 23, 24, 25, 26, 27, 28 };

    rw_world();
    load_rule("deny move name=gear unless group=20\n");
    CHECK_EQ_INT(judge_as(2001, 20, 0, NULL), 0);                      /* primary group 20 */
    CHECK_EQ_INT(judge_as(2002, 30, 1, PACK), 0);                      /* supplementary group 20 */
    CHECK_EQ_INT(judge_as(2003, 30, 3, JUNK), EACCES);                 /* not carried: refused */
    CHECK_STR_EQ(rw_v.check, "rules");
    CHECK_EQ_INT(judge_as(2004, 30, 0, NULL), EACCES);
    CHECK_EQ_INT(judge_as(0, 0, 0, NULL), EACCES);                     /* root is not exempt here */
    /* ngroups is a count the sender chose: far past the array, only the real list is read. */
    memset(&rw_rq, 0, sizeof rw_rq);
    rw_rq.msg.object_id = RW_GEAR;
    rw_rq.msg.dst_id = RW_TOTE;
    rw_rq.msg.uid = 2005;
    rw_rq.msg.gid = 30;
    rw_rq.msg.ngroups = 0xFFFFFFF0u;
    memcpy(rw_rq.msg.groups, HOSTILE, sizeof HOSTILE);
    rw_rq.world.act = 1;
    CHECK_EQ_INT(referee_judge(&rw_sc, &rw_rq, RW_NOW_NS, &rw_rules, &rw_grid, &rw_v), EACCES);
    /* A group name is resolved for the gid the message carries, not for one the caller names. */
    load_rule("deny move name=gear unless group=supervisor\n");
    memset(&rw_rq, 0, sizeof rw_rq);
    rw_rq.msg.object_id = RW_GEAR;
    rw_rq.msg.dst_id = RW_TOTE;
    rw_rq.msg.uid = 2006;
    rw_rq.msg.gid = 30;
    rw_rq.msg.ngroups = 1;
    rw_rq.msg.groups[0] = SUP[0];
    rw_rq.world.act = 1;
    rw_rq.gid_is_named = named;
    CHECK_EQ_INT(referee_judge(&rw_sc, &rw_rq, RW_NOW_NS, &rw_rules, &rw_grid, &rw_v), 0);
    rw_rq.msg.groups[0] = 102;
    CHECK_EQ_INT(referee_judge(&rw_sc, &rw_rq, RW_NOW_NS, &rw_rules, &rw_grid, &rw_v), EACCES);
    rw_rq.gid_is_named = NULL;                                          /* no lookup: no group */
    rw_rq.msg.groups[0] = SUP[0];
    CHECK_EQ_INT(referee_judge(&rw_sc, &rw_rq, RW_NOW_NS, &rw_rules, &rw_grid, &rw_v), EACCES);
}

int main(void) {
    test_access_table();
    test_unknown_caller();
    test_move_table();
    test_referee_reads_message_creds();
    printf("c_perm_creds: %d users x %d patterns x 3 access bits, move, chmod, chown, rule "
           "groups; target half (two users on QNX): NOT RUN (needs QNX)\n", NU,
           (int)(sizeof PATTERNS / sizeof PATTERNS[0]));
    return UT_DONE();
}
