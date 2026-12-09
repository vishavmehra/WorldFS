/* tests/unit/whatif_world.h -- the world the whatif, commit and restore tests share (metres, base
 * frame). Header only and static inline, so a test that uses part of it builds clean.
 *
 *   places   shelf (0.30, 0.20, z 0.40) 0.40 x 0.30
 *            orders (0.20,-0.30, z 0.30) 0.60 x 0.40, holding the tote 1042 (a container place,
 *            opening 0.30 x 0.20, depth 0.10, load limit 2 kg)
 *            bench (0.40, 0.00, z 0.30) 0.50 x 0.40
 *            bin (0.60,-0.40, z 0.30) 0.30 x 0.30
 *   objects  gear 6 x 6 x 4 cm, 0.2 kg, and nut 4 x 4 x 3 cm, 0.05 kg, on the shelf; bolt 2 x 2 x 6 cm,
 *            0.03 kg, on the bench.
 * The scene is fresh at WW_NOW_NS (frame 0.1 s old, objects seen 0.2 s ago). */
#ifndef WFS_WHATIF_WORLD_H
#define WFS_WHATIF_WORLD_H

#include <stdio.h>
#include <string.h>

#include "shm.h"

#define WW_SEC    1000000000ULL
#define WW_NOW_NS (100ULL * WW_SEC)

enum { W_SHELF = 1, W_ORDERS, W_TOTE, W_BENCH, W_BIN };
enum { W_GEAR = 10, W_NUT = 20, W_BOLT = 30 };

static inline wfs_pose_t ww_pose(double x, double y, double z) {
    wfs_pose_t p;
    memset(&p, 0, sizeof p);
    p.p[0] = x;
    p.p[1] = y;
    p.p[2] = z;
    p.q[0] = 1.0;
    return p;
}

static inline wfs_place_t *ww_place(wfs_scene_t *sc, uint32_t id, uint32_t parent,
                                    const char *name, double x, double y, double z, double w,
                                    double d) {
    wfs_place_t *p = &sc->places[sc->n_places++];
    memset(p, 0, sizeof *p);
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose = ww_pose(x, y, z);
    p->extent[0] = w;
    p->extent[1] = d;
    p->uid = 1001;
    p->gid = 100;
    p->mode = 0775;
    return p;
}

static inline wfs_object_t *ww_box(wfs_scene_t *sc, uint32_t id, uint32_t parent,
                                   const char *name, double w, double d, double h, double x,
                                   double y, double z, double mass) {
    wfs_object_t *o = &sc->objects[sc->n_objects++];
    memset(o, 0, sizeof *o);
    o->id = id;
    o->parent_id = parent;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", name);
    o->shape = SHAPE_BOX;
    o->size[0] = w;
    o->size[1] = d;
    o->size[2] = h;
    o->pose = ww_pose(x, y, z);
    o->pos_var = 1e-6;
    o->mass_kg = mass;
    o->mass_src = MASS_MEASURED;
    o->confidence = 0.9f;
    o->state = ST_RESTING;
    o->uid = 1001;
    o->gid = 100;
    o->mode = 0775;
    o->t_first_ns = o->t_seen_ns = WW_NOW_NS - WW_SEC / 5;
    return o;
}

static inline void ww_world(wfs_scene_t *sc) {
    memset(sc, 0, sizeof *sc);
    sc->version = WFS_SCENE_VERSION;
    sc->t_frame_ns = WW_NOW_NS - WW_SEC / 10;
    ww_place(sc, W_SHELF, 0, "shelf", 0.30, 0.20, 0.40, 0.40, 0.30);
    ww_place(sc, W_ORDERS, 0, "orders", 0.20, -0.30, 0.30, 0.60, 0.40);
    wfs_place_t *t = ww_place(sc, W_TOTE, W_ORDERS, "1042", 0.20, -0.30, 0.30, 0.30, 0.20);
    t->is_container = 1;
    t->opening[0] = 0.30;
    t->opening[1] = 0.20;
    t->opening[2] = 0.10;
    t->load_limit_kg = 2.0;
    ww_place(sc, W_BENCH, 0, "bench", 0.40, 0.00, 0.30, 0.50, 0.40);
    ww_place(sc, W_BIN, 0, "bin", 0.60, -0.40, 0.30, 0.30, 0.30);
    ww_box(sc, W_GEAR, W_SHELF, "gear", 0.06, 0.06, 0.04, 0.25, 0.20, 0.42, 0.2);
    ww_box(sc, W_NUT, W_SHELF, "nut", 0.04, 0.04, 0.03, 0.35, 0.20, 0.415, 0.05);
    ww_box(sc, W_BOLT, W_BENCH, "bolt", 0.02, 0.02, 0.06, 0.40, 0.00, 0.33, 0.03);
}

/* The object with this id. A missing one is a zeroed stand-in (id 0, name ""), never NULL, so a
 * test's own check fails on the value and the compiler has no null to warn about. */
static inline wfs_object_t *ww_obj(wfs_scene_t *sc, uint32_t id) {
    static wfs_object_t none;
    for (uint32_t i = 0; i < sc->n_objects; i++) {
        if (sc->objects[i].id == id) {
            return &sc->objects[i];
        }
    }
    memset(&none, 0, sizeof none);
    return &none;
}

#endif /* WFS_WHATIF_WORLD_H */
