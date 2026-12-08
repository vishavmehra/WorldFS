/* tests/synth/synth.c -- see synth.h. */
#include <math.h>

#include "synth.h"
#include "math3d.h"

double synth_rand(uint64_t *s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    return (double)(z >> 11) / 9007199254740992.0;   /* 53 bits */
}

/* Rotation matrix with columns right, down, forward -> unit quaternion (Shepperd). */
static void quat_from_columns(const double r[3], const double d[3], const double f[3],
                              double q[4]) {
    double m[3][3] = { { r[0], d[0], f[0] }, { r[1], d[1], f[1] }, { r[2], d[2], f[2] } };
    double tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0.0) {
        double s = sqrt(tr + 1.0) * 2.0;
        q[0] = 0.25 * s;
        q[1] = (m[2][1] - m[1][2]) / s;
        q[2] = (m[0][2] - m[2][0]) / s;
        q[3] = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        double s = sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
        q[0] = (m[2][1] - m[1][2]) / s;
        q[1] = 0.25 * s;
        q[2] = (m[0][1] + m[1][0]) / s;
        q[3] = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        double s = sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
        q[0] = (m[0][2] - m[2][0]) / s;
        q[1] = (m[0][1] + m[1][0]) / s;
        q[2] = 0.25 * s;
        q[3] = (m[1][2] + m[2][1]) / s;
    } else {
        double s = sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
        q[0] = (m[1][0] - m[0][1]) / s;
        q[1] = (m[0][2] + m[2][0]) / s;
        q[2] = (m[1][2] + m[2][1]) / s;
        q[3] = 0.25 * s;
    }
    math3d_normalize_quat(q);
}

void synth_look_at(const double eye[3], const double target[3], wfs_pose_t *cam) {
    double f[3], r[3], d[3];
    const double up[3] = { 0.0, 0.0, 1.0 };
    math3d_sub_v3(target, eye, f);
    math3d_normalize_v3(f);
    math3d_cross_v3(f, up, r);
    math3d_normalize_v3(r);
    math3d_cross_v3(f, r, d);
    math3d_copy_v3(eye, cam->p);
    quat_from_columns(r, d, f, cam->q);
}

/* ---- Ray against one primitive: nearest t > 0, or -1 --------------------------------------- */

#define EPS_T 1e-9

static double hit_box(const synth_prim_t *p, const double o[3], const double d[3]) {
    double cs = cos(-p->yaw), sn = sin(-p->yaw);
    double lo[3] = { o[0] - p->c[0], o[1] - p->c[1], o[2] - p->c[2] };
    double l[3] = { cs * lo[0] - sn * lo[1], sn * lo[0] + cs * lo[1], lo[2] };
    double ld[3] = { cs * d[0] - sn * d[1], sn * d[0] + cs * d[1], d[2] };
    double tmin = -1e30, tmax = 1e30;
    for (int i = 0; i < 3; i++) {
        double half = 0.5 * p->size[i];
        if (fabs(ld[i]) < 1e-14) {
            if (fabs(l[i]) > half) {
                return -1.0;
            }
            continue;
        }
        double t1 = (-half - l[i]) / ld[i], t2 = (half - l[i]) / ld[i];
        if (t1 > t2) {
            double t = t1; t1 = t2; t2 = t;
        }
        tmin = t1 > tmin ? t1 : tmin;
        tmax = t2 < tmax ? t2 : tmax;
    }
    return (tmin <= tmax && tmin > EPS_T) ? tmin : -1.0;
}

static double hit_cyl(const synth_prim_t *p, const double o[3], const double d[3]) {
    double l[3] = { o[0] - p->c[0], o[1] - p->c[1], o[2] - p->c[2] };
    double r = p->size[0], hh = 0.5 * p->size[2], best = -1.0;
    double a = d[0] * d[0] + d[1] * d[1];
    double b = 2.0 * (l[0] * d[0] + l[1] * d[1]);
    double c = l[0] * l[0] + l[1] * l[1] - r * r;
    double disc = b * b - 4.0 * a * c;
    if (a > 1e-14 && disc >= 0.0) {
        double sq = sqrt(disc);
        double ts[2] = { (-b - sq) / (2.0 * a), (-b + sq) / (2.0 * a) };
        for (int i = 0; i < 2; i++) {
            double z = l[2] + ts[i] * d[2];
            if (ts[i] > EPS_T && fabs(z) <= hh && (best < 0.0 || ts[i] < best)) {
                best = ts[i];
            }
        }
    }
    if (fabs(d[2]) > 1e-14) {
        for (int s = -1; s <= 1; s += 2) {
            double t = (s * hh - l[2]) / d[2];
            double x = l[0] + t * d[0], y = l[1] + t * d[1];
            if (t > EPS_T && x * x + y * y <= r * r && (best < 0.0 || t < best)) {
                best = t;
            }
        }
    }
    return best;
}

