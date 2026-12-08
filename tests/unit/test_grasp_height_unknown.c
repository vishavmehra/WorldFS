// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* Objects whose height is unknown (scene version 2, wfs_object_t.height_unknown). The rule:
 *   - size[2] is WFS_OBJ_MAX_M then, a bound and not a measurement; no grasp height is chosen
 *     from it. The one pinch height is the bottom plus WFS_OBJ_MIN_M / 2.
 *   - If the fingertips cannot be that low (the surface under the object is too close, the arm
 *     cannot get there) there is no grasp. The height is not raised to what would fit.
 *   - A destination that stands on such an object is refused (its top is unknown).
 * The flag exists from scene version 2. Before that grasp_height_unknown() is 0 and the
 * flag-dependent checks are compiled out; the refusal of a place onto an unknown top does not
 * depend on the scene version. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/grasp.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

static const double park_q[WFS_ARM_NJOINTS] = WFS_SEG_PARK_Q;

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES];

static double fake_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t     obs[16];
    int           n;
    wfs_object_t  obj;
    wfs_move_req_t rq;
    double        clock;
} scene_t;

static int add_box(scene_t *sc, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    sc->obs[sc->n] = b;
    return sc->n++;
}

#define SHELF_TOP 0.10

/* The demo's upper shelf (top 0.10) and tote 1043 (floor top 0.01, walls to 0.12), in the arm
 * base frame. The object stands on the shelf with its bottom `sink` below the shelf top. */
static void build_scene(scene_t *sc, double height, double sink) {
    memset(sc, 0, sizeof *sc);
    int shelf = add_box(sc, 0.73, 0.0, 0.05, 0.06, 0.38, 0.05);
    int floor_i = add_box(sc, 0.36, 0.0, 0.005, 0.17, 0.17, 0.005);
    add_box(sc, 0.36 + 0.175, 0.0, 0.06, 0.005, 0.18, 0.06);
    add_box(sc, 0.36 - 0.175, 0.0, 0.06, 0.005, 0.18, 0.06);
    add_box(sc, 0.36, 0.175, 0.06, 0.17, 0.005, 0.06);
    add_box(sc, 0.36, -0.175, 0.06, 0.17, 0.005, 0.06);

    wfs_object_t *o = &sc->obj;
    o->id = 9;
    o->shape = SHAPE_CYLINDER;
    math3d_set_v3(o->size, 0.03, 0.03, height);
    math3d_set_v3(o->pose.p, 0.73, -0.15, SHELF_TOP - sink + 0.5 * height);
    o->pose.q[0] = 1.0;

    wfs_move_req_t *rq = &sc->rq;
    rq->req_id = 1;
    rq->dest_id = 3;
    rq->obj = o;
    math3d_set_v3(rq->dest.p, 0.36, 0.0, 0.01 + 0.5 * height + 0.0005);
    rq->dest.q[0] = 1.0;
    rq->obstacles = sc->obs;
    rq->n_obstacles = sc->n;
    rq->pick_support = shelf;
    rq->place_support = floor_i;
    rq->speed_frac = 1.0;
    rq->now_ms = fake_ms;
    rq->clock_ctx = &sc->clock;
    memcpy(rq->q_start, park_q, sizeof park_q);
}

static void test_flag_reads_zero_without_it(void) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    CHECK_EQ_INT(grasp_height_unknown(&o), 0);
    CHECK_EQ_INT(grasp_height_unknown(NULL), 0);
}

/* A destination that stands on an object of unknown height is refused, whatever else is true
 * of the request; nothing is planned and no stage is blamed. */
static void test_a_place_onto_an_unknown_top_is_refused(void) {
    scene_t sc;
    build_scene(&sc, 0.02, 0.0);
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);                                   /* the control: the move plans */
    sc.rq.place_top_unknown = 1;
    n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK_EQ_INT(n, WFS_SEG_ERR_SUPPORT);
    CHECK_EQ_INT(pl.fail_step, -1);
}

#if WFS_SCENE_VERSION >= 2

/* The tool heights of the candidates, all of them, relative to `bottom`. */
static int candidate_heights_ok(const wfs_object_t *o, double support_top, double bottom,
                                double want_above_bottom) {
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    int n = isfinite(support_top) ? grasp_list_candidates_on(o, 0.0, support_top, g)
                                  : grasp_list_candidates(o, 0.0, g);
    int ok = n > 0;
    for (int i = 0; i < n; i++) {
        ok = ok && fabs(g[i].tool.p[2] - (bottom + want_above_bottom)) < 1e-9;
        ok = ok && fabs(g[i].depth_m - 0.5 * WFS_OBJ_MIN_M) < 1e-9;
    }
    return ok;
}

