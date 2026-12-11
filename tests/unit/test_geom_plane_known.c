// SOURCES: qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/frame.c qnx/eyes/armmask.c qnx/eyes/color.c qnx/eyes/crop.c qnx/plan/kin.c tests/synth/synth.c
/* tests/unit/test_geom_plane_known.c -- supports from the place table (plane_find_supports_known).
 *
 * The warehouse bench as the site has it: two shelf levels 12 cm wide, three order totes and an inbox
 * and a bin with 1 cm walls, and 19 objects on them. plane_find_supports alone cannot see these
 * surfaces (a support must be about 35 cm wide), so the objects on them are lost and the shelf
 * faces and tote walls become clusters. With the place table the surfaces are measured where
 * the table says they are: every object must come out, with the plane it stands on, and nothing
 * else. Then the table is made to lie, or to be garbage, or the surface is hidden: no plane
 * where there is none, no crash, and the discovery of unknown supports still works.
 * The table here is test data, as the tree's would be; nothing in qnx/eyes knows a layout. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../qnx/eyes/frame.h"
#include "../../qnx/eyes/geom.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W        WFS_CAM_W
#define H        WFS_CAM_H
#define NPIX     ((size_t)W * H)
#define MAXP     64
#define VOX_CAP  (1u << 17)

typedef struct {
    synth_prim_t prims[MAXP];
    int          nprim, obj0, nobj;
    wfs_place_t  places[WFS_MAX_PLACES + 8];
    uint32_t     nplaces;
} world_t;

typedef struct {
    int           nplanes, nclusters, nfits;
    wfs_plane_t   planes[WFS_PLANE_CAP];
    wfs_cluster_t clusters[WFS_MAX_OBJECTS];
    wfs_fit_t     fits[WFS_MAX_OBJECTS];
} result_t;

static uint16_t    g_depth[NPIX], g_alone[NPIX];
static wfs_pt_t    g_pts[NPIX], g_out[NPIX];
static wfs_voxel_t g_vox[VOX_CAP];
static uint32_t    g_queue[VOX_CAP];
static wfs_intrinsics_t g_k;
static wfs_pose_t  g_cam, g_cam_est;      /* g_cam_est: the pose the chain is told */
static double      g_worst_pos, g_worst_size, g_sum_pos, g_hid_pos, g_hid_size;
static int         g_matched, g_hidden_n;
static uint8_t     g_hidden[WFS_MAX_OBJECTS];

static synth_prim_t box(double w, double d, double h, double x, double y, double z) {
    return (synth_prim_t){ SHAPE_BOX, { w, d, h }, { x, y, z }, 0.0 };
}

static void place(world_t *w, const char *name, double x, double y, double top, double ex,
                  double ey, double depth) {
    wfs_place_t *p = &w->places[w->nplaces];
    memset(p, 0, sizeof *p);
    p->id = ++w->nplaces;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x; p->pose.p[1] = y; p->pose.p[2] = top; p->pose.q[0] = 1.0;
    p->extent[0] = ex; p->extent[1] = ey;
    if (depth > 0.0) {                       /* a container: the inside of the 1 cm walls */
        p->is_container = 1;
        p->opening[0] = ex - 0.02; p->opening[1] = ey - 0.02; p->opening[2] = depth;
    }
}

/* Floor and four walls of 1 cm: what host/plant/scene.py builds for a container. */
static void tote(world_t *w, double x, double y, double ex, double ey, double h) {
    const double hw = 0.5 * (h - 0.01), zc = 0.01 + hw;
    w->prims[w->nprim++] = box(ex, ey, 0.01, x, y, 0.005);
    w->prims[w->nprim++] = box(0.01, ey, 2 * hw, x + 0.5 * ex - 0.005, y, zc);
    w->prims[w->nprim++] = box(0.01, ey, 2 * hw, x - 0.5 * ex + 0.005, y, zc);
    w->prims[w->nprim++] = box(ex - 0.02, 0.01, 2 * hw, x, y + 0.5 * ey - 0.005, zc);
    w->prims[w->nprim++] = box(ex - 0.02, 0.01, 2 * hw, x, y - 0.5 * ey + 0.005, zc);
}

