// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* One whole move, a gear from a shelf into a tote, in a scene built here: the trajectory
 * exists, holds the limits at every 1 kHz sample, keeps clear of every box, closes and opens the
 * gripper where it should, and puts the gear's centre on its destination within
 * WFS_IK_POS_TOL_M. Then a column between shelf and tote that forces the RRT, a neighbour that
 * rules out the best grasp, and the refusals. The clock is a counter, so the run is the same on
 * every machine. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/arm_model.gen.h"
#include "math3d.h"

#define PI 3.14159265358979323846
#define SLACK 1e-9

static const double park_q[WFS_ARM_NJOINTS] = WFS_SEG_PARK_Q;

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];

static double fake_ms(void *ctx) {              /* 0.05 ms per read: the budget is 6000 reads */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t     obs[16];
    int           n;
    wfs_object_t  gear;
    wfs_move_req_t rq;
    double        clock;
} scene_t;

static void add_box(scene_t *sc, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    sc->obs[sc->n++] = b;
}

/* Bench frame = arm base frame, z up. Shelf top at z = 0.12 with the gear (cylinder r 0.03,
 * h 0.06) on it at (0.42, -0.28). Tote at (0.42, 0.28): floor top at 0.02, walls to 0.10,
 * inner width 0.32. The gear goes in the middle of the tote. The arm starts hovering over the
 * gear. Obstacle 0 is the shelf, obstacle 1 the tote floor. */
static void build_scene(scene_t *sc, int column) {
    memset(sc, 0, sizeof *sc);
    add_box(sc, 0.42, -0.28, 0.06, 0.12, 0.14, 0.06);
    add_box(sc, 0.42, 0.28, 0.01, 0.16, 0.16, 0.01);
    add_box(sc, 0.42 + 0.165, 0.28, 0.06, 0.005, 0.17, 0.04);
    add_box(sc, 0.42 - 0.165, 0.28, 0.06, 0.005, 0.17, 0.04);
    add_box(sc, 0.42, 0.28 + 0.165, 0.06, 0.17, 0.005, 0.04);
    add_box(sc, 0.42, 0.28 - 0.165, 0.06, 0.17, 0.005, 0.04);
    if (column) {
        add_box(sc, 0.50, 0.0, 0.30, 0.04, 0.04, 0.30);
    }
    wfs_object_t *g = &sc->gear;
    g->id = 7;
    g->shape = SHAPE_CYLINDER;
    math3d_set_v3(g->size, 0.03, 0.03, 0.06);
    math3d_set_v3(g->pose.p, 0.42, -0.28, 0.15);
    g->pose.q[0] = 1.0;

    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = g;
    math3d_set_v3(rq->dest.p, 0.42, 0.28, 0.05);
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
    wfs_pose_t hover = {{0.42, -0.28, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);                  /* tool z down */
    ik_solve_pose(&hover, HOME, rq->q_start, NULL);
}

static uint64_t fnv(const wfs_traj_sample_t *s, int n) {
    const unsigned char *p = (const unsigned char *)s;
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < (size_t)n * sizeof *s; i++) {
        h = (h ^ p[i]) * 0x100000001B3ull;
    }
    return h;
}

/* Speed, acceleration and jerk limits and the joint range at every sample: at the referee's
 * factor up to the sample idx_home (the retreat), at normal speed on the way home after it. */
static int limit_violations(int n, double move_frac, int idx_home) {
    int bad = 0;
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    for (int k = 0; k < n; k++) {
        const double frac = k <= idx_home ? move_frac : 1.0;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            const wfs_traj_sample_t *s = &g_out[k];
            if (fabs(s->qd[j]) > frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j] + SLACK) bad++;
            if (fabs(s->qdd[j]) > frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j] + SLACK) bad++;
            if (s->q[j] < WFS_ARM_Q_MIN[j] || s->q[j] > WFS_ARM_Q_MAX[j]) bad++;
            if (k + 1 < n &&
                fabs((g_out[k + 1].qdd[j] - s->qdd[j]) / dt) > WFS_ARM_QDDD_MAX[j] + SLACK) {
                bad++;
            }
        }
    }
    return bad;
}

