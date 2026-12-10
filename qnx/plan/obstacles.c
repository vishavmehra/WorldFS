/* qnx/plan/obstacles.c -- see obstacles.h. Pure: no OS call, no allocation, no printf. */
#include "obstacles.h"

#include <stddef.h>

#include "math3d.h"

/* A box in the frame of pose `base` (a place's top-surface centre): centre offset (ox, oy, oz) and
 * half extents. Appends to out; returns its index, or -1 when out is full. */
static int add_local(wfs_obb_t *out, int cap, int *n, const wfs_pose_t *base, double ox,
                     double oy, double oz, double hx, double hy, double hz) {
    if (*n >= cap) return -1;
    wfs_obb_t *b = &out[*n];
    double off[3] = { ox, oy, oz };
    math3d_apply_pose(base, off, b->pose.p);
    math3d_copy_quat(base->q, b->pose.q);
    b->half[0] = hx;
    b->half[1] = hy;
    b->half[2] = hz;
    return (*n)++;
}

static int index_of_place(const wfs_scene_t *sc, uint32_t id) {
    for (uint32_t i = 0; i < sc->n_places && i < WFS_MAX_PLACES; i++) {
        if (sc->places[i].id == id) return (int)i;
    }
    return -1;
}

/* The place's physical boxes. Returns the index of the box things stand on (the slab, or the
 * container's floor), -1 for a zone, or -2 when out is full. */
static int add_place(const wfs_place_t *pl, wfs_obb_t *out, int cap, int *n) {
    if (pl->is_zone) return -1;
    double hx = 0.5 * pl->extent[0], hy = 0.5 * pl->extent[1];
    if (!pl->is_container || pl->opening[2] <= 0.0) {
        int s = add_local(out, cap, n, &pl->pose, 0.0, 0.0, -0.5 * WFS_PLAN_SLAB_THICK_M, hx, hy,
                          0.5 * WFS_PLAN_SLAB_THICK_M);
        return s < 0 ? -2 : s;
    }
    /* A container: the floor sits one opening depth below the rim; walls fill the ring between
     * the opening and the outside, from the floor up to the rim. */
    double depth = pl->opening[2];
    double ox = 0.5 * pl->opening[0], oy = 0.5 * pl->opening[1];
    int floor_i = add_local(out, cap, n, &pl->pose, 0.0, 0.0,
                            -depth - 0.5 * WFS_PLAN_SLAB_THICK_M, hx, hy,
                            0.5 * WFS_PLAN_SLAB_THICK_M);
    if (floor_i < 0) return -2;
    double wx = hx - ox, wy = hy - oy;                    /* wall thickness on each side */
    double zc = -0.5 * depth, zh = 0.5 * depth;
    int ok = 1;
    if (wx > 0.0) {
        ok = ok && add_local(out, cap, n, &pl->pose, -(ox + 0.5 * wx), 0.0, zc, 0.5 * wx, hy,
                             zh) >= 0;
        ok = ok && add_local(out, cap, n, &pl->pose, ox + 0.5 * wx, 0.0, zc, 0.5 * wx, hy,
                             zh) >= 0;
    }
    if (wy > 0.0) {
        ok = ok && add_local(out, cap, n, &pl->pose, 0.0, -(oy + 0.5 * wy), zc, ox, 0.5 * wy,
                             zh) >= 0;
        ok = ok && add_local(out, cap, n, &pl->pose, 0.0, oy + 0.5 * wy, zc, ox, 0.5 * wy,
                             zh) >= 0;
    }
    return ok ? floor_i : -2;
}

int plan_obstacles_build(const wfs_scene_t *sc, uint32_t moved_id, uint32_t dest_id,
                         uint32_t keepout_places, wfs_obb_t *out, int cap, int *pick_support,
                         int *place_support) {
    if (pick_support != NULL) *pick_support = -1;
    if (place_support != NULL) *place_support = -1;
    if (sc == NULL || out == NULL || cap < 1) return PLAN_OBS_ARGS;
    int n = 0;
    uint32_t n_obj = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    uint32_t n_pl = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;

    uint32_t moved_parent = 0;
    int obj_box[WFS_MAX_OBJECTS];                         /* object index to box index, or -1 */
    for (uint32_t i = 0; i < n_obj; i++) {
        const wfs_object_t *o = &sc->objects[i];
        obj_box[i] = -1;
        if (o->id == moved_id) {
            moved_parent = o->parent_id;
            continue;
        }
        if (o->state == ST_LOST) continue;                /* gone: not an obstacle */
        if (n >= cap) return PLAN_OBS_FULL;
        wfs_obb_t *b = &out[n];
        b->pose = o->pose;
        /* box w,d,h; cylinder r,r,h; sphere r,r,r: half extents of the bounding box */
        b->half[0] = o->shape == SHAPE_BOX ? 0.5 * o->size[0] : o->size[0];
        b->half[1] = o->shape == SHAPE_BOX ? 0.5 * o->size[1] : o->size[1];
        b->half[2] = o->shape == SHAPE_SPHERE ? o->size[2] : 0.5 * o->size[2];
        obj_box[i] = n++;
    }

    int floor_of[WFS_MAX_PLACES];
    for (uint32_t i = 0; i < n_pl; i++) {
        floor_of[i] = add_place(&sc->places[i], out, cap, &n);
        if (floor_of[i] == -2) return PLAN_OBS_FULL;
    }
    for (uint32_t i = 0; i < n_pl; i++) {
        if (!((keepout_places >> i) & 1u)) continue;
        const wfs_place_t *pl = &sc->places[i];
        if (add_local(out, cap, &n, &pl->pose, 0.0, 0.0, 0.5 * WFS_PLAN_KEEPOUT_H_M,
                      0.5 * pl->extent[0], 0.5 * pl->extent[1], 0.5 * WFS_PLAN_KEEPOUT_H_M) < 0) {
            return PLAN_OBS_FULL;
        }
    }

    if (pick_support != NULL && moved_parent != 0) {
        int p = index_of_place(sc, moved_parent);
        if (p >= 0) {
            *pick_support = floor_of[p];
        } else {
            for (uint32_t i = 0; i < n_obj; i++) {
                if (sc->objects[i].id == moved_parent) *pick_support = obj_box[i];
            }
        }
    }
    if (place_support != NULL && dest_id != 0) {
        int p = index_of_place(sc, dest_id);
        if (p >= 0) *place_support = floor_of[p];
    }
    return n;
}
