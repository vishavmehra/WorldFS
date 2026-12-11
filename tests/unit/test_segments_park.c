// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* The rest pose between moves (WFS_ARM_PARK_Q): it is inside the joint limits, the arm is clear
 * of itself and of the warehouse layout there, the tool is where the camera wants it (near
 * (0, -0.30, 0.30), pointing down), and every plan starts and ends on it, at rest. A PARK that
 * something stands in fails the move at the way home, with that stage named. The layout is
 * the walkthrough's (tests/scenes/warehouse.yaml): two shelf levels, three order totes, the
 * inbox and the bin, all in the arm base frame; the same numbers as tests/bench, which leaves
 * the bench slab out too (the arm's base stands on it, the objects' supports lie on it). */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/plan/ik.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/kin.h"
#include "../../qnx/common/arm_limits.gen.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];

static double stub_ms(void *ctx) {              /* 0.05 ms per read, as in the move test */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t     obs[48];
    int           n;
    int           shelf, tote_floor;             /* indices of the pick and place supports */
    wfs_object_t  gear;
    wfs_move_req_t rq;
    double        clock;
} scene_t;

static int add_box(scene_t *sc, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    sc->obs[sc->n] = b;
    return sc->n++;
}

/* A container: a floor 0.01 thick and four 0.01 walls of height h round its (dx x dy) opening.
 * Returns the index of the floor. */
static int add_tote(scene_t *sc, double cx, double cy, double dx, double dy, double h) {
    const double t = 0.01;
    int floor_i = add_box(sc, cx, cy, 0.5 * t, 0.5 * dx, 0.5 * dy, 0.5 * t);
    add_box(sc, cx + 0.5 * dx + 0.5 * t, cy, 0.5 * h, 0.5 * t, 0.5 * dy + t, 0.5 * h);
    add_box(sc, cx - 0.5 * dx - 0.5 * t, cy, 0.5 * h, 0.5 * t, 0.5 * dy + t, 0.5 * h);
    add_box(sc, cx, cy + 0.5 * dy + 0.5 * t, 0.5 * h, 0.5 * dx, 0.5 * t, 0.5 * h);
    add_box(sc, cx, cy - 0.5 * dy - 0.5 * t, 0.5 * h, 0.5 * dx, 0.5 * t, 0.5 * h);
    return floor_i;
}

static void build_warehouse(scene_t *sc) {
    memset(sc, 0, sizeof *sc);
    add_box(sc, 0.61, 0.0, 0.025, 0.06, 0.38, 0.025);                 /* shelf/lower, top 0.05 */
    sc->shelf = add_box(sc, 0.73, 0.0, 0.05, 0.06, 0.38, 0.05);       /* shelf/upper, top 0.10 */
    add_tote(sc, 0.36, 0.36, 0.34, 0.34, 0.12);                       /* orders/1042 */
    sc->tote_floor = add_tote(sc, 0.36, 0.0, 0.34, 0.34, 0.12);       /* orders/1043 */
    add_tote(sc, 0.36, -0.36, 0.34, 0.34, 0.12);                      /* orders/1044 */
    add_tote(sc, 0.0, 0.45, 0.34, 0.34, 0.03);                        /* inbox */
    add_tote(sc, 0.0, -0.45, 0.34, 0.34, 0.12);                       /* bin */

    wfs_object_t *g = &sc->gear;
    g->id = 7;
    g->shape = SHAPE_CYLINDER;
    math3d_set_v3(g->size, 0.03, 0.03, 0.02);              /* the warehouse gear: 60 across, 20 high */
    math3d_set_v3(g->pose.p, 0.73, -0.15, 0.1105);                   /* on shelf/upper */
    g->pose.q[0] = 1.0;

    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = g;
    math3d_set_v3(rq->dest.p, 0.36, 0.0, 0.0205);                     /* the middle of 1043 */
    rq->dest.q[0] = 1.0;
    rq->obstacles = sc->obs;
    rq->n_obstacles = sc->n;
    rq->pick_support = sc->shelf;
    rq->place_support = sc->tote_floor;
    rq->speed_frac = 1.0;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &sc->clock;
    memcpy(rq->q_start, WFS_ARM_PARK_Q, sizeof WFS_ARM_PARK_Q);
}

static void test_park_is_inside_the_joint_limits(void) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        /* a margin, so the safety monitor's limit check has room at the rest pose */
        CHECK(WFS_ARM_PARK_Q[j] > WFS_ARM_Q_MIN[j] + 0.05);
        CHECK(WFS_ARM_PARK_Q[j] < WFS_ARM_Q_MAX[j] - 0.05);
    }
}

static void test_park_is_a_clear_start(void) {
    scene_t sc;
    build_warehouse(&sc);
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(WFS_ARM_PARK_Q, f);
    double self_min = 0.0, obs_min = 0.0;
    CHECK_EQ_INT(collide_check_self(f, &self_min), 0);
    CHECK(self_min > WFS_COLLISION_MARGIN_M);
    CHECK_EQ_INT(collide_check_arm(f, sc.obs, sc.n, &obs_min), 0);
    CHECK(obs_min > WFS_COLLISION_MARGIN_M);
    /* the planner's own test of a pose: the same answer */
    seg_world_t w;
    world_set(&w, &sc.rq, &g_scratch, -1, NULL);
    CHECK_EQ_INT(seg_is_free(WFS_ARM_PARK_Q, &w), 1);
    printf("PARK: self clearance %.4f m, nearest obstacle %.4f m (margin %.3f)\n", self_min,
           obs_min, (double)WFS_COLLISION_MARGIN_M);
}

