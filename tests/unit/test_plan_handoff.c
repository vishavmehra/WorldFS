// SOURCES: qnx/plan/handoff.c qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c
// SOURCES: qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_plan_handoff.c -- two arms and a hand-off place, planned with the real planner.
 *
 * World frame, metres. Arm A stands at the origin, arm B at (1.0, 0) turned half a circle, so the
 * two face each other across a metre of bench. A shelf on A's side holds a gear (r 3 cm, h 6 cm);
 * between the arms is the hand-off pad; B's tote is on the far side. A picks the gear from the
 * shelf and puts it on the pad, goes back to its start pose; B picks it from the pad and puts it
 * in the tote. Both arms start from the park pose of config.h.
 *
 * Checked on the samples, not on the plan's own word: every 1 kHz sample keeps the limits and the
 * joint range, the arm clears every box (the supports it stands next to excepted, the gear's own
 * box carried along), the gear ends on the pad and then in the tote, the two arms never come
 * within reach of each other while one of them moves, and the same request gives the same
 * samples. Then the frame change alone (a base moved or turned gives the same joints) and the
 * refusals. The clock is a counter, so the run is the same on every machine. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/handoff.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

#define PI 3.14159265358979323846
#define SLACK 1e-9
static wfs_seg_scratch_t g_scratch;
static handoff_work_t g_work;
static wfs_traj_sample_t g_a[WFS_TRAJ_MAX_SAMPLES];
static wfs_traj_sample_t g_park[WFS_TRAJ_MAX_SAMPLES];
static wfs_traj_sample_t g_b[WFS_TRAJ_MAX_SAMPLES];

/* The arm starts away from the park pose. Every move now ends at the park pose, so from the park
 * pose the way home would be empty; turning the last wrist joint is clear of every box. */
static double g_q0[WFS_ARM_NJOINTS];
static void start_pose(void) {
    memcpy(g_q0, WFS_ARM_PARK_Q, sizeof g_q0);
    g_q0[WFS_ARM_NJOINTS - 1] += 0.9;
}

static double step_ms(void *ctx) {              /* 0.05 ms per read: the budget is 6000 reads */
    double *t = ctx;
    *t += 0.05;
    return *t;
}

typedef struct {
    wfs_obb_t     obs[16];
    int           n;
    wfs_object_t  gear;
    handoff_req_t rq;
    double        clock;
} cell_t;

enum { SHELF = 0, PAD, TOTE_FLOOR };            /* indices in obs[]: the three supports */

static void add_box(cell_t *c, double x, double y, double z, double hx, double hy, double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    c->obs[c->n++] = b;
}

static wfs_pose_t yaw_pose(double x, double y, double yaw) {
    const double ez[3] = {0, 0, 1};
    wfs_pose_t p = {{x, y, 0.0}, {1, 0, 0, 0}};
    math3d_make_quat(ez, yaw, p.q);
    return p;
}

static void build_cell(cell_t *c) {
    memset(c, 0, sizeof *c);
    add_box(c, 0.40, -0.28, 0.06, 0.12, 0.14, 0.06);           /* shelf, top at 0.12      */
    add_box(c, 0.52, 0.04, 0.01, 0.10, 0.10, 0.01);            /* the pad, top at 0.02    */
    add_box(c, 0.64, 0.33, 0.01, 0.16, 0.16, 0.01);            /* tote floor, top at 0.02 */
    add_box(c, 0.64 + 0.165, 0.33, 0.06, 0.005, 0.17, 0.04);   /* tote walls              */
    add_box(c, 0.64 - 0.165, 0.33, 0.06, 0.005, 0.17, 0.04);
    add_box(c, 0.64, 0.33 + 0.165, 0.06, 0.17, 0.005, 0.04);
    add_box(c, 0.64, 0.33 - 0.165, 0.06, 0.17, 0.005, 0.04);

    wfs_object_t *g = &c->gear;
    g->id = 7;
    g->shape = SHAPE_CYLINDER;
    math3d_set_v3(g->size, 0.03, 0.03, 0.06);
    math3d_set_v3(g->pose.p, 0.40, -0.28, 0.15);
    g->pose.q[0] = 1.0;

    handoff_req_t *r = &c->rq;
    r->req_id = 1;
    r->relay_id = 5;
    r->dest_id = 3;
    r->obj = g;
    math3d_set_v3(r->relay.p, 0.52, 0.04, 0.05);
    r->relay.q[0] = 1.0;
    math3d_set_v3(r->dest.p, 0.64, 0.33, 0.05);
    r->dest.q[0] = 1.0;
    r->obstacles = c->obs;
    r->n_obstacles = c->n;
    r->pick_support = SHELF;
    r->relay_support = PAD;
    r->place_support = TOTE_FLOOR;
    r->arm_a.base = yaw_pose(0.0, 0.0, 0.0);
    r->arm_b.base = yaw_pose(1.0, 0.0, PI);
    start_pose();
    memcpy(r->arm_a.q_start, g_q0, sizeof r->arm_a.q_start);
    memcpy(r->arm_b.q_start, WFS_ARM_PARK_Q, sizeof r->arm_b.q_start);
    r->speed_frac = 1.0;
    r->now_ms = step_ms;
    r->clock_ctx = &c->clock;
}

