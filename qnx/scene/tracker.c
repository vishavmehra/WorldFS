/* qnx/scene/tracker.c -- see tracker.h. Pure logic: no OS calls, no allocation. */
#include "tracker.h"

#include <math.h>
#include <string.h>

#include "../eyes/sanitize.h"
#include "config.h"
#include "math3d.h"

#define NS_PER_S 1e9

static double elapsed_s(uint64_t now, uint64_t then) {
    return now > then ? (double)(now - then) / NS_PER_S : 0.0;   /* a clock step back is 0 s */
}

/* The class text of a detection, made safe the way a name is (sanitize_label): "Solvent",
 * "SOLVENT", "solvent " and "solvent" + ESC all become "solvent", so a rule on class=solvent
 * holds. The source may come from an untrusted coprocessor. Returns the length; 0 means nothing
 * usable, and dst is "" (the tracker reads that as "no label"). */
static size_t sanitize_class(char dst[WFS_CLASS_LEN], const char src[WFS_CLASS_LEN]) {
    size_t n = 0;
    while (n < WFS_CLASS_LEN && src[n] != '\0') {
        n++;
    }
    return sanitize_label(src, n, dst, WFS_CLASS_LEN);
}

/* A number beyond these is a fault upstream, not an object. They do not gate: they keep every
 * product the tracker, the Kalman update and the mass prior form finite (WFS_DEPTH_MAX_M and
 * WFS_OBJ_MAX_M are far inside them). CONFIG-REQUEST: WFS_TRACK_CENTRE_MAX_M,
 * WFS_TRACK_SIZE_MAX_M. PLACEHOLDER. */
#ifndef WFS_TRACK_CENTRE_MAX_M
#define WFS_TRACK_CENTRE_MAX_M 10.0
#endif
#ifndef WFS_TRACK_SIZE_MAX_M
#define WFS_TRACK_SIZE_MAX_M (4.0 * WFS_OBJ_MAX_M)
#endif

static int in_range(double v, double limit) {
    return isfinite(v) && fabs(v) <= limit;
}

static int size_ok(double v) {
    return isfinite(v) && v >= 0.0 && v <= WFS_TRACK_SIZE_MAX_M;
}

/* Finite and inside the room, size 0 to WFS_TRACK_SIZE_MAX_M (a missing height is det_effective's
 * business), finite confidence. */
static int det_valid(const wfs_detection_t *d) {
    for (int k = 0; k < 3; k++) {
        if (!in_range(d->centre[k], WFS_TRACK_CENTRE_MAX_M) ||
            (!size_ok(d->size[k]) && !(k == 2 && d->height_unknown))) {
            return 0;
        }
    }
    return isfinite(d->confidence);
}

/* A pose to compose with: a position inside the room and a quaternion of about unit length (NaN,
 * inf and zero all fail). A refused pose never reaches the pose maths, so the object keeps the
 * last pose it had. */
static int pose_ok(const wfs_pose_t *p) {
    double n2 = 0.0;
    for (int k = 0; k < 4; k++) {
        n2 += p->q[k] * p->q[k];
    }
    return in_range(p->p[0], WFS_TRACK_CENTRE_MAX_M) && in_range(p->p[1], WFS_TRACK_CENTRE_MAX_M) &&
           in_range(p->p[2], WFS_TRACK_CENTRE_MAX_M) && n2 >= 0.25 && n2 <= 4.0;
}

/* The detection as the tracker uses it: a height the camera did not give becomes the bound
 * WFS_OBJ_MAX_M with the centre half of it above the given bottom, so the bottom stays exact.
 * A sphere is as tall as it is wide, so nothing about it is unknown. */
static void det_effective(const wfs_detection_t *d, wfs_detection_t *e) {
    *e = *d;
    e->height_unknown = d->height_unknown != 0;
    if (!e->height_unknown) {
        return;
    }
    if (d->shape == SHAPE_SPHERE) {
        e->height_unknown = 0;
        e->size[2] = d->size[0];
        e->centre[2] = d->centre[2] + d->size[0];
    } else {
        e->size[2] = WFS_OBJ_MAX_M;
        e->centre[2] = d->centre[2] + 0.5 * WFS_OBJ_MAX_M;
    }
}

static double bottom_z(double centre_z, uint32_t shape, const double size[3]) {
    return centre_z - 0.5 * (shape == SHAPE_SPHERE ? 2.0 * size[2] : size[2]);
}

static int track_eligible(const wfs_track_t *t) {
    return t->used && !t->held && (t->tentative || t->state != ST_LOST);
}

