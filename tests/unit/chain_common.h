/* tests/unit/chain_common.h -- the perception-to-tree chain on synthetic depth frames (host only).
 * Per frame: depth -> backproject -> armmask -> plane -> cluster -> fit (L3) -> tracker -> names
 * -> scene model (L4) -> resolve_path (L6), each through its public header. Glue the scene
 * process does not have yet is written here: the stub coprocessor (the truth object within
 * WFS_VERIFY_TOL_M of a blob names it), name assignment and the tracker's blocked() callback.
 * World: data/warehouse_scene.xml under its overhead camera; bracket and motor are their bounding box.
 * Speed: the bench is rendered once; each moving primitive in a window, z-merged. */
#ifndef WFS_CHAIN_COMMON_H
#define WFS_CHAIN_COMMON_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/geom.h"
#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/plan/arm_capsules.gen.h"
#include "../../qnx/plan/kin.h"
#include "../../qnx/scene/names.h"
#include "../../qnx/scene/scene_model.h"
#include "../../qnx/tree/resolve.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define CH_W        WFS_CAM_W
#define CH_H        WFS_CAM_H
#define CH_NPIX     ((size_t)CH_W * (size_t)CH_H)
#define CH_VOX_CAP  (1u << 17)
#define CH_MAX_OBJ  16
#define CH_MAX_PRIM 40                   /* static boxes */
#define CH_MAX_CL   WFS_MAX_OBJECTS      /* the cluster cap applies before the size filter */
#define CH_FIRST_ID 100u                 /* object ids start clear of the place ids */
#define CH_FRAME_NS (1000000000ULL / WFS_CAM_FPS)
#define CH_FLAT     1
#define CH_WAREHOUSE     0

enum { CH_BENCH = 1, CH_ZONE, CH_SHELF, CH_LOWER, CH_UPPER, CH_ORDERS, CH_T1042, CH_T1043,
       CH_T1044, CH_INBOX, CH_BIN, CH_NPLACES = CH_BIN };

typedef struct {
    const char  *name;        /* the warehouse scene's name (messages only) */
    synth_prim_t prim;        /* shape, size (shm.h convention), centre; yaw for a box */
    uint8_t      rgb[3];
    int          place, present;   /* the place id it stands on or in; 0: not in the world now */
    char         cls[WFS_CLASS_LEN];   /* what the stub coprocessor says: the name up to the dot */
} ch_obj_t;

typedef struct {
    wfs_intrinsics_t k;
    wfs_pose_t       cam;
    wfs_place_t      places[CH_NPLACES];
    ch_obj_t         obj[CH_MAX_OBJ];
    synth_prim_t     stat[CH_MAX_PRIM];         /* the bench, shelves and totes */
    wfs_capsule_t    caps[WFS_ARM_NCAPSULES];   /* the arm, always in the picture */
    int              nplaces, nobj, nstat, ncaps;   /* nplaces: 2 in the flat world */
    uint16_t         bg[CH_NPIX], cur[CH_NPIX], win[CH_NPIX];
    wfs_pt_t         pts[CH_NPIX], out[CH_NPIX];
    wfs_voxel_t      vox[CH_VOX_CAP];
    uint32_t         queue[CH_VOX_CAP];
    wfs_plane_t      planes[WFS_PLANE_MAX];
    int              nplanes, nclusters, nfits;
    wfs_cluster_t    clusters[CH_MAX_CL];
    wfs_detection_t  dets[CH_MAX_CL];
    wfs_tracker_t    tr;
    wfs_name_table_t names;
    wfs_scene_t      scene;
    uint64_t         t_ns;
    int              frame;                     /* frames stepped so far */
} ch_t;

static inline synth_prim_t ch_box(double w, double d, double h, double x, double y, double z) {
    return (synth_prim_t){ SHAPE_BOX, { w, d, h }, { x, y, z }, 0.0 };
}