static handoff_out_t outs(void) {
    handoff_out_t o = { g_a, WFS_TRAJ_MAX_SAMPLES, g_park, WFS_TRAJ_MAX_SAMPLES, g_b,
                        WFS_TRAJ_MAX_SAMPLES };
    return o;
}

static uint64_t fnv(const wfs_traj_sample_t *s, int n) {
    const unsigned char *p = (const unsigned char *)s;
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < (size_t)n * sizeof *s; i++) {
        h = (h ^ p[i]) * 0x100000001B3ull;
    }
    return h;
}

/* Speed, acceleration and jerk limits and the joint range at every sample. */
static int limit_violations(const wfs_traj_sample_t *o, int n) {
    int bad = 0;
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    for (int k = 0; k < n; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            const wfs_traj_sample_t *s = &o[k];
            if (fabs(s->qd[j]) > WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j] + SLACK) bad++;
            if (fabs(s->qdd[j]) > WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j] + SLACK) bad++;
            if (s->q[j] < WFS_ARM_Q_MIN[j] || s->q[j] > WFS_ARM_Q_MAX[j]) bad++;
            if (k + 1 < n && fabs((o[k + 1].qdd[j] - s->qdd[j]) / dt) > WFS_ARM_QDDD_MAX[j] + SLACK) {
                bad++;
            }
        }
    }
    return bad;
}

/* Obstacles in an arm's own frame, supports left out when skip_a / skip_b name them. */
static int local_obstacles(const cell_t *c, const wfs_pose_t *base, int skip_a, int skip_b,
                           wfs_obb_t *out) {
    int m = 0;
    for (int i = 0; i < c->n; i++) {
        if (i != skip_a && i != skip_b) {
            handoff_pose_to_local(base, &c->obs[i].pose, &out[m].pose);
            memcpy(out[m].half, c->obs[i].half, sizeof out[m].half);
            m++;
        }
    }
    return m;
}

/* Samples where the arm touches a box of its own frame, the carried gear included between the
 * grasp and the release. */
static int collisions(const cell_t *c, const wfs_pose_t *base, const wfs_object_t *gear_world,
                      const wfs_move_plan_t *pl, const wfs_traj_sample_t *o, int n, int skip_a,
                      int skip_b) {
    wfs_obb_t others[16];
    int m = local_obstacles(c, base, skip_a, skip_b, others);
    wfs_object_t g = *gear_world;
    handoff_pose_to_local(base, &gear_world->pose, &g.pose);
    wfs_capsule_t held;
    CHECK_EQ_INT(collide_make_held_capsule(&g, &pl->tool_pick, &held), 0);
    int bad = 0;
    for (int k = 0; k < n; k++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(o[k].q, f);
        int carrying = k >= pl->idx_grasped && k < pl->idx_released;
        if (collide_check_arm_held(f, carrying ? &held : NULL, others, m, NULL) != 0) {
            bad++;
        }
    }
    return bad;
}

