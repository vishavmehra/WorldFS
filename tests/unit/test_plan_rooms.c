// SOURCES: qnx/plan/rooms.c qnx/plan/handoff.c qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c
// SOURCES: qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/common/matn.c qnx/common/math3d.c
/* tests/unit/test_plan_rooms.c -- rooms, a mobile base, and a move across rooms (P1-8).
 *
 * Two rooms: "kitchen" with its dock at the origin facing +x, and "store" with its dock at
 * (-3, 1) turned half a circle, facing west. Each room has a counter 12 cm high to the left of the tray
 * position (kitchen: to the right) and a table. A gear (r 3 cm, h 6 cm) stands on the kitchen
 * counter. Inside the kitchen it moves to the kitchen table with one plan; to the store it goes
 * through the tray: pick, fold, drive, place. The numbers of the drive are worked out by hand
 * in the comments. The clock is a counter, so the run is the same on every machine. */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/plan/rooms.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"

#define PI 3.14159265358979323846

static wfs_seg_scratch_t g_scratch;
static rooms_work_t g_rw;
static wfs_traj_sample_t g_a[WFS_TRAJ_MAX_SAMPLES], g_h[WFS_TRAJ_MAX_SAMPLES],
                         g_b[WFS_TRAJ_MAX_SAMPLES];
static wfs_scene_t g_scene;
static rooms_table_t g_t;

/* The arm starts away from the park pose. Every move now ends at the park pose, so from the park
 * pose the way home would be empty; turning the last wrist joint is clear of every box. */
static double g_q0[WFS_ARM_NJOINTS];
static void start_pose(void) {
    memcpy(g_q0, WFS_ARM_PARK_Q, sizeof g_q0);
    g_q0[WFS_ARM_NJOINTS - 1] += 0.9;
}

static const char GOOD[] =
    "# docks\r\n"
    "\r\n"
    "room kitchen 0 0 0\r\n"
    "  room   store  -3.0 1.0 180   # the far room\n"
    "room hall -2.5e0 -1 -359.5";

static double step_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

static void expect_parse(const char *text, int want, const char *err_start) {
    rooms_table_t t;
    char err[96];
    int rc = rooms_parse(text, strlen(text), &t, err, sizeof err);
    CHECK_EQ_INT(rc, want);
    CHECK_EQ_INT((int)t.n, want == 0 ? (int)t.n : 0);
    if (err_start != NULL) {
        CHECK(strncmp(err, err_start, strlen(err_start)) == 0);
    }
}

