// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* Four things about the planner's search: the place yaw of a rotationally symmetric object is
 * free (segments.h WFS_SEG_PLACE_YAWS), the gripper is commanded WFS_SEG_GRIP_SQUEEZE_M past the
 * object so a missed grasp shows, a pose the first IK answer reaches with the arm folded into
 * itself is reached another way (WFS_SEG_IK_SEEDS), and the RRT runs one request may spend are
 * bounded (WFS_SEG_RRT_RUNS).
 *
 * The scene: a pick pad and a place pad on the bench, each between two walls that are as far
 * apart as the hand is long across, so the hand fits only with its closing axis along the
 * corridor. The pick corridor runs along bench y and the place corridor along bench x, so a
 * tool yaw that fits at the pick does not fit at the place. A cylinder or sphere is turned in
 * the hand and gets through; a box keeps its yaw and is refused. The clock is a counter, so
 * the runs are the same on every machine. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

#define PI 3.14159265358979323846
#define PICK_Y   0.28
#define PLACE_Y (-0.28)
#define PAD_X    0.42

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];

static double fake_ms(void *ctx) {              /* 0.05 ms per read: the budget is 6000 reads */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t      obs[16];
    int            n;
    wfs_object_t   obj;
    wfs_move_req_t rq;
    double         clock;
} scene_t;

static void add_box(scene_t *sc, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    sc->obs[sc->n++] = b;
}

/* Obstacle 0 is the pick pad (top 0.02), 1 the place pad. With walls, 2 and 3 flank the pick
 * pad along x and 4 and 5 the place pad along y: inner faces 0.10 from the pad's centre, 0.10
 * high. The hand is 0.246 long and 0.097 across, and the collision margin is 0.015: it fits
 * between the walls only with its long axis within about 30 degrees of the corridor. */
static void build_scene(scene_t *sc, int shape, double size, int walls) {
    memset(sc, 0, sizeof *sc);
    add_box(sc, PAD_X, PICK_Y, 0.01, 0.12, 0.12, 0.01);
    add_box(sc, PAD_X, PLACE_Y, 0.01, 0.12, 0.12, 0.01);
    if (walls) {
        add_box(sc, PAD_X + 0.11, PICK_Y, 0.05, 0.01, 0.15, 0.05);
        add_box(sc, PAD_X - 0.11, PICK_Y, 0.05, 0.01, 0.15, 0.05);
        add_box(sc, PAD_X, PLACE_Y + 0.11, 0.05, 0.15, 0.01, 0.05);
        add_box(sc, PAD_X, PLACE_Y - 0.11, 0.05, 0.15, 0.01, 0.05);
    }
    wfs_object_t *o = &sc->obj;
    o->id = 7;
    o->shape = (uint32_t)shape;
    math3d_set_v3(o->size, size, size, 0.05);       /* box: size x size x 0.05 */
    if (shape == SHAPE_CYLINDER || shape == SHAPE_SPHERE) {
        math3d_set_v3(o->size, 0.5 * size, 0.5 * size, shape == SHAPE_SPHERE ? 0.5 * size : 0.05);
    }
    double half_h = shape == SHAPE_SPHERE ? o->size[2] : 0.5 * o->size[2];
    math3d_set_v3(o->pose.p, PAD_X, PICK_Y, 0.02 + half_h + 0.0005);
    o->pose.q[0] = 1.0;

    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = o;
    math3d_set_v3(rq->dest.p, PAD_X, PLACE_Y, o->pose.p[2]);
    rq->dest.q[0] = 1.0;
    rq->obstacles = sc->obs;
    rq->n_obstacles = sc->n;
    rq->pick_support = 0;
    rq->place_support = 1;
    rq->speed_frac = 1.0;
    rq->now_ms = fake_ms;
    rq->clock_ctx = &sc->clock;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{PAD_X, PICK_Y, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);                  /* tool z down */
    ik_solve_pose(&hover, HOME, rq->q_start, NULL);
}

