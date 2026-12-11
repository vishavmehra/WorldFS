// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* The contact stages of a move: the fingertips stay above the surface the object stands on
 * (pick) or goes onto (place) at every 1 kHz sample, a destination that would push the
 * fingertips into the floor is refused, and a flat object is grasped high enough. The scene is
 * the one of test_segments_move.c: a gear on a shelf (top 0.12) and a tote (floor top 0.02). */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];

static double stub_ms(void *ctx) {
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

/* Obstacle 0 is the shelf (top 0.12), 1 the tote floor (top 0.02), 2..5 the tote walls. The
 * object, a box 0.05 x 0.04 x h or a sphere of diameter h, stands on the shelf at
 * (0.42, -0.28) and goes onto the tote floor at (0.42, 0.28). */
static void build_scene(scene_t *sc, uint32_t shape, double h) {
    memset(sc, 0, sizeof *sc);
    add_box(sc, 0.42, -0.28, 0.06, 0.12, 0.14, 0.06);
    add_box(sc, 0.42, 0.28, 0.01, 0.16, 0.16, 0.01);
    add_box(sc, 0.42 + 0.165, 0.28, 0.06, 0.005, 0.17, 0.04);
    add_box(sc, 0.42 - 0.165, 0.28, 0.06, 0.005, 0.17, 0.04);
    add_box(sc, 0.42, 0.28 + 0.165, 0.06, 0.17, 0.005, 0.04);
    add_box(sc, 0.42, 0.28 - 0.165, 0.06, 0.17, 0.005, 0.04);
    wfs_object_t *o = &sc->obj;
    o->id = 7;
    o->shape = shape;
    if (shape == SHAPE_SPHERE) {
        math3d_set_v3(o->size, 0.5 * h, 0.5 * h, 0.5 * h);
    } else {
        math3d_set_v3(o->size, 0.05, 0.04, h);
    }
    math3d_set_v3(o->pose.p, 0.42, -0.28, 0.12 + 0.5 * h);
    o->pose.q[0] = 1.0;

    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = o;
    math3d_set_v3(rq->dest.p, 0.42, 0.28, 0.02 + 0.5 * h);
    rq->dest.q[0] = 1.0;
    rq->obstacles = sc->obs;
    rq->n_obstacles = sc->n;
    rq->pick_support = 0;
    rq->place_support = 1;
    rq->speed_frac = 1.0;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &sc->clock;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{0.42, -0.28, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);
    ik_solve_pose(&hover, HOME, rq->q_start, NULL);
}

static double lowest_finger(int k) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(g_out[k].q, f);
    return collide_lowest_finger_z(f);
}

/* The 60 mm tall gear-sized box, normal speed: every sample in the pick window (start to a
 * third of a second after the grasp) has its fingertips above shelf top + clearance, and
 * every sample from the dwell before the release to the end above floor top + clearance. */
static void test_fingertips_stay_above_the_surface(void) {
    scene_t sc;
    build_scene(&sc, SHAPE_BOX, 0.06);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    const int dwell = WFS_TRAJ_GRIP_DWELL_MS * 1000 / WFS_CTRL_PERIOD_US;
    double low_pick = 1.0e9, low_place = 1.0e9;
    for (int k = 0; k <= pl.idx_grasped + 300 && k < n; k++) {
        low_pick = fmin(low_pick, lowest_finger(k));
    }
    for (int k = pl.idx_released - dwell; k < n; k++) {
        low_place = fmin(low_place, lowest_finger(k));
    }
    CHECK(low_pick >= 0.12 + WFS_GRASP_FINGER_CLEAR_M);
    CHECK(low_place >= 0.02 + WFS_GRASP_FINGER_CLEAR_M);
    printf("fingertips: lowest %.4f m over the shelf (top 0.12), %.4f m over the floor (0.02)\n",
           low_pick, low_place);
}

/* A destination that sinks the fingertips into the floor. A sphere of diameter 0.06 is held by
 * its centre, which is the tool point, 0.009358 m above the lowest fingertip, so the fingertip
 * clearance is z - 0.009358 - 0.02 and it needs WFS_GRASP_FINGER_CLEAR_M. A sphere's held
 * capsule is the sphere itself, so nothing else minds the low destination. At z = 0.0344 the
 * clearance is 0.005, 0.002 above the limit; at 0.0304 it is 0.002 under it. The 2 mm either
 * way is more than the IK tolerance can move the tip (0.0575 m of finger spread times
 * WFS_IK_ROT_TOL_RAD = 0.5 mm). */
static void test_destination_in_the_floor_is_refused(void) {
    scene_t sc;
    wfs_move_plan_t pl;
    build_scene(&sc, SHAPE_SPHERE, 0.06);
    sc.rq.dest.p[2] = 0.0344;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    CHECK(lowest_finger(pl.idx_released) >= 0.02 + WFS_GRASP_FINGER_CLEAR_M);

    build_scene(&sc, SHAPE_SPHERE, 0.06);
    sc.rq.dest.p[2] = 0.0304;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_BLOCKED);
    build_scene(&sc, SHAPE_SPHERE, 0.06);
    sc.rq.dest.p[2] = 0.02;
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_BLOCKED);
}

/* Flat objects. 5 mm and 12 mm tall boxes leave less than WFS_GRASP_MIN_DEPTH_M between the
 * fingers (see test_grasp_flat.c) and are refused; a 20 mm one is held with the tool point
 * 0.0135 m over the shelf, and the whole move keeps its fingertips off both surfaces. */
static void test_flat_objects(void) {
    scene_t sc;
    wfs_move_plan_t pl;
    build_scene(&sc, SHAPE_BOX, 0.005);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_GRASP);
    build_scene(&sc, SHAPE_BOX, 0.012);
    CHECK_EQ_INT(segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl),
                 WFS_SEG_ERR_GRASP);

    build_scene(&sc, SHAPE_BOX, 0.02);
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    CHECK_NEAR(pl.tool_pick.p[2], 0.12 + 0.009358000 + 0.003 + 0.0005 + 0.06994819323 * 0.0087,
               1e-9);
    const int dwell = WFS_TRAJ_GRIP_DWELL_MS * 1000 / WFS_CTRL_PERIOD_US;
    double low_pick = 1.0e9, low_place = 1.0e9;
    for (int k = 0; k <= pl.idx_grasped + 300 && k < n; k++) {
        low_pick = fmin(low_pick, lowest_finger(k));
    }
    for (int k = pl.idx_released - dwell; k < n; k++) {
        low_place = fmin(low_place, lowest_finger(k));
    }
    CHECK(low_pick >= 0.12 + WFS_GRASP_FINGER_CLEAR_M);
    CHECK(low_place >= 0.02 + WFS_GRASP_FINGER_CLEAR_M);
    /* the object, carried rigidly, ends on its destination */
    wfs_pose_t t, inv_pick, in_hand, now;
    kin_compute_tool(g_out[pl.idx_released].q, &t);
    math3d_invert_pose(&pl.tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &sc.obj.pose, &in_hand);
    math3d_compose_pose(&t, &in_hand, &now);
    CHECK(math3d_dist_v3(now.p, sc.rq.dest.p) <= 0.002);
    printf("flat 20 mm object: %d samples, fingertips %.4f over the shelf, %.4f over the floor\n",
           n, low_pick - 0.12, low_place - 0.02);
}

int main(void) {
    test_fingertips_stay_above_the_surface();
    test_destination_in_the_floor_is_refused();
    test_flat_objects();
    return UT_DONE();
}