static void test_parse(void) {
    char err[96] = "x";
    CHECK_EQ_INT(rooms_parse(GOOD, strlen(GOOD), &g_t, err, sizeof err), 0);
    CHECK_EQ_INT((int)g_t.n, 3);
    CHECK_EQ_INT(err[0], '\0');
    CHECK(strcmp(g_t.room[0].name, "kitchen") == 0);
    CHECK(strcmp(g_t.room[1].name, "store") == 0);
    CHECK_NEAR(g_t.room[1].x_m, -3.0, 0.0);
    CHECK_NEAR(g_t.room[1].y_m, 1.0, 0.0);
    CHECK_NEAR(g_t.room[1].yaw_rad, PI, 1e-12);
    CHECK_NEAR(g_t.room[1].dock.p[0], -3.0, 0.0);
    CHECK_NEAR(g_t.room[1].dock.p[2], 0.0, 0.0);
    CHECK_NEAR(g_t.room[1].dock.q[0], 0.0, 1e-12);              /* a half turn about z */
    CHECK_NEAR(g_t.room[1].dock.q[3], 1.0, 1e-12);
    CHECK_NEAR(g_t.room[2].x_m, -2.5, 0.0);
    CHECK_NEAR(g_t.room[2].yaw_rad, -359.5 * PI / 180.0, 1e-12);
    CHECK_EQ_INT((int)g_t.room[0].place_id, 0);
    CHECK_EQ_INT(rooms_parse("", 0, &g_t, NULL, 0), 0);          /* nothing is a valid table */
    CHECK_EQ_INT((int)g_t.n, 0);
    CHECK_EQ_INT(rooms_parse("# only a comment", 16, &g_t, err, sizeof err), 0);

    expect_parse("room a 0 0 0\nroom b 1 0\n", EINVAL, "line 2:");       /* too few fields    */
    expect_parse("room a 0 0 0 9\n", EINVAL, "line 1:");                  /* too many fields   */
    expect_parse("rooms a 0 0 0\n", EINVAL, "line 1:");                   /* wrong keyword     */
    expect_parse("room .a 0 0 0\n", EINVAL, "line 1:");                   /* leading dot       */
    expect_parse("room a/b 0 0 0\n", EINVAL, "line 1:");                  /* slash             */
    expect_parse("room aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 0 0 0\n", EINVAL, "line 1:");
    expect_parse("room a x 0 0\n", EINVAL, "line 1:");                    /* not a number      */
    expect_parse("room a 0 0 1e999\n", EINVAL, "line 1:");                /* out of range      */
    expect_parse("room a 51 0 0\n", EINVAL, "line 1:");                   /* beyond the limit  */
    expect_parse("room a 0 nan 0\n", EINVAL, "line 1:");                  /* not finite        */
    expect_parse("room a 0 0 361\n", EINVAL, "line 1:");                  /* heading range     */
    expect_parse("room a 0 0 0\nroom a 1 1 1\n", EEXIST, "line 2:");      /* the same name     */
    char nul[] = "room a 0 0 0\n\0room b 1 1 1\n";
    CHECK_EQ_INT(rooms_parse(nul, sizeof nul - 1, &g_t, err, sizeof err), EINVAL);
    CHECK(strncmp(err, "line 2:", 7) == 0);
    char many[400] = "";
    for (int i = 0; i < WFS_ROOMS_MAX + 1; i++) {
        char l[40];
        snprintf(l, sizeof l, "room r%d %d 0 0\n", i, i);
        strcat(many, l);
    }
    expect_parse(many, ENOSPC, "line 9:");
    char longl[300];
    memset(longl, 'a', sizeof longl);
    memcpy(longl, "# ", 2);
    CHECK_EQ_INT(rooms_parse(longl, sizeof longl, &g_t, err, sizeof err), EINVAL);   /* too long */
    CHECK_EQ_INT(rooms_parse(NULL, 5, &g_t, err, sizeof err), EINVAL);
    CHECK_EQ_INT(rooms_parse("x", 1, NULL, err, sizeof err), EINVAL);
    CHECK_EQ_INT(rooms_parse("room a 0 0 0\nbad\n", 17, &g_t, NULL, 0), EINVAL);     /* no err ok */
    CHECK_EQ_INT((int)g_t.n, 0);                                 /* a refused text leaves nothing */
    CHECK_EQ_INT(rooms_parse(GOOD, strlen(GOOD), &g_t, err, sizeof err), 0);
}

enum { KITCHEN = 1, COUNTER, K_TABLE, STORE, S_TABLE, S_COUNTER, GEAR = 20, MUG = 21, UNHOUSED = 40 };

static void add_place(uint32_t id, uint32_t parent, const char *name) {
    wfs_place_t *p = &g_scene.places[g_scene.n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
}

static void add_object(uint32_t id, uint32_t parent) {
    wfs_object_t *o = &g_scene.objects[g_scene.n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
}

static void test_lookup(void) {
    memset(&g_scene, 0, sizeof g_scene);
    add_place(KITCHEN, 0, "kitchen");
    add_place(COUNTER, KITCHEN, "counter");
    add_place(K_TABLE, COUNTER, "table");               /* a place on a place: still the kitchen */
    add_place(STORE, 0, "store");
    add_place(S_TABLE, STORE, "table");
    add_place(UNHOUSED, 0, "garage");                   /* a top-level place with no room */
    add_object(GEAR, COUNTER);
    add_object(MUG, GEAR);                              /* an object inside an object */
    CHECK_EQ_INT(rooms_find(&g_t, "store"), 1);
    CHECK_EQ_INT(rooms_find(&g_t, "garage"), -1);
    CHECK_EQ_INT(rooms_find(&g_t, NULL), -1);
    CHECK_EQ_INT(rooms_find(NULL, "store"), -1);
    CHECK_EQ_INT(rooms_bind(&g_t, &g_scene), 2);        /* kitchen and store; "hall" has none */
    CHECK_EQ_INT((int)g_t.room[0].place_id, KITCHEN);
    CHECK_EQ_INT((int)g_t.room[1].place_id, STORE);
    CHECK_EQ_INT((int)g_t.room[2].place_id, 0);
    CHECK_EQ_INT(rooms_bind(NULL, &g_scene), 0);
    CHECK_EQ_INT(rooms_bind(&g_t, NULL), 0);

    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, KITCHEN), 0);      /* the room's own place */
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, COUNTER), 0);
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, K_TABLE), 0);
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, GEAR), 0);
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, MUG), 0);
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, S_TABLE), 1);
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, UNHOUSED), -1);    /* top-level, not a room */
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, 999), -1);         /* no such id */
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, 0), -1);
    CHECK_EQ_INT(rooms_room_of(NULL, &g_scene, GEAR), -1);
    CHECK_EQ_INT(rooms_room_of(&g_t, NULL, GEAR), -1);
    g_scene.places[2].parent_id = K_TABLE;                        /* a cycle: K_TABLE under itself */
    CHECK_EQ_INT(rooms_room_of(&g_t, &g_scene, K_TABLE), -1);     /* the walk is bounded */
    g_scene.places[2].parent_id = COUNTER;
}

