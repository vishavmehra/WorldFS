/* tests/bench/bench_world.h -- the warehouse scene as the planner bench sees it (bench only).
 * The places and objects are the generated tables of bench_scene.gen.h; this file turns them
 * into obstacle boxes, picks the objects to move and the totes to move them into, and finds the
 * spot of a tote where a moved object goes. Included by bench_plan.c, after its includes. */
#ifndef WFS_BENCH_WORLD_H
#define WFS_BENCH_WORLD_H

#include <math.h>
#include <string.h>

#include "../../qnx/plan/segments.h"
#include "math3d.h"
#include "bench_scene.gen.h"

/* The scene, read once: which objects are moved, which places are the order totes, and the
 * index of the box that stands for each place in an obstacle list. */
static int g_support[BS_N_PLACES];         /* box an object on the place stands on, or -1  */
static int g_src[BS_N_OBJECTS], g_n_src;   /* shelf objects light enough to be moved       */
static int g_tote[BS_N_PLACES], g_n_tote;  /* the order totes, orders/NNNN               */

static double place_top(const bs_place_t *p) {
    return p->container ? p->z + BS_FLOOR_T : p->z;
}

static int is_shelf(const bs_place_t *p) {
    return !p->container && p->z > 0.0;
}

static void add_box(wfs_obb_t *obs, int *n, double x, double y, double z, double hx, double hy,
                    double hz) {
    wfs_obb_t b = {{{x, y, z}, {1, 0, 0, 0}}, {hx, hy, hz}};
    obs[(*n)++] = b;
}

/* The scene's places as boxes: a shelf is a block up to its top, a container a floor and four
 * walls (floor first, the box objects in it stand on), as host/plant/scene.py builds them. The
 * bench slab is left out. */
static void add_places(wfs_obb_t *obs, int *n) {
    const double t = BS_FLOOR_T;
    for (int i = 0; i < BS_N_PLACES; i++) {
        const bs_place_t *p = &BS_PLACES[i];
        g_support[i] = -1;
        if (!p->container) {
            if (is_shelf(p)) {
                g_support[i] = *n;
                add_box(obs, n, p->x, p->y, 0.5 * p->z, 0.5 * p->dx, 0.5 * p->dy, 0.5 * p->z);
            }
            continue;
        }
        double hz = 0.5 * (p->h - t), zc = p->z + t + hz;
        g_support[i] = *n;
        add_box(obs, n, p->x, p->y, p->z + 0.5 * t, 0.5 * p->dx, 0.5 * p->dy, 0.5 * t);
        add_box(obs, n, p->x + 0.5 * p->dx - 0.5 * t, p->y, zc, 0.5 * t, 0.5 * p->dy, hz);
        add_box(obs, n, p->x - 0.5 * p->dx + 0.5 * t, p->y, zc, 0.5 * t, 0.5 * p->dy, hz);
        add_box(obs, n, p->x, p->y + 0.5 * p->dy - 0.5 * t, zc, 0.5 * p->dx - t, 0.5 * t, hz);
        add_box(obs, n, p->x, p->y - 0.5 * p->dy + 0.5 * t, zc, 0.5 * p->dx - t, 0.5 * t, hz);
    }
}

static void read_scene(void) {
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        const bs_object_t *o = &BS_OBJECTS[i];
        if (is_shelf(&BS_PLACES[o->place]) && o->mass_kg <= WFS_ARM_PAYLOAD_KG) {
            g_src[g_n_src++] = i;
        }
    }
    for (int i = 0; i < BS_N_PLACES; i++) {
        if (strncmp(BS_PLACES[i].name, "orders/", 7) == 0) {
            g_tote[g_n_tote++] = i;
        }
    }
}

/* Half the height of an object: a sphere has its radius in every size slot (shm.h), so size[2] is
 * not a height to halve there. */
static double half_height(const wfs_object_t *o) {
    return o->shape == SHAPE_SPHERE ? o->size[0] : 0.5 * o->size[2];
}

/* Object b standing on its place, turned by yaw; (x, y) as given. */
static void make_object(wfs_object_t *o, uint32_t id, const bs_object_t *b, double x, double y,
                        double yaw) {
    const double ez[3] = {0, 0, 1};
    memset(o, 0, sizeof *o);
    o->id = id;
    o->shape = b->shape;
    for (int i = 0; i < 3; i++) {
        o->size[i] = b->size[i];
    }
    math3d_set_v3(o->pose.p, x, y, place_top(&BS_PLACES[b->place]) + half_height(o) + 0.0005);
    math3d_make_quat(ez, yaw, o->pose.q);
}

/* The object as an obstacle box: its bounding box, turned by its yaw. */
static void add_object_box(wfs_obb_t *obs, int *n, const wfs_object_t *o) {
    double hx = o->shape == SHAPE_BOX ? 0.5 * o->size[0] : o->size[0];
    double hy = o->shape == SHAPE_BOX ? 0.5 * o->size[1] : o->size[1];
    wfs_obb_t b = {o->pose, {hx, hy, half_height(o)}};
    obs[(*n)++] = b;
}

/* How far an object's footprint reaches from its centre. */
static double reach_of(const bs_object_t *b) {
    return b->shape == SHAPE_BOX ? 0.5 * sqrt(b->size[0] * b->size[0] + b->size[1] * b->size[1])
                                 : b->size[0];
}

/* How far from the centre of a container an object of this reach may stand: inside the walls,
 * with a centimetre to spare. */
static void inner_range(const bs_place_t *c, double reach, double *mx, double *my) {
    *mx = 0.5 * c->dx - BS_FLOOR_T - reach - 0.01;
    *my = 0.5 * c->dy - BS_FLOOR_T - reach - 0.01;
}

/* Where an object of this reach goes in a tote that holds objects: the middle if that is free
 * (tote 1042 holds eight gears around a gap there: the middle is where the warehouse drops, and the
 * hand fits it only by turning between the ring, which an off-centre spot makes impossible),
 * else the spot of the floor farthest from the objects already in it, on a 1 cm grid. */
static void freest_spot(int tote, double reach, double *fx, double *fy) {
    const bs_place_t *c = &BS_PLACES[tote];
    double mx, my;
    inner_range(c, reach, &mx, &my);
    double best = -1.0, nearest = 1e9;
    *fx = c->x;
    *fy = c->y;
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        if (BS_OBJECTS[i].place == tote) {
            nearest = fmin(nearest, hypot(c->x - BS_OBJECTS[i].x, c->y - BS_OBJECTS[i].y));
        }
    }
    if (nearest >= reach + 0.04) {
        return;
    }
    for (double x = c->x - mx; x <= c->x + mx + 1e-9; x += 0.01) {
        for (double y = c->y - my; y <= c->y + my + 1e-9; y += 0.01) {
            double d = 1e9;
            for (int i = 0; i < BS_N_OBJECTS; i++) {
                if (BS_OBJECTS[i].place == tote) {
                    d = fmin(d, hypot(x - BS_OBJECTS[i].x, y - BS_OBJECTS[i].y));
                }
            }
            if (d > best + 1e-9) {
                best = d;
                *fx = x;
                *fy = y;
            }
        }
    }
}

static int tote_holds_objects(int tote) {
    for (int i = 0; i < BS_N_OBJECTS; i++) {
        if (BS_OBJECTS[i].place == tote) {
            return 1;
        }
    }
    return 0;
}

#endif /* WFS_BENCH_WORLD_H */