/* A container: floor and four walls of 1 cm, as host/plant/scene.py builds them. */
static inline void ch_add_tote(ch_t *c, double cx, double cy, double dx, double dy, double h) {
    double hw = 0.5 * (h - 0.01), zc = 0.01 + hw;
    c->stat[c->nstat++] = ch_box(dx, dy, 0.01, cx, cy, 0.005);
    c->stat[c->nstat++] = ch_box(0.01, dy, 2 * hw, cx + 0.5 * dx - 0.005, cy, zc);
    c->stat[c->nstat++] = ch_box(0.01, dy, 2 * hw, cx - 0.5 * dx + 0.005, cy, zc);
    c->stat[c->nstat++] = ch_box(dx - 0.02, 0.01, 2 * hw, cx, cy + 0.5 * dy - 0.005, zc);
    c->stat[c->nstat++] = ch_box(dx - 0.02, 0.01, 2 * hw, cx, cy - 0.5 * dy + 0.005, zc);
}

static inline void ch_place(ch_t *c, int id, int parent, const char *name, double x, double y,
                            double top, double w, double d, double open_depth) {
    wfs_place_t *p = &c->places[id - 1];
    p->id = (uint32_t)id;
    p->parent_id = (uint32_t)parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->pose.p[0] = x; p->pose.p[1] = y; p->pose.p[2] = top; p->pose.q[0] = 1.0;
    p->extent[0] = w; p->extent[1] = d; p->uid = 1001; p->gid = 100; p->mode = 0775;
    if (open_depth > 0.0) {              /* the opening is the inside of the 1 cm walls */
        p->is_container = 1;
        p->opening[0] = w - 0.02; p->opening[1] = d - 0.02; p->opening[2] = open_depth;
    }
}

#define CYL(r, h) SHAPE_CYLINDER, { r, r, h }
#define BOX(w, d, h) SHAPE_BOX, { w, d, h }
#define SPH(r) SHAPE_SPHERE, { r, r, r }
#define V3(a, b, c) { a, b, c }
#define OBJ(n, shape, at, rgb, pl) { n, { shape, at, 0.0 }, rgb, pl, 1, "" }

static const ch_obj_t CH_SPEC[] = {
    OBJ("gear", CYL(0.03, 0.02), V3(0.64, -0.15, 0.1105), V3(191, 196, 204), CH_UPPER),
    OBJ("gear.2", CYL(0.03, 0.02), V3(0.64, -0.05, 0.1105), V3(191, 196, 204), CH_UPPER),
    OBJ("bracket", BOX(0.04, 0.06, 0.05), V3(0.64, 0.05, 0.1255), V3(191, 196, 204), CH_UPPER),
    OBJ("sensor-box", BOX(0.05, 0.07, 0.04), V3(0.64, 0.15, 0.1205), V3(38, 140, 89), CH_UPPER),
    OBJ("oil-bottle", CYL(0.03, 0.10), V3(0.52, -0.15, 0.1005), V3(230, 204, 77), CH_LOWER),
    OBJ("vial", CYL(0.0125, 0.06), V3(0.52, -0.05, 0.0805), V3(77, 140, 242), CH_LOWER),
    OBJ("solvent", CYL(0.035, 0.12), V3(0.52, 0.05, 0.1105), V3(230, 153, 26), CH_LOWER),
    OBJ("motor", BOX(0.10, 0.08, 0.08), V3(0.52, 0.15, 0.0905), V3(26, 26, 26), CH_LOWER),
    OBJ("ball-bearing", SPH(0.0165), V3(0.30, 0.54, 0.017), V3(77, 79, 84), CH_BENCH),
    OBJ("apple", SPH(0.0375), V3(0.30, -0.54, 0.038), V3(204, 26, 26), CH_BENCH),
    OBJ("gear.3", CYL(0.03, 0.02), V3(0.28, 0.25, 0.0205), V3(140, 145, 153), CH_T1042),
    OBJ("gear.4", CYL(0.03, 0.02), V3(0.36, 0.25, 0.0205), V3(140, 145, 153), CH_T1042),
    OBJ("gear.5", CYL(0.03, 0.02), V3(0.28, 0.33, 0.0205), V3(140, 145, 153), CH_T1042),
    OBJ("gear.6", CYL(0.03, 0.02), V3(0.36, 0.33, 0.0205), V3(140, 145, 153), CH_T1042),
    OBJ("gear.7", CYL(0.03, 0.02), V3(0.28, 0.41, 0.0205), V3(140, 145, 153), CH_T1042),
};

