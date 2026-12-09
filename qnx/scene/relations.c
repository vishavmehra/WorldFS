/* qnx/scene/relations.c -- see relations.h. */
#include "relations.h"

#include <math.h>

#include "config.h"

#define TIE_EPS 1e-9   /* overlap fractions and gaps (m) closer than this are equal in a tie */
#define VOL_EPS 1e-12  /* opening volumes (m^3) closer than this are equal in a tie */

/* A horizontal surface something can stand on: a place top or an object top. */
typedef struct {
    double   c[2];       /* centre x, y */
    double   half[2];    /* half extents x, y */
    double   top;        /* height of the surface */
    uint32_t id;
    int      is_place;
} surface_t;

static double surface_area(const surface_t *s) {
    return 4.0 * s->half[0] * s->half[1];
}

/* The best candidate so far. "On" ranks by overlap then gap; "in" by opening volume. */
typedef struct {
    int      found;
    double   key[2];     /* on: {overlap, gap}   in: {volume, 0} */
    double   area;       /* on: footprint area of the surface */
    int      is_place;
    uint32_t id;
} best_t;

static double obj_height(const wfs_object_t *o) {
    return o->shape == SHAPE_SPHERE ? 2.0 * o->size[2] : o->size[2];
}

/* Half extents of the axis-aligned footprint. size is w,d,h for a box and r,r,h otherwise. */
static void obj_half(const wfs_object_t *o, double half[2]) {
    if (o->shape == SHAPE_BOX) {
        half[0] = 0.5 * o->size[0];
        half[1] = 0.5 * o->size[1];
    } else {
        half[0] = half[1] = o->size[0];
    }
}

static double interval_overlap(double c0, double h0, double c1, double h1) {
    double lo = fmax(c0 - h0, c1 - h1);
    double hi = fmin(c0 + h0, c1 + h1);
    return hi > lo ? hi - lo : 0.0;
}

/* Fraction of o's footprint that lies over the surface. */
static double overlap_frac(const wfs_object_t *o, const surface_t *s) {
    double half[2];
    obj_half(o, half);
    double area = 4.0 * half[0] * half[1];
    if (!(area > 0.0)) {
        return 0.0;
    }
    double ox = interval_overlap(o->pose.p[0], half[0], s->c[0], s->half[0]);
    double oy = interval_overlap(o->pose.p[1], half[1], s->c[1], s->half[1]);
    return ox * oy / area;
}

static int is_better_on(const best_t *b, double overlap, double gap, const surface_t *s) {
    if (!b->found) {
        return 1;
    }
    if (fabs(overlap - b->key[0]) > TIE_EPS) {
        return overlap > b->key[0];
    }
    if (fabs(gap - b->key[1]) > TIE_EPS) {
        return gap < b->key[1];
    }
    if (s->is_place != b->is_place) {
        return s->is_place;
    }
    if (s->is_place && fabs(surface_area(s) - b->area) > TIE_EPS) {
        return surface_area(s) < b->area;       /* most specific: a zone beats its surface */
    }
    return s->id < b->id;
}

static void consider_on(best_t *b, const wfs_object_t *o, const surface_t *s) {
    double gap = fabs((o->pose.p[2] - 0.5 * obj_height(o)) - s->top);
    if (gap > WFS_ON_TOL_M) {
        return;
    }
    double overlap = overlap_frac(o, s);
    if (overlap < WFS_ON_OVERLAP_FRAC || !is_better_on(b, overlap, gap, s)) {
        return;
    }
    b->found = 1; b->key[0] = overlap; b->key[1] = gap; b->area = surface_area(s);
    b->is_place = s->is_place; b->id = s->id;
}

static int is_better_in(const best_t *b, double vol, int is_place, uint32_t id) {
    if (!b->found) {
        return 1;
    }
    if (fabs(vol - b->key[0]) > VOL_EPS) {
        return vol < b->key[0];
    }
    if (is_place != b->is_place) {
        return is_place;
    }
    return id < b->id;
}

/* Centre c inside the box of half extents h centred at m: x, y within, z in [z_lo, z_hi]. An
 * object of unknown height has no known centre, only a bottom, and that must be in the box
 * (within the same tolerance as "on", since a thing on the floor has its bottom at z_lo). */