static void test_drive_and_tray(void) {
    rooms_drive_t d;
    /* kitchen (0,0, 0 deg) to store (-3,1, 180 deg), 0.8 m clear at each dock. The pre-dock points
     * are (-0.8, 0) and (-2.2, 1): 1.4 m west and 1 m north, so the straight run is
     * sqrt(1.96 + 1) = 1.72047 m on a course of atan2(1, -1.4) = 2.52134 rad. The first turn is the
     * whole 2.52134 rad (the dock faces east), the second is pi - 2.52134 = 0.62025 rad.
     * time = (1.6 + 1.72047) / 0.25 + (2.52134 + 0.62025) / 0.6 = 13.2819 + 5.2360 = 18.5178 s. */
    CHECK_EQ_INT(rooms_drive(&g_t, 0, 1, &d), 0);
    CHECK_NEAR(d.back_m, 0.8, 0.0);
    CHECK_NEAR(d.dist_m, sqrt(2.96), 1e-12);
    CHECK_NEAR(d.turn_before_rad, PI - atan2(1.0, 1.4), 1e-12);
    CHECK_NEAR(d.turn_after_rad, atan2(1.0, 1.4), 1e-12);
    CHECK_NEAR(d.time_s, 18.5178, 1e-3);
    /* the way back is the same drive turned round: course atan2(-1, 1.4), then the same two turns */
    CHECK_EQ_INT(rooms_drive(&g_t, 1, 0, &d), 0);
    CHECK_NEAR(d.dist_m, sqrt(2.96), 1e-12);
    CHECK_NEAR(d.turn_before_rad, PI - atan2(1.0, 1.4), 1e-12);
    CHECK_NEAR(d.turn_after_rad, atan2(1.0, 1.4), 1e-12);
    CHECK_NEAR(d.time_s, 18.5178, 1e-3);
    CHECK_EQ_INT(rooms_drive(&g_t, 0, 0, &d), 0);                /* the same dock: nothing to do */
    CHECK_NEAR(d.time_s, 0.0, 0.0);
    CHECK_NEAR(d.back_m, 0.0, 0.0);
    CHECK_NEAR(d.dist_m, 0.0, 0.0);
    /* two docks on one spot, headings 350 and 10 deg: the pre-dock points are 1.6 sin(10 deg)
     * = 0.27784 m apart, straight south of each other (course -90 deg): 80 deg to turn first,
     * 100 deg after. time = (1.6 + 0.27784) / 0.25 + (pi) / 0.6 = 7.5114 + 5.2360 = 12.7474 s. */
    rooms_table_t t2;
    CHECK_EQ_INT(rooms_parse("room a 1 1 350\nroom b 1 1 10\n", 29, &t2, NULL, 0), 0);
    CHECK_EQ_INT(rooms_drive(&t2, 0, 1, &d), 0);
    CHECK_NEAR(d.dist_m, 1.6 * sin(10.0 * PI / 180.0), 1e-9);
    CHECK_NEAR(d.turn_before_rad, 80.0 * PI / 180.0, 1e-9);
    CHECK_NEAR(d.turn_after_rad, 100.0 * PI / 180.0, 1e-9);
    CHECK_NEAR(d.time_s, 12.7474, 1e-3);
    /* the same heading on the same spot: out and back in, no turn, no run */
    CHECK_EQ_INT(rooms_parse("room a 1 1 0\nroom b 1 1 0\n", 26, &t2, NULL, 0), 0);
    CHECK_EQ_INT(rooms_drive(&t2, 0, 1, &d), 0);
    CHECK_NEAR(d.dist_m, 0.0, 0.0);
    CHECK_NEAR(d.turn_before_rad, 0.0, 0.0);
    CHECK_NEAR(d.time_s, 1.6 / WFS_ROOMS_BASE_SPEED_MPS, 1e-9);
    CHECK_EQ_INT(rooms_drive(&g_t, -1, 0, &d), EINVAL);
    CHECK_EQ_INT(rooms_drive(&g_t, 0, 3, &d), EINVAL);
    CHECK_EQ_INT(rooms_drive(NULL, 0, 1, &d), EINVAL);
    CHECK_EQ_INT(rooms_drive(&g_t, 0, 1, NULL), EINVAL);

    wfs_pose_t id = {{0, 0, 0}, {1, 0, 0, 0}};
    wfs_obb_t box;
    rooms_tray_box(&id, &box);
    CHECK_NEAR(box.pose.p[0], WFS_ROOMS_TRAY_X_M, 0.0);
    CHECK_NEAR(box.pose.p[2], 0.01, 1e-12);
    CHECK_NEAR(box.half[0], WFS_ROOMS_TRAY_HALF_M, 0.0);
    CHECK_NEAR(box.half[2], 0.01, 1e-12);
    rooms_tray_box(&g_t.room[1].dock, &box);             /* the store dock: forward is world -x */
    CHECK_NEAR(box.pose.p[0], -3.0 - WFS_ROOMS_TRAY_X_M, 1e-12);
    CHECK_NEAR(box.pose.p[1], 1.0, 1e-12);

    wfs_object_t gear = {0};
    gear.shape = SHAPE_CYLINDER;
    math3d_set_v3(gear.size, 0.03, 0.03, 0.06);
    wfs_pose_t r;
    rooms_tray_rest(&gear, &id, &r);
    CHECK_NEAR(r.p[2], 0.05, 1e-12);                     /* tray top 0.02 + half of 0.06 */
    CHECK_NEAR(r.p[0], WFS_ROOMS_TRAY_X_M, 0.0);
    wfs_object_t cube = gear, ball = gear;
    cube.shape = SHAPE_BOX;
    math3d_set_v3(cube.size, 0.05, 0.05, 0.04);
    rooms_tray_rest(&cube, &id, &r);
    CHECK_NEAR(r.p[2], 0.04, 1e-12);
    ball.shape = SHAPE_SPHERE;
    math3d_set_v3(ball.size, 0.02, 0.02, 0.02);
    rooms_tray_rest(&ball, &id, &r);
    CHECK_NEAR(r.p[2], 0.04, 1e-12);
    rooms_tray_rest(&gear, &g_t.room[1].dock, &r);
    CHECK_NEAR(r.p[0], -3.0 - WFS_ROOMS_TRAY_X_M, 1e-12);
    CHECK_NEAR(r.p[1], 1.0, 1e-12);
    CHECK_NEAR(r.q[3], 1.0, 1e-12);                      /* it sits upright, turned with the base */
}

