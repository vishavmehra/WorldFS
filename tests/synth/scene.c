/* tests/synth/scene.c -- see scene.h. */
#include <math.h>
#include <string.h>

#include "scene.h"
#include "math3d.h"

#define W WFS_CAM_W
#define H WFS_CAM_H
#define QW (W / 4)
#define QH (H / 4)
#define DEG (WFS_GEOM_PI / 180.0)

const wfs_intrinsics_t SYNTH_K = { 525.0, 525.0, 319.5, 239.5 };
const uint8_t SYNTH_PALETTE[11][3] = {
    { 25, 25, 25 }, { 240, 240, 240 }, { 128, 128, 128 }, { 210, 40, 40 }, { 240, 150, 30 },
    { 235, 210, 50 }, { 40, 160, 70 }, { 50, 90, 210 }, { 130, 50, 160 }, { 245, 170, 190 },
    { 120, 70, 30 }
};
const char *const SYNTH_WORDS[11] = {
    "black", "white", "grey", "red", "orange", "yellow", "green", "blue", "purple", "pink",
    "brown"
};

static const double ROW_X[3] = { 0.42, 0.80, 1.20 };
static const double ROW_Z[3] = { 0.0, 0.12, 0.24 };

static double urand(uint64_t *rng, double lo, double hi) {
    return lo + (hi - lo) * synth_rand(rng);
}

static void add_prim(synth_scene_t *s, synth_prim_t p, const uint8_t rgb[3]) {
    s->prims[s->nprims] = p;
    memcpy(s->color[s->nprims], rgb, 3);
    s->nprims++;
}

static void add_supports(synth_scene_t *s, int levels) {
    static const uint8_t C0[3] = { 190, 190, 190 }, C1[3] = { 165, 150, 135 };
    static const uint8_t C2[3] = { 140, 150, 165 };
    add_prim(s, (synth_prim_t){ SHAPE_BOX, { 10.0, 10.0, 0.1 }, { 0.5, 0.0, -0.05 }, 0.0 }, C0);
    for (int l = 1; l < levels; l++) {
        add_prim(s, (synth_prim_t){ SHAPE_BOX, { 0.40, 1.2, ROW_Z[l] },
                                    { ROW_X[l], 0.0, 0.5 * ROW_Z[l] }, 0.0 },
                 l == 1 ? C1 : C2);
    }
    s->nlevels = levels;
    for (int l = 0; l < levels; l++) {
        s->level_z[l] = ROW_Z[l];
    }
}

/* One object of the given shape resting on z = z_top; rho is its circumradius on the level. */
static synth_prim_t random_object(uint64_t *rng, uint32_t shape, double z_top, double rho_max,
                                  double max_size, double *rho) {
    synth_prim_t o = { shape, { 0, 0, 0 }, { 0, 0, z_top }, 0.0 };
    const double h_max = fmin(max_size, 0.12);
    const double side_max = fmin(max_size, rho_max * 1.41421356);
    if (shape == SHAPE_BOX) {
        o.size[0] = urand(rng, 0.03, fmax(0.031, side_max));
        o.size[1] = urand(rng, 0.03, fmax(0.031, side_max));
        o.size[2] = urand(rng, 0.03, h_max);
        o.yaw = urand(rng, 0.0, WFS_GEOM_PI);
        o.c[2] += 0.5 * o.size[2];
        *rho = 0.5 * hypot(o.size[0], o.size[1]);
    } else if (shape == SHAPE_CYLINDER) {
        o.size[0] = o.size[1] = urand(rng, 0.015, fmin(rho_max, 0.5 * max_size));
        o.size[2] = urand(rng, 0.03, h_max);
        o.c[2] += 0.5 * o.size[2];
        *rho = o.size[0];
    } else {
        o.size[0] = o.size[1] = o.size[2] = urand(rng, 0.015, fmin(rho_max, 0.5 * max_size));
        o.c[2] += o.size[0];
        *rho = o.size[0];
    }
    return o;
}

static int in_picture(const wfs_pose_t *cam, const double p[3]) {
    double u, v, z;
    return backproject_project_point(&SYNTH_K, cam, p, &u, &v, &z) == 0 &&
           u > 40 && u < W - 40 && v > 40 && v < H - 40;
}

static int count_id(const uint8_t *ids, int id) {
    int c = 0;
    for (int i = 0; i < QW * QH; i++) {
        c += ids[i] == id;
    }
    return c;
}

/* Every object must be nearly whole in a quarter-size render: neither hidden by a neighbour nor
 * by the arm. Each object is also rendered alone with the supports, to know what "whole" is. */
