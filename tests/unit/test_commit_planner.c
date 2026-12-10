// SOURCES: qnx/whatif/whatif.c qnx/whatif/commit.c qnx/whatif/commit_plan.c qnx/referee/why.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/whatif/commit_text.c qnx/eyes/sanitize.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/segments.c
// SOURCES: qnx/plan/grasp.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* The commit plan with the arm planner behind the referee (P1-2): a gear from a shelf into a tote
 * in a scene the arm can work in (the one of test_segments_move.c, as a scene block), so the
 * plan carries a real trajectory length and a duration; a column that forces the RRT around it;
 * a tote out of the arm's reach (ERANGE, "reach") and a wall with no way past (EHOSTUNREACH,
 * "path"); and the obstacle boxes the planner is given, one by one. The clock is a counter, so a
 * run is the same on every machine. */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/whatif/commit.h"

enum { P_SHELF = 1, P_TOTE, P_BENCH, P_ZONE };
enum { O_GEAR = 7, O_COLUMN = 8, O_WALL = 9, O_LOST = 10 };

static wfs_scene_t g_live, g_target, g_work;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static wfs_commit_ctx_t g_ctx;
static wfs_commit_plan_t g_plan;
static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_samples[WFS_TRAJ_MAX_SAMPLES];
static double g_clock;

static double tick_ms(void *ctx) {              /* 0.05 ms per read: the budget is 6000 reads */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

static wfs_object_t *add_object(wfs_scene_t *sc, uint32_t id, uint32_t parent, const char *name,
                                uint32_t shape, double s0, double s1, double s2, double x,
                                double y, double z) {
    wfs_object_t *o = ww_box(sc, id, parent, name, s0, s1, s2, x, y, z, 0.2);
    o->shape = shape;
    return o;
}

/* Bench frame, the arm at the origin. The shelf top is at z 0.12 with the gear (cylinder r 0.03,
 * h 0.06) on it at (0.42, -0.28); the tote's rim is at 0.10 and its floor at 0.02, centred at
 * (0.42, 0.28); the bench is the plane z = 0. */
static void setup(double tote_x) {
    memset(&g_live, 0, sizeof g_live);
    g_live.version = WFS_SCENE_VERSION;
    g_live.t_frame_ns = WW_NOW_NS - WW_SEC / 10;
    ww_place(&g_live, P_SHELF, 0, "shelf", 0.42, -0.28, 0.12, 0.24, 0.28);
    wfs_place_t *t = ww_place(&g_live, P_TOTE, 0, "tote", tote_x, 0.28, 0.10, 0.33, 0.33);
    t->is_container = 1;
    t->opening[0] = t->opening[1] = 0.31;
    t->opening[2] = 0.08;
    t->load_limit_kg = 2.0;
    ww_place(&g_live, P_BENCH, 0, "bench", 0.40, 0.0, 0.0, 1.0, 1.0);
    add_object(&g_live, O_GEAR, P_SHELF, "gear", SHAPE_CYLINDER, 0.03, 0.03, 0.06, 0.42, -0.28,
               0.15);
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, O_GEAR)->parent_id = P_TOTE;

    memset(&g_rules, 0, sizeof g_rules);
    memset(&g_ctx, 0, sizeof g_ctx);
    g_ctx.rq.world.act = 1;
    g_ctx.rules = &g_rules;
    g_ctx.grid = &g_grid;
    g_ctx.work = &g_work;
    g_ctx.seg = &g_scratch;
    g_ctx.samples = g_samples;
    g_ctx.sample_cap = WFS_TRAJ_MAX_SAMPLES;
    g_ctx.now_ms = tick_ms;
    g_ctx.clock_ctx = &g_clock;
    g_clock = 0.0;
}

static int plan(void) {
    return commit_plan(&g_live, &g_target, WW_NOW_NS, &g_ctx, &g_plan);
}

static void test_a_move_the_arm_can_make(void) {
    setup(0.42);
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK_STR_EQ(g_plan.step[0].src, "shelf/gear");
    CHECK_STR_EQ(g_plan.step[0].dst, "tote");
    CHECK(g_plan.step[0].n_samples > 1000);               /* at 1 kHz: more than a second */
    CHECK(g_plan.duration_s > 1.0 && g_plan.duration_s < 20.0);
    CHECK_NEAR(g_plan.duration_s, (g_plan.step[0].n_samples - 1) * 1e-3, 1e-9);
    char text[512];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK(strstr(text, "commit: 1 move\n1. mv shelf/gear tote\nwould succeed\nduration  about ") ==
          text);
    CHECK(text[strlen(text) - 1] == '\n');
    /* the same request gives the same plan: the planner is seeded from the request */
    wfs_commit_plan_t again;
    g_clock = 0.0;
    CHECK_EQ_INT(commit_plan(&g_live, &g_target, WW_NOW_NS, &g_ctx, &again), 0);
    CHECK_EQ_INT(again.step[0].n_samples, g_plan.step[0].n_samples);
}

