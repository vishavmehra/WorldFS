// SOURCES: qnx/whatif/whatif.c qnx/whatif/whatif_move.c qnx/whatif/past.c qnx/eyes/sanitize.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/whatif/commit.c qnx/whatif/commit_plan.c qnx/whatif/commit_text.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/segments.c
// SOURCES: qnx/plan/grasp.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* The commit plan (P1-2) and the restore plan (P1-4), judged by the referee alone: the difference
 * between two scenes as ordered mv steps, the order that lets a refused step wait for an earlier
 * one, the first step that stays refused, what cannot be put back, a plan taken from a /whatif
 * overlay and one taken from a /past snapshot, and the text. Nothing here writes the live scene. */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/whatif/whatif.h"
#include "../../qnx/whatif/past.h"
#include "../../qnx/whatif/commit.h"

static wfs_scene_t g_live, g_target, g_work, g_pristine, g_view;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static wfs_commit_ctx_t g_ctx;
static wfs_commit_plan_t g_plan;
static wfs_whatif_t g_w;
static wfs_past_t g_past;

static void setup(void) {
    ww_world(&g_live);
    memcpy(&g_target, &g_live, sizeof g_target);
    memset(&g_rules, 0, sizeof g_rules);
    memset(&g_ctx, 0, sizeof g_ctx);
    g_ctx.rq.world.act = 1;
    g_ctx.rq.msg.uid = 1001;
    g_ctx.rq.msg.gid = 100;
    g_ctx.rules = &g_rules;
    g_ctx.grid = &g_grid;
    g_ctx.work = &g_work;
}

static int plan(void) {
    return commit_plan(&g_live, &g_target, WW_NOW_NS, &g_ctx, &g_plan);
}

static void put_in_tote(wfs_scene_t *sc, uint32_t id, double x) {
    wfs_object_t *o = ww_obj(sc, id);
    o->parent_id = W_TOTE;
    o->pose = ww_pose(x, -0.30, 0.22);
}

static void test_nothing_to_do(void) {
    setup();
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_wanted, 0);
    CHECK_EQ_INT(g_plan.n_steps, 0);
    CHECK_EQ_INT(g_plan.err_step, -1);
    CHECK_EQ_INT(g_plan.n_missing + g_plan.n_no_place, 0);
    /* where an object rests inside its parent is not a difference */
    ww_obj(&g_target, W_GEAR)->pose.p[0] += 0.05;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 0);
    char text[256];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK_STR_EQ(text, "commit: nothing to do\nwould succeed\n");
}

static void test_one_move(void) {
    setup();
    memcpy(&g_pristine, &g_live, sizeof g_pristine);
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_wanted, 1);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK_EQ_INT(g_plan.err, 0);
    const wfs_commit_step_t *s = &g_plan.step[0];
    CHECK_EQ_INT(s->kind, COMMIT_MOVE);
    CHECK_EQ_INT(s->object_id, W_GEAR);
    CHECK_EQ_INT(s->dst_id, W_TOTE);
    CHECK_STR_EQ(s->src, "shelf/gear");
    CHECK_STR_EQ(s->dst, "orders/1042");
    CHECK_EQ_INT(s->n_samples, 0);                      /* no planner in this context */
    CHECK(s->placement.p[2] > 0.20 && s->placement.p[2] < 0.30);   /* inside the tote */
    CHECK(s->speed_frac > 0.0 && s->speed_frac <= 1.0);
    CHECK(memcmp(&g_live, &g_pristine, sizeof g_live) == 0);       /* nothing is written */

    char text[512];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK_STR_EQ(text, "commit: 1 move\n1. mv shelf/gear orders/1042\nwould succeed\n");
}