static void obj(world_t *w, uint32_t shape, double a, double b, double c, double x, double y,
                double z) {
    w->prims[w->nprim++] = (synth_prim_t){ shape, { a, b, c }, { x, y, z }, 0.0 };
    w->nobj++;
}

/* The warehouse bench as tests/scenes/warehouse.yaml has it (D-121, D-123): bench 1.02 x 1.40, shelf/lower
 * and shelf/upper 12 x 76 cm, three order totes and a bin with a 0.32 m opening, an inbox, and
 * the zone (which is no support). 19 objects: 5 on the upper shelf, 4 on the lower, 2 on the
 * bench and 8 in tote 1042 (a 3 x 3 pattern with an empty middle). Objects a hand must reach are
 * 0.15 m or more apart. Positions are the yaml's `pos` with the collision shapes of
 * data/warehouse_scene.xml (the camera sees the same bodies). */
static void warehouse_world(world_t *w) {
    memset(w, 0, sizeof *w);
    w->prims[w->nprim++] = box(1.02, 1.40, 0.04, 0.31, 0.0, -0.02);
    place(w, "bench", 0.31, 0.0, 0.0, 1.02, 1.40, 0.0);
    place(w, "lower", 0.61, 0.0, 0.05, 0.12, 0.76, 0.0);
    place(w, "upper", 0.73, 0.0, 0.10, 0.12, 0.76, 0.0);
    place(w, "1042", 0.36, 0.36, 0.12, 0.34, 0.34, 0.11);
    place(w, "1043", 0.36, 0.00, 0.12, 0.34, 0.34, 0.11);
    place(w, "1044", 0.36, -0.36, 0.12, 0.34, 0.34, 0.11);
    place(w, "inbox", 0.0, 0.45, 0.03, 0.34, 0.34, 0.02);
    place(w, "bin", 0.0, -0.45, 0.12, 0.34, 0.34, 0.11);
    place(w, "left", 0.55, 0.60, 0.0, 0.20, 0.12, 0.0);
    w->places[w->nplaces - 1].is_zone = 1;
    w->prims[w->nprim++] = box(0.12, 0.76, 0.05, 0.61, 0.0, 0.025);
    w->prims[w->nprim++] = box(0.12, 0.76, 0.10, 0.73, 0.0, 0.05);
    tote(w, 0.36, 0.36, 0.34, 0.34, 0.12);
    tote(w, 0.36, 0.00, 0.34, 0.34, 0.12);
    tote(w, 0.36, -0.36, 0.34, 0.34, 0.12);
    tote(w, 0.0, 0.45, 0.34, 0.34, 0.03);
    tote(w, 0.0, -0.45, 0.34, 0.34, 0.12);
    w->obj0 = w->nprim;
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.73, -0.15, 0.1105);        /* shelf/upper: gear */
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.73, 0.0, 0.1105);          /* gear.2 */
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.73, 0.15, 0.1105);         /* gear.3 */
    obj(w, SHAPE_BOX, 0.04, 0.06, 0.05, 0.73, -0.30, 0.1255);             /* bracket */
    obj(w, SHAPE_BOX, 0.05, 0.07, 0.04, 0.73, 0.30, 0.1205);              /* sensor-box */
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.10, 0.61, -0.30, 0.1005);        /* shelf/lower: oil */
    obj(w, SHAPE_CYLINDER, 0.0125, 0.0125, 0.06, 0.59, -0.10, 0.0805);    /* vial */
    obj(w, SHAPE_CYLINDER, 0.035, 0.035, 0.10, 0.61, 0.10, 0.1005);       /* solvent */
    obj(w, SHAPE_BOX, 0.10, 0.08, 0.08, 0.61, 0.30, 0.0905);              /* motor */
    obj(w, SHAPE_SPHERE, 0.0165, 0.0165, 0.0165, 0.30, 0.63, 0.017);      /* bench: bearing */
    obj(w, SHAPE_SPHERE, 0.0375, 0.0375, 0.0375, 0.30, -0.63, 0.038);     /* apple */
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.36, 0.27, 0.0205);         /* tote 1042: gears */
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.36, 0.45, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.235, 0.235, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.485, 0.235, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.235, 0.485, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.485, 0.485, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.235, 0.36, 0.0205);
    obj(w, SHAPE_CYLINDER, 0.03, 0.03, 0.02, 0.485, 0.36, 0.0205);
}

