/* qnx/plan/rearrange_motion.c -- see rearrange_motion.h. Pure: no allocation, no OS call. */
#include "rearrange_motion.h"

#include <string.h>

#include "math3d.h"

#define SLAB_HALF_M   0.01     /* places: a slab 2 cm thick under the surface                  */
#define WALL_HALF_M   0.005    /* containers: walls 1 cm thick                                  */

typedef struct {
    wfs_obb_t *out;
    int        n, max;
} acc_t;

/* One box, given in the place's frame, becomes a box in the bench frame. */
static int add_local(acc_t *a, const wfs_pose_t *place, double x, double y, double z, double hx,
                     double hy, double hz) {
    wfs_pose_t local, world;
    if (a->n >= a->max) {
        return -1;
    }
    math3d_identity_pose(&local);
    math3d_set_v3(local.p, x, y, z);
    math3d_compose_pose(place, &local, &world);
    a->out[a->n].pose = world;
    math3d_set_v3(a->out[a->n].half, hx, hy, hz);
    a->n++;
    return a->n - 1;                    /* the index of the slab or wall just added */
}

/* Adds a place; returns the index of its supporting slab, or -1 (zone, or no room). */
static int add_place(acc_t *a, const wfs_place_t *p) {
    if (p->is_zone) {
        return -1;
    }
    if (!p->is_container) {
        return add_local(a, &p->pose, 0.0, 0.0, -SLAB_HALF_M, 0.5 * p->extent[0],
                         0.5 * p->extent[1], SLAB_HALF_M);
    }
    double w = 0.5 * p->opening[0], d = 0.5 * p->opening[1], h = p->opening[2];
    int floor_ix = add_local(a, &p->pose, 0.0, 0.0, -h - SLAB_HALF_M, w + 2 * WALL_HALF_M,
                             d + 2 * WALL_HALF_M, SLAB_HALF_M);
    int ok = floor_ix >= 0;
    ok = ok && add_local(a, &p->pose, w + WALL_HALF_M, 0.0, -0.5 * h, WALL_HALF_M, d, 0.5 * h) >= 0;
    ok = ok && add_local(a, &p->pose, -w - WALL_HALF_M, 0.0, -0.5 * h, WALL_HALF_M, d, 0.5 * h) >= 0;
    ok = ok && add_local(a, &p->pose, 0.0, d + WALL_HALF_M, -0.5 * h, w, WALL_HALF_M, 0.5 * h) >= 0;
    ok = ok && add_local(a, &p->pose, 0.0, -d - WALL_HALF_M, -0.5 * h, w, WALL_HALF_M, 0.5 * h) >= 0;
    return ok ? floor_ix : -2;
}

static void object_half(const wfs_object_t *o, double h[3]) {
    switch (o->shape) {
    case SHAPE_BOX:
        math3d_set_v3(h, 0.5 * o->size[0], 0.5 * o->size[1], 0.5 * o->size[2]);
        break;
    case SHAPE_CYLINDER:
        math3d_set_v3(h, o->size[0], o->size[0], 0.5 * o->size[2]);
        break;
    default:
        math3d_set_v3(h, o->size[0], o->size[0], o->size[0]);
        break;
    }
}

int rearrange_motion_obstacles(const wfs_scene_t *sc, uint32_t mover_id, uint32_t dst_id,
                               wfs_obb_t *out, int max, int *pick_support, int *place_support) {
    acc_t a = {out, 0, max};
    uint32_t parent = 0;
    int ps = -1, ds = -1;
    uint32_t np = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    uint32_t no = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < no; i++) {
        if (sc->objects[i].id == mover_id) {
            parent = sc->objects[i].parent_id;
        }
    }
    for (uint32_t i = 0; i < np; i++) {
        int ix = add_place(&a, &sc->places[i]);
        if (ix == -2) {
            return -1;
        }
        if (sc->places[i].id == parent) {
            ps = ix;
        }
        if (sc->places[i].id == dst_id) {
            ds = ix;
        }
    }
    for (uint32_t i = 0; i < no; i++) {
        const wfs_object_t *o = &sc->objects[i];
        double half[3];
        if (o->id == mover_id || o->state == ST_LOST) {
            continue;
        }
        if (a.n >= a.max) {
            return -1;
        }
        object_half(o, half);
        a.out[a.n].pose = o->pose;
        math3d_copy_v3(half, a.out[a.n].half);
        a.n++;
    }
    *pick_support = ps;
    *place_support = ds;
    return a.n;
}

int rearrange_motion_ok(void *ctx, const wfs_scene_t *scene, const referee_request_t *step,
                        const referee_verdict_t *verdict) {
    rearrange_motion_t *m = ctx;
    const wfs_object_t *mover = NULL;
    wfs_move_req_t rq;
    if (m == NULL || scene == NULL || step == NULL || verdict == NULL || verdict->err != 0) {
        return 0;
    }
    uint32_t no = scene->n_objects < WFS_MAX_OBJECTS ? scene->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < no; i++) {
        if (scene->objects[i].id == step->msg.object_id) {
            mover = &scene->objects[i];
        }
    }
    if (mover == NULL) {
        return 0;
    }
    memset(&rq, 0, sizeof rq);
    int n = rearrange_motion_obstacles(scene, mover->id, step->msg.dst_id, m->obstacles,
                                       WFS_SEG_MAX_OBSTACLES, &rq.pick_support,
                                       &rq.place_support);
    if (n < 0) {
        m->last_result = WFS_SEG_ERR_ARGS;
        return 0;
    }
    rq.req_id = step->msg.hdr.req_id;
    rq.dest_id = step->msg.dst_id;
    rq.obj = mover;
    rq.dest = verdict->placement;
    rq.obstacles = m->obstacles;
    rq.n_obstacles = n;
    memcpy(rq.q_start, m->q_start, sizeof rq.q_start);
    rq.speed_frac = m->speed_frac;
    rq.now_ms = m->now_ms;
    rq.clock_ctx = m->clock_ctx;
    m->last_result = segments_plan_move(&rq, m->scratch, m->out, m->capacity, NULL);
    return m->last_result > 0;
}