/* The capsules of an arm in the world frame. */
static void caps_world(const wfs_pose_t *base, const double q[WFS_ARM_NJOINTS],
                       wfs_capsule_t out[WFS_ARM_NCAPSULES]) {
    wfs_pose_t f[WFS_KIN_NFRAMES], w;
    kin_compute_frames(q, f);
    for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
        const wfs_arm_capsule_def_t *d = &WFS_ARM_CAPSULES[i];
        handoff_pose_to_world(base, &f[d->frame], &w);
        math3d_apply_pose(&w, d->a, out[i].a);
        math3d_apply_pose(&w, d->b, out[i].b);
        out[i].r = d->r;
    }
}

/* Smallest clearance between the moving arm and the arm that stands still, over every 10th
 * sample. */
static double arm_gap(const wfs_pose_t *mover, const wfs_traj_sample_t *o, int n,
                      const wfs_pose_t *still, const double q_still[WFS_ARM_NJOINTS]) {
    wfs_capsule_t cs[WFS_ARM_NCAPSULES], cm[WFS_ARM_NCAPSULES];
    double gap = 1e9;
    caps_world(still, q_still, cs);
    for (int k = 0; k < n; k += 10) {
        caps_world(mover, o[k].q, cm);
        for (int i = 0; i < WFS_ARM_NCAPSULES; i++) {
            for (int j = 0; j < WFS_ARM_NCAPSULES; j++) {
                double d = collide_clear_capsule_capsule(&cm[i], &cs[j]);
                gap = d < gap ? d : gap;
            }
        }
    }
    return gap;
}

/* Where the carried gear stands when the tool is at the release, in the world frame. */
static void gear_at_release(const wfs_pose_t *base, const wfs_object_t *gear_world,
                            const wfs_move_plan_t *pl, const wfs_traj_sample_t *o,
                            wfs_pose_t *gear_now) {
    wfs_pose_t t, inv_pick, in_hand, gear_local, g_pick;
    handoff_pose_to_local(base, &gear_world->pose, &g_pick);
    kin_compute_tool(o[pl->idx_released].q, &t);
    math3d_invert_pose(&pl->tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &g_pick, &in_hand);
    math3d_compose_pose(&t, &in_hand, &gear_local);
    handoff_pose_to_world(base, &gear_local, gear_now);
}

static void test_frames(void) {
    wfs_pose_t base = yaw_pose(1.0, 0.0, PI), w = {{0.6, 0.3, 0.05}, {1, 0, 0, 0}}, l, back;

    handoff_pose_to_local(&base, &w, &l);
    CHECK_NEAR(l.p[0], 0.4, 1e-12);                     /* 1.0 - 0.6 */
    CHECK_NEAR(l.p[1], -0.3, 1e-12);                    /* a half turn flips y */
    CHECK_NEAR(l.p[2], 0.05, 1e-12);
    CHECK_NEAR(fabs(l.q[3]), 1.0, 1e-12);               /* an upright pose is now turned by pi */
    handoff_pose_to_world(&base, &l, &back);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(back.p[i], w.p[i], 1e-12);
    }
    CHECK_NEAR(math3d_angle_quat(back.q, w.q), 0.0, 1e-9);

    wfs_pose_t id = yaw_pose(0, 0, 0), shift = yaw_pose(0.5, -0.25, 0.0);
    handoff_pose_to_local(&id, &w, &l);
    CHECK_NEAR(l.p[0], 0.6, 1e-12);
    handoff_pose_to_local(&shift, &w, &l);
    CHECK_NEAR(l.p[0], 0.1, 1e-12);
    CHECK_NEAR(l.p[1], 0.55, 1e-12);
    CHECK_NEAR(l.q[0], 1.0, 1e-12);
    /* a turn of a quarter circle sends world +x to local -y */
    wfs_pose_t quarter = yaw_pose(0, 0, PI / 2), px = {{1, 0, 0}, {1, 0, 0, 0}};
    handoff_pose_to_local(&quarter, &px, &l);
    CHECK_NEAR(l.p[0], 0.0, 1e-12);
    CHECK_NEAR(l.p[1], -1.0, 1e-12);
}