/* ---- Matching ------------------------------------------------------------------------------ */

/* c = w_d*dist + w_s*size_diff + w_c*color_diff, or -1 outside the gate. Size difference is the
 * length of the size-vector difference in metres; colour difference is the RGB distance scaled
 * to 0..1. */
static double pair_cost(const wfs_track_t *t, const wfs_detection_t *d) {
    /* One side's height is a guess and the other's is not (a camera switch): their centres differ
     * by half the guess' error, so compare where each stands and leave the height out of the
     * size difference. Same flag on both sides: the plain comparison. */
    int mixed = t->height_unknown != d->height_unknown;
    double dist = math3d_dist_v3(t->pose.p, d->centre);
    if (mixed) {
        const double a[3] = { t->pose.p[0], t->pose.p[1],
                              bottom_z(t->pose.p[2], t->shape, t->size) };
        const double b[3] = { d->centre[0], d->centre[1],
                              bottom_z(d->centre[2], d->shape, d->size) };
        dist = math3d_dist_v3(a, b);
    }
    if (dist > WFS_TRACK_GATE_M) {
        return -1.0;
    }
    double ds[3];
    math3d_sub_v3(t->size, d->size, ds);
    if (mixed) {
        ds[2] = 0.0;
    }
    double dr = (double)t->color_rgb[0] - (double)d->color_rgb[0];
    double dg = (double)t->color_rgb[1] - (double)d->color_rgb[1];
    double db = (double)t->color_rgb[2] - (double)d->color_rgb[2];
    double color_diff = sqrt(dr * dr + dg * dg + db * db) / (255.0 * sqrt(3.0));
    double c = WFS_TRACK_W_DIST * dist + WFS_TRACK_W_SIZE * math3d_norm_v3(ds) +
               WFS_TRACK_W_COLOR * color_diff;
    return t->pinned && dist <= WFS_TRACK_PIN_GATE_M ? c * WFS_TRACK_PIN_PRIORITY : c;
}

/* Greedy assignment, lowest cost first. det_of[i] = matched detection or -1; taken[j] is set for
 * matched detections (and was pre-set by the caller for invalid ones). */
static void assign_greedy(wfs_tracker_t *tr, const wfs_detection_t *dets, uint32_t nd,
                          int det_of[WFS_MAX_OBJECTS], uint8_t taken[WFS_MAX_OBJECTS]) {
    for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
        det_of[i] = -1;
        for (uint32_t j = 0; j < nd; j++) {
            tr->cost[i][j] = (float)(track_eligible(&tr->tracks[i]) && !taken[j]
                                         ? pair_cost(&tr->tracks[i], &dets[j]) : -1.0);
        }
    }
    for (;;) {
        int bi = -1, bj = -1;
        float best = 0.0f;
        for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
            if (det_of[i] >= 0) {
                continue;
            }
            for (uint32_t j = 0; j < nd; j++) {
                float c = tr->cost[i][j];
                if (c >= 0.0f && !taken[j] && (bi < 0 || c < best)) {
                    bi = (int)i; bj = (int)j; best = c;   /* strict <: ties keep the lower index */
                }
            }
        }
        if (bi < 0) {
            return;
        }
        det_of[bi] = bj;
        taken[bj] = 1;
    }
}

/* ---- One track ----------------------------------------------------------------------------- */

static void predict(wfs_track_t *t) {
    for (int k = 0; k < 3; k++) {
        t->var[k] += WFS_TRACK_Q_POS;
    }
}

/* Moved more than the threshold: MOVING. Still for WFS_STILL_S since the last move: RESTING. */
static void update_motion(wfs_track_t *t, uint64_t t_ns) {
    if (math3d_dist_v3(t->pose.p, t->anchor) > WFS_MOVE_THRESH_M) {
        t->state = ST_MOVING;
        t->t_moved_ns = t_ns;
        math3d_copy_v3(t->pose.p, t->anchor);
    } else if (t->state == ST_MOVING && elapsed_s(t_ns, t->t_moved_ns) >= WFS_STILL_S) {
        t->state = ST_RESTING;
    }
}

static void confirm_if_ready(wfs_tracker_t *tr, wfs_track_t *t) {
    if (t->tentative && t->hits >= WFS_TRACK_CONFIRM_HITS) {
        t->tentative = 0;
        t->id = tr->next_id++;
        t->state = ST_RESTING;
        t->t_moved_ns = t->t_first_ns;
        math3d_copy_v3(t->pose.p, t->anchor);
    }
}