static void camera(void) {
    const double f = 240.0 / tan(27.5 * WFS_GEOM_PI / 180.0);   /* fovy 55 (D-123) */
    const double eye[3] = { 0.32, 0.0, 1.1 }, tgt[3] = { 0.3201, 0.0, 0.0 };
    g_k = (wfs_intrinsics_t){ f, f, 319.5, 239.5 };
    synth_look_at(eye, tgt, &g_cam);
    g_cam_est = g_cam;
}

/* Renders the world and runs the chain with the table given (NULL: none). */
static void perceive(const world_t *w, double sigma, const wfs_place_t *pl, uint32_t npl,
                     uint64_t seed, int max_planes, result_t *r) {
    synth_render_depth(g_depth, NULL, W, H, &g_k, &g_cam, w->prims, w->nprim, sigma, seed);
    size_t n = backproject_depth_image(g_depth, W, H, &g_k, &g_cam_est, 1, g_pts, NPIX);
    r->nplanes = plane_find_supports_known(g_pts, &n, pl, npl, seed, r->planes, max_planes);
    wfs_cluster_ws_t ws = { g_vox, g_queue, VOX_CAP, 0 };
    r->nclusters = cluster_find_objects(g_pts, n, r->planes, r->nplanes, &ws, g_out, r->clusters,
                                        WFS_MAX_OBJECTS);
    r->nfits = 0;
    for (int i = 0; i < r->nclusters; i++) {
        if (fit_cluster_shape(&g_out[r->clusters[i].first], r->clusters[i].count, r->planes,
                              r->nplanes, &r->fits[r->nfits]) == 0) {
            r->nfits++;
        }
    }
}

static double base_z(const synth_prim_t *o) {
    return o->c[2] - (o->shape == SHAPE_SPHERE ? o->size[0] : 0.5 * o->size[2]);
}

/* The share of an object's pixels, drawn alone, that the rest of the world leaves in the picture.
 * A tote wall hides the near edge of a part that stands within 2 cm behind it: the top face is
 * cut by a straight line, which no outline fit can tell from a part with that edge. */
static double visible_share(const world_t *w, int i) {
    synth_render_depth(g_alone, NULL, W, H, &g_k, &g_cam, &w->prims[w->obj0 + i], 1, 0.0, 1);
    synth_render_depth(g_depth, NULL, W, H, &g_k, &g_cam, w->prims, w->nprim, 0.0, 1);
    size_t all = 0, seen = 0;
    for (size_t k = 0; k < NPIX; k++) {
        if (g_alone[k] != 0) {
            all++;
            seen += abs((int)g_depth[k] - (int)g_alone[k]) <= 1;
        }
    }
    return all > 0 ? (double)seen / (double)all : 0.0;
}

/* Marks the objects a wall hides a tenth or more of. */
static void find_hidden(const world_t *w) {
    g_hidden_n = 0;
    for (int i = 0; i < w->nobj; i++) {
        g_hidden[i] = visible_share(w, i) < 0.9;
        g_hidden_n += g_hidden[i];
    }
}

/* Each object of the world against the nearest fit, each fit once: shape, centre, size, and the
 * plane it stands on. An object a wall hides part of is found and stands on its plane, but its
 * shape, centre and size are only reported (g_hid_*). */
static void check_objects(const world_t *w, const result_t *r, double pos_tol) {
    int used[WFS_MAX_OBJECTS] = { 0 };
    for (int i = 0; i < w->nobj; i++) {
        const synth_prim_t *o = &w->prims[w->obj0 + i];
        int best = -1;
        double best_e = 1e30;
        for (int k = 0; k < r->nfits; k++) {
            const double e = math3d_dist_v3(r->fits[k].pose.p, o->c);
            if (!used[k] && e < best_e) {
                best_e = e;
                best = k;
            }
        }
        CHECK(best >= 0 && best_e < 0.02);
        if (best < 0 || best_e >= 0.02) {
            continue;
        }
        const wfs_fit_t *f = &r->fits[best];
        used[best] = 1;
        const double ds = o->shape == SHAPE_BOX ? fabs(f->size[2] - o->size[2])
                                                : fabs(f->size[0] - o->size[0]);
        if (g_hidden[i]) {
            g_hid_pos = fmax(g_hid_pos, best_e);
            g_hid_size = fmax(g_hid_size, ds);
        } else {
            CHECK_EQ_INT(f->shape, o->shape);
            CHECK(best_e < pos_tol);
            g_worst_pos = fmax(g_worst_pos, best_e);
            g_sum_pos += best_e;
            g_matched++;
            CHECK(ds < 0.006);
            g_worst_size = fmax(g_worst_size, ds);
        }
        CHECK(f->support >= 0 && f->support < r->nplanes);
        if (f->support >= 0 && f->support < r->nplanes) {
            const wfs_plane_t *sp = &r->planes[f->support];
            CHECK_NEAR(sp->d, base_z(o), 0.003);          /* the plane it really stands on */
            CHECK_EQ_INT(sp->bounded, 1);
        }
    }
}