static void test_rename_and_move_with_name(void) {
    setup();
    strcpy(ww_obj(&g_target, W_NUT)->name, "stud");
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK_EQ_INT(g_plan.step[0].kind, COMMIT_RENAME);
    CHECK_STR_EQ(g_plan.step[0].src, "shelf/nut");
    CHECK_STR_EQ(g_plan.step[0].dst, "shelf/stud");

    ww_obj(&g_target, W_BOLT)->parent_id = W_BIN;           /* move and relabel in one call */
    strcpy(ww_obj(&g_target, W_BOLT)->name, "screw");
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 2);
    CHECK_EQ_INT(g_plan.step[0].kind, COMMIT_RENAME);       /* the order of the object table */
    CHECK_EQ_INT(g_plan.step[1].kind, COMMIT_MOVE);
    CHECK_EQ_INT(g_plan.step[1].object_id, W_BOLT);
    CHECK_STR_EQ(g_plan.step[1].dst, "bin/screw");
    CHECK_STR_EQ(g_plan.step[1].name, "screw");

    char text[512];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK_STR_EQ(text, "commit: 2 moves\n1. mv shelf/nut shelf/stud\n"
                       "2. mv bench/bolt bin/screw\nwould succeed\n");
}

/* The tote holds 2 kg. The nut (1 kg) is in it; the gear (1.5 kg) wants in and the nut wants out.
 * The gear comes first in the object table and is refused first; it goes once the nut has left. */
static void test_order_follows_what_frees_space(void) {
    setup();
    ww_obj(&g_live, W_GEAR)->mass_kg = 1.5;
    ww_obj(&g_live, W_NUT)->mass_kg = 1.0;
    put_in_tote(&g_live, W_NUT, 0.20);
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    ww_obj(&g_target, W_NUT)->parent_id = W_BIN;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 2);
    CHECK_EQ_INT(g_plan.step[0].object_id, W_NUT);
    CHECK_STR_EQ(g_plan.step[0].src, "orders/1042/nut");
    CHECK_STR_EQ(g_plan.step[0].dst, "bin");
    CHECK_EQ_INT(g_plan.step[1].object_id, W_GEAR);
    CHECK_STR_EQ(g_plan.step[1].dst, "orders/1042");
}

static void test_stuck_plan_stops_at_the_refused_step(void) {
    setup();
    ww_obj(&g_live, W_GEAR)->mass_kg = 1.5;
    ww_obj(&g_live, W_NUT)->mass_kg = 1.0;
    put_in_tote(&g_live, W_NUT, 0.20);
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;          /* the nut stays: over the load limit */
    ww_obj(&g_target, W_BOLT)->parent_id = W_BIN;
    CHECK_EQ_INT(plan(), ENOSPC);
    CHECK_EQ_INT(g_plan.err, ENOSPC);
    CHECK_EQ_INT(g_plan.n_wanted, 2);
    CHECK_EQ_INT(g_plan.n_steps, 2);                        /* the bolt went, then the stop */
    CHECK_EQ_INT(g_plan.err_step, 1);
    CHECK_EQ_INT(g_plan.step[0].object_id, W_BOLT);
    CHECK_EQ_INT(g_plan.step[1].object_id, W_GEAR);
    CHECK_STR_EQ(g_plan.check, "load");
    CHECK(strlen(g_plan.why) > 0);

    char text[1024];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK(strstr(text, "2. mv shelf/gear orders/1042\n") != NULL);
    CHECK(strstr(text, "would be refused: No space left on device\n") != NULL);
    CHECK(strstr(text, g_plan.why) != NULL);
    CHECK(strstr(text, "would succeed") == NULL);
    CHECK(strstr(text, "\n\n") == NULL);                    /* the why sentence brings its newline */
    CHECK(text[strlen(text) - 1] == '\n');
}

static void test_first_refusal_alone(void) {
    setup();
    ww_obj(&g_live, W_GEAR)->mass_kg = 6.0;                 /* over the arm's payload */
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    CHECK_EQ_INT(plan(), EFBIG);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK_EQ_INT(g_plan.err_step, 0);
    CHECK_STR_EQ(g_plan.check, "payload");
}

static void test_missing_and_no_place(void) {
    setup();
    ww_box(&g_target, 99, W_SHELF, "ghost", 0.03, 0.03, 0.03, 0.30, 0.20, 0.415, 0.1);
    ww_obj(&g_target, W_NUT)->parent_id = 4242;             /* its place is gone */
    ww_box(&g_live, 77, W_SHELF, "extra", 0.03, 0.03, 0.03, 0.30, 0.25, 0.415, 0.1);
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_missing, 1);
    CHECK_EQ_INT(g_plan.n_no_place, 1);
    CHECK_EQ_INT(g_plan.n_steps, 0);                        /* what the target lacks is left be */
    char text[512];
    CHECK(commit_format(&g_plan, "restore", text, sizeof text) > 0);
    CHECK(strstr(text, "skipped   1 object no longer in the world\n") != NULL);
    CHECK(strstr(text, "skipped   1 object whose place is gone\n") != NULL);
    CHECK(strstr(text, "restore: nothing to do\n") == text);
}

