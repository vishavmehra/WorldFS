/* qnx/whatif/commit_plan.c -- what the arm planner is asked for one step of a commit (see
 * commit.h): the scene as obstacle boxes, the request, and the planner's refusals as errnos with
 * the sentences content.md 4.2 gives. Pure logic.
 *
 * PLACEHOLDER-grade adaptor: wfs-plan's own glue (still to be written) must build the same boxes
 * from the same scene, or a commit would approve a move the planner then refuses. When it does,
 * this file shrinks to a call into that code. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "commit.h"
#include "math3d.h"
#include "../referee/why.h"

#define NO_BOX (-1)

/* Where a box is added and where a support is noted, so the callers do not repeat themselves. */
typedef struct {
    wfs_obb_t *out;
    int        cap;
    int        n;
    uint32_t   pick_parent;
    uint32_t   place_parent;
    int        pick_idx;
    int        place_idx;
} boxes_t;

/* Adds a box of half extents h centred at local offset off in pose frame f. Returns its index, or
 * -1 when the list is full. */
static int add_box(boxes_t *b, const wfs_pose_t *f, const double off[3], const double h[3]) {
    if (b->n >= b->cap) {
        return NO_BOX;
    }
    wfs_obb_t *o = &b->out[b->n];
    math3d_apply_pose(f, off, o->pose.p);
    math3d_copy_quat(f->q, o->pose.q);
    math3d_copy_v3(h, o->half);
    return b->n++;
}

static void note_support(boxes_t *b, uint32_t id, int idx) {
    if (id == b->pick_parent) {
        b->pick_idx = idx;
    }
    if (id == b->place_parent) {
        b->place_idx = idx;
    }
}

/* A tote: a floor box the object rests on and four wall boxes up to the rim. pose.z of a
 * container is its rim; its floor is opening[2] below it (placement.c, FS spec 3.2). */
static int add_container(boxes_t *b, const wfs_place_t *p) {
    const double hx = p->extent[0] * 0.5, hy = p->extent[1] * 0.5;
    const double t = WFS_COMMIT_WALL_M, depth = p->opening[2] > t ? p->opening[2] : t;
    const double floor_off[3] = {0.0, 0.0, -depth - WFS_COMMIT_FLOOR_M * 0.5};
    const double floor_h[3] = {hx, hy, WFS_COMMIT_FLOOR_M * 0.5};
    const double wall_z = -depth * 0.5;
    const double wx_h[3] = {t * 0.5, hy, depth * 0.5}, wy_h[3] = {hx - t, t * 0.5, depth * 0.5};
    const double w[4][3] = {{hx - t * 0.5, 0.0, wall_z}, {-hx + t * 0.5, 0.0, wall_z},
                            {0.0, hy - t * 0.5, wall_z}, {0.0, -hy + t * 0.5, wall_z}};
    int idx = add_box(b, &p->pose, floor_off, floor_h);
    if (idx < 0) {
        return -1;
    }
    note_support(b, p->id, idx);
    for (int i = 0; i < 4; i++) {
        if (add_box(b, &p->pose, w[i], i < 2 ? wx_h : wy_h) < 0) {
            return -1;
        }
    }
    return 0;
}

/* A raised surface is a solid block from the bench plane up to its top, as in the plant. A surface
 * at or below the bench plane is the bench: the arm's workspace already starts there
 * (WFS_SAFE_WORKSPACE_MIN), and a box flush with a tote's floor would shut out every grasp
 * near it. */
static int add_surface(boxes_t *b, const wfs_place_t *p) {
    if (p->pose.p[2] <= 0.0) {
        return 0;
    }
    const double off[3] = {0.0, 0.0, -p->pose.p[2] * 0.5};
    const double h[3] = {p->extent[0] * 0.5, p->extent[1] * 0.5, p->pose.p[2] * 0.5};
    int idx = add_box(b, &p->pose, off, h);
    if (idx < 0) {
        return -1;
    }
    note_support(b, p->id, idx);
    return 0;
}

/* Full w, d, h of the box around an object, as half extents in its own frame. */
static void object_half(const wfs_object_t *o, double h[3]) {
    if (o->shape == SHAPE_BOX) {
        math3d_set_v3(h, o->size[0] * 0.5, o->size[1] * 0.5, o->size[2] * 0.5);
    } else if (o->shape == SHAPE_CYLINDER) {
        math3d_set_v3(h, o->size[0], o->size[0], o->size[2] * 0.5);
    } else {
        math3d_set_v3(h, o->size[0], o->size[0], o->size[0]);
    }
}

int commit_obstacles(const wfs_scene_t *sc, uint32_t skip_object_id, uint32_t pick_parent,
                     uint32_t place_parent, wfs_obb_t *out, int cap, int *pick_idx,
                     int *place_idx) {
    boxes_t b = {out, cap, 0, pick_parent, place_parent, NO_BOX, NO_BOX};
    if (sc == NULL || out == NULL || cap < 0 || pick_idx == NULL || place_idx == NULL) {
        return -1;
    }
    uint32_t np = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    uint32_t no = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < np; i++) {
        const wfs_place_t *p = &sc->places[i];
        if (p->is_zone || p->extent[0] <= 0.0 || p->extent[1] <= 0.0) {
            continue;                                   /* a zone is a rule region, not matter */
        }
        if ((p->is_container ? add_container(&b, p) : add_surface(&b, p)) < 0) {
            return -1;
        }
    }
    for (uint32_t i = 0; i < no; i++) {
        const wfs_object_t *o = &sc->objects[i];
        if (o->id == skip_object_id || o->state == ST_LOST) {
            continue;
        }
        const double zero[3] = {0.0, 0.0, 0.0};
        double h[3];
        object_half(o, h);
        int idx = add_box(&b, &o->pose, zero, h);
        if (idx < 0) {
            return -1;
        }
        note_support(&b, o->id, idx);
    }
    *pick_idx = b.pick_idx;
    *place_idx = b.place_idx;
    return b.n;
}

