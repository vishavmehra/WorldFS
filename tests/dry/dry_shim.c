/* tests/dry/dry_shim.c -- host-only glue for the dry-run harness (tests/dry/dry_move.py).
 *
 * Built into one shared library with the real planner (qnx/plan) and the real referee
 * (qnx/referee). It is NOT part of any QNX process. It gives ctypes what is awkward to get
 * from Python: a clock for the planner's search budget, a flat call into referee_judge, the
 * sizes of the C structs (so the Python mirrors can be checked) and two diagnostics that say
 * where a plan stopped.
 */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "checks.h"

/* The planner's own file, so the diagnostics below can call its static stage functions and
 * report the exact stage that refused. Nothing in segments.c is changed. */
#include "../../qnx/plan/segments.c"
#include "arm_capsules.gen.h"

#define DRY_STAGES 6

/* The planner grew support-aware contact stages (collide_check_arm_contact and friends) after
 * its first merge. dry_native.py defines DRY_HAVE_CONTACT when collide.h declares them, so the
 * diagnostics below read the same whichever planner is in the tree. */
#ifndef DRY_HAVE_CONTACT
#define DRY_HAVE_CONTACT 0
#endif

/* Height of the highest point of an oriented box, bench frame. */
static double dry_box_top_z(const wfs_obb_t *b) {
    double R[3][3], top = b->pose.p[2];
    math3d_mat3_from_quat(b->pose.q, R);
    for (int i = 0; i < 3; i++) {
        top += fabs(R[2][i]) * b->half[i];
    }
    return top;
}

typedef struct {
    int    err;                          /* attempt_grasp: 0 = whole plan, else WFS_SEG_ERR_*  */
    int    stage;                        /* the stage that failed: 0 grasp/IK, 1..6 segments   */
    int    ik_ok;                        /* all six stage poses reached by IK                  */
    int    _pad0;
    double width_m, yaw_rad, depth_m;    /* the grasp                                          */
    wfs_pose_t tool;                     /* tool pose at the grasp                             */
    double q[DRY_STAGES][WFS_ARM_NJOINTS]; /* approach, grasp, lift, place_app, place, retreat */
} dry_attempt_t;

/* Milliseconds from a wall clock; only differences are used (rrt.h). */
double dry_now_ms(void *ctx) {
    (void)ctx;
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == 0) {
        return 0.0;
    }
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

/* sizeof of the structs the Python side mirrors, by name; 0 for an unknown name. */
size_t dry_size_of(const char *name) {
    static const struct { const char *name; size_t size; } T[] = {
        {"wfs_obb_t", sizeof(wfs_obb_t)},
        {"wfs_move_req_t", sizeof(wfs_move_req_t)},
        {"wfs_move_plan_t", sizeof(wfs_move_plan_t)},
        {"wfs_seg_scratch_t", sizeof(wfs_seg_scratch_t)},
        {"dry_attempt_t", sizeof(dry_attempt_t)},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        if (strcmp(name, T[i].name) == 0) {
            return T[i].size;
        }
    }
    return 0;
}

/* The warehouse's three user groups, as numbers (docs/walkthrough.md 1.3). The rules file names groups; the
 * request carries numbers; this table is the stand-in for /etc/group. */
#define DRY_GID_MOVER      1000u
#define DRY_GID_SUPERVISOR 2000u
#define DRY_GID_OPERATOR   3000u

static wfs_rules_t g_rules;
static int g_rules_loaded;

static int dry_gid_is_named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return (gid == DRY_GID_MOVER && strcmp(name, "mover") == 0) ||
           (gid == DRY_GID_SUPERVISOR && strcmp(name, "supervisor") == 0) ||
           (gid == DRY_GID_OPERATOR && strcmp(name, "operator") == 0);
}

/* Parses the site rules (the text of data/site.rules). Returns 0, or the 1-based line of the
 * first bad line (-1 when the whole text is at fault). */
int dry_rules_load(const char *text, size_t len) {
    wfs_rules_error_t err = {0, 0};
    if (rules_parse(text, len, &g_rules, &err) != 0) {
        g_rules_loaded = 0;
        return err.line != 0 ? (int)err.line : -1;
    }
    g_rules_loaded = 1;
    return 0;
}