static void test_warehouse_bench(double sigma, uint64_t seed, double pos_tol) {
    world_t w;
    result_t r;
    warehouse_world(&w);
    static int hidden_done;
    if (!hidden_done) {                                  /* the same world every time */
        hidden_done = 1;
        find_hidden(&w);
        CHECK_EQ_INT(g_hidden_n, 2);       /* gear.6, gear.7: the stops by 1042's near wall */
    }
    perceive(&w, sigma, w.places, w.nplaces, seed, WFS_PLANE_CAP, &r);
    CHECK_EQ_INT(r.nplanes, 8);                          /* every place but the zone */
    const double want[8] = { 0.0, 0.05, 0.10, 0.01, 0.01, 0.01, 0.01, 0.01 };
    for (int k = 0; k < r.nplanes && k < 8; k++) {
        CHECK_EQ_INT(r.planes[k].bounded, 1);
        CHECK_NEAR(r.planes[k].d, want[k], 0.0015);
        CHECK(r.planes[k].n[2] > 0.9995);
        CHECK(r.planes[k].inliers > 500);
    }
    CHECK_EQ_INT(r.nclusters, w.nobj);                   /* neither a miss nor a ghost */
    CHECK_EQ_INT(r.nfits, w.nobj);
    check_objects(&w, &r, pos_tol);
}

/* Planes of a result: how many are known (bounded), and how many lie at a height. */
static int count_bounded(const result_t *r) {
    int n = 0;
    for (int k = 0; k < r->nplanes; k++) {
        n += r->planes[k].bounded != 0;
    }
    return n;
}

static int count_level(const result_t *r, double d) {
    int n = 0;
    for (int k = 0; k < r->nplanes; k++) {
        n += fabs(r->planes[k].n[2] - 1.0) < 0.001 && fabs(r->planes[k].d - d) < 0.001;
    }
    return n;
}

/* The same bench with no table, or a table that is wrong about the height: the shelves (12 cm
 * wide) are not supports then and no plane is a known one, but the bench is found, once, and
 * nothing crashes. The tote floors (32 cm, all at 1 cm) are wide enough to be found as well. */
static void test_discovery_fallback(void) {
    world_t w;
    result_t r, r2;
    warehouse_world(&w);
    perceive(&w, 0.0, NULL, 0, 7, WFS_PLANE_CAP, &r);
    CHECK_EQ_INT(count_bounded(&r), 0);
    CHECK_EQ_INT(count_level(&r, 0.0), 1);               /* the bench, discovered */
    CHECK_EQ_INT(count_level(&r, 0.05) + count_level(&r, 0.10), 0);   /* not the shelves */

    w.places[0].pose.p[2] = 0.20;                        /* the table puts the bench 20 cm up */
    perceive(&w, 0.0, w.places, 1, 7, WFS_PLANE_CAP, &r2);
    CHECK_EQ_INT(count_bounded(&r2), 0);                 /* not known: found by discovery */
    CHECK_EQ_INT(count_level(&r2, 0.0), 1);
    CHECK_EQ_INT(count_level(&r2, 0.20), 0);
}

/* A place the table lists but the camera cannot see, or sees as something else, gives no plane;
 * the rest are unaffected. */
