// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* tests/unit/test_referee_uncertain.c -- SEC-01 and SEC-06 through referee_judge(): the refusal a
 * class rule gives for an object whose label is uncertain, the sentence that says so, and the
 * refusal of every move while the rules file is a failed load. One small world: a shelf, a tote
 * and two objects (a gear, a "solvent") that fit the tote. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "config.h"
#include "ut.h"

#define SEC    1000000000ULL
#define NOW_NS (100ULL * SEC)

enum { SHELF = 1, TOTE = 2 };
enum { GEAR = 10, SOLVENT = 11 };

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;

static void add_place(uint32_t id, const char *name, double x, double y, int container) {
    wfs_place_t *p = &g_sc.places[g_sc.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x;
    p->pose.p[1] = y;
    p->pose.p[2] = 0.30;
    p->pose.q[0] = 1.0;
    p->extent[0] = 0.40;
    p->extent[1] = 0.30;
    p->is_container = container;
    if (container) {
        p->opening[0] = 0.30;
        p->opening[1] = 0.20;
        p->opening[2] = 0.10;
    }
}

static wfs_object_t *add_obj(uint32_t id, const char *name, const char *cls, double x, double h) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = SHELF;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    o->shape = SHAPE_BOX;
    o->size[0] = o->size[1] = 0.04;
    o->size[2] = h;
    o->pose.p[0] = x;
    o->pose.p[1] = 0.0;
    o->pose.p[2] = 0.30 + 0.5 * h;
    o->pose.q[0] = 1.0;
    o->pos_var = 1e-6;
    o->mass_kg = 0.2;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    return o;
}

static int judge(const wfs_rules_t *rules, uint32_t obj) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = TOTE;
    g_rq.msg.uid = 1001;
    g_rq.msg.gid = 100;
    g_rq.world.act = 1;
    return referee_judge(&g_sc, &g_rq, NOW_NS, rules, &g_grid, &g_v);
}

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    add_place(SHELF, "shelf", 0.30, 0.20, 0);
    add_place(TOTE, "1042", 0.20, -0.30, 1);
    add_obj(GEAR, "gear", "gear", 0.25, 0.04);
    add_obj(SOLVENT, "solvent", "solvent", 0.35, 0.08);
}

static void load(const char *text) {
    wfs_rules_error_t e;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_rules, &e), 0);
}

static void test_uncertain_label_refuses_with_its_own_sentence(void) {
    world();
    load("deny move class=solvent\n");
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);            /* a sure label: as before */
    CHECK_STR_EQ(g_v.check, "rules");
    CHECK_EQ_INT(g_v.rule_line, 1);
    CHECK_STR_EQ(g_v.why, "Rule 1 in /world/.wfs/rules: deny move class=solvent.\n");
    CHECK_EQ_INT(judge(&g_rules, GEAR), 0);                    /* a sure other class: allowed */

    g_sc.objects[1].confidence = 0.3f;                         /* the camera is not sure */
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);
    CHECK_STR_EQ(g_v.check, "rules");
    CHECK_EQ_INT(g_v.rule_line, 1);
    CHECK_STR_EQ(g_v.why, "Rule 1 in /world/.wfs/rules: deny move class=solvent. The label of "
                          "solvent is uncertain, so the rule applies to be safe.\n");

    g_sc.objects[1].confidence = NAN;                          /* a broken confidence: the same */
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);
    CHECK_STR_EQ(g_v.check, "rules");

    g_sc.objects[0].confidence = 0.2f;     /* an unsure gear could be a solvent: refused, by name */
    CHECK_EQ_INT(judge(&g_rules, GEAR), EACCES);
    CHECK(strstr(g_v.why, "The label of gear is uncertain") != NULL);

    world();                                                   /* the caller is exempt (uid) */
    load("deny move class=solvent unless uid=1001\n");
    g_sc.objects[1].confidence = 0.3f;
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), 0);                 /* the exception still holds */
}

static void test_sec47_empty_class_object_fails_closed(void) {
    world();
    load("deny move class=solvent\n");
    snprintf(g_sc.objects[1].cls, sizeof g_sc.objects[1].cls, "%s", "");
    CHECK(g_sc.objects[1].confidence > 0.8f);                  /* sure of nothing: a sure "" */
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);            /* not skipped as "not a solvent" */
    CHECK_STR_EQ(g_v.check, "rules");
    CHECK_EQ_INT(g_v.rule_line, 1);
    CHECK_STR_EQ(g_v.why, "Rule 1 in /world/.wfs/rules: deny move class=solvent. The label of "
                          "solvent is uncertain, so the rule applies to be safe.\n");
    CHECK_EQ_INT(judge(&g_rules, GEAR), 0);                    /* it has a class: as before */
    load("slow class=solvent speed<=0.3\n");
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), 0);                 /* slow never refuses... */
    CHECK(g_v.speed_frac <= 0.3);                              /* ...but it now applies to it */
    CHECK_EQ_INT(judge(&g_rules, GEAR), 0);
    CHECK(g_v.speed_frac > 0.9);                               /* a gear with a class: untouched */

    /* A place destination has an empty class and is a place: it never matches on class=. */
    world();
    load("deny move any on class=solvent\n");
    CHECK_EQ_INT(judge(&g_rules, GEAR), 0);
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), 0);
}

/* SEC-78: the class text reaching the referee is not trusted. "Solvent", "SOLVENT" and "solvent "
 * are the label "solvent" once case and surrounding white space are set aside, so the deny rule
 * fires as a sure match; text that cannot be made a label fires it as an unsure one. */
