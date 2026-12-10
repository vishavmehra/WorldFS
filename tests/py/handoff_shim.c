/* tests/py/handoff_shim.c -- host stand-in that lets Python call the real planner for two arms and
 * for rooms (tests/py/test_handoff_sim.py).
 *
 * Built with the REAL qnx/plan/handoff.c, rooms.c, segments.c and the rest of the planner into a
 * shared library. Everything crosses as flat arrays of doubles; the planner's trajectory samples
 * are written straight into the caller's arrays (a wfs_traj_sample_t is 22 doubles, no padding).
 * The clock the planner's time budget reads is a counter, so a run is the same on every machine.
 * Not part of the QNX build. */
#include <stddef.h>
#include <string.h>

#include "../../qnx/plan/handoff.h"
#include "../../qnx/plan/rooms.h"
#include "../../qnx/referee/actuate.h"

static wfs_seg_scratch_t g_scratch;
static handoff_work_t    g_hand;
static rooms_work_t      g_rooms_work;
static rooms_table_t     g_table;
static wfs_obb_t         g_obs[WFS_SEG_MAX_OBSTACLES];
static wfs_object_t      g_obj;
static double            g_clock;

static double tick_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

/* The Python side checks its mirrors against these answers. */
size_t shim_size_of(int what) {
    switch (what) {
    case 0: return sizeof(wfs_traj_sample_t);
    case 1: return sizeof(wfs_actuator_t);
    case 2: return sizeof(wfs_actuators_t);
    default: return 0;
    }
}

int shim_const(int what) {
    switch (what) {
    case 0: return ACTUATE_KIND_DOOR;
    case 1: return ACTUATE_KIND_POWER;
    case 2: return ACTUATE_DOOR_CLOSED;
    case 3: return ACTUATE_DOOR_OPEN;
    case 4: return ACTUATE_DOOR_MOVING;
    case 5: return ACTUATE_POWER_OFF;
    case 6: return ACTUATE_POWER_ON;
    case 7: return ACTUATE_MAX;
    default: return -1;
    }
}

static void pose_in(const double *a, wfs_pose_t *p) {   /* x y z qw qx qy qz */
    memcpy(p->p, a, 3 * sizeof(double));
    memcpy(p->q, a + 3, 4 * sizeof(double));
}

static int world_in(const double *obs, int n_obs, const double *obj) {
    if (n_obs < 0 || n_obs > WFS_SEG_MAX_OBSTACLES) {
        return -1;
    }
    for (int i = 0; i < n_obs; i++) {                    /* x y z qw qx qy qz hx hy hz */
        pose_in(obs + 10 * i, &g_obs[i].pose);
        memcpy(g_obs[i].half, obs + 10 * i + 7, 3 * sizeof(double));
    }
    memset(&g_obj, 0, sizeof g_obj);                     /* id shape sx sy sz x y z qw qx qy qz */
    g_obj.id = (uint32_t)obj[0];
    g_obj.shape = (uint32_t)obj[1];
    memcpy(g_obj.size, obj + 2, 3 * sizeof(double));
    pose_in(obj + 5, &g_obj.pose);
    g_clock = 0.0;
    return 0;
}

/* Two arms. sup = {pick, relay, place} indices into obs. counts = {n_a, n_park, n_b, fail_leg}.
 * Returns the planner's code (0 on success). */