/* data/warehouse_scene.xml and tests/scenes/warehouse.yaml on lane L7, numbers copied. flat = CH_FLAT: the
 * same 15 objects on the open bench (z lowered by what they stood on), no shelf or totes.
 * plane_find_supports takes only 35 cm wide supports, so in the warehouse world the geometry cannot
 * see what stands on them (test_chain_warehouse.c); the rest of the chain is tested flat. */
static inline void ch_build_world(ch_t *c, int flat) {
    static const double TOP[] = { 0, 0, 0, 0, 0.05, 0.10, 0, 0.01 };   /* by place id */
    const double f = 240.0 / tan(22.5 * WFS_GEOM_PI / 180.0);          /* fovy 45 deg, 480 rows */
    /* the target is a hair off nadir so look_at's up vector is not degenerate */
    const double eye[3] = { 0.32, 0.0, 1.1 }, tgt[3] = { 0.3201, 0.0, 0.0 };
    memset(c, 0, sizeof *c);
    c->k = (wfs_intrinsics_t){ f, f, 319.5, 239.5 };
    synth_look_at(eye, tgt, &c->cam);
    ch_place(c, CH_BENCH, 0, "bench", 0.32, 0.0, 0.0, 0.80, 1.20, 0.0);
    ch_place(c, CH_ZONE, CH_BENCH, "left", 0.50, 0.54, 0.0, 0.30, 0.12, 0.0);
    c->places[CH_ZONE - 1].is_zone = 1;
    c->nplaces = 2;
    c->stat[c->nstat++] = ch_box(0.80, 1.20, 0.04, 0.32, 0.0, -0.02);
    if (!flat) {
        ch_place(c, CH_SHELF, 0, "shelf", 0.58, 0.0, 0.0, 0.0, 0.0, 0.0);
        ch_place(c, CH_LOWER, CH_SHELF, "lower", 0.52, 0.0, 0.05, 0.12, 0.50, 0.0);
        ch_place(c, CH_UPPER, CH_SHELF, "upper", 0.64, 0.0, 0.10, 0.12, 0.50, 0.0);
        ch_place(c, CH_ORDERS, 0, "orders", 0.32, 0.0, 0.0, 0.0, 0.0, 0.0);
        ch_place(c, CH_T1042, CH_ORDERS, "1042", 0.32, 0.33, 0.12, 0.20, 0.30, 0.11);
        ch_place(c, CH_T1043, CH_ORDERS, "1043", 0.32, 0.00, 0.12, 0.20, 0.30, 0.11);
        ch_place(c, CH_T1044, CH_ORDERS, "1044", 0.32, -0.33, 0.12, 0.20, 0.30, 0.11);
        ch_place(c, CH_INBOX, 0, "inbox", 0.07, 0.42, 0.03, 0.20, 0.25, 0.02);
        ch_place(c, CH_BIN, 0, "bin", 0.07, -0.42, 0.12, 0.20, 0.25, 0.11);
        c->nplaces = CH_NPLACES;
        c->stat[c->nstat++] = ch_box(0.12, 0.50, 0.05, 0.52, 0.0, 0.025);
        c->stat[c->nstat++] = ch_box(0.12, 0.50, 0.10, 0.64, 0.0, 0.05);
        ch_add_tote(c, 0.32, 0.33, 0.20, 0.30, 0.12);
        ch_add_tote(c, 0.32, 0.00, 0.20, 0.30, 0.12);
        ch_add_tote(c, 0.32, -0.33, 0.20, 0.30, 0.12);
        ch_add_tote(c, 0.07, 0.42, 0.20, 0.25, 0.03);
        ch_add_tote(c, 0.07, -0.42, 0.20, 0.25, 0.12);
    }
    for (size_t i = 0; i < sizeof CH_SPEC / sizeof CH_SPEC[0]; i++) {
        ch_obj_t *o = &c->obj[c->nobj++];
        *o = CH_SPEC[i];
        snprintf(o->cls, sizeof o->cls, "%.*s", (int)strcspn(o->name, "."), o->name);
        o->present = 1;
        if (flat) {
            o->prim.c[2] -= TOP[o->place];
            o->place = CH_BENCH;
        }
    }
}

/* Radius of a sphere that holds the primitive, for the render window. */
static inline double ch_radius(const synth_prim_t *p) {
    double cyl = hypot(p->size[0], 0.5 * p->size[2]), box = 0.5 * math3d_norm_v3(p->size);
    return p->shape == SHAPE_SPHERE ? p->size[0] : (p->shape == SHAPE_CYLINDER ? cyl : box);
}

