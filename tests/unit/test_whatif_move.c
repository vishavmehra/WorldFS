// SOURCES: qnx/whatif/whatif.c qnx/whatif/whatif_move.c qnx/eyes/sanitize.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* A move inside /whatif (P1-1) goes through the real referee against the viewed scene and then
 * becomes an edit. Checked: the live scene is never written; observe mode and the stop latch do
 * not hold a simulated copy back, but the other checks (freshness, payload, rules, space) do;
 * the second move sees the first; move and relabel in one call (FS-52). */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/whatif/whatif.h"

static wfs_scene_t g_base, g_view, g_pristine, g_after;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;
static wfs_whatif_t g_w;

static void setup(void) {
    ww_world(&g_base);
    memset(&g_rules, 0, sizeof g_rules);
    whatif_init(&g_w, 1001);
}

static int mv(uint32_t obj, uint32_t dst, const char *name, uint32_t flags) {
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.object_id = obj;
    g_rq.msg.dst_id = dst;
    g_rq.msg.flags = flags;
    /* observe mode and a latched stop: neither may refuse a move in the copy */
    g_rq.world.act = 0;
    g_rq.world.stopped = 1;
    return whatif_judge_move(&g_w, &g_base, WW_NOW_NS, &g_rq, &g_rules, &g_grid, name, &g_view,
                             &g_v);
}

static void test_approved_move_is_an_edit(void) {
    setup();
    memcpy(&g_pristine, &g_base, sizeof g_pristine);
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, NULL, 0), 0);
    CHECK_EQ_INT(g_v.err, 0);
    CHECK_EQ_INT(whatif_count(&g_w), 1);
    const wfs_whatif_edit_t *e = whatif_edit_of(&g_w, W_GEAR);
    CHECK(e != NULL);
    if (e != NULL) {
        CHECK_EQ_INT(e->parent_id, W_TOTE);
        CHECK_NEAR(e->pose.p[0], g_v.placement.p[0], 1e-12);   /* the referee's resting pose */
        CHECK_NEAR(e->pose.p[2], g_v.placement.p[2], 1e-12);
    }
    CHECK(memcmp(&g_base, &g_pristine, sizeof g_base) == 0);   /* /world untouched */

    whatif_view(&g_w, &g_base, &g_after);
    CHECK_EQ_INT(ww_obj(&g_after, W_GEAR)->parent_id, W_TOTE);
    /* it rests inside the tote (0.30 x 0.20 at 0.20, -0.30; the place z is the rim, the floor is 0.10 lower) */
    CHECK(fabs(ww_obj(&g_after, W_GEAR)->pose.p[0] - 0.20) < 0.15);
    CHECK(fabs(ww_obj(&g_after, W_GEAR)->pose.p[1] + 0.30) < 0.10);
    CHECK(ww_obj(&g_after, W_GEAR)->pose.p[2] > 0.20 && ww_obj(&g_after, W_GEAR)->pose.p[2] < 0.30);   /* on the floor, below the rim */
}

static void test_second_move_sees_the_first(void) {
    setup();
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, NULL, 0), 0);
    wfs_pose_t first = g_v.placement;
    CHECK_EQ_INT(mv(W_NUT, W_TOTE, NULL, 0), 0);
    wfs_pose_t second = g_v.placement;
    double dx = fabs(first.p[0] - second.p[0]), dy = fabs(first.p[1] - second.p[1]);
    /* gear is 6 cm, nut is 4 cm: half widths 0.03 + 0.02 plus the clearance */
    CHECK(dx >= 0.05 + WFS_CLEARANCE_M - 1e-9 || dy >= 0.05 + WFS_CLEARANCE_M - 1e-9);
    CHECK_EQ_INT(whatif_count(&g_w), 2);
}

static void test_dry_run_adds_no_edit(void) {
    setup();
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, NULL, WFS_REQ_F_DRY_RUN), 0);
    CHECK_EQ_INT(whatif_count(&g_w), 0);
    CHECK(g_v.placement.p[2] > 0.20 && g_v.placement.p[2] < 0.30);   /* it says where it would go */
}