/* Samples where the arm touches a box (supports left out), and, between the grasp and the
 * release, where the arm with the gear in its hand does. */
static int collisions(const scene_t *sc, const wfs_move_plan_t *pl, int n) {
    wfs_obb_t others[16];
    int m = 0, bad = 0;
    for (int i = 0; i < sc->n; i++) {
        if (i != sc->rq.pick_support && i != sc->rq.place_support) {
            others[m++] = sc->obs[i];
        }
    }
    wfs_capsule_t held;
    CHECK_EQ_INT(collide_make_held_capsule(&sc->gear, &pl->tool_pick, &held), 0);
    /* where the object ends up, and its box: an obstacle once the arm has retreated from it */
    wfs_pose_t inv_pick, in_hand, at_place;
    wfs_obb_t placed;
    math3d_invert_pose(&pl->tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &sc->gear.pose, &in_hand);
    math3d_compose_pose(&pl->tool_place, &in_hand, &at_place);
    seg_object_box(&sc->gear, &at_place, &placed);
    for (int k = 0; k < n; k++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k >= pl->idx_grasped && k < pl->idx_released;
        int cnt = m;
        if (k > pl->idx_home) {
            others[cnt++] = placed;
        }
        if (collide_check_arm_held(f, carrying ? &held : NULL, others, cnt, NULL) != 0) {
            bad++;
        }
    }
    return bad;
}

static void test_gear_shelf_to_tote(void) {
    scene_t sc;
    build_scene(&sc, 0);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    CHECK_EQ_INT(pl.n_samples, n);
    CHECK_EQ_INT(limit_violations(n, 1.0, pl.idx_home), 0);
    CHECK_EQ_INT(collisions(&sc, &pl, n), 0);
    /* starts where the arm is and ends at rest */
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_out[0].q[j], sc.rq.q_start[j], 0.0);
        CHECK_NEAR(g_out[0].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_out[n - 1].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_out[n - 1].qdd[j], 0.0, 0.0);
    }
    /* the gripper: open, then closed by the dwell before idx_grasped, closed while carrying,
     * open again from the dwell before idx_released; the arm stands still in both dwells */
    const int dwell = WFS_TRAJ_GRIP_DWELL_MS * 1000 / WFS_CTRL_PERIOD_US;
    const double close_m = 2 * 0.03 - WFS_SEG_GRIP_SQUEEZE_M;
    CHECK_NEAR(g_out[0].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(g_out[pl.idx_grasped - dwell - 1].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(g_out[pl.idx_grasped - dwell].grip_m, close_m, 1e-12);
    CHECK_NEAR(g_out[pl.idx_grasped].grip_m, close_m, 1e-12);
    CHECK_NEAR(g_out[pl.idx_released - dwell - 1].grip_m, close_m, 1e-12);
    CHECK_NEAR(g_out[pl.idx_released - dwell].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    CHECK_NEAR(g_out[n - 1].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);
    for (int k = pl.idx_grasped - dwell; k <= pl.idx_grasped; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            CHECK_NEAR(g_out[k].q[j], g_out[pl.idx_grasped].q[j], 0.0);
            CHECK_NEAR(g_out[k].qd[j], 0.0, 0.0);
        }
    }
    /* the tool is on the grasp at the grasp and on the placement pose at the release */
    wfs_pose_t t;
    kin_compute_tool(g_out[pl.idx_grasped].q, &t);
    CHECK(math3d_dist_v3(t.p, pl.tool_pick.p) <= WFS_IK_POS_TOL_M);
    CHECK(math3d_angle_quat(t.q, pl.tool_pick.q) <= WFS_IK_ROT_TOL_RAD);
    kin_compute_tool(g_out[pl.idx_released].q, &t);
    CHECK(math3d_dist_v3(t.p, pl.tool_place.p) <= WFS_IK_POS_TOL_M);
    CHECK(math3d_angle_quat(t.q, pl.tool_place.q) <= WFS_IK_ROT_TOL_RAD);
    /* the gear, carried rigidly, then stands on its destination: its pose in the hand is the
     * pose it had at the grasp */
    wfs_pose_t inv_pick, in_hand, gear_now;
    math3d_invert_pose(&pl.tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &sc.gear.pose, &in_hand);
    math3d_compose_pose(&t, &in_hand, &gear_now);
    CHECK(math3d_dist_v3(gear_now.p, sc.rq.dest.p) <= WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    CHECK_NEAR(gear_now.p[2], 0.05, 0.002);
    /* the rise afterwards ends WFS_RETREAT_M above the release, plus the fingertip's distance
     * below the tool point (the retreat waypoint, where the way home starts), and the move then
     * ends at PARK */
    kin_compute_tool(g_out[pl.idx_home].q, &t);
    CHECK_NEAR(t.p[2] - pl.tool_place.p[2], WFS_RETREAT_M + WFS_ARM_FINGERTIP_BELOW_TOOL_M,
               WFS_IK_POS_TOL_M);
    CHECK_NEAR(t.p[0], pl.tool_place.p[0], WFS_IK_POS_TOL_M);
    CHECK_NEAR(t.p[1], pl.tool_place.p[1], WFS_IK_POS_TOL_M);
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_out[n - 1].q[j], park_q[j], 1e-9);
        CHECK_NEAR(g_out[n - 1].qd[j], 0.0, 0.0);
    }
    printf("gear move: %d samples (%.2f s), %d waypoints, carry %d, grasp %d\n", n,
           (n - 1) * 1e-3, pl.n_wp, pl.n_transit_wp, pl.grasp_index);
}