/* The bench-frame heading of the tool's closing axis (tool y), in degrees from the bench y axis
 * folded into [0, 90]: 0 is along bench y, 90 along bench x. */
static double closing_axis_from_y_deg(const wfs_pose_t *tool) {
    const double ey[3] = {0, 1, 0};
    double y[3];
    math3d_rotate_v3(tool->q, ey, y);
    double a = fabs(atan2(y[0], y[1])) * 180.0 / PI;       /* 0..180 from +y */
    return a > 90.0 ? 180.0 - a : a;
}

/* Samples (every 5th) where the arm touches a box other than the two pads, with the object in
 * the hand between the grasp and the release. */
static int collisions(const scene_t *sc, const wfs_move_plan_t *pl, int n) {
    wfs_obb_t others[16];
    int m = 0, bad = 0;
    for (int i = 0; i < sc->n; i++) {
        if (i != sc->rq.pick_support && i != sc->rq.place_support) {
            others[m++] = sc->obs[i];
        }
    }
    wfs_capsule_t held;
    CHECK_EQ_INT(collide_make_held_capsule(&sc->obj, &pl->tool_pick, &held), 0);
    /* where the object ends up, and its box: an obstacle once the arm has retreated from it */
    wfs_pose_t inv_pick, in_hand, at_place;
    wfs_obb_t placed;
    math3d_invert_pose(&pl->tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &sc->obj.pose, &in_hand);
    math3d_compose_pose(&pl->tool_place, &in_hand, &at_place);
    seg_object_box(&sc->obj, &at_place, &placed);
    for (int k = 0; k < n; k += 5) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k >= pl->idx_grasped && k < pl->idx_released;
        int cnt = m;
        if (k > pl->idx_home) {
            others[cnt++] = placed;
        }
        bad += collide_check_arm_held(f, carrying ? &held : NULL, others, cnt, NULL) != 0;
    }
    return bad;
}

static uint64_t fnv(const wfs_traj_sample_t *s, int n) {
    const unsigned char *p = (const unsigned char *)s;
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < (size_t)n * sizeof *s; i++) {
        h = (h ^ p[i]) * 0x100000001B3ull;
    }
    return h;
}

/* The tied yaw is what the pick implies; the corridors are chosen so that it cannot work. */
static void test_symmetric_objects_turn_in_the_hand(void) {
    const int shapes[2] = {SHAPE_CYLINDER, SHAPE_SPHERE};
    for (int s = 0; s < 2; s++) {
        scene_t sc;
        build_scene(&sc, shapes[s], 0.05, 1);
        wfs_move_plan_t pl;
        int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
        CHECK(n > 1000);
        if (n <= 0) {
            continue;
        }
        CHECK_EQ_INT(collisions(&sc, &pl, n), 0);
        /* at the pick the closing axis runs along the corridor (bench y), at the place along
         * the other corridor (bench x): the object was turned in the hand */
        CHECK(closing_axis_from_y_deg(&pl.tool_pick) <= 30.0);
        CHECK(closing_axis_from_y_deg(&pl.tool_place) >= 45.0);
        CHECK(pl.place_index != 0);
        CHECK(fabs(pl.place_yaw_rad) >= PI / WFS_SEG_PLACE_YAWS - 1e-12);
        CHECK(fabs(pl.place_yaw_rad) <= 0.5 * PI + 1e-12);
        printf("shape %d: grasp %d, place yaw %d (%.0f deg), closing axis %.0f -> %.0f deg from "
               "y, %d samples\n", shapes[s], pl.grasp_index, pl.place_index,
               pl.place_yaw_rad * 180.0 / PI, closing_axis_from_y_deg(&pl.tool_pick),
               closing_axis_from_y_deg(&pl.tool_place), n);
    }
}