static void test_a_column_in_the_way(void) {
    setup(0.42);
    add_object(&g_live, O_COLUMN, P_BENCH, "column", SHAPE_BOX, 0.08, 0.08, 0.60, 0.50, 0.0, 0.30);
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, O_GEAR)->parent_id = P_TOTE;
    CHECK_EQ_INT(plan(), 0);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK(g_plan.step[0].n_samples > 1000);
}

static void test_out_of_reach(void) {
    setup(1.40);                                          /* a tote far beyond the arm */
    CHECK_EQ_INT(plan(), ERANGE);
    CHECK_EQ_INT(g_plan.err_step, 0);
    CHECK_EQ_INT(g_plan.n_steps, 1);
    CHECK_STR_EQ(g_plan.check, "reach");
    CHECK(strlen(g_plan.why) > 0);
    CHECK(strstr(g_plan.why, "tote") != NULL);
    CHECK(g_plan.duration_s == 0.0);
    char text[1024];
    CHECK(commit_format(&g_plan, "commit", text, sizeof text) > 0);
    CHECK(strstr(text, "would be refused: Numerical result out of range\n") != NULL);
    CHECK(strstr(text, "\n\n") == NULL);
}

static void test_no_way_past(void) {
    setup(0.42);
    /* a wall across the bench between the arm and everything it must reach */
    add_object(&g_live, O_WALL, P_BENCH, "wall", SHAPE_BOX, 0.02, 2.0, 1.5, 0.25, 0.0, 0.75);
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, O_GEAR)->parent_id = P_TOTE;
    CHECK_EQ_INT(plan(), EHOSTUNREACH);
    CHECK_STR_EQ(g_plan.check, "path");
    CHECK(strlen(g_plan.why) > 0);
    CHECK(strstr(g_plan.why, "shelf/gear") != NULL);
    CHECK_EQ_INT(g_plan.step[0].n_samples, 0);
}

static void test_the_referee_still_goes_first(void) {
    setup(0.42);
    ww_obj(&g_live, O_GEAR)->mass_kg = 6.0;               /* over the payload: refused before any planning */
    memcpy(&g_target, &g_live, sizeof g_target);
    ww_obj(&g_target, O_GEAR)->parent_id = P_TOTE;
    g_clock = 0.0;
    CHECK_EQ_INT(plan(), EFBIG);
    CHECK_STR_EQ(g_plan.check, "payload");
    CHECK(g_clock == 0.0);                                /* the RRT's clock was never read */
}

/* ---- The obstacle boxes --------------------------------------------------------------------- */

static void test_obstacle_boxes(void) {
    setup(0.42);
    wfs_obb_t box[WFS_SEG_MAX_OBSTACLES];
    int pick = 99, place = 99;
    /* shelf block, five tote boxes; the bench is the plane z = 0 and the gear is the mover */
    int n = commit_obstacles(&g_live, O_GEAR, P_SHELF, P_TOTE, box, WFS_SEG_MAX_OBSTACLES, &pick,
                             &place);
    CHECK_EQ_INT(n, 6);
    CHECK_EQ_INT(pick, 0);
    CHECK_EQ_INT(place, 1);                               /* the tote's floor, not a wall */
    /* the shelf: a block from the bench up to its top */
    CHECK_NEAR(box[0].pose.p[2], 0.06, 1e-12);
    CHECK_NEAR(box[0].half[2], 0.06, 1e-12);
    CHECK_NEAR(box[0].half[0], 0.12, 1e-12);
    CHECK_NEAR(box[0].half[1], 0.14, 1e-12);
    /* the tote's floor: top at the rim less the opening depth, WFS_COMMIT_FLOOR_M thick */
    CHECK_NEAR(box[1].pose.p[2] + box[1].half[2], 0.02, 1e-12);
    CHECK_NEAR(box[1].half[2], WFS_COMMIT_FLOOR_M * 0.5, 1e-12);
    /* four walls between the floor and the rim */
    for (int i = 2; i <= 5; i++) {
        CHECK_NEAR(box[i].pose.p[2] - box[i].half[2], 0.02, 1e-12);
        CHECK_NEAR(box[i].pose.p[2] + box[i].half[2], 0.10, 1e-12);
    }
    CHECK_NEAR(box[2].pose.p[0], 0.42 + 0.165 - WFS_COMMIT_WALL_M * 0.5, 1e-12);
    CHECK_NEAR(box[3].pose.p[0], 0.42 - 0.165 + WFS_COMMIT_WALL_M * 0.5, 1e-12);
    CHECK_NEAR(box[4].pose.p[1], 0.28 + 0.165 - WFS_COMMIT_WALL_M * 0.5, 1e-12);
    CHECK_NEAR(box[5].pose.p[1], 0.28 - 0.165 + WFS_COMMIT_WALL_M * 0.5, 1e-12);

    /* the gear as an obstacle when something else moves: a box around the cylinder */
    n = commit_obstacles(&g_live, 12345, P_SHELF, P_TOTE, box, WFS_SEG_MAX_OBSTACLES, &pick,
                         &place);
    CHECK_EQ_INT(n, 7);
    CHECK_NEAR(box[6].half[0], 0.03, 1e-12);
    CHECK_NEAR(box[6].half[1], 0.03, 1e-12);
    CHECK_NEAR(box[6].half[2], 0.03, 1e-12);
    CHECK_NEAR(box[6].pose.p[2], 0.15, 1e-12);
}