static void apply_detection(wfs_tracker_t *tr, wfs_track_t *t, const wfs_detection_t *d,
                            uint64_t t_ns) {
    if (t->height_unknown != d->height_unknown) {
        /* The height changed hands: the bottom is what stayed, the centre moves with the height.
         * Re-base z so the filter does not read the jump as motion. */
        t->pose.p[2] = t->anchor[2] = d->centre[2];
    }
    predict(t);
    for (int k = 0; k < 3; k++) {
        double gain = t->var[k] / (t->var[k] + WFS_TRACK_R_POS);
        t->pose.p[k] += gain * (d->centre[k] - t->pose.p[k]);
        t->var[k] *= 1.0 - gain;
    }
    /* Size, shape and colour: the newest fit wins; the vision stage already smooths them. */
    memcpy(t->size, d->size, sizeof t->size);
    memcpy(t->color_rgb, d->color_rgb, sizeof t->color_rgb);
    t->shape = d->shape;
    t->height_unknown = d->height_unknown;
    char cls[WFS_CLASS_LEN] = {0};   /* all of it is copied: no stack bytes after the NUL */
    if (!t->cls_user && sanitize_class(cls, d->label) > 0
        && (t->cls[0] == '\0' || d->confidence >= t->confidence)) {
        memcpy(t->cls, cls, sizeof t->cls);
        t->confidence = d->confidence;
    }
    t->t_seen_ns = t_ns;
    t->hits++;
    t->pinned = 0;   /* re-acquired: the pin has done its job */
    if (t->tentative) {
        confirm_if_ready(tr, t);
        return;
    }
    if (t->state == ST_OCCLUDED) {
        t->state = ST_RESTING;   /* seen again; update_motion may turn it into MOVING */
    }
    update_motion(t, t_ns);
}

/* Not matched this frame. A tentative track must be seen on consecutive frames, so it is dropped.
 * A confirmed one is OCCLUDED until its limit: WFS_TRACK_OCCL_MAX_S if the view of it is blocked,
 * otherwise WFS_TRACK_LOST_S, then LOST. */
static void mark_unseen(wfs_track_t *t, const wfs_tracker_frame_t *f) {
    if (t->tentative) {
        memset(t, 0, sizeof *t);
        return;
    }
    predict(t);
    t->hits = 0;
    t->state = ST_OCCLUDED;
    int blocked = f->blocked != NULL && f->blocked(f->blocked_ctx, t->pose.p);
    double limit = blocked ? WFS_TRACK_OCCL_MAX_S : WFS_TRACK_LOST_S;
    if (elapsed_s(f->t_ns, t->t_seen_ns) > limit) {
        t->state = ST_LOST;
    }
}

/* Held: the pose is the tool pose composed with the pose the object had in the tool frame on
 * the first held frame. The tool's orientation is followed too, so a tilted carry tilts it. */
static void follow_tool(wfs_track_t *t, const wfs_pose_t *tool, uint64_t t_ns) {
    t->state = ST_HELD;
    t->t_seen_ns = t_ns;   /* the arm knows where it is, even when the camera does not */
    if (tool == NULL || !pose_ok(tool)) {
        return;
    }
    if (!t->held_init) {
        wfs_pose_t inv;
        math3d_invert_pose(tool, &inv);
        math3d_compose_pose(&inv, &t->pose, &t->held_rel);
        t->held_init = 1;
        return;
    }
    math3d_compose_pose(tool, &t->held_rel, &t->pose);
    math3d_normalize_quat(t->pose.q);
}

/* ---- Birth ---------------------------------------------------------------------------------- */

static int find_free_slot(const wfs_tracker_t *tr) {
    int lost = -1;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (!tr->tracks[i].used) {
            return i;
        }
        if (lost < 0 && !tr->tracks[i].tentative && tr->tracks[i].state == ST_LOST) {
            lost = i;
        }
    }
    return lost;   /* a lost track's slot is reused; its id is not */
}

/* While an object is held, no birth next to the gripper or the held object: that blob is the
 * held object or the arm. With nothing held the gripper gets no special treatment. */
static int near_gripper(const wfs_tracker_t *tr, const wfs_pose_t *tool,
                        const wfs_detection_t *d) {
    int any_held = 0;
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        const wfs_track_t *t = &tr->tracks[i];
        if (t->used && t->held) {
            any_held = 1;
            if (math3d_dist_v3(d->centre, t->pose.p) <= WFS_TRACK_GATE_M) {
                return 1;
            }
        }
    }
    return any_held && tool != NULL && math3d_dist_v3(d->centre, tool->p) <= WFS_TRACK_GATE_M;
}