static void test_unseen_places(void) {
    world_t w;
    result_t r;
    warehouse_world(&w);
    place(&w, "phantom", 0.72, -0.55, 0.0, 0.10, 0.10, 0.0);       /* on the bench: it is seen */
    place(&w, "far", 3.0, 3.0, 0.0, 0.30, 0.30, 0.0);              /* outside the picture */
    place(&w, "high", 0.32, 0.0, 0.50, 0.30, 0.30, 0.0);           /* nothing at that height */
    perceive(&w, 0.0, w.places, w.nplaces, 3, WFS_PLANE_CAP, &r);
    CHECK_EQ_INT(r.nplanes, 9);                          /* the 8, and the phantom on the bench */
    CHECK_EQ_INT(r.nfits, w.nobj);

    /* a slab hides the whole footprint of the upper shelf: no plane for it, and no crash */
    w.prims[w.nprim++] = box(0.30, 0.90, 0.02, 0.72, 0.0, 0.25);
    perceive(&w, 0.0, w.places, 11, 3, WFS_PLANE_CAP, &r);
    int upper = 0;
    for (int k = 0; k < r.nplanes; k++) {
        upper += fabs(r.planes[k].d - 0.10) < 0.002;
    }
    CHECK_EQ_INT(upper, 0);
}

/* Entries that are not places: NaN, infinity, no extent, a zone, more than the table holds. */
static void test_garbage_table(void) {
    world_t w;
    result_t r, ref;
    wfs_place_t bad[WFS_MAX_PLACES + 8];
    warehouse_world(&w);
    perceive(&w, 0.0, w.places, w.nplaces, 5, WFS_PLANE_CAP, &ref);
    memset(bad, 0, sizeof bad);
    for (int i = 0; i < WFS_MAX_PLACES + 8; i++) {
        bad[i].extent[0] = bad[i].extent[1] = 0.1;
        bad[i].pose.p[0] = 0.4;
        bad[i].pose.q[0] = 1.0;
    }
    bad[0].pose.p[0] = NAN;
    bad[1].pose.p[2] = INFINITY;
    bad[2].extent[0] = -1.0;
    bad[3].extent[1] = 0.0;
    bad[4].extent[0] = NAN;
    bad[5].is_zone = 1;
    bad[6].is_container = 1;                              /* a container with no opening */
    bad[6].opening[2] = NAN;
    bad[7].extent[0] = 1e9;
    for (int i = 8; i < WFS_MAX_PLACES + 8; i++) {        /* then more entries than the table */
        bad[i].pose.p[2] = 0.30 + 0.001 * i;
    }
    perceive(&w, 0.0, bad, WFS_MAX_PLACES + 8, 5, WFS_PLANE_CAP, &r);
    CHECK(r.nplanes >= 0 && r.nplanes <= WFS_PLANE_CAP);
    perceive(&w, 0.0, w.places, 0, 5, WFS_PLANE_CAP, &r);             /* a table of none */
    CHECK_EQ_INT(count_bounded(&r), 0);
    CHECK_EQ_INT(count_level(&r, 0.0), 1);
    perceive(&w, 0.0, w.places, w.nplaces, 5, 3, &r);                 /* room for 3 planes */
    CHECK_EQ_INT(r.nplanes, 3);
    CHECK_EQ_INT(plane_find_supports_known(NULL, NULL, NULL, 0, 0, NULL, 0), 0);
    size_t nz = 0;
    CHECK_EQ_INT(plane_find_supports_known(g_pts, &nz, w.places, w.nplaces, 1, r.planes, 0), 0);
    CHECK_EQ_INT(plane_find_supports_known(g_pts, &nz, w.places, w.nplaces, 1, r.planes,
                                           WFS_PLANE_CAP), 0);        /* no points: no planes */
    perceive(&w, 0.0, w.places, w.nplaces, 5, WFS_PLANE_CAP, &r);     /* and the same again */
    CHECK_EQ_INT(r.nplanes, ref.nplanes);
    CHECK_EQ_INT(r.nfits, ref.nfits);
    for (int k = 0; k < r.nplanes; k++) {
        CHECK(memcmp(&r.planes[k], &ref.planes[k], sizeof r.planes[k]) == 0);
    }
}

/* A support the table does not list is still found. Here the bench is left out of it: the
 * shelves and totes are measured, the bench is discovered, and every object still comes out. */