/* L12 asked for the tool at (0, -0.30, 0.30), pointing down, so the camera sees the bench. */
static void test_park_tool_is_where_the_camera_wants_it(void) {
    wfs_pose_t t;
    kin_compute_tool(WFS_ARM_PARK_Q, &t);
    const double want[3] = {0.0, -0.30, 0.30};
    CHECK(math3d_dist_v3(t.p, want) <= 0.03);
    /* a rotation about the vertical is free: only the tool's z axis has to point down */
    double z[3] = {0, 0, 1}, zt[3];
    math3d_rotate_v3(t.q, z, zt);
    CHECK(zt[2] < -cos(5.0 * PI / 180.0));
}

static void test_plan_starts_and_ends_at_park(void) {
    scene_t sc;
    build_warehouse(&sc);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    if (n <= 0) {
        fprintf(stderr, "plan failed with %d (step %d)\n", n, pl.fail_step);
        return;
    }
    CHECK_EQ_INT(pl.fail_step, -1);
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_out[0].q[j], WFS_ARM_PARK_Q[j], 0.0);
        CHECK_NEAR(g_out[0].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_out[n - 1].q[j], WFS_ARM_PARK_Q[j], 1e-9);
        CHECK_NEAR(g_out[n - 1].qd[j], 0.0, 0.0);
    }
    CHECK(pl.idx_home > pl.idx_released && pl.idx_home < n - 100);
    /* the arm touches nothing on the way: the two supports are left out of the check (the
     * gripper is deliberately next to them), the object stands in the way after the retreat */
    wfs_obb_t others[48];
    int m = 0, bad = 0;
    for (int i = 0; i < sc.n; i++) {
        if (i != sc.rq.pick_support && i != sc.rq.place_support) {
            others[m++] = sc.obs[i];
        }
    }
    wfs_capsule_t held;
    CHECK_EQ_INT(collide_make_held_capsule(&sc.gear, &pl.tool_pick, &held), 0);
    wfs_pose_t inv_pick, in_hand, at_place;
    wfs_obb_t placed;
    math3d_invert_pose(&pl.tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &sc.gear.pose, &in_hand);
    math3d_compose_pose(&pl.tool_place, &in_hand, &at_place);
    seg_object_box(&sc.gear, &at_place, &placed);
    for (int k = 0; k < n; k += 5) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k >= pl.idx_grasped && k < pl.idx_released;
        int cnt = m;
        if (k > pl.idx_home) {
            others[cnt++] = placed;
        }
        bad += collide_check_arm_held(f, carrying ? &held : NULL, others, cnt, NULL) != 0;
    }
    CHECK_EQ_INT(bad, 0);
    printf("PARK to PARK: %d samples (%.2f s), retreat at sample %d\n", n, (n - 1) * 1e-3,
           pl.idx_home);
}

/* A box where the arm would rest: the move fails at the way home, and says so. The arm starts
 * elsewhere (hovering over the gear) so the start is not what fails. */
static void test_blocked_park_fails_at_the_way_home(void) {
    scene_t sc;
    build_warehouse(&sc);
    add_box(&sc, 0.0, -0.30, 0.30, 0.04, 0.04, 0.04);                 /* in the hand at PARK */
    sc.rq.n_obstacles = sc.n;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{0.73, -0.15, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);
    CHECK_EQ_INT(ik_solve_pose(&hover, HOME, sc.rq.q_start, NULL), 0);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK_EQ_INT(n, WFS_SEG_ERR_BLOCKED);
    CHECK_EQ_INT(pl.fail_step, WFS_SEG_STEP_HOME_RRT);
    /* the same request with PARK free plans */
    sc.n--;
    sc.rq.n_obstacles = sc.n;
    n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
}

/* seg_object_box: the box the planner puts at the destination once the object is down. */
static void test_object_boxes(void) {
    wfs_pose_t p = {{0.1, 0.2, 0.3}, {1, 0, 0, 0}};
    wfs_obb_t b;
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.shape = SHAPE_BOX;
    math3d_set_v3(o.size, 0.04, 0.06, 0.05);
    seg_object_box(&o, &p, &b);
    CHECK_NEAR(b.half[0], 0.02, 1e-12);
    CHECK_NEAR(b.half[1], 0.03, 1e-12);
    CHECK_NEAR(b.half[2], 0.025, 1e-12);
    CHECK_NEAR(b.pose.p[2], 0.3, 0.0);
    o.shape = SHAPE_CYLINDER;                          /* size = radius, radius, height */
    math3d_set_v3(o.size, 0.03, 0.03, 0.04);
    seg_object_box(&o, &p, &b);
    CHECK_NEAR(b.half[0], 0.03, 1e-12);
    CHECK_NEAR(b.half[1], 0.03, 1e-12);
    CHECK_NEAR(b.half[2], 0.02, 1e-12);
    o.shape = SHAPE_SPHERE;
    math3d_set_v3(o.size, 0.0375, 0.0375, 0.0375);
    seg_object_box(&o, &p, &b);
    CHECK_NEAR(b.half[0], 0.0375, 1e-12);
    CHECK_NEAR(b.half[2], 0.0375, 1e-12);
}

int main(void) {
    test_park_is_inside_the_joint_limits();
    test_park_is_a_clear_start();
    test_park_tool_is_where_the_camera_wants_it();
    test_plan_starts_and_ends_at_park();
    test_blocked_park_fails_at_the_way_home();
    test_object_boxes();
    return UT_DONE();
}