/* The same request gives the same samples; the seed follows the request. */
static void test_deterministic_and_seeded(void) {
    scene_t sc;
    build_scene(&sc, 1);
    int n1 = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
    uint64_t h1 = fnv(g_out, n1);
    build_scene(&sc, 1);
    int n2 = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
    CHECK(n1 > 0);
    CHECK_EQ_INT(n1, n2);
    CHECK(h1 == fnv(g_out, n2));

    /* with the column in the way the RRT really runs, so another request gives another path */
    int differs = 0;
    for (uint32_t id = 2; id < 7; id++) {
        build_scene(&sc, 1);
        sc.rq.req_id = id;
        int n3 = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, NULL);
        CHECK(n3 > 0);
        differs += fnv(g_out, n3) != h1;
    }
    CHECK(differs >= 3);

    CHECK_EQ_INT(segments_seed(5, 7, 9) == segments_seed(5, 7, 9), 1);
    CHECK(segments_seed(5, 7, 9) != segments_seed(6, 7, 9));
    CHECK(segments_seed(5, 7, 9) != segments_seed(5, 8, 9));
    CHECK(segments_seed(5, 7, 9) != segments_seed(5, 7, 10));
    CHECK(segments_seed(1, 2, 3) != segments_seed(3, 2, 1));
    uint32_t seen[1000];
    int dup = 0;
    for (uint32_t i = 0; i < 1000; i++) {
        seen[i] = segments_seed(i, 7, 3);
        for (uint32_t k = 0; k < i; k++) {
            dup += seen[k] == seen[i];
        }
    }
    CHECK_EQ_INT(dup, 0);
}

/* A column between shelf and tote: the plain move runs into it, the planned one goes around
 * and holds every limit. */
static void test_column_forces_the_rrt(void) {
    scene_t plain, col;
    build_scene(&plain, 0);
    wfs_move_plan_t pp, pc;
    int np = segments_plan_move(&plain.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pp);
    CHECK(np > 0);
    /* audit the move planned without the column against a scene that has it */
    scene_t both;
    build_scene(&both, 1);
    both.rq.obj = &both.gear;
    CHECK(collisions(&both, &pp, np) > 0);

    build_scene(&col, 1);
    int nc = segments_plan_move(&col.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pc);
    CHECK(nc > 0);
    CHECK(pc.n_transit_wp > pp.n_transit_wp);
    CHECK_EQ_INT(collisions(&col, &pc, nc), 0);
    CHECK_EQ_INT(limit_violations(nc, 1.0, pc.idx_home), 0);
    printf("column move: %d samples (%.2f s), carry %d waypoints (%d without the column)\n",
           nc, (nc - 1) * 1e-3, pc.n_transit_wp, pp.n_transit_wp);
}