static void test_object_box(void) {
    wfs_pose_t at = {{1, 2, 3}, {1, 0, 0, 0}};
    wfs_object_t o = {0};
    math3d_set_v3(o.size, 0.1, 0.2, 0.4);
    o.shape = SHAPE_BOX;
    wfs_obb_t b = handoff_object_box(&o, &at);
    CHECK_NEAR(b.half[0], 0.05, 0.0);
    CHECK_NEAR(b.half[1], 0.1, 0.0);
    CHECK_NEAR(b.half[2], 0.2, 0.0);
    CHECK_NEAR(b.pose.p[2], 3.0, 0.0);
    o.shape = SHAPE_CYLINDER;                            /* r, r, h */
    b = handoff_object_box(&o, &at);
    CHECK_NEAR(b.half[0], 0.1, 0.0);
    CHECK_NEAR(b.half[1], 0.2, 0.0);
    CHECK_NEAR(b.half[2], 0.2, 0.0);
    o.shape = SHAPE_SPHERE;                              /* r, r, r: the third is the radius */
    b = handoff_object_box(&o, &at);
    CHECK_NEAR(b.half[2], 0.4, 0.0);
}

/* ---- Moves ---- */

typedef struct {
    wfs_obb_t     obs[8];
    int           n;
    wfs_object_t  gear;
    rooms_req_t   rq;
    double        clock;
} world_t;