/* errno value of a name, as the C headers the referee was built with define it; -1 unknown. */
int dry_errno(const char *name) {
    static const struct { const char *name; int value; } T[] = {
        {"EPERM", EPERM}, {"ENOENT", ENOENT}, {"EACCES", EACCES}, {"EBUSY", EBUSY},
        {"EFBIG", EFBIG}, {"ENOSPC", ENOSPC}, {"ESTALE", ESTALE}, {"EINVAL", EINVAL},
        {"EROFS", EROFS}, {"ENOTEMPTY", ENOTEMPTY}, {"EIO", EIO}, {"EAGAIN", EAGAIN},
        {"ENOTSUP", ENOTSUP}, {"EEXIST", EEXIST}, {"EMLINK", EMLINK},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        if (strcmp(name, T[i].name) == 0) {
            return T[i].value;
        }
    }
    return -1;
}

/* The referee's verdict on moving object_id into dst_id, as the tree would ask for it: moves
 * are allowed (act = 1), nobody holds a lock. The site rules are the ones loaded by
 * dry_rules_load, or none. The caller is uid with gid and the group list. placement gets the
 * object's resting pose as p[3], q[4]; *speed_frac the allowed fraction of normal speed.
 * Returns the errno (0 approved); check and why are filled for a refusal. */
int dry_judge(const wfs_scene_t *scene, uint32_t object_id, uint32_t dst_id, uint64_t now_ns,
              uint32_t uid, uint32_t gid, const uint32_t *groups, uint32_t ngroups,
              double placement[7], double *speed_frac, char *check, size_t check_len, char *why,
              size_t why_len) {
    static placement_grid_t grid;
    referee_request_t rq;
    referee_verdict_t v;
    memset(&rq, 0, sizeof rq);
    wfs_hdr_init(&rq.msg.hdr, WFS_MSG_JUDGE_REQ, 1);
    rq.msg.object_id = object_id;
    rq.msg.dst_id = dst_id;
    rq.msg.uid = uid;
    rq.msg.gid = gid;
    for (uint32_t i = 0; i < ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        rq.msg.groups[rq.msg.ngroups++] = groups[i];
    }
    rq.world.act = 1;
    rq.gid_is_named = dry_gid_is_named;
    int err = referee_judge(scene, &rq, now_ns, g_rules_loaded ? &g_rules : NULL, &grid, &v);
    memcpy(placement, v.placement.p, 3 * sizeof(double));
    memcpy(placement + 3, v.placement.q, 4 * sizeof(double));
    *speed_frac = v.speed_frac;
    if (check_len > 0) {
        strncpy(check, v.check, check_len - 1);
        check[check_len - 1] = '\0';
    }
    if (why_len > 0) {
        strncpy(why, v.why, why_len - 1);
        why[why_len - 1] = '\0';
    }
    return err;
}

/* ---- Diagnostics: where a plan stopped ---------------------------------------------------- */

/* Tries every grasp candidate the way segments_plan_move does, but reports each one in out[]
 * (room for WFS_GRASP_CANDIDATES). Returns the number of candidates. */
int dry_diagnose(const wfs_move_req_t *rq, wfs_seg_scratch_t *s, dry_attempt_t *out) {
    wfs_grasp_t g[WFS_GRASP_CANDIDATES];
    wfs_pose_t tool0;
    double ey[3] = {0, 1, 0}, y[3];
    kin_compute_tool(rq->q_start, &tool0);
    math3d_rotate_v3(tool0.q, ey, y);
    double top = rq->pick_support >= 0 ? dry_box_top_z(&rq->obstacles[rq->pick_support])
                                       : -HUGE_VAL;
#if DRY_HAVE_CONTACT
    int n = grasp_list_candidates_on(rq->obj, atan2(y[1], y[0]), top, g);
#else
    (void)top;
    int n = grasp_list_candidates(rq->obj, atan2(y[1], y[0]), g);
#endif
    for (int i = 0; i < n; i++) {
        seg_stages_t st;
        seg_attempt_t at = {0};
        dry_attempt_t *o = &out[i];
        memset(&st, 0, sizeof st);
        memset(o, 0, sizeof *o);
        o->err = attempt_grasp(rq, s, &g[i], &at);
        o->stage = at.stage;
        o->ik_ok = stages_solve(rq, &g[i], &st) == 0;
        o->width_m = g[i].width_m;
        o->yaw_rad = g[i].yaw_rad;
        o->depth_m = g[i].depth_m;
        o->tool = g[i].tool;
        const double *qs[DRY_STAGES] = {st.q_app, st.q_gr, st.q_lift, st.q_papp, st.q_pl,
                                        st.q_ret};
        for (int k = 0; k < DRY_STAGES; k++) {
            memcpy(o->q[k], qs[k], sizeof o->q[k]);
        }
    }
    return n;
}

