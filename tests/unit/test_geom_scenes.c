// SOURCES: qnx/eyes/backproject.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c tests/synth/synth.c tests/synth/pipeline.c
/* tests/unit/test_geom_scenes.c -- the exit test for lane L3.
 *
 * Synthetic scenes of 1 to 6 separated boxes, cylinders and spheres of 3 to 15 cm on a plane,
 * seen from 0.8 to 1.2 m away and 45 to 60 degrees down at the full 640 x 480. The whole chain
 * runs: back-projection, support planes, clusters, shape fits. Every object must be found,
 * once, with the right shape and a centre within 5 mm of the truth. */
#include <stdint.h>
#include <stdio.h>

#include "../../qnx/eyes/geom.h"
#include "../synth/pipeline.h"
#include "../synth/synth.h"
#include "math3d.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H
#define MAXOBJ 6
#define DEG (WFS_GEOM_PI / 180.0)

static uint16_t g_depth[W * H];
static uint16_t g_alone[W * H];
static uint8_t  g_ids[W * H];
static const wfs_intrinsics_t K = { 525.0, 525.0, 319.5, 239.5 };

typedef struct {
    synth_prim_t prims[1 + MAXOBJ];       /* prims[0] is the ground */
    int          nobj;
    wfs_pose_t   cam;
} scene_t;

static double urand(uint64_t *rng, double lo, double hi) {
    return lo + (hi - lo) * synth_rand(rng);
}

/* A random object of 3 to 15 cm resting on z = 0; rho is its circumradius on the plane. */
static synth_prim_t random_object(uint64_t *rng, uint32_t shape, double *rho) {
    synth_prim_t o = { shape, { 0, 0, 0 }, { 0, 0, 0 }, 0.0 };
    if (shape == SHAPE_BOX) {
        o.size[0] = urand(rng, 0.03, 0.15);
        o.size[1] = urand(rng, 0.03, 0.15);
        o.size[2] = urand(rng, 0.03, 0.15);
        o.yaw = urand(rng, 0.0, WFS_GEOM_PI);
        o.c[2] = 0.5 * o.size[2];
        *rho = 0.5 * hypot(o.size[0], o.size[1]);
    } else if (shape == SHAPE_CYLINDER) {
        o.size[0] = o.size[1] = urand(rng, 0.015, 0.075);
        o.size[2] = urand(rng, 0.03, 0.15);
        o.c[2] = 0.5 * o.size[2];
        *rho = o.size[0];
    } else {
        o.size[0] = o.size[1] = o.size[2] = urand(rng, 0.015, 0.075);
        o.c[2] = o.size[0];
        *rho = o.size[0];
    }
    return o;
}

static int in_picture(const wfs_pose_t *cam, const double p[3]) {
    double u, v, z;
    return backproject_project_point(&K, cam, p, &u, &v, &z) == 0 &&
           u > 50 && u < W - 50 && v > 50 && v < H - 50;
}

static int count_id(int id) {
    int c = 0;
    for (int i = 0; i < W * H; i++) {
        c += g_ids[i] == id;
    }
    return c;
}

/* Lays the objects in a row across the line of sight so that none stands in another's shadow
 * (the camera cannot see what is hidden, and the test is about the geometry, not occlusion),
 * then checks that the picture really shows each one nearly whole. Returns 0 when it does. */
static int try_scene(uint64_t *rng, uint64_t seed, int nobj, scene_t *s) {
    double rho[MAXOBJ], at[MAXOBJ];
    s->nobj = nobj;
    s->prims[0] = (synth_prim_t){ SHAPE_BOX, { 10.0, 10.0, 0.1 }, { 0.5, 0.0, -0.05 }, 0.0 };
    for (int i = 0; i < nobj; i++) {
        s->prims[1 + i] = random_object(rng, (uint32_t)((seed + (uint64_t)i) % 3), &rho[i]);
        at[i] = i == 0 ? 0.0 : at[i - 1] + rho[i - 1] + rho[i] + urand(rng, 0.04, 0.08);
    }
    double mid = 0.5 * (at[nobj - 1] + rho[nobj - 1] - rho[0]);
    double az = urand(rng, -0.35, 0.35), elev = urand(rng, 45.0, 60.0) * DEG;
    double dist = urand(rng, 0.8, 1.2);
    double fwd[3] = { cos(az), sin(az), 0.0 }, lat[3] = { -sin(az), cos(az), 0.0 };
    const double tgt[3] = { 0.5, 0.0, 0.0 };
    double eye[3] = { tgt[0] - dist * cos(elev) * fwd[0], tgt[1] - dist * cos(elev) * fwd[1],
                      dist * sin(elev) };
    synth_look_at(eye, tgt, &s->cam);
    for (int i = 0; i < nobj; i++) {
        synth_prim_t *o = &s->prims[1 + i];
        double along = at[i] - mid, depth = urand(rng, -0.03, 0.03);
        o->c[0] = tgt[0] + along * lat[0] + depth * fwd[0];
        o->c[1] = tgt[1] + along * lat[1] + depth * fwd[1];
        for (int e = -1; e <= 1; e += 2) {
            double top = o->shape == SHAPE_SPHERE ? 2.0 * o->size[0] : o->size[2];
            double lo[3] = { o->c[0] + e * rho[i] * lat[0], o->c[1] + e * rho[i] * lat[1], 0.0 };
            double hi[3] = { lo[0], lo[1], top };
            if (!in_picture(&s->cam, lo) || !in_picture(&s->cam, hi)) {
                return -1;
            }
        }
    }
    synth_render_depth(g_depth, g_ids, W, H, &K, &s->cam, s->prims, 1 + nobj, 0.0, 1);
    for (int i = 0; i < nobj; i++) {
        int seen = count_id(i + 2);
        synth_prim_t two[2] = { s->prims[0], s->prims[1 + i] };
        synth_render_depth(g_alone, g_ids, W, H, &K, &s->cam, two, 2, 0.0, 1);
        int whole = count_id(2);
        synth_render_depth(g_depth, g_ids, W, H, &K, &s->cam, s->prims, 1 + nobj, 0.0, 1);
        if (whole == 0 || seen < 0.97 * whole) {
            return -1;
        }
    }
    return 0;
}