/* A box 12 cm high at (lx, ly) in the frame of a dock, placed in the world. */
static void add_box(world_t *w, const wfs_pose_t *dock, double lx, double ly, double top) {
    wfs_pose_t l = {{lx, ly, 0.5 * top}, {1, 0, 0, 0}};
    wfs_obb_t *b = &w->obs[w->n++];
    handoff_pose_to_world(dock, &l, &b->pose);
    b->half[0] = 0.12;
    b->half[1] = 0.14;
    b->half[2] = 0.5 * top;
}

enum { O_COUNTER, O_K_TABLE, O_S_TABLE };

static wfs_pose_t spot(const wfs_pose_t *dock, double lx, double ly, double z) {
    wfs_pose_t l = {{lx, ly, z}, {1, 0, 0, 0}}, w;
    handoff_pose_to_world(dock, &l, &w);
    return w;
}

static void build(world_t *w, int from, int to, int to_table) {
    memset(w, 0, sizeof *w);
    const wfs_pose_t *k = &g_t.room[0].dock, *s = &g_t.room[1].dock;
    add_box(w, k, 0.40, -0.28, 0.12);                    /* the kitchen counter, right of the tray */
    add_box(w, k, 0.40, 0.30, 0.12);                     /* the kitchen table, left of it */
    add_box(w, s, 0.45, 0.30, 0.10);                     /* the store table */
    w->gear.id = GEAR;
    w->gear.shape = SHAPE_CYLINDER;
    math3d_set_v3(w->gear.size, 0.03, 0.03, 0.06);
    w->gear.pose = spot(k, 0.40, -0.28, 0.15);
    rooms_req_t *r = &w->rq;
    r->req_id = 1;
    r->dest_id = to_table ? S_TABLE : K_TABLE;
    r->obj = &w->gear;
    r->dest = to_table ? spot(s, 0.45, 0.30, 0.13) : spot(k, 0.40, 0.30, 0.15);
    r->obstacles = w->obs;
    r->n_obstacles = w->n;
    r->pick_support = O_COUNTER;
    r->place_support = to_table ? O_S_TABLE : O_K_TABLE;
    r->from_room = from;
    r->to_room = to;
    start_pose();
    memcpy(r->q_start, g_q0, sizeof r->q_start);
    r->speed_frac = 1.0;
    r->now_ms = step_ms;
    r->clock_ctx = &w->clock;
}

static handoff_out_t outs(void) {
    handoff_out_t o = { g_a, WFS_TRAJ_MAX_SAMPLES, g_h, WFS_TRAJ_MAX_SAMPLES, g_b,
                        WFS_TRAJ_MAX_SAMPLES };
    return o;
}

/* Where the carried gear is when the tool is at the release, in the world frame. */
static double release_error(const wfs_pose_t *dock, const wfs_object_t *obj, const wfs_move_plan_t *pl,
                            const wfs_traj_sample_t *o, const wfs_pose_t *want) {
    wfs_pose_t t, inv, in_hand, g_local, g_pick, now;
    handoff_pose_to_local(dock, &obj->pose, &g_pick);
    kin_compute_tool(o[pl->idx_released].q, &t);
    math3d_invert_pose(&pl->tool_pick, &inv);
    math3d_compose_pose(&inv, &g_pick, &in_hand);
    math3d_compose_pose(&t, &in_hand, &g_local);
    handoff_pose_to_world(dock, &g_local, &now);
    return math3d_dist_v3(now.p, want->p);
}