static void test_handoff_whole(void) {
    static cell_t c;
    static handoff_plan_t pl;
    build_cell(&c);
    handoff_out_t out = outs();
    int rc = handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl);
    CHECK_EQ_INT(rc, 0);
    CHECK_EQ_INT(pl.fail_leg, 0);
    CHECK(pl.n_a > 1000);
    CHECK(pl.n_park > 100);
    CHECK(pl.n_b > 1000);
    CHECK_EQ_INT(pl.plan_a.n_samples, pl.n_a);
    CHECK_EQ_INT(pl.plan_b.n_samples, pl.n_b);

    /* the limits hold on every sample of every plan */
    CHECK_EQ_INT(limit_violations(g_a, pl.n_a), 0);
    CHECK_EQ_INT(limit_violations(g_park, pl.n_park), 0);
    CHECK_EQ_INT(limit_violations(g_b, pl.n_b), 0);

    /* each plan starts where its arm is and ends at rest; A comes home exactly */
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_a[0].q[j], c.rq.arm_a.q_start[j], 0.0);
        CHECK_NEAR(g_a[0].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_a[pl.n_a - 1].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_park[0].q[j], g_a[pl.n_a - 1].q[j], 0.0);
        CHECK_NEAR(g_park[pl.n_park - 1].q[j], c.rq.arm_a.q_start[j], 0.0);
        CHECK_NEAR(g_park[pl.n_park - 1].qd[j], 0.0, 0.0);
        CHECK_NEAR(g_b[0].q[j], c.rq.arm_b.q_start[j], 0.0);
        CHECK_NEAR(g_b[pl.n_b - 1].qd[j], 0.0, 0.0);
    }
    CHECK_NEAR(g_park[pl.n_park - 1].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);   /* open all the way */
    CHECK_NEAR(g_park[0].grip_m, WFS_ARM_GRIP_MAX_M, 0.0);

    /* the gear ends on the pad (arm A), and then in the tote (arm B), in the WORLD frame */
    wfs_pose_t now;
    gear_at_release(&c.rq.arm_a.base, &c.gear, &pl.plan_a, g_a, &now);
    CHECK(math3d_dist_v3(now.p, c.rq.relay.p) <= WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    wfs_object_t on_pad = c.gear;
    on_pad.pose = c.rq.relay;
    gear_at_release(&c.rq.arm_b.base, &on_pad, &pl.plan_b, g_b, &now);
    CHECK(math3d_dist_v3(now.p, c.rq.dest.p) <= WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    CHECK_NEAR(now.p[2], 0.05, 0.002);

    CHECK(pl.plan_a.idx_grasped > 0 && pl.plan_a.idx_released > pl.plan_a.idx_grasped);
    CHECK(pl.plan_b.idx_grasped > 0 && pl.plan_b.idx_released > pl.plan_b.idx_grasped);

    /* nothing touches anything: each arm against the boxes in its own frame. The supports it
     * stands next to are left out for the straight stages, as segments.c does. */
    CHECK_EQ_INT(collisions(&c, &c.rq.arm_a.base, &c.gear, &pl.plan_a, g_a, pl.n_a, SHELF, PAD), 0);
    CHECK_EQ_INT(collisions(&c, &c.rq.arm_b.base, &on_pad, &pl.plan_b, g_b, pl.n_b, PAD,
                            TOTE_FLOOR), 0);
    /* arm A going home: every box counts, supports included, and so does the gear on the pad */
    wfs_obb_t all[16];
    int m = local_obstacles(&c, &c.rq.arm_a.base, -1, -1, all);
    wfs_pose_t pad_local;
    handoff_pose_to_local(&c.rq.arm_a.base, &c.rq.relay, &pad_local);
    wfs_obb_t gear_box = {pad_local, {0.03, 0.03, 0.03}};
    all[m++] = gear_box;
    int park_bad = 0;
    for (int k = 0; k < pl.n_park; k++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_park[k].q, f);
        park_bad += collide_check_arm(f, all, m, NULL) != 0;
    }
    CHECK_EQ_INT(park_bad, 0);

    /* the two arms do not meet: B stands at its start pose while A works, and A at its start
     * pose while B works (A is home by then) */
    double gap_a = arm_gap(&c.rq.arm_a.base, g_a, pl.n_a, &c.rq.arm_b.base, c.rq.arm_b.q_start);
    double gap_p = arm_gap(&c.rq.arm_a.base, g_park, pl.n_park, &c.rq.arm_b.base,
                           c.rq.arm_b.q_start);
    double gap_b = arm_gap(&c.rq.arm_b.base, g_b, pl.n_b, &c.rq.arm_a.base, c.rq.arm_a.q_start);
    CHECK(gap_a > WFS_COLLISION_MARGIN_M);
    CHECK(gap_p > WFS_COLLISION_MARGIN_M);
    CHECK(gap_b > WFS_COLLISION_MARGIN_M);
    printf("hand-off: A %d samples, home %d, B %d (%.2f s in all); arm gap %.3f / %.3f / %.3f m\n",
           pl.n_a, pl.n_park, pl.n_b, (pl.n_a + pl.n_park + pl.n_b - 3) * 1e-3, gap_a, gap_p,
           gap_b);
}

