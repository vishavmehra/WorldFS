// SOURCES: qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c qnx/common/matn.c qnx/common/math3d.c
/* Planner benchmark, host only; NOT part of host-test (run it with `mingw32-make bench-plan`).
 *
 * Runs segments_plan_move on BENCH_REQUESTS seeded pick-and-place requests in the warehouse scene
 * layout. The layout is not written here: bench_scene.gen.h is made from tests/scenes/warehouse.yaml
 * by gen_bench_scene.py, so run that again when the scene changes. An object from a shelf goes
 * into one of the order totes (orders/1042 and so on), a third of them at the fragile speed. A
 * tote that already holds objects takes the new one in its middle if that is free (tote 1042
 * keeps its middle empty), else at its freest spot; an empty tote takes it anywhere inside. The
 * arm starts hovering over the object, over a point of the bench or over a tote. Everything else
 * in the scene is an obstacle, as the referee passes it: the other objects as upright boxes, the
 * shelves and the containers as boxes. The motor is not moved: at 3.1 kg it is over the payload
 * and never reaches the planner. The bench slab is not an obstacle (the arm base stands on it).
 *
 * Prints the success rate, the planning time, the failures by reason, and the trajectory
 * length against WFS_TRAJ_MAX_SAMPLES. Every plan that succeeds is audited too: the speed,
 * acceleration, jerk and range limits at every sample, and the arm against every box except the
 * two supports at every BENCH_AUDIT_STRIDE-th sample.
 *
 * The RRT's time budget is counted in clock reads (a counter clock, 0.05 ms a read), so the
 * results are the same on every run and machine. Planning times are real time on this host
 * and say nothing about QNX. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../qnx/plan/segments.h"
#include "../../qnx/plan/seg_world.h"
#include "../../qnx/plan/ik.h"
#include "math3d.h"
#include "bench_world.h"

#define PI 3.14159265358979323846
#define BENCH_REQUESTS      600
#define BENCH_SEED          20261209ull
#define BENCH_AUDIT_STRIDE  20
/* How far from the middle of an empty tote a destination may be. The hand is 0.25 m wide (its
 * capsule reaches 0.123 m from the tool point along the closing axis) and a tote opens 0.32 m,
 * so a hand that fits inside the walls, with the collision margin, puts the object within a few
 * centimetres of the middle; a destination nearer a wall cannot be reached by any plan. The
 * warehouse scene's destinations are in the middle. -DBENCH_PLACE_RANGE_M=0.12 spreads them over the whole
 * floor to see that. */
#ifndef BENCH_PLACE_RANGE_M
#define BENCH_PLACE_RANGE_M 0.03
#endif
#define SLACK               1e-9
#define MAX_OBS             WFS_SEG_MAX_OBSTACLES

static uint64_t rng_state = BENCH_SEED;
static double rnd(double lo, double hi) {
    rng_state ^= rng_state >> 12; rng_state ^= rng_state << 25; rng_state ^= rng_state >> 27;
    uint64_t x = rng_state * 0x2545F4914F6CDD1Dull;
    return lo + (hi - lo) * ((double)(x >> 11) / 9007199254740992.0);
}

static wfs_seg_scratch_t g_scratch;
/* Planned into a buffer four times the real one, so that a move too long for it is still
 * planned, audited and counted by how many samples it needs; it only counts as a success if it
 * fits WFS_TRAJ_MAX_SAMPLES. */
#define BENCH_BUFFER (4 * WFS_TRAJ_MAX_SAMPLES)
static wfs_traj_sample_t g_out[BENCH_BUFFER];

static double stub_ms(void *ctx) {
    double *t = ctx;
    *t += 0.05;
    return *t;
}

static double real_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return ts.tv_sec * 1e3 + ts.tv_nsec * 1e-6;
}

typedef struct {
    wfs_obb_t      obs[MAX_OBS];
    int            n;
    wfs_object_t   obj;
    wfs_move_req_t rq;
    double         clock;
    int            src, tote, fragile, start_kind;   /* indices: BS_OBJECTS, BS_PLACES */
} request_t;

static int hover_ik(double x, double y, double z, const double *seed, double *q) {
    const double ex[3] = {1, 0, 0};
    wfs_pose_t hover = {{x, y, z}, {1, 0, 0, 0}};
    math3d_make_quat(ex, PI, hover.q);                  /* tool z down */
    return ik_solve_pose(&hover, seed, q, NULL);
}