static void test_name_rules(void) {
    setup();
    strcpy(ww_obj(&g_target, W_GEAR)->name, "nut");         /* taken by a sibling (FS-53) */
    CHECK_EQ_INT(plan(), EEXIST);
    CHECK_EQ_INT(g_plan.err_step, 0);
    CHECK(strstr(g_plan.why, "nut") != NULL);
    CHECK(g_plan.why[strlen(g_plan.why) - 1] == '\n');      /* every sentence ends in one newline */

    strcpy(ww_obj(&g_target, W_GEAR)->name, ".hidden");     /* FS-10 */
    CHECK_EQ_INT(plan(), EINVAL);
    CHECK(g_plan.why[strlen(g_plan.why) - 1] == '\n');

    setup();                                                /* moving a gear into a tote that has one */
    strcpy(ww_obj(&g_live, W_NUT)->name, "gear");
    ww_obj(&g_live, W_NUT)->parent_id = W_TOTE;
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    CHECK_EQ_INT(plan(), EEXIST);
}

static void test_the_world_flags_apply(void) {
    setup();
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    g_ctx.rq.world.act = 0;                                 /* observe mode: a real mv is refused */
    CHECK_EQ_INT(plan(), EROFS);
    CHECK_STR_EQ(g_plan.check, "mode");
    g_ctx.rq.world.act = 1;
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS + 60 * WW_SEC, &g_ctx, &g_plan), ESTALE);
    CHECK_STR_EQ(g_plan.check, "freshness");
}

static void test_plan_from_a_whatif_overlay(void) {
    setup();
    whatif_init(&g_w, 1001);
    referee_request_t rq;
    referee_verdict_t v;
    memset(&rq, 0, sizeof rq);
    rq.msg.object_id = W_GEAR;
    rq.msg.dst_id = W_TOTE;
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_live, WW_NOW_NS, &rq, &g_rules, &g_grid, NULL, &g_view,
                                   &v), 0);
    rq.msg.object_id = W_NUT;
    rq.msg.dst_id = W_BIN;
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_live, WW_NOW_NS, &rq, &g_rules, &g_grid, "stud",
                                   &g_view, &v), 0);
    memcpy(&g_pristine, &g_live, sizeof g_pristine);
    CHECK_EQ_INT(whatif_view(&g_w, &g_live, &g_target), 0);
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 2);
    CHECK_STR_EQ(g_plan.step[0].dst, "orders/1042");
    CHECK_STR_EQ(g_plan.step[1].dst, "bin/stud");
    /* the same referee, the same scene order: the rest pose it chose in the overlay is the one the
     * commit would use for the first move */
    const wfs_whatif_edit_t *e = whatif_edit_of(&g_w, W_GEAR);
    CHECK(e != NULL);
    if (e != NULL) {
        CHECK_NEAR(g_plan.step[0].placement.p[0], e->pose.p[0], 1e-9);
        CHECK_NEAR(g_plan.step[0].placement.p[1], e->pose.p[1], 1e-9);
    }
    CHECK(memcmp(&g_live, &g_pristine, sizeof g_live) == 0);

    /* once the live scene has caught up, nothing is left to do and the overlay can be pruned */
    memcpy(&g_live, &g_target, sizeof g_live);
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 0);
    CHECK_EQ_INT(whatif_prune(&g_w, &g_live), 2);
    CHECK_EQ_INT(whatif_count(&g_w), 0);
}