static void test_deterministic(void) {
    static cell_t c;
    static handoff_plan_t pl, pl2;
    build_cell(&c);
    handoff_out_t out = outs();
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), 0);
    uint64_t ha = fnv(g_a, pl.n_a), hp = fnv(g_park, pl.n_park), hb = fnv(g_b, pl.n_b);
    build_cell(&c);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl2), 0);
    CHECK_EQ_INT(pl.n_a, pl2.n_a);
    CHECK(ha == fnv(g_a, pl2.n_a));
    CHECK(hp == fnv(g_park, pl2.n_park));
    CHECK(hb == fnv(g_b, pl2.n_b));
}

/* One leg in a frame that is moved and turned plans the same joints as the same leg in the plain
 * frame: the planner sees only the local poses. */
static void test_leg_is_frame_invariant(void) {
    static cell_t c;
    static wfs_traj_sample_t ref[WFS_TRAJ_MAX_SAMPLES];
    static wfs_move_plan_t p0, p1;
    build_cell(&c);

    handoff_leg_t leg;
    memset(&leg, 0, sizeof leg);
    leg.req_id = 1;
    leg.dest_id = 5;
    leg.obj = &c.gear;
    leg.dest = c.rq.relay;
    leg.obstacles = c.obs;
    leg.n_obstacles = c.n;
    leg.pick_support = SHELF;
    leg.place_support = PAD;
    leg.base = yaw_pose(0, 0, 0);
    memcpy(leg.q_start, WFS_ARM_PARK_Q, sizeof leg.q_start);
    leg.speed_frac = 1.0;
    leg.now_ms = step_ms;
    leg.clock_ctx = &c.clock;
    int n0 = handoff_plan_leg(&leg, &g_work, &g_scratch, ref, WFS_TRAJ_MAX_SAMPLES, &p0);
    CHECK(n0 > 1000);

    /* the segments planner called by hand gives the very same samples */
    wfs_move_req_t rq;
    memset(&rq, 0, sizeof rq);
    rq.req_id = leg.req_id;
    rq.dest_id = leg.dest_id;
    rq.obj = &c.gear;
    rq.dest = leg.dest;
    rq.obstacles = c.obs;
    rq.n_obstacles = c.n;
    rq.pick_support = SHELF;
    rq.place_support = PAD;
    memcpy(rq.q_start, WFS_ARM_PARK_Q, sizeof rq.q_start);
    rq.speed_frac = 1.0;
    rq.now_ms = step_ms;
    c.clock = 0.0;
    rq.clock_ctx = &c.clock;
    int nd = segments_plan_move(&rq, &g_scratch, g_a, WFS_TRAJ_MAX_SAMPLES, NULL);
    CHECK_EQ_INT(nd, n0);
    CHECK(fnv(g_a, nd) == fnv(ref, n0));

    /* now the whole world is turned 40 degrees and shifted, and the base goes with it */
    wfs_pose_t rig = yaw_pose(0.7, -0.3, 40.0 * PI / 180.0), tmp;
    cell_t d = c;
    for (int i = 0; i < d.n; i++) {
        handoff_pose_to_world(&rig, &c.obs[i].pose, &tmp);
        d.obs[i].pose = tmp;
    }
    handoff_pose_to_world(&rig, &c.gear.pose, &d.gear.pose);
    handoff_pose_to_world(&rig, &leg.dest, &tmp);
    leg.dest = tmp;
    leg.obstacles = d.obs;
    leg.obj = &d.gear;
    leg.base = rig;
    d.clock = 0.0;
    leg.clock_ctx = &d.clock;
    int n1 = handoff_plan_leg(&leg, &g_work, &g_scratch, g_b, WFS_TRAJ_MAX_SAMPLES, &p1);
    CHECK_EQ_INT(n1, n0);
    double worst = 0.0;
    for (int k = 0; k < n0 && k < n1; k++) {
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            worst = fmax(worst, fabs(g_b[k].q[j] - ref[k].q[j]));
        }
    }
    CHECK(worst < 1e-6);
    CHECK_EQ_INT(p1.idx_grasped, p0.idx_grasped);
    CHECK_EQ_INT(p1.idx_released, p0.idx_released);
    printf("frame change: worst joint difference %.2e rad over %d samples\n", worst, n0);
}

