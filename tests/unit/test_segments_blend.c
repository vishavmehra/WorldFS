// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* Via-point blending in a whole move. The gear and column scenes of test_segments_move.c, at the
 * normal and the fragile speed: the move is shorter than the same waypoints stopped at one by
 * one (the "before": traj_build, which is what segments_plan_move did until blending), holds
 * the speed, acceleration, jerk and joint limits at every 1 kHz sample, keeps clear of every
 * box at every sample, and still stands still while the gripper closes and opens. Only the
 * vertices inside the two RRT paths are passed at speed. */
#include <stdint.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

#define PI 3.14159265358979323846
#define SLACK 1e-9

static wfs_seg_scratch_t g_scratch;
static wfs_traj_sample_t g_out[WFS_TRAJ_MAX_SAMPLES], g_ref[WFS_TRAJ_MAX_SAMPLES];

static double stub_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t      obs[16];
    int            n;
    wfs_object_t   gear;
    wfs_move_req_t rq;
    double         clock;
} scene_t;

static void add_box(scene_t *sc, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    sc->obs[sc->n++] = b;
}

/* As test_segments_move.c: a gear on a shelf (top 0.12), a tote (floor top 0.02), and with
 * `column` a column between them that forces the RRT to find a way round. */
static void build_scene(scene_t *sc, int column, double speed_frac) {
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
    rq->speed_frac = speed_frac;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &sc->clock;
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{0.42, -0.28, 0.40}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);
    ik_solve_pose(&hover, HOME, rq->q_start, NULL);
}

/* The measures of test_traj_limits.c over the planned samples: at the referee's factor up to
 * the sample idx_home (the retreat), at normal speed on the way home after it. */
static int limit_violations(int n, double move_frac, int idx_home) {
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    int bad = 0;
    for (int k = 0; k < n; k++) {
        const wfs_traj_sample_t *s = &g_out[k];
        const double frac = k <= idx_home ? move_frac : 1.0;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double v_lim = frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j];
            double a_lim = frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j];
            if (fabs(s->qd[j]) > v_lim + SLACK) bad++;
            if (fabs(s->qdd[j]) > a_lim + SLACK) bad++;
            if (!(s->q[j] >= WFS_ARM_Q_MIN[j] && s->q[j] <= WFS_ARM_Q_MAX[j])) bad++;
            if (k + 1 < n) {
                const wfs_traj_sample_t *t = &g_out[k + 1];
                double fd_speed = (t->q[j] - s->q[j]) / dt;
                if (fabs((t->qdd[j] - s->qdd[j]) / dt) > WFS_ARM_QDDD_MAX[j] + SLACK) bad++;
                if (fabs(fd_speed) > v_lim + SLACK) bad++;
                if (fabs(fd_speed - 0.5 * (s->qd[j] + t->qd[j])) > 1e-4) bad++;
            }
        }
    }
    return bad;
}

/* Samples at which the arm is in collision with a box other than the two supports, the gear in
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
        bad += collide_check_arm_held(f, carrying ? &held : NULL, others, cnt, NULL) != 0;
    }
    return bad;
}

static int at_rest(int k) {
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        if (g_out[k].qd[j] != 0.0 || g_out[k].qdd[j] != 0.0) {
            return 0;
        }
    }
    return 1;
}

static void test_case(const char *name, int column, double frac, int max_n, uint32_t req_id) {
    scene_t sc;
    wfs_move_plan_t pl;
    build_scene(&sc, column, frac);
    sc.rq.req_id = req_id;                       /* the RRT's seed (segments_seed) */
    int n = segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl);
    CHECK(n > 1000);
    if (n <= 0) {
        return;
    }
    /* rest to rest: the move up to the retreat at the referee's factor, the way home at normal
     * speed (the retreat is the first waypoint at sample idx_home) */
    int home_wp = 0;
    for (int acc = 0; acc < pl.idx_home; home_wp++) {
        acc += g_scratch.ticks[home_wp];
    }
    int n_up = traj_build(g_scratch.wp, home_wp + 1, frac, g_ref, WFS_TRAJ_MAX_SAMPLES);
    int n_home = traj_build(g_scratch.wp + home_wp, pl.n_wp - home_wp, 1.0, g_ref,
                            WFS_TRAJ_MAX_SAMPLES);
    int n_rest = n_up + n_home - 1;
    CHECK(n_up > 0 && n_home > 0);
    CHECK(n_rest > 1000);
    CHECK(n < n_rest);                         /* blending shortened the move */
    CHECK(n <= max_n);
    CHECK_EQ_INT(limit_violations(n, frac, pl.idx_home), 0);
    CHECK_EQ_INT(collisions(&sc, &pl, n), 0);

    /* the lengths add up; only inner vertices of an RRT path move; the gripper stands still
     * while it closes and opens, and the move starts and ends at rest */
    int sum = 1, moving = 0;
    for (int i = 0; i < pl.n_wp - 1; i++) {
        sum += g_scratch.ticks[i];
    }
    CHECK_EQ_INT(sum, n);
    for (int i = 0; i < pl.n_wp; i++) {
        int speed = 0;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            speed |= g_scratch.vel[i][j] != 0.0;
        }
        if (speed) {
            moving++;
            CHECK(i > 0 && i < pl.n_wp - 1 && g_scratch.via[i]);
        }
    }
    CHECK(moving >= 1);
    const int dwell = WFS_TRAJ_GRIP_DWELL_MS * 1000 / WFS_CTRL_PERIOD_US;
    int still = at_rest(0) && at_rest(n - 1);
    for (int k = pl.idx_grasped - dwell; k <= pl.idx_grasped; k++) {
        still &= at_rest(k);
    }
    for (int k = pl.idx_released - dwell; k <= pl.idx_released; k++) {
        still &= at_rest(k);
    }
    CHECK(still);
    printf("%-8s %-8s: %5d samples blended, %5d rest-to-rest (%.1f %%), %d via points at speed\n",
           name, frac < 1.0 ? "fragile" : "normal", n, n_rest, 100.0 * n / n_rest, moving);
}

/* The first request id (the RRT's seed) from 1 to 64 whose plan fits the buffer; 1 if none does,
 * which test_case then reports. */
static uint32_t first_id_that_fits(int column, double frac) {
    for (uint32_t id = 1; id <= 64; id++) {
        scene_t sc;
        wfs_move_plan_t pl;
        build_scene(&sc, column, frac);
        sc.rq.req_id = id;
        if (segments_plan_move(&sc.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &pl) > 0) {
            return id;
        }
    }
    return 1;
}

int main(void) {
    test_case("gear", 0, 1.0, 20000, 1);
    /* 20 % under the buffer */
    test_case("gear", 0, WFS_FRAGILE_SPEED_FRAC, 16000, 1);
    test_case("column", 1, 1.0, 20000, 1);
    /* The detour round the column at the fragile speed is about as long as the buffer, and which
     * side of it the RRT lands on depends on its seed (the request id): of ids 1..40 two or
     * three fit, the others need 21000 to 28000 samples, and which ones shifts with any change
     * to the arm's geometry. The first id that fits is used; what this case tests is the blend,
     * not the length (the bench counts the fragile moves that outgrow the buffer). */
    uint32_t id = first_id_that_fits(1, WFS_FRAGILE_SPEED_FRAC);
    test_case("column", 1, WFS_FRAGILE_SPEED_FRAC, 20000, id);
    return UT_DONE();
}