static void test_unknown_support_beside_known(void) {
    world_t w;
    result_t r;
    warehouse_world(&w);
    perceive(&w, 0.0, &w.places[1], w.nplaces - 1, 9, WFS_PLANE_CAP, &r);
    CHECK_EQ_INT(r.nplanes, 8);
    CHECK_EQ_INT(r.planes[7].bounded, 0);                  /* the last is the discovered bench */
    CHECK_NEAR(r.planes[7].d, 0.0, 0.001);
    int known = 0;
    for (int k = 0; k < 7; k++) {
        known += r.planes[k].bounded;
    }
    CHECK_EQ_INT(known, 7);
    CHECK_EQ_INT(r.nfits, w.nobj);
    for (int i = 0; i < r.nfits; i++) {
        const wfs_plane_t *sp = &r.planes[r.fits[i].support];
        CHECK(sp->bounded || fabs(sp->d) < 0.001);          /* a bench object stands on the bench */
    }
}

/* frame_find_objects hands the table to the planes step: the warehouse bench in one call, with the
 * tracker's detections ready to use. */
static wfs_frame_scratch_t g_scr;
static wfs_frame_out_t     g_fout;

static void test_frame_with_places(void) {
    world_t w;
    warehouse_world(&w);
    synth_render_depth(g_depth, NULL, W, H, &g_k, &g_cam, w.prims, w.nprim, 0.0, 1);
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = g_depth;
    in.w = W;
    in.h = H;
    in.k = g_k;
    in.cam_to_bench = g_cam;
    in.seed = 1;
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_fout), WFS_FRAME_OK);
    CHECK(g_fout.ndets < w.nobj);                         /* no table: the shelves are not seen */
    in.places = w.places;
    in.n_places = w.nplaces;
    CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_fout), WFS_FRAME_OK);
    CHECK_EQ_INT(g_fout.nplanes, 8);
    CHECK_EQ_INT(g_fout.ndets, w.nobj);
    CHECK_EQ_INT(g_fout.n_unfit, 0);
    for (int i = 0; i < w.nobj; i++) {
        const synth_prim_t *o = &w.prims[w.obj0 + i];
        int hit = 0;
        for (int k = 0; k < g_fout.ndets; k++) {
            hit += math3d_dist_v3(g_fout.dets[k].centre, o->c) < 0.005 &&
                   g_fout.dets[k].shape == o->shape;
        }
        CHECK_EQ_INT(hit, 1);
    }
    /* cost of the table, host CPU time only (a proxy, not a QNX number): the chain with and
     * without it, median of 7 */
    double ms[2][7];
    for (int with = 0; with < 2; with++) {
        in.places = with ? w.places : NULL;
        in.n_places = with ? w.nplaces : 0;
        for (int rep = 0; rep < 7; rep++) {
            const clock_t t0 = clock();
            CHECK_EQ_INT(frame_find_objects(&in, &g_scr, &g_fout), WFS_FRAME_OK);
            ms[with][rep] = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;
        }
        for (int a = 0; a < 7; a++) {
            for (int b = a + 1; b < 7; b++) {
                if (ms[with][b] < ms[with][a]) {
                    const double t = ms[with][a];
                    ms[with][a] = ms[with][b];
                    ms[with][b] = t;
                }
            }
        }
    }
    printf("frame_find_objects, warehouse bench, host CPU median of 7: %.1f ms without the table, "
           "%.1f ms with it\n", ms[0][3], ms[1][3]);
}

/* A surface is level when its footprint cannot show a tilt (the shelves, the tote floors: noise
 * only), and keeps a tilt it can show. The chain is told a camera turned by 0.4 degrees about
 * its own x axis: the bench (1.02 x 1.40 m) stands about 4 mm off level at its edges and stays
 * tilted (0.007); a shelf or a tote floor stands within 1 mm and is level, at the height it has. */