static void test_sec78_class_text_is_compared_as_a_label(void) {
    static const char *const same[] = {"Solvent", "SOLVENT", "solvent ", " solvent", "\tSolvent\n"};
    static const char *const odd[] = {"sol vent", "solvent-", "sol_vent", "solvent.", "   "};
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        world();
        load("deny move class=solvent\n");
        snprintf(g_sc.objects[1].cls, sizeof g_sc.objects[1].cls, "%s", same[i]);
        CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);        /* these slipped past the rule */
        CHECK_STR_EQ(g_v.check, "rules");
        CHECK_EQ_INT(g_v.rule_line, 1);
        CHECK_STR_EQ(g_v.why, "Rule 1 in /world/.wfs/rules: deny move class=solvent.\n");
        CHECK_EQ_INT(judge(&g_rules, GEAR), 0);                /* a real other label: as before */
    }
    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; i++) {
        world();
        load("deny move class=solvent\n");
        snprintf(g_sc.objects[1].cls, sizeof g_sc.objects[1].cls, "%s", odd[i]);
        CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);        /* cannot be normalised: closed */
        CHECK_STR_EQ(g_v.check, "rules");
        CHECK_EQ_INT(g_v.rule_line, 1);
        CHECK(strstr(g_v.why, "label of solvent is uncertain") != NULL);
        CHECK_EQ_INT(judge(&g_rules, GEAR), 0);
    }
    /* The field is WFS_CLASS_LEN bytes. The longest label, WFS_LABEL_MAX characters, that is not
     * "solvent" is no match; it must not be read past its end. */
    world();
    load("deny move class=solvent\n");
    memset(g_sc.objects[1].cls, '\0', sizeof g_sc.objects[1].cls);
    memset(g_sc.objects[1].cls, 'a', WFS_LABEL_MAX);
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), 0);
    /* A field full to its last byte with no NUL (main's WFS_CLASS_LEN 36 is one more than the
     * longest label) cannot be a label, so it fails closed. It used to be an allowed no-match
     * while WFS_CLASS_LEN was 32; the field grew, the answer for a full field changed. */
    memset(g_sc.objects[1].cls, 'a', sizeof g_sc.objects[1].cls);
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);
    CHECK_STR_EQ(g_v.check, "rules");
    CHECK(strstr(g_v.why, "label of solvent is uncertain") != NULL);
}

static void test_name_rule_covers_a_numbered_copy(void) {
    world();
    snprintf(g_sc.objects[1].name, sizeof g_sc.objects[1].name, "solvent.2");
    load("deny move name=solvent\n");
    CHECK_EQ_INT(judge(&g_rules, SOLVENT), EACCES);            /* SEC-02, through the referee */
    CHECK_EQ_INT(g_v.rule_line, 1);
}

static void test_a_failed_load_refuses_every_move(void) {
    static wfs_rules_t failed, unreadable, empty;
    const char bad[] = "deny move class=solvent\nunless nobody\n";
    world();
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", bad, sizeof bad - 1, &failed), -1);
    for (uint32_t obj = GEAR; obj <= SOLVENT; obj++) {
        CHECK_EQ_INT(judge(&failed, obj), EACCES);
        CHECK_STR_EQ(g_v.check, "rules");
        CHECK_EQ_INT(g_v.check_id, WFS_CHECK_RULES);
        CHECK_STR_EQ(g_v.why, "The site rules in /world/.wfs/rules did not load: line 2, unknown "
                              "rule word; use deny, limit, keep, slow or zone. Every move is "
                              "refused until the file is fixed.\n");
    }
    rules_load_unreadable("/world/.wfs/rules", &unreadable);
    CHECK_EQ_INT(judge(&unreadable, GEAR), EACCES);
    CHECK_STR_EQ(g_v.why, "The site rules in /world/.wfs/rules did not load: the file could not "
                          "be read. Every move is refused until the file is fixed.\n");
    /* SEC-64 (reverses this test's first form, which let a file with no rule in it go ahead as
     * "an empty rule set"): such a file is how a cut-short or emptied file looks, so it is a
     * failed load and every move is refused, a solvent and a gear alike. */
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", "# nothing yet\n", 14, &empty), -1);
    for (uint32_t obj = GEAR; obj <= SOLVENT; obj++) {
        CHECK_EQ_INT(judge(&empty, obj), EACCES);
        CHECK_STR_EQ(g_v.check, "rules");
        CHECK_STR_EQ(g_v.why, "The site rules in /world/.wfs/rules did not load: the file holds "
                              "no rules, so it may have been cut short. Every move is refused "
                              "until the file is fixed.\n");
    }
    CHECK_EQ_INT(rules_load("/world/.wfs/rules", "", 0, &empty), -1);
    CHECK_EQ_INT(judge(&empty, SOLVENT), EACCES);
    /* One rule that matches nothing here is a real rule set: the gear goes. */
    load("deny move class=solvent\n");
    CHECK_EQ_INT(judge(&g_rules, GEAR), 0);
    /* The earlier checks keep their own reasons: a stopped world is ECANCELED, not "rules". */
    judge(&failed, GEAR);
    g_rq.world.stopped = 1;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &failed, &g_grid, &g_v), ECANCELED);
    CHECK_STR_EQ(g_v.check, "mode");
}

int main(void) {
    test_uncertain_label_refuses_with_its_own_sentence();
    test_sec47_empty_class_object_fails_closed();
    test_sec78_class_text_is_compared_as_a_label();
    test_name_rule_covers_a_numbered_copy();
    test_a_failed_load_refuses_every_move();
    return UT_DONE();
}