int shim_handoff(const double *obs, int n_obs, const double *obj, const double *relay,
                 const double *dest, const int *sup, const double *base_a, const double *base_b,
                 const double *q_a, const double *q_b, double *out_a, double *out_park,
                 double *out_b, int cap, int *counts) {
    handoff_req_t rq;
    handoff_plan_t pl;
    if (world_in(obs, n_obs, obj) != 0) {
        return HANDOFF_ERR_ARGS;
    }
    memset(&rq, 0, sizeof rq);
    rq.req_id = 1;
    rq.relay_id = 5;
    rq.dest_id = 3;
    rq.obj = &g_obj;
    pose_in(relay, &rq.relay);
    pose_in(dest, &rq.dest);
    rq.obstacles = g_obs;
    rq.n_obstacles = n_obs;
    rq.pick_support = sup[0];
    rq.relay_support = sup[1];
    rq.place_support = sup[2];
    pose_in(base_a, &rq.arm_a.base);
    pose_in(base_b, &rq.arm_b.base);
    memcpy(rq.arm_a.q_start, q_a, sizeof rq.arm_a.q_start);
    memcpy(rq.arm_b.q_start, q_b, sizeof rq.arm_b.q_start);
    rq.speed_frac = 1.0;
    rq.now_ms = tick_ms;
    rq.clock_ctx = &g_clock;
    handoff_out_t out = { (wfs_traj_sample_t *)out_a, cap, (wfs_traj_sample_t *)out_park, cap,
                          (wfs_traj_sample_t *)out_b, cap };
    int rc = handoff_plan_move(&rq, &g_hand, &g_scratch, &out, &pl);
    counts[0] = pl.n_a;
    counts[1] = pl.n_park;
    counts[2] = pl.n_b;
    counts[3] = pl.fail_leg;
    return rc;
}

/* The rooms file. Fills docks with x, y, yaw_rad per room; returns the number of rooms, or the
 * negative errno of the parser. */
int shim_rooms_parse(const char *text, int len, double *docks, int max) {
    int rc = rooms_parse(text, (size_t)len, &g_table, NULL, 0);
    if (rc != 0) {
        return -rc;
    }
    for (int i = 0; i < (int)g_table.n && i < max; i++) {
        docks[3 * i] = g_table.room[i].x_m;
        docks[3 * i + 1] = g_table.room[i].y_m;
        docks[3 * i + 2] = g_table.room[i].yaw_rad;
    }
    return (int)g_table.n;
}

/* The drive between two docks of the parsed table: back, dist, turn before, turn after, time. */
int shim_rooms_drive(int from, int to, double *out5) {
    rooms_drive_t d;
    int rc = rooms_drive(&g_table, from, to, &d);
    out5[0] = d.back_m;
    out5[1] = d.dist_m;
    out5[2] = d.turn_before_rad;
    out5[3] = d.turn_after_rad;
    out5[4] = d.time_s;
    return rc;
}

/* A move between rooms of the parsed table. sup = {pick, place}; counts = {n_a, n_home, n_b,
 * fail_leg, cross}. */
int shim_rooms_plan(const double *obs, int n_obs, const double *obj, const double *dest,
                    const int *sup, int from, int to, const double *q_start, double *out_a,
                    double *out_home, double *out_b, int cap, int *counts) {
    rooms_req_t rq;
    rooms_plan_t pl;
    if (world_in(obs, n_obs, obj) != 0) {
        return HANDOFF_ERR_ARGS;
    }
    memset(&rq, 0, sizeof rq);
    rq.req_id = 1;
    rq.dest_id = 3;
    rq.obj = &g_obj;
    pose_in(dest, &rq.dest);
    rq.obstacles = g_obs;
    rq.n_obstacles = n_obs;
    rq.pick_support = sup[0];
    rq.place_support = sup[1];
    rq.from_room = from;
    rq.to_room = to;
    memcpy(rq.q_start, q_start, sizeof rq.q_start);
    rq.speed_frac = 1.0;
    rq.now_ms = tick_ms;
    rq.clock_ctx = &g_clock;
    handoff_out_t out = { (wfs_traj_sample_t *)out_a, cap, (wfs_traj_sample_t *)out_home, cap,
                          (wfs_traj_sample_t *)out_b, cap };
    int rc = rooms_plan_move(&g_table, &rq, &g_rooms_work, &g_scratch, &out, &pl);
    counts[0] = pl.n_a;
    counts[1] = pl.n_home;
    counts[2] = pl.n_b;
    counts[3] = pl.fail_leg;
    counts[4] = pl.cross;
    return rc;
}