static void test_tilt(void) {
    world_t w;
    result_t r;
    warehouse_world(&w);
    const double ax[3] = { 1.0, 0.0, 0.0 };
    double qe[4];
    math3d_make_quat(ax, 0.4 * WFS_GEOM_PI / 180.0, qe);
    math3d_mul_quat(g_cam.q, qe, g_cam_est.q);
    perceive(&w, 0.0, w.places, w.nplaces, 1, WFS_PLANE_CAP, &r);
    g_cam_est = g_cam;
    CHECK_EQ_INT(r.nplanes, 8);
    const double bench_tilt = hypot(r.planes[0].n[0], r.planes[0].n[1]);
    CHECK(bench_tilt > 0.005 && bench_tilt < 0.009);      /* the bench: tilted, as told */
    for (int k = 1; k < r.nplanes && k < 8; k++) {
        CHECK_EQ_INT(r.planes[k].bounded, 1);
        CHECK(r.planes[k].n[2] == 1.0);                   /* the rest: level */
        CHECK(r.planes[k].n[0] == 0.0 && r.planes[k].n[1] == 0.0);
    }
}

/* A bench object next to a tote: the tote floor is 1 cm over the bench, which a cluster's lowest
 * point (4 mm over the bench once the support band is cut) cannot tell from the bench by height
 * alone. Only the footprint can. */
static void test_pick_support(void) {
    wfs_plane_t pl[3];
    memset(pl, 0, sizeof pl);
    pl[0] = (wfs_plane_t){ { 0.0, 0.0, 1.0 }, 0.0, 1000, 1, { -1.0, -1.0 }, { 1.0, 1.0 } };
    pl[1] = (wfs_plane_t){ { 0.0, 0.0, 1.0 }, 0.01, 1000, 1, { 0.2, 0.2 }, { 0.4, 0.4 } };
    pl[2] = (wfs_plane_t){ { 0.0, 0.0, 1.0 }, 0.50, 1000, 0, { 0.0, 0.0 }, { 0.0, 0.0 } };
    wfs_pt_t c[100];
    for (int i = 0; i < 100; i++) {
        c[i] = (wfs_pt_t){ 0.0f, 0.0f, 0.0f };
    }
    for (int i = 0; i < 100; i++) {                    /* 4 cm tall, over (0.7, 0.7): the bench */
        c[i] = (wfs_pt_t){ 0.7f + 0.01f * (float)(i % 5), 0.7f, 0.004f + 0.0004f * (float)i };
    }
    CHECK_EQ_INT(plane_pick_support(c, 100, pl, 3), 0);
    for (int i = 0; i < 100; i++) {                       /* over the tote, 4 mm over its floor */
        c[i].x = 0.28f + 0.01f * (float)(i % 5);
        c[i].y = 0.30f;
        c[i].z += 0.010f;
    }
    CHECK_EQ_INT(plane_pick_support(c, 100, pl, 3), 1);
    for (int i = 0; i < 100; i++) {                       /* over the bench at 1.4 cm: the bench */
        c[i].x = 0.7f;
    }
    CHECK_EQ_INT(plane_pick_support(c, 100, pl, 3), 0);
    for (int i = 0; i < 100; i++) {                       /* under every plane */
        c[i].z = -0.2f;
    }
    CHECK_EQ_INT(plane_pick_support(c, 100, pl, 3), -1);
}

int main(void) {
    camera();
    test_warehouse_bench(0.0, 1, 0.003);
    const double clean_pos = g_worst_pos, clean_size = g_worst_size;
    const int clean_n = g_matched;
    g_worst_pos = g_worst_size = g_sum_pos = 0.0;
    g_matched = 0;
    for (uint64_t seed = 1; seed <= 6; seed++) {
        test_warehouse_bench(0.001, seed, 0.006);                    /* 1 mm of depth noise */
    }
    printf("warehouse bench, 19 objects: noise-free worst centre error %.3f mm, size %.3f mm (%d "
           "matched); 1 mm noise over 6 frames mean %.3f mm, worst %.3f mm, size %.3f mm "
           "(%d matched); %d objects part hidden by a wall, worst centre %.3f mm, size %.3f mm "
           "(reported, not checked)\n", clean_pos * 1e3, clean_size * 1e3, clean_n,
           1e3 * g_sum_pos / (g_matched ? g_matched : 1), g_worst_pos * 1e3,
           g_worst_size * 1e3, g_matched, g_hidden_n, g_hid_pos * 1e3, g_hid_size * 1e3);
    test_discovery_fallback();
    test_unseen_places();
    test_garbage_table();
    test_unknown_support_beside_known();
    test_frame_with_places();
    test_pick_support();
    test_tilt();
    return UT_DONE();
}