/* Renders one primitive in a window around its bounding sphere and z-merges it into cur. */
static inline void ch_blit(ch_t *c, const synth_prim_t *p) {
    double u, v, z, rho = ch_radius(p);
    int u0 = 0, v0 = 0, u1 = CH_W, v1 = CH_H;
    if (backproject_project_point(&c->k, &c->cam, p->c, &u, &v, &z) == 0 && z - rho > 0.1) {
        double pad = rho * c->k.fx / (z - rho) + 3.0;
        u0 = (int)fmax(0.0, floor(u - pad)); u1 = (int)fmin(CH_W, ceil(u + pad) + 1.0);
        v0 = (int)fmax(0.0, floor(v - pad)); v1 = (int)fmin(CH_H, ceil(v + pad) + 1.0);
    }
    if (u1 <= u0 || v1 <= v0) {
        return;
    }
    wfs_intrinsics_t kw = c->k;
    kw.cx -= u0; kw.cy -= v0;
    synth_render_depth(c->win, NULL, u1 - u0, v1 - v0, &kw, &c->cam, p, 1, 0.0, 0);
    for (int j = 0; j < v1 - v0; j++) {
        for (int i = 0; i < u1 - u0; i++) {
            uint16_t d = c->win[(size_t)j * (size_t)(u1 - u0) + (size_t)i];
            size_t at = (size_t)(v0 + j) * CH_W + (size_t)(u0 + i);
            if (d != 0 && (c->cur[at] == 0 || d < c->cur[at])) {
                c->cur[at] = d;
            }
        }
    }
}

/* The arm at q: L2's arm_capsules.gen.h on the kin frames (frame.h clashes with tracker.h). */
static inline void ch_set_arm(ch_t *c, const double q[WFS_ARM_NJOINTS]) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    c->ncaps = WFS_ARM_NCAPSULES;
    for (int i = 0; i < c->ncaps; i++) {
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].a, c->caps[i].a);
        math3d_apply_pose(&f[WFS_ARM_CAPSULES[i].frame], WFS_ARM_CAPSULES[i].b, c->caps[i].b);
        c->caps[i].r = WFS_ARM_CAPSULES[i].r;
    }
}

/* Drawn as a chain of spheres of the capsule radius, half a radius apart: inside the mask's pad. */
static inline void ch_blit_arm(ch_t *c) {
    for (int i = 0; i < c->ncaps; i++) {
        double d[3], r = c->caps[i].r;
        math3d_sub_v3(c->caps[i].b, c->caps[i].a, d);
        int n = (int)ceil(math3d_norm_v3(d) / (0.5 * r)) + 2;
        for (int s = 0; s < n; s++) {
            synth_prim_t sp = { SHAPE_SPHERE, { r, r, r }, { 0, 0, 0 }, 0.0 };
            math3d_axpy_v3(c->caps[i].a, (double)s / (double)(n - 1), d, sp.c);
            ch_blit(c, &sp);
        }
    }
}

/* The frame: background, objects, arm; then uniform sensor noise (sigma in metres) and dropout
 * (a fraction of the pixels reads 0). */
static inline void ch_render(ch_t *c, double sigma_m, double dropout, uint64_t seed) {
    memcpy(c->cur, c->bg, sizeof c->cur);
    for (int i = 0; i < c->nobj; i++) {
        if (c->obj[i].present) {
            ch_blit(c, &c->obj[i].prim);
        }
    }
    ch_blit_arm(c);
    for (size_t i = 0; i < CH_NPIX && (sigma_m > 0.0 || dropout > 0.0); i++) {
        if (c->cur[i] != 0) {
            double n = sigma_m * 1000.0 * 1.7320508075688772 * (2.0 * synth_rand(&seed) - 1.0);
            double mm = floor((double)c->cur[i] + n + 0.5);
            c->cur[i] = synth_rand(&seed) < dropout || mm < 1.0 ? 0 : (uint16_t)mm;
        }
    }
}