static void make_scene(uint64_t seed, int nobj, scene_t *s) {
    uint64_t rng = seed * 7919 + 13;
    for (int attempt = 0; attempt < 400; attempt++) {
        if (try_scene(&rng, seed, nobj, s) == 0) {
            return;
        }
    }
    s->nobj = -1;                                /* the caller reports it */
}

static double g_worst_mm, g_sum_mm;
static int    g_objects, g_by_shape[3];

static void check_scene(uint64_t seed, int nobj) {
    static scene_t s;
    static synth_result_t r;
    make_scene(seed, nobj, &s);
    CHECK_EQ_INT(s.nobj, nobj);
    if (s.nobj != nobj) {
        return;
    }
    synth_render_depth(g_depth, NULL, W, H, &K, &s.cam, s.prims, 1 + nobj, 0.0, 1);
    synth_run_pipeline(g_depth, &K, &s.cam, seed, &r);
    /* The bench: one plane at height 0, level. */
    CHECK(r.nplanes >= 1);
    if (r.nplanes >= 1) {
        CHECK_NEAR(r.planes[0].d, 0.0, 0.001);
        CHECK(r.planes[0].n[2] > 0.99999);
    }
    /* Neither a miss nor a ghost: as many clusters and fits as objects. */
    CHECK_EQ_INT(r.nclusters, nobj);
    CHECK_EQ_INT(r.nfits, nobj);
    int used[SYNTH_MAX_CLUSTERS] = { 0 };
    for (int i = 0; i < nobj; i++) {
        const synth_prim_t *o = &s.prims[1 + i];
        int best = -1;
        double best_err = 1e30;
        for (int k = 0; k < r.nfits; k++) {
            double d[3] = { r.fits[k].pose.p[0] - o->c[0], r.fits[k].pose.p[1] - o->c[1],
                            r.fits[k].pose.p[2] - o->c[2] };
            double e = math3d_norm_v3(d);
            if (!used[k] && e < best_err) {
                best_err = e;
                best = k;
            }
        }
        CHECK(best >= 0);
        if (best < 0) {
            continue;
        }
        used[best] = 1;
        CHECK_EQ_INT(r.fits[best].shape, o->shape);
        CHECK(best_err < 0.005);                                  /* the exit criterion */
        g_worst_mm = fmax(g_worst_mm, best_err * 1e3);
        g_sum_mm += best_err * 1e3;
        g_objects++;
        g_by_shape[o->shape]++;
        if (o->shape == SHAPE_BOX) {                               /* sizes, long side first */
            CHECK_NEAR(r.fits[best].size[0], fmax(o->size[0], o->size[1]), 0.006);
            CHECK_NEAR(r.fits[best].size[1], fmin(o->size[0], o->size[1]), 0.006);
            CHECK_NEAR(r.fits[best].size[2], o->size[2], 0.004);
        } else {
            CHECK_NEAR(r.fits[best].size[0], o->size[0], 0.004);
            CHECK_NEAR(r.fits[best].size[2], o->size[2], 0.004);
        }
    }
}

int main(void) {
    /* Six object counts, five seeds each; shapes rotate with the seed, so each count sees all. */
    for (uint64_t seed = 1; seed <= 30; seed++) {
        check_scene(seed, 1 + (int)((seed - 1) % MAXOBJ));
    }
    CHECK(g_by_shape[0] > 10 && g_by_shape[1] > 10 && g_by_shape[2] > 10);
    printf("test_geom_scenes: %d objects (%d box, %d cylinder, %d sphere), centre error "
           "mean %.2f mm, worst %.2f mm\n", g_objects, g_by_shape[0], g_by_shape[1],
           g_by_shape[2], g_objects ? g_sum_mm / g_objects : 0.0, g_worst_mm);
    return UT_DONE();
}