static void consider_in(best_t *b, const wfs_object_t *o, const double m[2], const double h[2],
                        double z_lo, double z_hi, int is_place, uint32_t id) {
    const double *p = o->pose.p;
    double z = o->height_unknown ? p[2] - 0.5 * obj_height(o) : p[2];
    double slack = o->height_unknown ? WFS_ON_TOL_M : 0.0;
    if (fabs(p[0] - m[0]) > h[0] || fabs(p[1] - m[1]) > h[1] || z + slack < z_lo || z > z_hi) {
        return;
    }
    double vol = 4.0 * h[0] * h[1] * (z_hi - z_lo);
    if (!is_better_in(b, vol, is_place, id)) {
        return;
    }
    b->found = 1; b->key[0] = vol; b->key[1] = 0.0; b->is_place = is_place; b->id = id;
}

static surface_t place_surface(const wfs_place_t *p) {
    surface_t s = { { p->pose.p[0], p->pose.p[1] }, { 0.5 * p->extent[0], 0.5 * p->extent[1] },
                    p->pose.p[2], p->id, 1 };
    return s;
}

static surface_t object_surface(const wfs_object_t *o) {
    surface_t s = { { o->pose.p[0], o->pose.p[1] }, { 0, 0 },
                    o->pose.p[2] + 0.5 * obj_height(o), o->id, 0 };
    obj_half(o, s.half);
    return s;
}

static void find_container(best_t *b, const wfs_object_t *objs, uint32_t n_objs, uint32_t self,
                           const wfs_place_t *places, uint32_t n_places) {
    const wfs_object_t *o = &objs[self];
    for (uint32_t k = 0; k < n_places; k++) {
        const wfs_place_t *p = &places[k];
        if (p->is_container && p->opening[0] > 0.0 && p->opening[1] > 0.0 && p->opening[2] > 0.0) {
            double h[2] = { 0.5 * p->opening[0], 0.5 * p->opening[1] };
            consider_in(b, o, p->pose.p, h, p->pose.p[2] - p->opening[2], p->pose.p[2], 1, p->id);
        }
    }
    for (uint32_t k = 0; k < n_objs; k++) {
        const wfs_object_t *c = &objs[k];
        if (k == self || !c->container || c->state == ST_HELD || !(obj_height(c) > 0.0)
            || c->height_unknown) {          /* no known opening depth: nothing is "in" it */
            continue;
        }
        double h[2];
        obj_half(c, h);
        double z_lo = c->pose.p[2] - 0.5 * obj_height(c);
        consider_in(b, o, c->pose.p, h, z_lo, z_lo + obj_height(c), 0, c->id);
    }
}

static void find_support(best_t *b, const wfs_object_t *objs, uint32_t n_objs, uint32_t self,
                         const wfs_place_t *places, uint32_t n_places) {
    for (uint32_t k = 0; k < n_places; k++) {
        surface_t s = place_surface(&places[k]);
        consider_on(b, &objs[self], &s);
    }
    for (uint32_t k = 0; k < n_objs; k++) {
        if (k != self && objs[k].state != ST_HELD && !objs[k].height_unknown) {   /* top unknown */
            surface_t s = object_surface(&objs[k]);
            consider_on(b, &objs[self], &s);
        }
    }
}

void relations_assign_parents(wfs_object_t *objs, uint32_t n_objs,
                              const wfs_place_t *places, uint32_t n_places) {
    for (uint32_t i = 0; i < n_objs; i++) {
        best_t in = { 0, { 0.0, 0.0 }, 0.0, 0, 0 };
        best_t on = { 0, { 0.0, 0.0 }, 0.0, 0, 0 };
        objs[i].parent_id = 0;
        if (objs[i].state == ST_HELD) {
            continue;
        }
        find_container(&in, objs, n_objs, i, places, n_places);
        if (in.found) {
            objs[i].parent_id = in.id;
            continue;
        }
        find_support(&on, objs, n_objs, i, places, n_places);
        if (on.found) {
            objs[i].parent_id = on.id;
        }
    }
}