/* Samples where the arm touches one of the boxes (given in the world frame) or the carried gear. */
static int touches(const wfs_pose_t *dock, const wfs_obb_t *world, int n, const wfs_object_t *obj,
                   const wfs_move_plan_t *pl, const wfs_traj_sample_t *o, int ns, int skip_a, int skip_b) {
    wfs_obb_t loc[10];
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (i != skip_a && i != skip_b) {
            handoff_pose_to_local(dock, &world[i].pose, &loc[m].pose);
            memcpy(loc[m++].half, world[i].half, sizeof loc[0].half);
        }
    }
    wfs_object_t g = *obj;
    handoff_pose_to_local(dock, &obj->pose, &g.pose);
    wfs_capsule_t held;
    CHECK_EQ_INT(collide_make_held_capsule(&g, &pl->tool_pick, &held), 0);
    int bad = 0;
    for (int k = 0; k < ns; k++) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(o[k].q, f);
        int carry = pl != NULL && k >= pl->idx_grasped && k < pl->idx_released;
        bad += collide_check_arm_held(f, carry ? &held : NULL, loc, m, NULL) != 0;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            bad += fabs(o[k].qd[j]) > WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j] + 1e-9;
            bad += o[k].q[j] < WFS_ARM_Q_MIN[j] || o[k].q[j] > WFS_ARM_Q_MAX[j];
        }
    }
    return bad;
}

static void test_one_room(void) {
    static world_t w;
    static rooms_plan_t pl;
    build(&w, 0, 0, 0);
    handoff_out_t out = outs();
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), 0);
    CHECK_EQ_INT(pl.cross, 0);
    CHECK_EQ_INT(pl.fail_leg, 0);
    CHECK(pl.n_a > 1000);
    CHECK_EQ_INT(pl.n_home, 0);
    CHECK_EQ_INT(pl.n_b, 0);
    CHECK_NEAR(pl.drive.time_s, 0.0, 0.0);
    CHECK(release_error(&g_t.room[0].dock, &w.gear, &pl.plan_a, g_a, &w.rq.dest) <=
          WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    CHECK_EQ_INT(touches(&g_t.room[0].dock, w.obs, w.n, &w.gear, &pl.plan_a, g_a, pl.n_a, O_COUNTER, O_K_TABLE), 0);
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_a[0].q[j], g_q0[j], 0.0);
        CHECK_NEAR(g_a[pl.n_a - 1].qd[j], 0.0, 0.0);
    }
}

static void test_two_rooms(void) {
    static world_t w;
    static rooms_plan_t pl;
    build(&w, 0, 1, 1);
    handoff_out_t out = outs();
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), 0);
    CHECK_EQ_INT(pl.cross, 1);
    CHECK_EQ_INT(pl.fail_leg, 0);
    CHECK(pl.n_a > 1000 && pl.n_home > 100 && pl.n_b > 1000);
    CHECK_NEAR(pl.drive.time_s, 18.5178, 1e-3);
    CHECK_NEAR(pl.drive.dist_m, sqrt(2.96), 1e-12);

    const wfs_pose_t *ka = &g_t.room[0].dock, *sb = &g_t.room[1].dock;
    wfs_pose_t on_tray_a, on_tray_b;
    rooms_tray_rest(&w.gear, ka, &on_tray_a);
    rooms_tray_rest(&w.gear, sb, &on_tray_b);
    /* the gear is put on the tray in the kitchen, and taken from it in the store */
    CHECK(release_error(ka, &w.gear, &pl.plan_a, g_a, &on_tray_a) <=
          WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    wfs_object_t on_tray = w.gear;
    on_tray.pose = on_tray_b;
    CHECK(release_error(sb, &on_tray, &pl.plan_b, g_b, &w.rq.dest) <=
          WFS_IK_POS_TOL_M + WFS_IK_ROT_TOL_RAD * 0.2);
    /* the arm folds back to where it started and starts the second plan from the same pose */
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        CHECK_NEAR(g_h[pl.n_home - 1].q[j], g_q0[j], 0.0);
        CHECK_NEAR(g_b[0].q[j], g_q0[j], 0.0);
        CHECK_NEAR(g_h[0].q[j], g_a[pl.n_a - 1].q[j], 0.0);
        CHECK_NEAR(g_h[pl.n_home - 1].qd[j], 0.0, 0.0);
    }
    /* nothing is touched: the world boxes and the tray, in each room's frame */
    wfs_obb_t all[8];
    memcpy(all, w.obs, sizeof w.obs);
    rooms_tray_box(ka, &all[w.n]);
    CHECK_EQ_INT(touches(ka, all, w.n + 1, &w.gear, &pl.plan_a, g_a, pl.n_a, O_COUNTER, w.n), 0);
    rooms_tray_box(sb, &all[w.n]);
    CHECK_EQ_INT(touches(sb, all, w.n + 1, &on_tray, &pl.plan_b, g_b, pl.n_b, O_S_TABLE, w.n), 0);
    printf("rooms: pick %d, fold %d, place %d samples; drive %.2f m in %.1f s\n", pl.n_a, pl.n_home,
           pl.n_b, pl.drive.dist_m, pl.drive.time_s);
}