static int all_visible(const synth_scene_t *s, const wfs_intrinsics_t *kq) {
    static uint8_t ids_all[QW * QH], ids_one[QW * QH];
    static uint16_t d[QW * QH];
    synth_render_depth(d, ids_all, QW, QH, kq, &s->cam, s->prims, s->nprims, 0.0, 1);
    for (int i = 0; i < s->nobj; i++) {
        synth_prim_t one[SCENE_MAX_PRIMS];
        int n = s->obj0;
        memcpy(one, s->prims, sizeof(synth_prim_t) * (size_t)n);
        one[n++] = s->prims[s->obj0 + i];
        synth_render_depth(d, ids_one, QW, QH, kq, &s->cam, one, n, 0.0, 1);
        const int whole = count_id(ids_one, n), seen = count_id(ids_all, s->obj0 + i + 1);
        if (whole == 0 || seen < 0.97 * whole) {
            return 0;
        }
    }
    return 1;
}

static int row_count(int nobj, int levels, int l) {
    return nobj / levels + (l < nobj % levels ? 1 : 0);
}

/* Lays the objects of every row and the camera; returns -1 when something is out of the picture. */
static int try_layout(const synth_scene_spec_t *sp, uint64_t *rng, synth_scene_t *s) {
    s->nprims = 0;
    add_supports(s, sp->levels);
    s->obj0 = s->nprims;
    s->nobj = sp->nobj;
    const double az = urand(rng, -0.15, 0.15), elev = urand(rng, 50.0, 60.0) * DEG;
    const double dist = urand(rng, 1.2, 1.4);
    const double tgt[3] = { 0.80, 0.5 * sp->row_y, 0.12 };
    const double eye[3] = { tgt[0] - dist * cos(elev) * cos(az),
                            tgt[1] - dist * cos(elev) * sin(az), tgt[2] + dist * sin(elev) };
    synth_look_at(eye, tgt, &s->cam);
    int idx = 0;
    for (int l = 0; l < sp->levels; l++) {
        const int k = row_count(sp->nobj, sp->levels, l);
        for (int j = 0; j < k; j++, idx++) {
            double rho;
            synth_prim_t o = random_object(rng, (uint32_t)((sp->seed + (uint64_t)idx) % 3),
                                           ROW_Z[l], k > 1 ? 0.055 : 0.10, sp->max_size, &rho);
            o.c[0] = ROW_X[l] + urand(rng, -0.03, 0.03);
            o.c[1] = sp->row_y + (j - 0.5 * (k - 1)) * SCENE_PITCH_M + urand(rng, -0.01, 0.01);
            const double top = o.c[2] + (o.shape == SHAPE_SPHERE ? o.size[0] : 0.5 * o.size[2]);
            const double pts[4][3] = { { o.c[0] - rho, o.c[1], ROW_Z[l] },
                                       { o.c[0] + rho, o.c[1], ROW_Z[l] },
                                       { o.c[0] - rho, o.c[1], top },
                                       { o.c[0] + rho, o.c[1], top } };
            for (int e = 0; e < 4; e++) {
                if (!in_picture(&s->cam, pts[e])) {
                    return -1;
                }
            }
            add_prim(s, o, SYNTH_PALETTE[(sp->seed + (uint64_t)idx) % 11]);
        }
    }
    static const uint8_t ARM_GREY[3] = { 90, 90, 100 };
    for (int i = 0; i < sp->narm && sp->arm != NULL; i++) {
        synth_prim_t c = { SYNTH_CAPSULE, { 0, 0, 0 }, { 0, 0, 0 }, sp->arm[i].r * sp->arm_scale };
        math3d_copy_v3(sp->arm[i].a, c.c);
        math3d_copy_v3(sp->arm[i].b, c.size);          /* far end; the radius is in yaw */
        add_prim(s, c, ARM_GREY);
    }
    return 0;
}

int synth_scene_build(const synth_scene_spec_t *spec, synth_scene_t *s) {
    if (spec->nobj < 0 || spec->nobj > SCENE_MAX_OBJ || spec->levels < 1 || spec->levels > 3 ||
        row_count(spec->nobj, spec->levels, 0) > 4) {
        return -1;
    }
    const wfs_intrinsics_t kq = { SYNTH_K.fx / 4.0, SYNTH_K.fy / 4.0, (SYNTH_K.cx - 1.5) / 4.0,
                                  (SYNTH_K.cy - 1.5) / 4.0 };
    uint64_t rng = spec->seed * 7919 + 13;
    for (int attempt = 0; attempt < 300; attempt++) {
        if (try_layout(spec, &rng, s) == 0 && all_visible(s, &kq)) {
            return 0;
        }
    }
    return -1;
}