static void make_request(request_t *r, int k) {
    static const double HOME[7] = {0, 0, 0, -1.57079, 0, 1.57079, -0.7853};
    int src = g_src[(int)rnd(0, g_n_src)];
    const bs_object_t *b = &BS_OBJECTS[src];
    memset(r, 0, sizeof *r);
    r->src = src;
    r->tote = g_tote[(int)rnd(0, g_n_tote)];
    r->fragile = b->fragile || rnd(0, 1) < 0.3;
    double x = b->x + rnd(-0.012, 0.012), y = b->y + rnd(-0.012, 0.012);
    double yaw = rnd(0, PI);
    make_object(&r->obj, 100 + src, b, x, y, yaw);

    add_places(r->obs, &r->n);
    for (int i = 0; i < BS_N_OBJECTS; i++) {            /* everything else in the scene */
        if (i != src) {
            wfs_object_t o;
            make_object(&o, 100 + i, &BS_OBJECTS[i], BS_OBJECTS[i].x, BS_OBJECTS[i].y,
                        BS_OBJECTS[i].yaw);
            add_object_box(r->obs, &r->n, &o);
        }
    }

    /* where it goes: a free spot of a tote that holds things, anywhere inside an empty one */
    const bs_place_t *c = &BS_PLACES[r->tote];
    double reach = reach_of(b), dx, dy, dyaw = rnd(0, 1) < 0.5 ? yaw : rnd(0, PI);
    if (tote_holds_objects(r->tote)) {
        freest_spot(r->tote, reach, &dx, &dy);
        dx += rnd(-0.004, 0.004);
        dy += rnd(-0.004, 0.004);
    } else {
        double mx, my;
        inner_range(c, reach, &mx, &my);
        mx = fmin(mx, BENCH_PLACE_RANGE_M);
        my = fmin(my, BENCH_PLACE_RANGE_M);
        dx = c->x + rnd(-mx, mx);
        dy = c->y + rnd(-my, my);
    }
    bs_object_t at = *b;
    at.place = r->tote;
    wfs_object_t at_dest;
    make_object(&at_dest, 0, &at, dx, dy, dyaw);

    wfs_move_req_t *rq = &r->rq;
    rq->req_id = (uint32_t)(k + 1);
    rq->dest_id = (uint32_t)(3 + r->tote);
    rq->obj = &r->obj;
    rq->dest = at_dest.pose;
    rq->obstacles = r->obs;
    rq->n_obstacles = r->n;
    rq->pick_support = g_support[b->place];
    rq->place_support = g_support[r->tote];             /* the tote's floor */
    rq->speed_frac = r->fragile ? WFS_FRAGILE_SPEED_FRAC : 1.0;
    rq->now_ms = stub_ms;
    rq->clock_ctx = &r->clock;

    /* the arm: at PARK (six in ten: that is where it rests between moves), else over the
     * object, over a spot of the bench, or over a tote */
    r->start_kind = rnd(0, 1) < 0.6 ? 3 : (int)rnd(0, 3);
    int ok = 0;
    if (r->start_kind == 3) {
        memcpy(rq->q_start, WFS_ARM_PARK_Q, sizeof WFS_ARM_PARK_Q);
        return;
    }
    if (r->start_kind == 1) {
        ok = hover_ik(rnd(0.25, 0.50), rnd(-0.30, 0.30), rnd(0.30, 0.45), HOME, rq->q_start) == 0;
    } else if (r->start_kind == 2) {
        const bs_place_t *t = &BS_PLACES[g_tote[(int)rnd(0, g_n_tote)]];
        ok = hover_ik(t->x, t->y, 0.35, HOME, rq->q_start) == 0;
    }
    if (!ok) {
        r->start_kind = 0;
        hover_ik(x, y, 0.40, HOME, rq->q_start);
    }
}

/* Sampled-limit violations: speed, acceleration, jerk, speed between samples, joint range. The
 * move runs at the referee's factor up to the sample idx_home (the retreat), the way home to
 * PARK after it at normal speed. */
static int limit_violations(int n, double move_frac, int idx_home) {
    const double dt = WFS_CTRL_PERIOD_US * 1e-6;
    int bad = 0;
    for (int k = 0; k < n; k++) {
        const wfs_traj_sample_t *s = &g_out[k];
        const double frac = k <= idx_home ? move_frac : 1.0;
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double v_lim = frac * WFS_TRAJ_SPEED_FRAC * WFS_ARM_QD_MAX[j];
            double a_lim = frac * WFS_TRAJ_ACC_FRAC * WFS_ARM_QDD_MAX[j];
            bad += !(fabs(s->qd[j]) <= v_lim + SLACK);
            bad += !(fabs(s->qdd[j]) <= a_lim + SLACK);
            bad += !(s->q[j] >= WFS_ARM_Q_MIN[j] && s->q[j] <= WFS_ARM_Q_MAX[j]);
            if (k + 1 < n) {
                const wfs_traj_sample_t *t = &g_out[k + 1];
                bad += !(fabs((t->qdd[j] - s->qdd[j]) / dt) <= WFS_ARM_QDDD_MAX[j] + SLACK);
                bad += !(fabs((t->q[j] - s->q[j]) / dt) <= v_lim + SLACK);
            }
        }
    }
    return bad;
}