static void spawn_track(wfs_tracker_t *tr, int slot, const wfs_detection_t *d, uint64_t t_ns) {
    wfs_track_t *t = &tr->tracks[slot];
    memset(t, 0, sizeof *t);
    t->used = 1;
    t->tentative = 1;
    t->hits = 1;
    t->state = ST_RESTING;
    t->shape = d->shape;
    math3d_copy_v3(d->centre, t->pose.p);
    math3d_identity_quat(t->pose.q);   /* detections carry no orientation */
    math3d_copy_v3(d->centre, t->anchor);
    for (int k = 0; k < 3; k++) {
        t->var[k] = WFS_TRACK_R_POS;   /* one measurement's worth of uncertainty */
    }
    memcpy(t->size, d->size, sizeof t->size);
    t->height_unknown = d->height_unknown;
    memcpy(t->color_rgb, d->color_rgb, sizeof t->color_rgb);
    t->confidence = sanitize_class(t->cls, d->label) > 0 ? d->confidence : 0.0f;
    t->t_first_ns = t->t_seen_ns = t->t_moved_ns = t_ns;
    confirm_if_ready(tr, t);   /* WFS_TRACK_CONFIRM_HITS of 1 confirms at once */
}

static void spawn_unmatched(wfs_tracker_t *tr, const wfs_tracker_frame_t *f, uint32_t nd,
                            const uint8_t taken[WFS_MAX_OBJECTS]) {
    for (uint32_t j = 0; j < nd; j++) {
        if (taken[j] || near_gripper(tr, f->tool, &f->dets[j])) {
            continue;
        }
        int slot = find_free_slot(tr);
        if (slot < 0) {
            tr->n_dropped++;
            continue;
        }
        spawn_track(tr, slot, &f->dets[j], f->t_ns);
    }
}

/* ---- Public --------------------------------------------------------------------------------- */

void tracker_init(wfs_tracker_t *tr, uint32_t first_id) {
    memset(tr, 0, sizeof *tr);
    tr->next_id = first_id != 0 ? first_id : 1u;   /* 0 means "no id" */
}

void tracker_update_frame(wfs_tracker_t *tr, const wfs_tracker_frame_t *frame) {
    int det_of[WFS_MAX_OBJECTS];
    uint8_t taken[WFS_MAX_OBJECTS];
    wfs_detection_t eff[WFS_MAX_OBJECTS];   /* the detections as the tracker uses them */
    wfs_tracker_frame_t ef = *frame;
    const wfs_tracker_frame_t *f = &ef;
    uint32_t nd = frame->n_dets < WFS_MAX_OBJECTS ? frame->n_dets : WFS_MAX_OBJECTS;

    if (frame->dets == NULL) {
        nd = 0;   /* a caller bug must not become a crash in the scene process */
    }
    ef.dets = eff;

    for (uint32_t j = 0; j < nd; j++) {
        taken[j] = !det_valid(&frame->dets[j]);   /* an invalid blob neither matches nor spawns */
        det_effective(&frame->dets[j], &eff[j]);
    }
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (tr->tracks[i].pinned && f->t_ns > tr->tracks[i].pin_until_ns) {
            tr->tracks[i].pinned = 0;   /* the verification window is over: no more priority */
        }
    }
    assign_greedy(tr, f->dets, nd, det_of, taken);

    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        wfs_track_t *t = &tr->tracks[i];
        if (!t->used) {
            continue;
        }
        if (t->just_released) {
            t->t_moved_ns = f->t_ns;   /* the arm moved it until this moment */
            t->just_released = 0;
        }
        if (t->held) {
            follow_tool(t, f->tool, f->t_ns);
        } else if (det_of[i] >= 0) {
            apply_detection(tr, t, &f->dets[det_of[i]], f->t_ns);
        } else if (t->tentative || t->state != ST_LOST) {
            mark_unseen(t, f);
        }
    }
    spawn_unmatched(tr, f, nd, taken);
}

static wfs_track_t *find_confirmed(wfs_tracker_t *tr, uint32_t id) {
    for (int i = 0; id != 0 && i < WFS_MAX_OBJECTS; i++) {
        wfs_track_t *t = &tr->tracks[i];
        if (t->used && !t->tentative && t->id == id) {
            return t;
        }
    }
    return NULL;
}