static void test_obstacle_edge_cases(void) {
    setup(0.42);
    wfs_obb_t box[WFS_SEG_MAX_OBSTACLES];
    int pick, place;
    ww_place(&g_live, P_ZONE, 0, "zone", 0.30, 0.0, 0.0, 0.20, 0.12)->is_zone = 1;
    add_object(&g_live, O_LOST, P_SHELF, "lost", SHAPE_BOX, 0.05, 0.05, 0.05, 0.40, -0.20, 0.15)
        ->state = ST_LOST;
    add_object(&g_live, O_COLUMN, O_GEAR, "ball", SHAPE_SPHERE, 0.02, 0.02, 0.02, 0.42, -0.28,
               0.20);
    int n = commit_obstacles(&g_live, O_GEAR, P_SHELF, O_COLUMN, box, WFS_SEG_MAX_OBSTACLES,
                             &pick, &place);
    CHECK_EQ_INT(n, 7);                                   /* a zone has no matter, a lost object is gone */
    CHECK_EQ_INT(pick, 0);
    CHECK_EQ_INT(place, 6);                               /* an object can be the support */
    CHECK_NEAR(box[6].half[0], 0.02, 1e-12);
    CHECK_NEAR(box[6].half[2], 0.02, 1e-12);

    /* nothing supports it: parent 0 */
    n = commit_obstacles(&g_live, O_GEAR, 0, 0, box, WFS_SEG_MAX_OBSTACLES, &pick, &place);
    CHECK_EQ_INT(pick, -1);
    CHECK_EQ_INT(place, -1);

    /* too many boxes for the caller's array */
    CHECK_EQ_INT(commit_obstacles(&g_live, O_GEAR, P_SHELF, P_TOTE, box, 6, &pick, &place), -1);
    CHECK_EQ_INT(commit_obstacles(&g_live, O_GEAR, P_SHELF, P_TOTE, box, 7, &pick, &place), 7);
    CHECK_EQ_INT(commit_obstacles(NULL, 0, 0, 0, box, 8, &pick, &place), -1);
    CHECK_EQ_INT(commit_obstacles(&g_live, 0, 0, 0, NULL, 8, &pick, &place), -1);
    CHECK_EQ_INT(commit_obstacles(&g_live, 0, 0, 0, box, 8, NULL, &place), -1);

    /* a turned place turns its boxes; the shelf's block keeps its centre */
    g_live.places[0].pose.q[0] = sqrt(0.5);
    g_live.places[0].pose.q[3] = sqrt(0.5);
    n = commit_obstacles(&g_live, O_GEAR, P_SHELF, P_TOTE, box, WFS_SEG_MAX_OBSTACLES, &pick,
                         &place);
    CHECK(n > 0);
    CHECK_NEAR(box[0].pose.p[0], 0.42, 1e-12);
    CHECK_NEAR(box[0].pose.q[3], sqrt(0.5), 1e-12);
}

int main(void) {
    test_obstacle_boxes();
    test_obstacle_edge_cases();
    test_a_move_the_arm_can_make();
    test_a_column_in_the_way();
    test_out_of_reach();
    test_no_way_past();
    test_the_referee_still_goes_first();
    return UT_DONE();
}