static void test_the_pinch_is_half_the_smallest_object_above_the_bottom(void) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.shape = SHAPE_CYLINDER;
    math3d_set_v3(o.size, 0.03, 0.03, WFS_OBJ_MAX_M);
    const double bottom = 0.10;
    math3d_set_v3(o.pose.p, 0.5, 0.0, bottom + 0.5 * WFS_OBJ_MAX_M);
    o.pose.q[0] = 1.0;
    o.height_unknown = 1;
    CHECK_EQ_INT(grasp_height_unknown(&o), 1);
    /* no surface given: the pinch, and nothing taller */
    CHECK(candidate_heights_ok(&o, -HUGE_VAL, bottom, 0.5 * WFS_OBJ_MIN_M));
    /* a surface well under the bottom (a shelf the object floats above): the same pinch */
    CHECK(candidate_heights_ok(&o, bottom - 0.05, bottom, 0.5 * WFS_OBJ_MIN_M));
    /* the same object with a known height of 0.25 is held near its top, far above the pinch */
    wfs_object_t k = o;
    k.height_unknown = 0;
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    int n = grasp_list_candidates(&k, 0.0, g);
    CHECK(n > 0);
    for (int i = 0; i < n; i++) {
        CHECK(g[i].tool.p[2] > bottom + 0.1);
    }
}

/* The surface is within the fingertips' clearance of the pinch height (the bottom is 4 mm under
 * the surface's top, as measured); no grasp, and not the height a known-height object would
 * get. */
static void test_no_grasp_when_the_pinch_height_does_not_clear_the_surface(void) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    o.shape = SHAPE_CYLINDER;
    math3d_set_v3(o.size, 0.03, 0.03, WFS_OBJ_MAX_M);
    const double top = 0.10;
    math3d_set_v3(o.pose.p, 0.5, 0.0, top - 0.004 + 0.5 * WFS_OBJ_MAX_M);
    o.pose.q[0] = 1.0;
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    o.height_unknown = 0;
    CHECK(grasp_list_candidates_on(&o, 0.0, top, g) > 0);   /* known height: raised, so it fits */
    o.height_unknown = 1;
    CHECK_EQ_INT(grasp_list_candidates_on(&o, 0.0, top, g), 0);
}

static void test_a_move_never_grasps_from_the_bound(void) {
    scene_t sc;
    /* standing on the shelf: the pinch clears it (by 1.6 um with the placeholder clearance, so
     * a different clearance may change this). The pick half is then planned from the pinch.
     * The place half does not plan today: the object is planned as a box as tall as its bound,
     * and the retreat of WFS_RETREAT_M ends inside it, so the way home is BLOCKED; a retreat
     * above the bound needs several straight stages (a single one of 0.32 m swings the arm).
     * The check below holds for both outcomes. */
    build_scene(&sc, WFS_OBJ_MAX_M, 0.0);
    sc.obj.height_unknown = 1;
    wfs_move_plan_t pl;
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    printf("unknown height, standing on the shelf: %s (%d, stage %d)\n",
           n > 0 ? "planned" : "no plan", n, pl.fail_step);
    if (n > 0) {
        CHECK_NEAR(pl.tool_pick.p[2], SHELF_TOP + 0.5 * WFS_OBJ_MIN_M, 1e-9);
    } else {
        CHECK(pl.fail_step >= WFS_SEG_STEP_PLACE_IK);   /* the pick half got through */
    }
    /* sunk 4 mm into the surface: the pinch cannot clear it, so there is no grasp at all */
    build_scene(&sc, WFS_OBJ_MAX_M, 0.004);
    sc.obj.height_unknown = 1;
    n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK_EQ_INT(n, WFS_SEG_ERR_GRASP);
    /* the control: the same object, height known, is picked (higher up) */
    sc.obj.height_unknown = 0;
    n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    printf("known 0.25 m height, same place: %s (%d, stage %d)\n",
           n > 0 ? "planned" : "no plan", n, pl.fail_step);
    if (n > 0) {
        CHECK(pl.tool_pick.p[2] > SHELF_TOP + 0.1);
    }
}

#endif /* WFS_SCENE_VERSION >= 2 */

int main(void) {
    test_flag_reads_zero_without_it();
    test_a_place_onto_an_unknown_top_is_refused();
#if WFS_SCENE_VERSION >= 2
    test_the_pinch_is_half_the_smallest_object_above_the_bottom();
    test_no_grasp_when_the_pinch_height_does_not_clear_the_surface();
    test_a_move_never_grasps_from_the_bound();
#else
    printf("scene version %d: the height_unknown checks are compiled out\n", WFS_SCENE_VERSION);
#endif
    return UT_DONE();
}