/* The same move at the fragile factor: slower, still inside the limits and the buffer. */
static void test_fragile_speed(void) {
    scene_t sc;
    build_scene(&sc, 0);
    sc.rq.speed_frac = WFS_FRAGILE_SPEED_FRAC;
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    CHECK_EQ_INT(limit_violations(n, WFS_FRAGILE_SPEED_FRAC, pl.idx_home), 0);
    /* the way home is not slowed: somewhere after the retreat a joint goes faster than the
     * fragile limit allows */
    int fast = 0;
    for (int k = pl.idx_home; k < n; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            fast |= fabs(g_out[k].qd[j]) >
                    WFS_FRAGILE_SPEED_FRAC * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j] + SLACK;
        }
    }
    CHECK(fast);
    printf("fragile move: %d samples of %d allowed\n", n, WFS_TRAJ_MAX_SAMPLES);
}

/* A neighbour on the shelf, right where the fingers of the best grasp would go: that grasp
 * is skipped and the next one works. */
static void test_neighbour_rules_out_the_best_grasp(void) {
    scene_t sc;
    build_scene(&sc, 0);
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    CHECK(grasp_list_candidates(&sc.gear, 0.0, g) > 1);
    wfs_pose_t t0;
    kin_compute_tool(sc.rq.q_start, &t0);
    double ey[3] = {0, 1, 0}, y[3];
    math3d_rotate_v3(t0.q, ey, y);
    CHECK(grasp_list_candidates(&sc.gear, atan2(y[1], y[0]), g) > 1);
    /* a 4 cm cube 0.10 m from the gear along the best grasp's closing axis, both sides */
    double c = cos(g[0].yaw_rad), s = sin(g[0].yaw_rad);
    for (int side = -1; side <= 1; side += 2) {
        add_box(&sc, 0.42 + side * 0.10 * c, -0.28 + side * 0.10 * s, 0.15, 0.02, 0.02, 0.03);
    }
    sc.rq.n_obstacles = sc.n;
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 0);
    CHECK(pl.grasp_index > 0);
    CHECK_EQ_INT(limit_violations(n, 1.0, pl.idx_home), 0);
    CHECK_EQ_INT(collisions(&sc, &pl, n), 0);
    printf("neighbours: grasp %d of the ranking used\n", pl.grasp_index);
}

static void test_refusals(void) {
    scene_t sc;
    wfs_move_plan_t pl;
    build_scene(&sc, 0);
    /* destination out of reach */
    math3d_set_v3(sc.rq.dest.p, 1.8, 0.0, 0.05);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_IK);
    /* a lid over the tote: the place approach is inside it */
    build_scene(&sc, 0);
    add_box(&sc, 0.42, 0.28, 0.14, 0.2, 0.2, 0.02);
    sc.rq.n_obstacles = sc.n;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_BLOCKED);
    /* a gear wider than the gripper opens */
    build_scene(&sc, 0);
    sc.gear.size[0] = sc.gear.size[1] = 0.05;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_GRASP);
    /* a buffer too small for the motion */
    build_scene(&sc, 0);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 1000, &pl), WFS_SEG_ERR_TRAJ);
    /* bad requests */
    build_scene(&sc, 0);
    CHECK_EQ_INT(segments_plan_move(NULL, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, NULL, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, NULL, 100, &pl), WFS_SEG_ERR_ARGS);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 0, &pl), WFS_SEG_ERR_ARGS);
    sc.rq.speed_frac = 0.0;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    sc.rq.speed_frac = 1.5;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    build_scene(&sc, 0);
    sc.rq.pick_support = sc.n;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    build_scene(&sc, 0);
    sc.rq.n_obstacles = WFS_SEG_MAX_OBSTACLES + 1;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
    build_scene(&sc, 0);
    sc.rq.now_ms = NULL;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, 100, &pl), WFS_SEG_ERR_ARGS);
}

int main(void) {
    test_gear_shelf_to_tote();
    test_deterministic_and_seeded();
    test_column_forces_the_rrt();
    test_fragile_speed();
    test_neighbour_rules_out_the_best_grasp();
    test_refusals();
    return UT_DONE();
}