static inline void ch_label(const ch_t *c, wfs_detection_t *d) {
    double best = WFS_VERIFY_TOL_M;
    for (int i = 0; i < c->nobj; i++) {
        double e = math3d_dist_v3(d->centre, c->obj[i].prim.c);
        if (c->obj[i].present && e <= best) {
            best = e;
            snprintf(d->label, sizeof d->label, "%s", c->obj[i].cls);
            memcpy(d->color_rgb, c->obj[i].rgb, 3);
            d->confidence = 0.9f;
        }
    }
}

/* backproject -> armmask -> plane -> cluster -> fit, the order geom.h gives. */
static inline void ch_perceive(ch_t *c, uint64_t plane_seed) {
    size_t n = backproject_depth_image(c->cur, CH_W, CH_H, &c->k, &c->cam, 1, c->pts, CH_NPIX);
    n = armmask_remove_points(c->pts, n, c->caps, (size_t)c->ncaps);
    c->nplanes = plane_find_supports(c->pts, &n, plane_seed, c->planes, WFS_PLANE_MAX);
    wfs_cluster_ws_t ws = { c->vox, c->queue, CH_VOX_CAP, 0 };
    c->nclusters = cluster_find_objects(c->pts, n, c->planes, c->nplanes, &ws, c->out,
                                        c->clusters, CH_MAX_CL);
    c->nfits = 0;
    for (int i = 0; i < c->nclusters; i++) {
        wfs_fit_t f;
        if (fit_cluster_shape(&c->out[c->clusters[i].first], c->clusters[i].count, c->planes,
                              c->nplanes, &f) != 0) {
            continue;
        }
        wfs_detection_t *d = &c->dets[c->nfits++];
        memset(d, 0, sizeof *d);
        math3d_copy_v3(f.pose.p, d->centre);
        math3d_copy_v3(f.size, d->size);
        d->shape = f.shape;
        ch_label(c, d);
    }
}

/* The tracker's view test: a point is hidden when the sight line from the camera crosses the arm
 * mask. 64 samples, about 1.7 cm apart, against capsules 12 cm across; the mask is the one the
 * perceiver itself applies, so "blocked" and "masked" agree. */