static void test_refusals(void) {
    static cell_t c;
    static handoff_plan_t pl;
    handoff_out_t out = outs();

    /* the relay out of A's reach: the first plan fails, with the planner's own code */
    build_cell(&c);
    math3d_set_v3(c.rq.relay.p, 1.8, 0.0, 0.05);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), WFS_SEG_ERR_IK);
    CHECK_EQ_INT(pl.fail_leg, 1);

    /* the destination out of B's reach: A's plans were made, B's failed */
    build_cell(&c);
    math3d_set_v3(c.rq.dest.p, -0.8, 0.0, 0.05);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), WFS_SEG_ERR_IK);
    CHECK_EQ_INT(pl.fail_leg, 3);
    CHECK(pl.n_a > 0 && pl.n_park > 0 && pl.n_b == 0);

    /* a buffer too small for arm A's plan */
    build_cell(&c);
    out = outs();
    out.cap_a = 100;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), WFS_SEG_ERR_TRAJ);
    CHECK_EQ_INT(pl.fail_leg, 1);

    /* a buffer too small for the way home */
    build_cell(&c);
    out = outs();
    out.cap_park = 10;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_PARK);
    CHECK_EQ_INT(pl.fail_leg, 2);

    /* bad arguments, each refused before anything is planned */
    build_cell(&c);
    out = outs();
    CHECK_EQ_INT(handoff_plan_move(NULL, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, NULL, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, NULL, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, NULL, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, NULL), HANDOFF_ERR_ARGS);
    handoff_out_t no_park = out;
    no_park.park = NULL;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &no_park, &pl), HANDOFF_ERR_ARGS);
    c.rq.obj = NULL;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    build_cell(&c);
    c.rq.arm_b.base.q[0] = 2.0;                              /* not a unit quaternion */
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    build_cell(&c);
    c.rq.arm_a.base.p[1] = NAN;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    build_cell(&c);
    c.rq.n_obstacles = WFS_SEG_MAX_OBSTACLES;                /* no room for the gear's own box */
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    build_cell(&c);
    c.rq.n_obstacles = -1;
    CHECK_EQ_INT(handoff_plan_move(&c.rq, &g_work, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);

    /* the same refusals for one leg */
    handoff_leg_t leg;
    memset(&leg, 0, sizeof leg);
    leg.obj = &c.gear;
    leg.base = yaw_pose(0, 0, 0);
    leg.speed_frac = 1.0;
    leg.now_ms = step_ms;
    leg.n_obstacles = 3;                                     /* obstacles is NULL */
    CHECK_EQ_INT(handoff_plan_leg(&leg, &g_work, &g_scratch, g_a, 100, NULL), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_leg(NULL, &g_work, &g_scratch, g_a, 100, NULL), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_leg(&leg, NULL, &g_scratch, g_a, 100, NULL), HANDOFF_ERR_ARGS);
    leg.n_obstacles = WFS_SEG_MAX_OBSTACLES + 1;
    leg.obstacles = c.obs;
    CHECK_EQ_INT(handoff_plan_leg(&leg, &g_work, &g_scratch, g_a, 100, NULL), HANDOFF_ERR_ARGS);
}

int main(void) {
    test_frames();
    test_handoff_whole();
    test_deterministic();
    test_leg_is_frame_invariant();
    test_refusals();
    return UT_DONE();
}