static void test_restore_from_a_snapshot(void) {
    setup();
    past_init(&g_past);
    CHECK_EQ_INT(past_record(&g_past, &g_live, 1000), PAST_STORED);
    /* later the gear goes to the bin and the nut is relabelled */
    ww_obj(&g_live, W_GEAR)->parent_id = W_BIN;
    ww_obj(&g_live, W_GEAR)->pose = ww_pose(0.60, -0.40, 0.33);
    strcpy(ww_obj(&g_live, W_NUT)->name, "stud");
    const wfs_past_snap_t *snap = past_find(&g_past, 1000);
    CHECK(snap != NULL);
    if (snap == NULL) {
        return;
    }
    memcpy(&g_pristine, &g_live, sizeof g_pristine);
    CHECK_EQ_INT(commit_plan(&g_live, &snap->scene, WW_NOW_NS, &g_ctx, &g_plan), 0);
    CHECK_EQ_INT(g_plan.n_steps, 2);
    CHECK_STR_EQ(g_plan.step[0].src, "bin/gear");
    CHECK_STR_EQ(g_plan.step[0].dst, "shelf");
    CHECK_STR_EQ(g_plan.step[1].src, "shelf/stud");
    CHECK_STR_EQ(g_plan.step[1].dst, "shelf/nut");
    CHECK(memcmp(&g_live, &g_pristine, sizeof g_live) == 0);
    char text[512];
    CHECK(commit_format(&g_plan, "restore 20261214-102231", text, sizeof text) > 0);
    CHECK(strstr(text, "restore 20261214-102231: 2 moves\n") == text);
    CHECK(strstr(text, "1. mv bin/gear shelf\n2. mv shelf/stud shelf/nut\n") != NULL);
}

static void test_a_plan_can_be_reused_and_bad_arguments(void) {
    setup();
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(plan(), 0);                                /* same result, no stale state */
    CHECK_EQ_INT(g_plan.n_steps, 1);
    ww_obj(&g_target, W_GEAR)->parent_id = W_SHELF;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 0);

    CHECK_EQ_INT(commit_plan(NULL, &g_target, WW_NOW_NS, &g_ctx, &g_plan), EINVAL);
    CHECK_EQ_INT(g_plan.err, EINVAL);
    CHECK_EQ_INT(commit_plan(&g_live, NULL, WW_NOW_NS, &g_ctx, &g_plan), EINVAL);
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS, NULL, &g_plan), EINVAL);
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS, &g_ctx, NULL), EINVAL);
    wfs_commit_ctx_t bad = g_ctx;
    bad.work = NULL;
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS, &bad, &g_plan), EINVAL);
    bad = g_ctx;
    wfs_seg_scratch_t *unused_seg = (wfs_seg_scratch_t *)&g_work;     /* never used: refused before */
    bad.seg = unused_seg;                                         /* a planner without samples or a clock */
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS, &bad, &g_plan), EINVAL);
}

static void test_format_limits(void) {
    setup();
    ww_obj(&g_target, W_GEAR)->parent_id = W_TOTE;
    CHECK_EQ_INT(plan(), 0);
    char text[512];
    int n = commit_format(&g_plan, "commit", text, sizeof text);
    CHECK(n > 0);
    CHECK_EQ_INT((int)strlen(text), n);
    char small[16];
    CHECK_EQ_INT(commit_format(&g_plan, "commit", small, sizeof small), -1);
    char fit[64];
    CHECK_EQ_INT(commit_format(&g_plan, "commit", fit, (size_t)n + 1), n);       /* exactly fits */
    CHECK_EQ_INT(commit_format(&g_plan, "commit", fit, (size_t)n), -1);          /* one short */
    CHECK_EQ_INT(commit_format(NULL, "commit", text, sizeof text), -1);
    CHECK_EQ_INT(commit_format(&g_plan, NULL, text, sizeof text), -1);
    CHECK_EQ_INT(commit_format(&g_plan, "commit", NULL, 10), -1);
    CHECK_EQ_INT(commit_format(&g_plan, "commit", text, 0), -1);
}

int main(void) {
    test_nothing_to_do();
    test_one_move();
    test_rename_and_move_with_name();
    test_order_follows_what_frees_space();
    test_stuck_plan_stops_at_the_refused_step();
    test_first_refusal_alone();
    test_missing_and_no_place();
    test_name_rules();
    test_the_world_flags_apply();
    test_plan_from_a_whatif_overlay();
    test_restore_from_a_snapshot();
    test_a_plan_can_be_reused_and_bad_arguments();
    test_format_limits();
    return UT_DONE();
}