static void place_cap(const wfs_pose_t *T, const wfs_arm_capsule_def_t *def,
                      wfs_capsule_t *c) {
    math3d_apply_pose(T, def->a, c->a);
    math3d_apply_pose(T, def->b, c->b);
    c->r = def->r;
}

/* Clearance of the arm at q to each obstacle alone (negative: overlapping), the held object
 * included when tool_pick is given. Obstacle `support` (or -1) is the contact surface: it is
 * measured against the links only. dist[0..n-1] are the obstacles (1e9 for the support),
 * dist[n] the clearance of the links to the support, dist[n+1] the lowest fingertip height
 * above the support's top (1e9 with no support). part[i] says which capsule is nearest to
 * obstacle i: 1..WFS_ARM_NCAPSULES-1 as in arm_capsules.gen.h, WFS_ARM_NCAPSULES for the
 * held object. extra[0] is the smallest clearance between parts of the arm (self collision),
 * extra[1] the smallest distance of any joint to its limit. Part and dist[i] follow the
 * capsule-box distance alone, so for an obstacle the contact stages treat specially they are
 * an indication, not the planner's own number. */
void dry_clearances(const double q[WFS_ARM_NJOINTS], const wfs_object_t *obj,
                    const wfs_pose_t *tool_pick, const wfs_obb_t *obs, int n, int support,
                    double *dist, int *part, double extra[2]) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    wfs_capsule_t held, cap[WFS_ARM_NCAPSULES];
    const wfs_capsule_t *hp = NULL;
    kin_compute_frames(q, f);
    extra[0] = 1e9;
    collide_check_self(f, &extra[0]);
    extra[1] = 1e9;
    for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
        extra[1] = fmin(extra[1], fmin(q[j] - WFS_ARM_Q_MIN[j], WFS_ARM_Q_MAX[j] - q[j]));
    }
    if (tool_pick != NULL && collide_make_held_capsule(obj, tool_pick, &held) == 0) {
        hp = &held;
    }
    for (int k = 0; k < WFS_ARM_NCAPSULES; k++) {
        place_cap(&f[WFS_ARM_CAPSULES[k].frame], &WFS_ARM_CAPSULES[k], &cap[k]);
    }
    for (int i = 0; i < n; i++) {
        double d = 1e9;
        part[i] = -1;
        if (i != support) {
#if DRY_HAVE_CONTACT
            collide_check_arm_contact(f, hp, &obs[i], 1, NULL, &d);
#else
            collide_check_arm_held(f, hp, &obs[i], 1, &d);
#endif
            double best = 1e9;
            for (int k = 1; k <= WFS_ARM_NCAPSULES; k++) {     /* the base never moves */
                double c = k < WFS_ARM_NCAPSULES ? collide_clear_capsule_box(&cap[k], &obs[i])
                           : hp ? collide_clear_capsule_box(hp, &obs[i]) : 1e9;
                if (c < best) {
                    best = c;
                    part[i] = k;
                }
            }
        }
        dist[i] = d;
    }
    dist[n] = 1e9;
    dist[n + 1] = 1e9;
    if (support >= 0) {
        double d = 1e9;
#if DRY_HAVE_CONTACT
        collide_check_arm_contact(f, hp, NULL, 0, &obs[support], &d);
        dist[n + 1] = collide_lowest_finger_z(f) - dry_box_top_z(&obs[support]);
#else
        collide_check_arm_held(f, hp, &obs[support], 1, &d);
#endif
        dist[n] = d;
    }
}