/* The place yaw of place_index k: 0, +step, -step, +2 step, ... , step = pi / WFS_SEG_PLACE_YAWS.
 * With the corridors above, the first yaw that fits is the one that turns the closing axis
 * enough: the plan's yaw is the offset of its index, and no earlier index would have fitted. */
static void test_place_yaw_follows_its_index(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 1);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    int k = pl.place_index;
    double expect = ((k & 1) ? 1.0 : -1.0) * (double)((k + 1) / 2) * PI / WFS_SEG_PLACE_YAWS;
    CHECK_NEAR(pl.place_yaw_rad, k == 0 ? 0.0 : expect, 1e-12);
    CHECK(k < WFS_SEG_PLACE_YAWS);
    /* the tool turned by the place yaw (mod a half turn) between the pick and the place,
     * to the accuracy of the IK */
    double turn = fabs(closing_axis_from_y_deg(&pl.tool_place) -
                       closing_axis_from_y_deg(&pl.tool_pick));
    CHECK(turn >= 30.0);
}

/* Nothing in the way: the first place yaw is used, and the object comes down with the same
 * heading it was lifted with. */
static void test_free_scene_keeps_the_tied_yaw(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 0);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    CHECK_EQ_INT(pl.place_index, 0);
    CHECK_NEAR(pl.place_yaw_rad, 0.0, 0.0);
    CHECK_NEAR(closing_axis_from_y_deg(&pl.tool_place), closing_axis_from_y_deg(&pl.tool_pick),
               1e-6);
    CHECK_EQ_INT(collisions(&sc, &pl, n), 0);
}

/* A box keeps the yaw tie: the same corridors, a 0.05 box, and the place corridor needs the
 * other heading than the pick. Refused, and as a collision, not for some other reason. */
static void test_box_keeps_the_tie(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_BOX, 0.05, 1);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK_EQ_INT(n, WFS_SEG_ERR_BLOCKED);
    /* without the place walls the box goes: it was the walls, not the box or the pads */
    build_scene(&sc, SHAPE_BOX, 0.05, 1);
    sc.rq.n_obstacles = 4;                              /* pads and the two pick walls */
    n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    CHECK_EQ_INT(pl.place_index, 0);
}

/* The search is deterministic, and bounded: a place the hand cannot enter in any yaw is
 * refused, after at most pick yaws x place yaws attempts, with the same code every time. */
static void test_deterministic_and_bounded(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 1);
    int n1 = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
    uint64_t h1 = fnv(g_out, n1);
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 1);
    int n2 = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
    CHECK(n1 > 0);
    CHECK_EQ_INT(n1, n2);
    CHECK(h1 == fnv(g_out, n2));

    /* a pocket 0.20 across all round, its four walls 0.16 high: the hand fits in no yaw. The
     * walls used to be 0.10 high; since the lowering to the place is checked 8 mm from a wall
     * (segments.h, WFS_SEG_PLACE_MARGIN_M) a hand held 12 mm higher (a raised grasp, grasp.h)
     * passes over a wall that low. */
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 1);
    for (int i = 4; i <= 5; i++) {                  /* the two walls along x of the place pad */
        sc.obs[i].pose.p[2] = 0.08;
        sc.obs[i].half[2] = 0.08;
    }
    add_box(&sc, PAD_X + 0.11, PLACE_Y, 0.08, 0.01, 0.15, 0.08);
    add_box(&sc, PAD_X - 0.11, PLACE_Y, 0.08, 0.01, 0.15, 0.08);
    sc.rq.n_obstacles = sc.n;
    for (int i = 0; i < 2; i++) {
        sc.clock = 0.0;
        CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL),
                     WFS_SEG_ERR_BLOCKED);
        /* no RRT ran: every attempt failed on a straight stage or an IK */
        CHECK_NEAR(sc.clock, 0.0, 0.0);
    }
}

/* ---- the squeeze -------------------------------------------------------------------------- */

/* An example tolerance of the opening check "opening below width minus tolerance": test-local,
 * not a project constant. */
#define MISS_TOL_M 0.004