static double g_min_clear = 1e9;       /* smallest clearance to a box over the audited samples */
static double g_min_clear_place = 1e9; /* the same from the hover above the place to the retreat */

/* The first audited sample (1-based) at which the arm touches a box other than the two supports,
 * the object in the hand between the grasp and the release, the object once down (a box) after
 * the retreat; 0 if there is none. From the hover above the place to the retreat the margin is
 * WFS_SEG_PLACE_MARGIN_M and the object in the hand is its bounding box, as the planner checks
 * the lowering and the retreat (segments.h); everywhere else the margin is the usual one and the
 * object a capsule. */
static int first_collision(const request_t *r, const wfs_move_plan_t *pl, int n) {
    wfs_obb_t others[MAX_OBS];
    int m = 0;
    for (int i = 0; i < r->n; i++) {
        if (i != r->rq.pick_support && i != r->rq.place_support) {
            others[m++] = r->obs[i];
        }
    }
    wfs_capsule_t held;
    wfs_held_box_t held_box;
    if (collide_make_held_capsule(&r->obj, &pl->tool_pick, &held) != 0 ||
        collide_make_held_box(&r->obj, &pl->tool_pick, &held_box) != 0) {
        return 1;
    }
    wfs_pose_t inv_pick, in_hand, at_place;
    wfs_obb_t placed;
    math3d_invert_pose(&pl->tool_pick, &inv_pick);
    math3d_compose_pose(&inv_pick, &r->obj.pose, &in_hand);
    math3d_compose_pose(&pl->tool_place, &in_hand, &at_place);
    seg_object_box(&r->obj, &at_place, &placed);
    for (int k = 0; k < n; k += BENCH_AUDIT_STRIDE) {
        wfs_pose_t f[WFS_KIN_NFRAMES];
        kin_compute_frames(g_out[k].q, f);
        int carrying = k >= pl->idx_grasped && k < pl->idx_released;
        int cnt = m;
        if (k > pl->idx_home) {
            others[cnt++] = placed;
        }
        double clear = 1e9;
        int place = k >= pl->idx_place_app && k <= pl->idx_home;
        int e = collide_check_arm_with(f, carrying && !place ? &held : NULL,
                                       carrying && place ? &held_box : NULL, others, cnt, NULL,
                                       place ? WFS_SEG_PLACE_MARGIN_M : WFS_COLLISION_MARGIN_M,
                                       &clear);
        if (place) {
            g_min_clear_place = fmin(g_min_clear_place, clear);
        } else {
            g_min_clear = fmin(g_min_clear, clear);
        }
        if (e != 0) {
            return k + 1;
        }
    }
    return 0;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* Nearest-rank percentile of v[0..n-1] (sorted in place). */
static double pct(double *v, int n, double p) {
    if (n == 0) {
        return 0.0;
    }
    qsort(v, (size_t)n, sizeof *v, cmp_double);
    int i = (int)ceil(p * n) - 1;
    return v[i < 0 ? 0 : i];
}

static const char *step_name(int step) {
    static const char *const NAMES[WFS_SEG_N_STEPS] = {
        "pick IK", "descent to the grasp", "rise with the object", "place IK",
        "lowering to the place", "retreat", "RRT to the approach", "RRT carry",
        "RRT way home to PARK"};
    return step >= 0 && step < WFS_SEG_N_STEPS ? NAMES[step] : "-";
}

static const char *reason(int code) {
    switch (code) {
    case WFS_SEG_ERR_ARGS:    return "ARGS    bad request";
    case WFS_SEG_ERR_GRASP:   return "GRASP   no grasp the gripper can make";
    case WFS_SEG_ERR_IK:      return "IK      a stage pose is unreachable";
    case WFS_SEG_ERR_BLOCKED: return "BLOCKED a stage pose or straight stage in collision";
    case WFS_SEG_ERR_NO_PATH: return "NO_PATH the RRT found no way";
    case WFS_SEG_ERR_TRAJ:    return "TRAJ    does not fit the sample buffer";
    case WFS_SEG_ERR_SUPPORT: return "SUPPORT destination stands on an object of unknown height";
    default:                  return "other";
    }
}

/* The audit of one plan: the limits at every sample, the arm against every box. */
static void audit(int k, const request_t *r, const wfs_move_plan_t *pl, int n, int *lim_bad,
                  int *col_bad) {
    *lim_bad += limit_violations(n, r->rq.speed_frac, pl->idx_home) != 0;
    int hit = first_collision(r, pl, n);
    if (hit) {
        (*col_bad)++;
        printf("audit: request %3d  %-10s -> %-11s the arm touches a box at sample %d of "
               "%d (grasped at %d, released at %d)\n", k,
               BS_OBJECTS[r->src].name, BS_PLACES[r->tote].name, hit - 1, n,
               pl->idx_grasped, pl->idx_released);
    }
}

int main(void) {
    static double t_all[BENCH_REQUESTS], t_ok[BENCH_REQUESTS], n_ok[BENCH_REQUESTS];
    static int by_code[8], by_obj_total[BS_N_OBJECTS], by_obj_fail[BS_N_OBJECTS];
    static int by_tote_total[BS_N_PLACES], by_tote_fail[BS_N_PLACES], by_step[WFS_SEG_N_STEPS];
    static int by_start_total[4], by_start_fail[4];
    int ok = 0, n_ok_normal = 0, n_normal = 0, n_ok_fragile = 0, n_fragile = 0;
    static double n_need[BENCH_REQUESTS];
    int lim_bad = 0, col_bad = 0, shown = 0, n_planned = 0;
    int n_long = 0, long_fragile = 0, n_recovered = 0;
    read_scene();
    printf("WorldFS planner benchmark: %d requests, seed %llu, warehouse scene layout "
           "(tests/scenes/warehouse.yaml)\n", BENCH_REQUESTS, (unsigned long long)BENCH_SEED);
    printf("Planning times are measured on host, not QNX.\n");
    printf("Moved: %d shelf objects (the others over the %.1f kg payload are left out), "
           "into %d order totes.\n\n", g_n_src, WFS_ARM_PAYLOAD_KG, g_n_tote);
    for (int k = 0; k < BENCH_REQUESTS; k++) {
        static request_t r;
        make_request(&r, k);
        wfs_move_plan_t pl;
        double t0 = real_ms();
        int n = segments_plan_move(&r.rq, &g_scratch, g_out, BENCH_BUFFER, &pl);
        const int planned = n > 0;
        if (planned) {
            n_need[n_planned++] = n;
        }
        t_all[k] = real_ms() - t0;
        by_obj_total[r.src]++;
        by_tote_total[r.tote]++;
        by_start_total[r.start_kind]++;
        if (r.fragile) {
            n_fragile++;
        } else {
            n_normal++;
        }
        if (planned) {
            audit(k, &r, &pl, n, &lim_bad, &col_bad);
        }
        if (planned && n > WFS_TRAJ_MAX_SAMPLES) {
            n_long++;
            /* segments_plan_move tries the next grasp when one does not fit; the first plan above
             * only had the room to be audited. Plan again in the real buffer. */
            long_fragile += r.fragile;
            wfs_move_plan_t p2;
            double t1 = real_ms();
            int n2 = segments_plan_move(&r.rq, &g_scratch, g_out, WFS_TRAJ_MAX_SAMPLES, &p2);
            t_all[k] += real_ms() - t1;
            if (n2 > 0) {
                n_recovered++;
                pl = p2;
                n = n2;
                audit(k, &r, &pl, n, &lim_bad, &col_bad);
            }
        }
        const int fits = n > 0 && n <= WFS_TRAJ_MAX_SAMPLES;
        if (fits) {
            ok++;
            if (r.fragile) {
                n_ok_fragile++;
            } else {
                n_ok_normal++;
            }
            t_ok[ok - 1] = t_all[k];
            n_ok[ok - 1] = n;
        } else {
            if (planned) {
                n = WFS_SEG_ERR_TRAJ;                   /* planned, but longer than the buffer */
            }
            by_code[-n]++;
            by_obj_fail[r.src]++;
            by_tote_fail[r.tote]++;
            by_start_fail[r.start_kind]++;
            if (pl.fail_step >= 0) {
                by_step[pl.fail_step]++;
            }
            if (shown++ < 12) {
                printf("failed: request %3d  %-10s -> %-11s %-7s start %d  %s\n", k,
                       BS_OBJECTS[r.src].name, BS_PLACES[r.tote].name,
                       r.fragile ? "fragile" : "normal", r.start_kind, reason(n));
            }
        }
    }
    if (shown) {
        printf("\n");
    }
    printf("success: %d of %d (%.1f %%)   normal %d of %d, fragile %d of %d\n", ok, BENCH_REQUESTS,
           100.0 * ok / BENCH_REQUESTS, n_ok_normal, n_normal, n_ok_fragile, n_fragile);
    printf("planning time per request, all requests (measured on host, not QNX): "
           "p50 %.1f ms, p95 %.1f ms, max %.1f ms\n",
           pct(t_all, BENCH_REQUESTS, 0.50), pct(t_all, BENCH_REQUESTS, 0.95),
           pct(t_all, BENCH_REQUESTS, 1.0));
    printf("planning time per request, successes only (measured on host, not QNX): "
           "p50 %.1f ms, p95 %.1f ms, max %.1f ms\n",
           pct(t_ok, ok, 0.50), pct(t_ok, ok, 0.95), pct(t_ok, ok, 1.0));
    double smax = pct(n_ok, ok, 1.0), s95 = pct(n_ok, ok, 0.95), s50 = pct(n_ok, ok, 0.50);
    printf("trajectory samples of the successes (1 ms each): p50 %.0f, p95 %.0f (%.0f %% of "
           "WFS_TRAJ_MAX_SAMPLES), max %.0f (%.0f %%), buffer %d\n", s50, s95,
           100.0 * s95 / WFS_TRAJ_MAX_SAMPLES, smax, 100.0 * smax / WFS_TRAJ_MAX_SAMPLES,
           WFS_TRAJ_MAX_SAMPLES);
    printf("planned at all: %d of %d (%.1f %%); %d of them need more than the buffer "
           "(%d of those fragile)\n", n_planned, BENCH_REQUESTS,
           100.0 * n_planned / BENCH_REQUESTS, n_long, long_fragile);
    printf("of those, %d plan in the buffer with another grasp (the real planner tries the next "
           "one when a plan is too long)\n", n_recovered);
    printf("samples needed by every planned move: p50 %.0f, p95 %.0f, max %.0f (buffer %d)\n",
           pct(n_need, n_planned, 0.50), pct(n_need, n_planned, 0.95),
           pct(n_need, n_planned, 1.0), WFS_TRAJ_MAX_SAMPLES);
    printf("failures by reason:\n");
    for (int c = 1; c < 8; c++) {
        if (by_code[c]) {
            printf("  %3d  %s\n", by_code[c], reason(-c));
        }
    }
    if (ok == BENCH_REQUESTS) {
        printf("  none\n");
    }
    printf("failures by the step they got furthest to:\n");
    for (int i = 0; i < WFS_SEG_N_STEPS; i++) {
        if (by_step[i]) {
            printf("  %3d  %s\n", by_step[i], step_name(i));
        }
    }
    printf("failures by object:\n");
    for (int i = 0; i < g_n_src; i++) {
        int o = g_src[i];
        printf("  %-12s %3d of %3d failed\n", BS_OBJECTS[o].name, by_obj_fail[o], by_obj_total[o]);
    }
    printf("failures by tote:\n");
    for (int i = 0; i < g_n_tote; i++) {
        int t = g_tote[i];
        printf("  %-12s %3d of %3d failed\n", BS_PLACES[t].name, by_tote_fail[t], by_tote_total[t]);
    }
    printf("failures by where the arm starts:\n");
    static const char *const START[4] = {"over the object", "over the bench",
                                         "over a tote", "at PARK"};
    for (int i = 3; i >= 0; i--) {
        printf("  %-16s %3d of %3d failed\n", START[i], by_start_fail[i],
               by_start_total[i]);
    }
    printf("audit of the %d planned moves (those too long for the buffer included): %d broke a "
           "speed, acceleration, jerk or range limit; %d touched a box (every %dth sample)\n",
           n_planned, lim_bad, col_bad, BENCH_AUDIT_STRIDE);
    printf("smallest clearance of the arm to a box over the audited samples: %.1f mm "
           "(margin %.0f mm)\n", 1e3 * g_min_clear, 1e3 * WFS_COLLISION_MARGIN_M);
    printf("the same from the hover above the place to the retreat, the object in the hand a box: "
           "%.1f mm (margin %.0f mm)\n", 1e3 * g_min_clear_place, 1e3 * WFS_SEG_PLACE_MARGIN_M);
    return (lim_bad || col_bad) ? 1 : 0;
}