static void test_refusals(void) {
    static world_t w;
    static rooms_plan_t pl;
    handoff_out_t out = outs();
    build(&w, 0, 1, 1);
    w.rq.from_room = 5;
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), ROOMS_ERR_ROOM);
    w.rq.from_room = 0;
    w.rq.to_room = -1;
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), ROOMS_ERR_ROOM);
    CHECK_EQ_INT(rooms_plan_move(NULL, &w.rq, &g_rw, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(rooms_plan_move(&g_t, NULL, &g_rw, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, NULL, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, NULL, &out, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, NULL, &pl), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, NULL), HANDOFF_ERR_ARGS);
    build(&w, 0, 1, 1);
    w.rq.n_obstacles = WFS_SEG_MAX_OBSTACLES - 1;          /* no room for the tray and the object */
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);
    build(&w, 0, 1, 1);
    w.rq.obj = NULL;
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), HANDOFF_ERR_ARGS);

    /* the object is in the store, but the request says kitchen: out of reach of the first dock */
    build(&w, 0, 1, 1);
    w.gear.pose = w.rq.dest;
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), WFS_SEG_ERR_IK);
    CHECK_EQ_INT(pl.fail_leg, 1);
    /* the destination is in the store, but the request says the kitchen's dock for the second leg */
    build(&w, 0, 1, 1);
    w.rq.dest = spot(&g_t.room[0].dock, 2.5, 0.0, 0.15);
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), WFS_SEG_ERR_IK);
    CHECK_EQ_INT(pl.fail_leg, 3);
    CHECK(pl.n_a > 0 && pl.n_home > 0 && pl.n_b == 0);
    /* a fold buffer that is too small */
    build(&w, 0, 1, 1);
    out.cap_park = 10;
    CHECK_EQ_INT(rooms_plan_move(&g_t, &w.rq, &g_rw, &g_scratch, &out, &pl), HANDOFF_ERR_PARK);
    CHECK_EQ_INT(pl.fail_leg, 2);

    /* handoff_plan_home alone: bad arguments */
    handoff_leg_t leg;
    memset(&leg, 0, sizeof leg);
    leg.obj = &w.gear;
    leg.base = g_t.room[0].dock;
    leg.obstacles = w.obs;
    leg.n_obstacles = w.n;
    leg.speed_frac = 1.0;
    leg.now_ms = step_ms;
    leg.clock_ctx = &w.clock;
    const double *q = WFS_ARM_PARK_Q;
    handoff_work_t *hw = &g_rw.hand;
    wfs_seg_scratch_t *sc = &g_scratch;
    CHECK_EQ_INT(handoff_plan_home(NULL, hw, sc, q, q, g_h, 100), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_home(&leg, NULL, sc, q, q, g_h, 100), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_home(&leg, hw, NULL, q, q, g_h, 100), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_home(&leg, hw, sc, NULL, q, g_h, 100), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_home(&leg, hw, sc, q, NULL, g_h, 100), HANDOFF_ERR_ARGS);
    CHECK_EQ_INT(handoff_plan_home(&leg, hw, sc, q, q, NULL, 100), HANDOFF_ERR_ARGS);
    leg.n_obstacles = WFS_SEG_MAX_OBSTACLES;               /* no free slot for the object */
    CHECK_EQ_INT(handoff_plan_home(&leg, hw, sc, q, q, g_h, 100), HANDOFF_ERR_ARGS);
}

int main(void) {
    test_parse();
    test_lookup();
    test_drive_and_tray();
    test_object_box();
    test_one_room();
    test_two_rooms();
    test_refusals();
    return UT_DONE();
}