static void grip_case(double width_m, int shape) {
    scene_t sc;
    build_scene(&sc, shape, width_m, 0);
    if (shape == SHAPE_BOX) {
        sc.obj.size[1] = 0.06;                          /* the narrow side is the first axis */
    }
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    if (n <= 0) {
        return;
    }
    const double want = fmax(pl.grip_hold_m - WFS_SEG_GRIP_SQUEEZE_M, WFS_ARM_GRIP_MIN_M);
    CHECK_NEAR(pl.grip_hold_m, width_m, 1e-9);
    CHECK_NEAR(pl.grip_close_m, want, 1e-12);
    CHECK_NEAR(g_out[pl.idx_grasped].grip_m, pl.grip_close_m, 1e-12);
    const int dwell = WFS_TRAJ_GRIP_DWELL_MS * 1000 / WFS_CTRL_PERIOD_US;
    CHECK_NEAR(g_out[pl.idx_released - dwell - 1].grip_m, pl.grip_close_m, 1e-12);
    CHECK_NEAR(g_out[pl.idx_released].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(g_out[0].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(g_out[n - 1].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK(pl.grip_close_m >= WFS_ARM_GRIP_MIN_M);
    /* the opening check: with the object between the fingers they stop at its width and
     * pass; with nothing there they close to the commanded target and fail */
    CHECK(!(pl.grip_hold_m < pl.grip_hold_m - MISS_TOL_M));
    CHECK(pl.grip_close_m < pl.grip_hold_m - MISS_TOL_M);
}

static void test_squeeze(void) {
    CHECK(WFS_SEG_GRIP_SQUEEZE_M >= 0.010 - 1e-12);
    grip_case(0.060, SHAPE_CYLINDER);        /* gear-sized: target 0.050 */
    grip_case(0.025, SHAPE_CYLINDER);        /* vial-sized: target 0.015 */
    grip_case(0.050, SHAPE_SPHERE);
    grip_case(0.050, SHAPE_BOX);             /* 0.05 across the first axis */
    /* a narrow object: the target is held at the gripper's least opening, so the margin to a
     * miss is only what is left, but there still is one */
    scene_t sc;
    build_scene(&sc, SHAPE_CYLINDER, 0.012, 0);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    if (n > 0) {
        CHECK_NEAR(pl.grip_close_m, WFS_ARM_GRIP_MIN_M, 0.0);
        CHECK(pl.grip_hold_m - pl.grip_close_m > 0.0);
    } else {
        CHECK_EQ_INT(n, WFS_SEG_ERR_GRASP);              /* too thin for the grasp rules */
    }
}

/* ---- IK seeds ------------------------------------------------------------------------------ */

/* A gear from the upper shelf into a tote right in front of the arm, at (0.30, 0): the tool
 * goes down to 0.02 over the tote floor, close to the base. The IK answer nearest the arm's
 * starting posture folds it into itself there (self clearance under the margin); a clear one
 * exists, at a different seed. This is the dry run's gear.2 -> orders/1043. Obstacle 0 is the
 * shelf, 1 the tote's floor, then the four walls (0.34 across outside, 0.12 high). */
static void build_near_tote(scene_t *sc) {
    memset(sc, 0, sizeof *sc);
    add_box(sc, 0.62, 0.0, 0.05, 0.05, 0.31, 0.05);
    add_box(sc, 0.30, 0.0, 0.005, 0.17, 0.17, 0.005);
    add_box(sc, 0.30 + 0.165, 0.0, 0.065, 0.005, 0.17, 0.055);
    add_box(sc, 0.30 - 0.165, 0.0, 0.065, 0.005, 0.17, 0.055);
    add_box(sc, 0.30, 0.165, 0.065, 0.16, 0.005, 0.055);
    add_box(sc, 0.30, -0.165, 0.065, 0.16, 0.005, 0.055);
    wfs_object_t *o = &sc->obj;
    o->id = 7;
    o->shape = SHAPE_CYLINDER;
    math3d_set_v3(o->size, 0.03, 0.03, 0.02);
    math3d_set_v3(o->pose.p, 0.62, -0.075, 0.1105);
    o->pose.q[0] = 1.0;
    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = o;
    math3d_set_v3(rq->dest.p, 0.30, 0.0, 0.0205);
    rq->dest.q[0] = 1.0;
    rq->obstacles = sc->obs;
    rq->n_obstacles = sc->n;
    rq->pick_support = 0;
    rq->place_support = 1;
    rq->speed_frac = 1.0;
    rq->now_ms = fake_ms;
    rq->clock_ctx = &sc->clock;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{0.62, -0.075, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);
    ik_solve_pose(&hover, HOME, rq->q_start, NULL);
}

static void test_another_ik_seed_clears_the_arm(void) {
    scene_t sc;
    build_near_tote(&sc);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    if (n > 0) {
        /* the object is the gear: reuse the audit with this scene's obstacles */
        wfs_obb_t others[16];
        int m = 0, bad = 0;
        for (int i = 2; i < sc.n; i++) {
            others[m++] = sc.obs[i];
        }
        wfs_capsule_t held;
        CHECK_EQ_INT(collide_make_held_capsule(&sc.obj, &pl.tool_pick, &held), 0);
        wfs_pose_t inv_pick, in_hand, at_place;
        wfs_obb_t placed;
        math3d_invert_pose(&pl.tool_pick, &inv_pick);
        math3d_compose_pose(&inv_pick, &sc.obj.pose, &in_hand);
        math3d_compose_pose(&pl.tool_place, &in_hand, &at_place);
        seg_object_box(&sc.obj, &at_place, &placed);
        for (int k = 0; k < n; k += 5) {
            wfs_pose_t f[WFS_KIN_NFRAMES];
            kin_compute_frames(g_out[k].q, f);
            int carrying = k >= pl.idx_grasped && k < pl.idx_released;
            int cnt = m;
            if (k > pl.idx_home) {
                others[cnt++] = placed;
            }
            bad += collide_check_arm_held(f, carrying ? &held : NULL, others, cnt, NULL) != 0;
            bad += collide_check_self(f, NULL) != 0;
        }
        CHECK_EQ_INT(bad, 0);
    }
}

/* ---- the RRT bound -------------------------------------------------------------------------- */

typedef struct { double t; int reads; } jump_clock_t;

static double jump_ms(void *ctx) {       /* every read is a second later: each RRT times out */
    jump_clock_t *c = ctx;
    c->reads++;
    c->t += 1000.0;
    return c->t;
}

/* A column between the pads forces the carry through the RRT, and a clock that jumps makes
 * every RRT give up. A request then ends in NO_PATH, after at most WFS_SEG_RRT_RUNS runs of
 * two clock reads (start and budget check), however many grasps and place yaws there are. */
static void test_rrt_runs_are_bounded(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_CYLINDER, 0.05, 0);
    add_box(&sc, 0.50, 0.0, 0.30, 0.04, 0.04, 0.30);
    sc.rq.n_obstacles = sc.n;
    jump_clock_t jc = {0.0, 0};
    sc.rq.now_ms = jump_ms;
    sc.rq.clock_ctx = &jc;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
    CHECK_EQ_INT(n, WFS_SEG_ERR_NO_PATH);
    CHECK(jc.reads >= 2);
    CHECK(jc.reads <= 2 * WFS_SEG_RRT_RUNS);
}

int main(void) {
    test_symmetric_objects_turn_in_the_hand();
    test_place_yaw_follows_its_index();
    test_free_scene_keeps_the_tied_yaw();
    test_box_keeps_the_tie();
    test_deterministic_and_bounded();
    test_squeeze();
    test_another_ik_seed_clears_the_arm();
    test_rrt_runs_are_bounded();
    return UT_DONE();
}