int tracker_set_held(wfs_tracker_t *tr, uint32_t id, int held) {
    wfs_track_t *t = find_confirmed(tr, id);
    if (t == NULL || t->state == ST_LOST) {
        return -1;
    }
    if (held && !t->held) {
        t->held = 1;
        t->pinned = 0;
        t->held_init = 0;
        t->state = ST_HELD;
    } else if (!held && t->held) {
        t->held = 0;
        t->just_released = 1;
        t->state = ST_MOVING;   /* the arm just put it down; RESTING after WFS_STILL_S */
        math3d_copy_v3(t->pose.p, t->anchor);
        for (int k = 0; k < 3; k++) {
            t->var[k] = WFS_TRACK_R_POS;   /* the release pose is as good as one measurement */
        }
    }
    return 0;
}

int tracker_attach(wfs_tracker_t *tr, uint32_t id, const wfs_pose_t *tool,
                   const wfs_pose_t *object) {
    wfs_track_t *t = find_confirmed(tr, id);
    wfs_pose_t inv;

    if (t == NULL || t->state == ST_LOST || tool == NULL || object == NULL || !pose_ok(tool) ||
        !pose_ok(object)) {
        return -1;
    }
    t->pose = *object;
    math3d_normalize_quat(t->pose.q);
    math3d_invert_pose(tool, &inv);
    math3d_compose_pose(&inv, &t->pose, &t->held_rel);   /* the same offset follow_tool keeps */
    t->held = 1;
    t->held_init = 1;
    t->pinned = 0;
    t->state = ST_HELD;
    return 0;
}

int tracker_detach(wfs_tracker_t *tr, uint32_t id, const wfs_pose_t *expected_release,
                   uint64_t now_ns) {
    wfs_track_t *t = find_confirmed(tr, id);

    if (t == NULL || !t->held) {
        return -1;
    }
    if (expected_release != NULL && pose_ok(expected_release)) {   /* else keep the last pose */
        t->pose = *expected_release;
        math3d_normalize_quat(t->pose.q);
    }
    t->held = 0;
    t->held_init = 0;
    t->just_released = 1;
    t->state = ST_OCCLUDED;   /* put down, not yet seen: only a camera match makes it RESTING */
    t->hits = 0;
    t->t_moved_ns = now_ns;   /* the arm moved it until now */
    math3d_copy_v3(t->pose.p, t->anchor);
    for (int k = 0; k < 3; k++) {
        t->var[k] = WFS_TRACK_R_POS;   /* the release pose is as good as one measurement */
    }
    t->pinned = 1;
    t->pin_until_ns = now_ns + (uint64_t)WFS_VERIFY_TIMEOUT_MS * 1000000ULL;
    return 0;
}

int tracker_set_mass(wfs_tracker_t *tr, uint32_t id, double kg, uint32_t mass_src) {
    wfs_track_t *t = find_confirmed(tr, id);
    if (t == NULL || !isfinite(kg) || kg < 0.0) {
        return -1;
    }
    t->mass_kg = kg;
    t->mass_src = mass_src;
    t->mass_set = 1;
    return 0;
}

int tracker_set_class(wfs_tracker_t *tr, uint32_t id, const char *cls) {
    wfs_track_t *t = find_confirmed(tr, id);
    size_t n = cls == NULL ? 0 : strnlen(cls, WFS_CLASS_LEN);
    if (t == NULL || n == 0 || n >= WFS_CLASS_LEN) {
        return -1;
    }
    memset(t->cls, 0, sizeof t->cls);
    memcpy(t->cls, cls, n);
    t->confidence = 1.0f;
    t->cls_user = 1;
    return 0;
}

int tracker_set_fragile(wfs_tracker_t *tr, uint32_t id, int fragile) {
    wfs_track_t *t = find_confirmed(tr, id);
    if (t == NULL) {
        return -1;
    }
    t->fragile_user = fragile ? 2 : 1;
    return 0;
}

const wfs_track_t *tracker_find_track(const wfs_tracker_t *tr, uint32_t id) {
    for (int i = 0; id != 0 && i < WFS_MAX_OBJECTS; i++) {
        const wfs_track_t *t = &tr->tracks[i];
        if (t->used && !t->tentative && t->id == id) {
            return t;
        }
    }
    return NULL;
}

double tracker_pos_var(const wfs_track_t *t) {
    double v = t->var[0];
    for (int k = 1; k < 3; k++) {
        if (t->var[k] > v) {
            v = t->var[k];
        }
    }
    return v;
}