static inline int ch_blocked(void *ctx, const double p[3]) {
    const ch_t *c = ctx;
    for (int s = 1; s <= 64; s++) {
        double d[3], x[3];
        math3d_sub_v3(p, c->cam.p, d);
        math3d_axpy_v3(c->cam.p, s / 65.0, d, x);
        wfs_pt_t q = { (float)x[0], (float)x[1], (float)x[2] };
        if (armmask_remove_points(&q, 1, c->caps, (size_t)c->ncaps) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Names (FS-7, FS-8): a newly confirmed id is named once, lowest id first, so the first gear is
 * "gear" and the next "gear.2". Every name in the table is taken, lost objects' too. */
static inline void ch_assign_names(ch_t *c) {
    for (int guard = 0; guard < WFS_MAX_OBJECTS; guard++) {
        const wfs_track_t *t = NULL;
        for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
            const wfs_track_t *u = &c->tr.tracks[i];
            if (u->used && !u->tentative && u->state != ST_LOST && !names_find(&c->names, u->id) &&
                (t == NULL || u->id < t->id)) {
                t = u;
            }
        }
        if (t == NULL) {
            return;
        }
        const char *existing[WFS_NAMES_MAX];
        wfs_name_entry_t e = { .id = t->id, .uid = 1001, .gid = 100, .mode = 0664 };
        for (uint32_t k = 0; k < c->names.n; k++) {
            existing[k] = c->names.e[k].name;
        }
        sanitize_make_name(t->cls, strlen(t->cls), NULL, existing, c->names.n, e.name);
        if (sanitize_label(t->cls, strlen(t->cls), e.cls, sizeof e.cls) == 0) {
            snprintf(e.cls, sizeof e.cls, "unknown");
        }
        if (names_set(&c->names, &e) != 0) {
            return;
        }
    }
}

static inline void ch_build_scene(ch_t *c) {
    wfs_scene_name_t nm[WFS_NAMES_MAX];
    for (uint32_t i = 0; i < c->names.n; i++) {
        nm[i].id = c->names.e[i].id;
        memcpy(nm[i].name, c->names.e[i].name, sizeof nm[i].name);
        nm[i].uid = c->names.e[i].uid; nm[i].gid = c->names.e[i].gid;
        nm[i].mode = c->names.e[i].mode;
    }
    wfs_scene_params_t prm = { c->t_ns, 1001, 100, 0664 };
    scene_model_build(&c->scene, &c->tr, c->places, (uint32_t)c->nplaces, nm, c->names.n, NULL,
                      &prm);
}

/* Where the arm waits: IK for the tool at (0, -0.30, 0.30) pointing down, hiding no object from
 * the camera. Not the plant's HOME_Q: as capsules (an upper bound) that pose shades 12 of 15. */
static const double CH_PARK[] = { -0.563, -1.224, -0.851, -2.753, -0.788, 1.650, -0.067 };

static inline void ch_init(ch_t *c, int flat) {
    ch_build_world(c, flat);
    synth_render_depth(c->bg, NULL, CH_W, CH_H, &c->k, &c->cam, c->stat, c->nstat, 0.0, 0);
    ch_set_arm(c, CH_PARK);
    tracker_init(&c->tr, CH_FIRST_ID);
    names_init(&c->names);
    c->t_ns = 1000000000ULL;
}

/* Renders, perceives, tracks, names and builds the scene for the world as it is now. The frame
 * number seeds the sensor noise and the plane search, so every run is the same. */
static inline void ch_step(ch_t *c, double sigma_m, double dropout) {
    uint64_t seed = 0x5EED0000ULL + 7919ULL * (uint64_t)c->frame;
    ch_render(c, sigma_m, dropout, seed);
    ch_perceive(c, seed ^ 0xA5A5ULL);
    c->t_ns += CH_FRAME_NS;
    wfs_tracker_frame_t f = { c->t_ns, c->dets, (uint32_t)c->nfits, NULL, ch_blocked, c };
    tracker_update_frame(&c->tr, &f);
    ch_assign_names(c);
    ch_build_scene(c);
    c->frame++;
}

/* The scene object nearest to truth object i (centre to centre), or NULL; *dist gets the gap. */
static inline const wfs_object_t *ch_scene_nearest(const ch_t *c, int i, double *dist) {
    const wfs_object_t *best = NULL;
    double bd = 1e30;
    for (uint32_t k = 0; k < c->scene.n_objects; k++) {
        double d = math3d_dist_v3(c->scene.objects[k].pose.p, c->obj[i].prim.c);
        if (d < bd) {
            bd = d;
            best = &c->scene.objects[k];
        }
    }
    *dist = bd;
    return best;
}

/* Largest size error over the three components, in the shm.h convention (box: w >= d). */
static inline double ch_size_err(const ch_obj_t *t, const wfs_object_t *o) {
    const double *s = t->prim.size;
    double want[3] = { s[0], s[1], s[2] }, worst = 0.0;
    if (t->prim.shape == SHAPE_BOX) {
        want[0] = fmax(s[0], s[1]);
        want[1] = fmin(s[0], s[1]);
    } else if (t->prim.shape == SHAPE_SPHERE) {
        want[2] = s[0];
    }
    for (int k = 0; k < 3; k++) {
        worst = fmax(worst, fabs(o->size[k] - want[k]));
    }
    return worst;
}

/* 1 if /world/<place path>/<name> resolves to the object with this id and the name is legal. */
static inline int ch_path_ok(const ch_t *c, int place, const char *name, uint32_t id) {
    int chain[8], n = 0;
    char path[160] = "/world";
    wfs_resolved_t r;
    for (int p = place; p != 0 && n < 8; p = (int)c->places[p - 1].parent_id) {
        chain[n++] = p;
    }
    for (int k = n - 1; k >= -1; k--) {          /* the root first, the object last */
        size_t l = strlen(path);
        snprintf(path + l, sizeof path - l, "/%s", k >= 0 ? c->places[chain[k] - 1].name : name);
    }
    return sanitize_name_ok(name, WFS_NAME_LEN - 1) && resolve_path(&c->scene, path, NULL, &r) == 0
           && r.kind == RES_OBJECT && r.id == id;
}

enum { CH_B_ID = 1, CH_B_NAME = 2, CH_B_REST = 4, CH_B_MOVED = 8, CH_B_SHAPE = 16, CH_B_CLS = 32,
       CH_B_PLACE = 64, CH_B_VAR = 128, CH_B_POS = 256, CH_B_SIZE = 512, CH_B_MISSED = 1024 };

/* One truth object over a run. Zero a ch_run_t with memset before use. */
typedef struct {
    uint32_t id;
    char     name[WFS_NAME_LEN];
    uint64_t t_moved_ns;
    int      first;     /* ch_step number (1 = the first) of the first match, 0 never */
    int      n;         /* frames matched */
    unsigned bad;       /* CH_B_* bits seen in any frame */
    double   pos_max, pos_sum, size_max, size_sum;   /* metres */
} ch_rec_t;

typedef struct { ch_rec_t r[CH_MAX_OBJ]; } ch_run_t;

/* After each ch_step: compare every present truth object with the scene. A match is the nearest
 * scene object inside WFS_TRACK_GATE_M. Gates: position WFS_VERIFY_TOL_M (the camera must confirm
 * an object that close to its destination); size WFS_CLEARANCE_M (a footprint error under the
 * clearance the referee leaves; chosen before any measurement); WFS_POSVAR_MAX_M2 (the referee
 * refuses a move above it); state RESTING and an unchanged t_moved (FS-31, WFS_MOVE_THRESH_M). */
static inline void ch_note(const ch_t *c, ch_run_t *run) {
    for (int i = 0; i < c->nobj; i++) {
        ch_rec_t *r = &run->r[i];
        const ch_obj_t *t = &c->obj[i];
        double d = 0.0;
        const wfs_object_t *o = t->present ? ch_scene_nearest(c, i, &d) : NULL;
        if (o == NULL || d > WFS_TRACK_GATE_M) {
            r->bad |= r->first > 0 ? CH_B_MISSED : 0;
            continue;
        }
        if (r->first == 0) {
            r->first = c->frame;
            r->id = o->id;
            memcpy(r->name, o->name, sizeof r->name);
            r->t_moved_ns = o->t_moved_ns;
        }
        double se = ch_size_err(t, o);
        r->n++;
        r->bad |= (o->id != r->id ? CH_B_ID : 0) | (strcmp(o->name, r->name) ? CH_B_NAME : 0) |
                  (o->state != ST_RESTING ? CH_B_REST : 0) |
                  (o->t_moved_ns != r->t_moved_ns ? CH_B_MOVED : 0) |
                  (o->shape != t->prim.shape ? CH_B_SHAPE : 0) |
                  (strcmp(o->cls, t->cls) ? CH_B_CLS : 0) |
                  (o->parent_id != (uint32_t)t->place ? CH_B_PLACE : 0) |
                  (o->pos_var > WFS_POSVAR_MAX_M2 ? CH_B_VAR : 0) |
                  (d > WFS_VERIFY_TOL_M ? CH_B_POS : 0) | (se > WFS_CLEARANCE_M ? CH_B_SIZE : 0);
        r->pos_max = fmax(r->pos_max, d); r->pos_sum += d;
        r->size_max = fmax(r->size_max, se); r->size_sum += se;
    }
}

/* One object's checks: found, and not one violation bit in any frame. */
static inline void ch_check_rec(const ch_t *c, const ch_run_t *run, int i) {
    const ch_rec_t *r = &run->r[i];
    if (r->first == 0 || r->bad != 0) {
        fprintf(stderr, "chain: %s: first %d, frames %d, violation bits 0x%x\n", c->obj[i].name,
                r->first, r->n, r->bad);
    }
    CHECK(r->first > 0);
    CHECK_EQ_INT((int)r->bad, 0);
}

/* The measured chain error over the objects of a run, in millimetres, for the report. */
static inline void ch_print_errors(const ch_t *c, const ch_run_t *run, const char *what) {
    double pm = 0, ps = 0, sm = 0, ss = 0;
    int n = 0;
    for (int i = 0; i < c->nobj; i++) {
        const ch_rec_t *r = &run->r[i];
        n += r->n;
        pm = fmax(pm, r->pos_max); ps += r->pos_sum;
        sm = fmax(sm, r->size_max); ss += r->size_sum;
    }
    printf("chain-error (host only) %s: %d matches, position mean %.2f max %.2f mm, size mean "
           "%.2f max %.2f mm\n", what, n, n ? 1e3 * ps / n : 0.0, 1e3 * pm, n ? 1e3 * ss / n : 0.0,
           1e3 * sm);
}

#endif /* WFS_CHAIN_COMMON_H */