/* ---- The planner's answer as an errno and a sentence ---------------------------------------- */

static const char *name_of(const wfs_scene_t *sc, uint32_t id) {
    for (uint32_t i = 0; i < sc->n_places && i < WFS_MAX_PLACES; i++) {
        if (sc->places[i].id == id) {
            return sc->places[i].name;
        }
    }
    for (uint32_t i = 0; i < sc->n_objects && i < WFS_MAX_OBJECTS; i++) {
        if (sc->objects[i].id == id) {
            return sc->objects[i].name;
        }
    }
    return "";
}

static void say(char *why, size_t n, int rc) {
    if (rc < 0 && n > 0) {
        why[0] = '\0';
    }
}

/* IK found no pose: the sentence names whichever of the object and its destination is farther
 * from the arm's base, the likelier one to be out of reach. */
static int refuse_reach(const wfs_scene_t *sc, const wfs_object_t *obj, uint32_t dst_id,
                        const wfs_pose_t *placement, char *why, size_t n) {
    int far_dest = math3d_norm_v3(placement->p) > math3d_norm_v3(obj->pose.p);
    say(why, n, why_format_reach(why, n, far_dest ? name_of(sc, dst_id) : obj->name, far_dest,
                                 far_dest ? placement->p : obj->pose.p, WFS_COMMIT_REACH_M));
    return ERANGE;
}

static int refuse(const wfs_scene_t *sc, const wfs_object_t *obj, uint32_t dst_id,
                  const wfs_pose_t *placement, int rc, wfs_check_e *check, char *why, size_t n) {
    char src[WFS_COMMIT_PATH_MAX], dst[WFS_COMMIT_PATH_MAX];
    referee_path_of(sc, obj->id, src, sizeof src);
    referee_path_of(sc, dst_id, dst, sizeof dst);
    *check = WFS_CHECK_PATH;
    switch (rc) {
    case WFS_SEG_ERR_IK:
        *check = WFS_CHECK_REACH;
        return refuse_reach(sc, obj, dst_id, placement, why, n);
    case WFS_SEG_ERR_GRASP:
        say(why, n, why_format_no_grasp(why, n, obj->name, WFS_GRASP_CANDIDATES));
        return EHOSTUNREACH;
    case WFS_SEG_ERR_ARGS:
        why[0] = '\0';
        return EINVAL;
    default:                                    /* blocked, no path, or too long to sample */
        say(why, n, why_format_path(why, n, src, dst, WFS_RRT_BUDGET_MS * 1e-3));
        return EHOSTUNREACH;
    }
}

int commit_plan_step(const wfs_commit_ctx_t *ctx, const wfs_scene_t *work,
                     const wfs_object_t *obj, uint32_t dst_id, const wfs_pose_t *placement,
                     double speed_frac, uint32_t req_id, uint32_t *n_samples, wfs_check_e *check,
                     char *why, size_t why_n) {
    wfs_obb_t obs[WFS_SEG_MAX_OBSTACLES];
    wfs_move_req_t rq;
    int pick = NO_BOX, place = NO_BOX;

    *n_samples = 0;
    *check = WFS_CHECK_NONE;
    if (why_n > 0) {
        why[0] = '\0';
    }
    if (ctx->seg == NULL) {
        return 0;                               /* referee only */
    }
    int n = commit_obstacles(work, obj->id, obj->parent_id, dst_id, obs, WFS_SEG_MAX_OBSTACLES,
                             &pick, &place);
    if (n < 0) {
        *check = WFS_CHECK_PATH;                /* PLACEHOLDER sentence, not in content.md 4.2 */
        snprintf(why, why_n, "No path was planned: the scene has more obstacles than the "
                 "planner can hold.\n");
        return EHOSTUNREACH;
    }
    memset(&rq, 0, sizeof rq);
    rq.req_id = req_id;
    rq.dest_id = dst_id;
    rq.obj = obj;
    rq.dest = *placement;
    rq.obstacles = obs;
    rq.n_obstacles = n;
    rq.pick_support = pick;
    rq.place_support = place;
    memcpy(rq.q_start, ctx->q_start != NULL ? ctx->q_start : WFS_ARM_PARK_Q, sizeof rq.q_start);
    rq.speed_frac = (speed_frac > 0.0 && speed_frac <= 1.0) ? speed_frac : 1.0;
    rq.now_ms = ctx->now_ms;
    rq.clock_ctx = ctx->clock_ctx;
    int rc = segments_plan_move(&rq, ctx->seg, ctx->samples, ctx->sample_cap, NULL);
    if (rc > 0) {
        *n_samples = (uint32_t)rc;
        return 0;
    }
    return refuse(work, obj, dst_id, placement, rc == 0 ? WFS_SEG_ERR_TRAJ : rc, check, why, why_n);
}