static double hit_sphere(const synth_prim_t *p, const double o[3], const double d[3]) {
    double l[3] = { o[0] - p->c[0], o[1] - p->c[1], o[2] - p->c[2] };
    double r = p->size[0];
    double a = math3d_dot_v3(d, d), b = 2.0 * math3d_dot_v3(l, d);
    double c = math3d_dot_v3(l, l) - r * r;
    double disc = b * b - 4.0 * a * c;
    if (disc < 0.0) {
        return -1.0;
    }
    double sq = sqrt(disc);
    double t1 = (-b - sq) / (2.0 * a), t2 = (-b + sq) / (2.0 * a);
    return t1 > EPS_T ? t1 : (t2 > EPS_T ? t2 : -1.0);
}

/* Capsule: the finite cylinder round the segment, then the two end spheres. */
static double hit_capsule(const synth_prim_t *p, const double o[3], const double d[3]) {
    double ba[3], oa[3];
    math3d_sub_v3(p->size, p->c, ba);             /* a capsule keeps its far end in size */
    math3d_sub_v3(o, p->c, oa);
    double baba = math3d_dot_v3(ba, ba), bard = math3d_dot_v3(ba, d);
    double baoa = math3d_dot_v3(ba, oa), rdoa = math3d_dot_v3(d, oa);
    double oaoa = math3d_dot_v3(oa, oa), r2 = p->yaw * p->yaw;   /* and its radius in yaw */
    double best = -1.0;
    double a = baba * math3d_dot_v3(d, d) - bard * bard;      /* d is not a unit vector */
    double b = baba * rdoa - baoa * bard;
    double c = baba * oaoa - baoa * baoa - r2 * baba;
    double h = b * b - a * c;
    if (a > 1e-14 && h >= 0.0) {
        double t = (-b - sqrt(h)) / a, y = baoa + t * bard;
        if (t > EPS_T && y > 0.0 && y < baba) {
            best = t;
        }
    }
    for (int e = 0; e < 2; e++) {
        synth_prim_t s = { SHAPE_SPHERE, { p->yaw, 0, 0 }, { 0, 0, 0 }, 0.0 };
        math3d_copy_v3(e == 0 ? p->c : p->size, s.c);
        double t = hit_sphere(&s, o, d);
        if (t > EPS_T && (best < 0.0 || t < best)) {
            best = t;
        }
    }
    return best;
}

static double hit_prim(const synth_prim_t *p, const double o[3], const double d[3]) {
    switch (p->shape) {
    case SHAPE_BOX:      return hit_box(p, o, d);
    case SHAPE_CYLINDER: return hit_cyl(p, o, d);
    case SHAPE_SPHERE:   return hit_sphere(p, o, d);
    default:             return hit_capsule(p, o, d);
    }
}

void synth_paint_rgb(uint8_t *rgb, const uint8_t *ids, int w, int h,
                     const uint8_t (*colors)[3], int ncolors, const uint8_t stray[3]) {
    for (int v = 0; v < h; v++) {
        for (int u = 0; u < w; u++) {
            const int id = ids[v * w + u];
            const uint8_t *c = colors[id > 0 && id <= ncolors ? id - 1 : 0];
            int mixed = 0;
            for (int dv = -1; dv <= 1 && stray != NULL; dv++) {
                for (int du = -1; du <= 1; du++) {
                    const int uu = u + du, vv = v + dv;
                    mixed |= uu >= 0 && uu < w && vv >= 0 && vv < h && ids[vv * w + uu] != id;
                }
            }
            for (int k = 0; k < 3; k++) {
                rgb[(v * w + u) * 3 + k] = mixed ? (uint8_t)((c[k] + stray[k]) / 2) : c[k];
            }
        }
    }
}

void synth_render_depth(uint16_t *depth_mm, uint8_t *ids, int w, int h,
                        const wfs_intrinsics_t *k, const wfs_pose_t *cam,
                        const synth_prim_t *prims, int n, double noise_sigma_m, uint64_t seed) {
    double R[3][3];
    math3d_mat3_from_quat(cam->q, R);
    uint64_t rng = seed;
    for (int v = 0; v < h; v++) {
        for (int u = 0; u < w; u++) {
            double dc[3] = { (u - k->cx) / k->fx, (v - k->cy) / k->fy, 1.0 };
            double d[3];
            math3d_mulv_mat3(R, dc, d);          /* dc[2] = 1, so t is the planar depth */
            double best = -1.0;
            int id = 0;
            for (int i = 0; i < n; i++) {
                double t = hit_prim(&prims[i], cam->p, d);
                if (t > 0.0 && (best < 0.0 || t < best)) {
                    best = t;
                    id = i + 1;
                }
            }
            size_t at = (size_t)v * (size_t)w + (size_t)u;
            double mm = 0.0;
            if (best > 0.0) {
                if (noise_sigma_m > 0.0) {
                    best += noise_sigma_m * 1.7320508075688772 * (2.0 * synth_rand(&rng) - 1.0);
                }
                mm = floor(best * 1000.0 + 0.5);
            }
            depth_mm[at] = (mm > 0.0 && mm <= 65535.0) ? (uint16_t)mm : 0;
            if (ids != NULL) {
                ids[at] = (uint8_t)(depth_mm[at] != 0 ? id : 0);
            }
        }
    }
}