static void test_refusals_add_no_edit(void) {
    setup();
    CHECK_EQ_INT(mv(W_GEAR, 9999, NULL, 0), ENOENT);                  /* no such place */
    CHECK_EQ_INT(mv(777, W_TOTE, NULL, 0), ENOENT);                   /* no such object */
    CHECK_EQ_INT(whatif_count(&g_w), 0);

    ww_obj(&g_base, W_GEAR)->mass_kg = 6.0;                           /* over the arm's payload */
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, NULL, 0), EFBIG);
    CHECK_STR_EQ(g_v.check, "payload");
    CHECK(strlen(g_v.why) > 0);
    CHECK_EQ_INT(whatif_count(&g_w), 0);
    ww_obj(&g_base, W_GEAR)->mass_kg = 0.2;

    /* a stale scene is refused in the copy as it is live: the base line is not trustworthy */
    g_base.t_frame_ns = WW_NOW_NS - 5 * WW_SEC;
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, NULL, 0), ESTALE);
    g_base.t_frame_ns = WW_NOW_NS - WW_SEC / 10;

    /* site rules apply in the copy */
    const char *text = "deny move name=gear on name=bin\n";
    wfs_rules_error_t re;
    CHECK_EQ_INT(rules_parse(text, strlen(text), &g_rules, &re), 0);
    CHECK_EQ_INT(mv(W_GEAR, W_BIN, NULL, 0), EACCES);
    CHECK_EQ_INT(mv(W_NUT, W_BIN, NULL, 0), 0);
    CHECK_EQ_INT(whatif_count(&g_w), 1);
}

static void test_no_space_is_refused(void) {
    setup();
    /* a bin of 5 x 5 cm cannot take a 6 x 6 cm gear */
    wfs_place_t *bin = &g_base.places[4];
    bin->extent[0] = 0.05;
    bin->extent[1] = 0.05;
    CHECK_EQ_INT(mv(W_GEAR, W_BIN, NULL, 0), ENOSPC);
    CHECK_EQ_INT(whatif_count(&g_w), 0);
}

static void test_move_and_relabel(void) {
    setup();
    CHECK_EQ_INT(mv(W_BOLT, W_SHELF, "gear", 0), EEXIST);       /* FS-53: gear is on the shelf */
    CHECK_EQ_INT(g_v.err, EEXIST);
    CHECK_EQ_INT(whatif_count(&g_w), 0);
    CHECK_EQ_INT(mv(W_BOLT, W_SHELF, ".bolt", 0), EINVAL);      /* FS-10 */
    CHECK_EQ_INT(mv(W_BOLT, W_SHELF, "Bolt", 0), EINVAL);       /* FS-6 */
    CHECK_EQ_INT(mv(W_BOLT, W_SHELF, "stud", 0), 0);
    CHECK_EQ_INT(whatif_count(&g_w), 1);
    whatif_view(&g_w, &g_base, &g_after);
    CHECK_STR_EQ(ww_obj(&g_after, W_BOLT)->name, "stud");
    CHECK_EQ_INT(ww_obj(&g_after, W_BOLT)->parent_id, W_SHELF);
    CHECK_STR_EQ(ww_obj(&g_base, W_BOLT)->name, "bolt");
    /* a name the move refuses leaves the old name */
    ww_obj(&g_base, W_GEAR)->mass_kg = 6.0;
    CHECK_EQ_INT(mv(W_GEAR, W_TOTE, "cog", 0), EFBIG);
    CHECK(whatif_edit_of(&g_w, W_GEAR) == NULL);
}

static void test_bad_arguments(void) {
    setup();
    memset(&g_rq, 0, sizeof g_rq);
    CHECK_EQ_INT(whatif_judge_move(NULL, &g_base, WW_NOW_NS, &g_rq, &g_rules, &g_grid, NULL,
                                   &g_view, &g_v), EINVAL);
    CHECK_EQ_INT(whatif_judge_move(&g_w, NULL, WW_NOW_NS, &g_rq, &g_rules, &g_grid, NULL,
                                   &g_view, &g_v), EINVAL);
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_base, WW_NOW_NS, NULL, &g_rules, &g_grid, NULL,
                                   &g_view, &g_v), EINVAL);
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_base, WW_NOW_NS, &g_rq, &g_rules, NULL, NULL,
                                   &g_view, &g_v), EINVAL);
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_base, WW_NOW_NS, &g_rq, &g_rules, &g_grid, NULL,
                                   NULL, &g_v), EINVAL);
    CHECK_EQ_INT(whatif_judge_move(&g_w, &g_base, WW_NOW_NS, &g_rq, &g_rules, &g_grid, NULL,
                                   &g_view, NULL), EINVAL);
}

int main(void) {
    test_approved_move_is_an_edit();
    test_second_move_sees_the_first();
    test_dry_run_adds_no_edit();
    test_refusals_add_no_edit();
    test_no_space_is_refused();
    test_move_and_relabel();
    test_bad_arguments();
    return UT_DONE();
}
