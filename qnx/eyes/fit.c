/* qnx/eyes/fit.c -- box, upright cylinder and sphere fitting for one cluster (pure).
 * technical-doc 5.4.
 *
 * The camera sees the top of an object and some of its sides, never the underside. So the
 * full object is rebuilt from the support plane it stands on: a box or cylinder is as tall as
 * its top is above the plane, its centre is half way up, and its footprint is the footprint
 * of its top face. All work is in a plane frame: x, y along the plane, h the height above it.
 *
 * Box yaw: the technical doc suggests a 2-D PCA of the top face. PCA has no answer for a
 * square top (equal eigenvalues), and a cube is a likely demo object, so the yaw here is the
 * one that gives the smallest bounding rectangle of the top's outline. For a rectangle that
 * is the same axis PCA finds; for a square it is still well defined. */
#include "geom.h"
#include "math3d.h"

typedef struct { double R[3][3]; double o[3]; double q[4]; } frame_t;

typedef struct {                    /* the outline of the top face: farthest point per bin */
    double x[WFS_FIT_RIM_BINS], y[WFS_FIT_RIM_BINS];
    int    n;
} rim_t;

typedef struct { double hmax, H, cx, cy, sigma; uint32_t nt; } top_t;

typedef struct { double c[2], yaw, cs, sn, w, d, h; } box_t;
typedef struct { double c[2], r, h; } cyl_t;
typedef struct { double c[3], r; } sph_t;

/* ---- Plane frame -------------------------------------------------------------------------- */

static void frame_init(frame_t *f, const wfs_plane_t *pl) {
    const double z[3] = { 0.0, 0.0, 1.0 };
    double axis[3];
    math3d_cross_v3(z, pl->n, axis);                    /* turns +Z onto the plane normal */
    double s = math3d_norm_v3(axis);
    if (s < 1e-12) {
        math3d_identity_quat(f->q);
    } else {
        math3d_scale_v3(axis, 1.0 / s, axis);
        math3d_make_quat(axis, atan2(s, pl->n[2]), f->q);
    }
    math3d_mat3_from_quat(f->q, f->R);
    math3d_scale_v3(pl->n, pl->d, f->o);
}

static void to_local(const frame_t *f, const wfs_pt_t *p, double l[3]) {
    double r[3] = { p->x - f->o[0], p->y - f->o[1], p->z - f->o[2] };
    for (int i = 0; i < 3; i++) {                       /* R transposed times r */
        l[i] = f->R[0][i] * r[0] + f->R[1][i] * r[1] + f->R[2][i] * r[2];
    }
}

static void from_local(frame_t *f, const double l[3], double w[3]) {
    math3d_mulv_mat3(f->R, l, w);
    math3d_add_v3(w, f->o, w);
}

/* ---- Top face ----------------------------------------------------------------------------- */

/* The top band is [hmax - WFS_PLANE_TOL_M, hmax]: the flat top and a few wall points under its
 * edge. Height and noise come from histograms of 0.1 mm bins over it, so the wall points do not
 * count: *H is the median height (under depth noise the unbiased height, where a mean over the
 * highest points would sit a millimetre or more too high), and the return value is the noise,
 * 1.4826 times the median absolute deviation from it (under 0.1 mm for a clean top). */
#define HBINS 40
static uint32_t hist_median(const uint32_t *hist, uint32_t total) {
    uint32_t b = 0, run = 0;
    while (b < HBINS - 1 && run + hist[b] < (total + 1) / 2) {
        run += hist[b++];
    }
    return b;
}

/* Bin of v in [0, nb): clamped in double, then cast; NaN and negatives go to bin 0 (SEC-58). */
static int bin_of(double v, int nb) {
    return !(v > 0.0) ? 0 : (v >= (double)nb ? nb - 1 : (int)v);
}

static double band_height_noise(const wfs_pt_t *pts, uint32_t n, const frame_t *f, double hmax,
                                double *height) {
    uint32_t hist[HBINS] = { 0 }, dev[HBINS] = { 0 }, total = 0;
    const double bw = WFS_PLANE_TOL_M / HBINS;
    double l[3];
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        if (l[2] >= hmax - WFS_PLANE_TOL_M) {
            hist[bin_of((hmax - l[2]) / bw, HBINS)]++;
            total++;
        }
    }
    const uint32_t mb = hist_median(hist, total);
    *height = hmax - (mb + 0.5) * bw;                 /* bin b counts down from the top */
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        if (l[2] >= hmax - WFS_PLANE_TOL_M) {
            dev[bin_of(fabs(l[2] - *height) / bw, HBINS)]++;
        }
    }
    return 1.4826 * (hist_median(dev, total) + 0.5) * bw;
}

static void find_top(const wfs_pt_t *pts, uint32_t n, const frame_t *f, top_t *t) {
    double l[3];
    t->hmax = -1e30;
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        t->hmax = l[2] > t->hmax ? l[2] : t->hmax;
    }
    double sx = 0, sy = 0;
    t->nt = 0;
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        if (l[2] >= t->hmax - WFS_PLANE_TOL_M) {
            t->nt++; sx += l[0]; sy += l[1];
        }
    }
    t->sigma = band_height_noise(pts, n, f, t->hmax, &t->H);
    t->cx = sx / t->nt;
    t->cy = sy / t->nt;
}

static void find_rim(const wfs_pt_t *pts, uint32_t n, const frame_t *f, const top_t *t,
                     rim_t *rim) {
    double r2[WFS_FIT_RIM_BINS], bx[WFS_FIT_RIM_BINS], by[WFS_FIT_RIM_BINS];
    for (int b = 0; b < WFS_FIT_RIM_BINS; b++) {
        r2[b] = -1.0;
    }
    for (uint32_t i = 0; i < n; i++) {
        double l[3];
        to_local(f, &pts[i], l);
        if (l[2] < t->hmax - WFS_PLANE_TOL_M) {
            continue;
        }
        double dx = l[0] - t->cx, dy = l[1] - t->cy;
        const int b = bin_of((atan2(dy, dx) + WFS_GEOM_PI) / (2.0 * WFS_GEOM_PI) * WFS_FIT_RIM_BINS,
                             WFS_FIT_RIM_BINS);
        if (dx * dx + dy * dy > r2[b]) {
            r2[b] = dx * dx + dy * dy; bx[b] = l[0]; by[b] = l[1];
        }
    }
    rim->n = 0;
    for (int b = 0; b < WFS_FIT_RIM_BINS; b++) {
        if (r2[b] >= 0.0) {
            rim->x[rim->n] = bx[b]; rim->y[rim->n] = by[b]; rim->n++;
        }
    }
}

/* ---- Box ---------------------------------------------------------------------------------- */

static double rim_area(const rim_t *rim, double th) {
    double cs = cos(th), sn = sin(th), u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30;
    for (int i = 0; i < rim->n; i++) {
        double u = rim->x[i] * cs + rim->y[i] * sn, v = -rim->x[i] * sn + rim->y[i] * cs;
        u0 = u < u0 ? u : u0; u1 = u > u1 ? u : u1;
        v0 = v < v0 ? v : v0; v1 = v > v1 ? v : v1;
    }
    return (u1 - u0) * (v1 - v0);
}

/* Yaw in [0, 90) degrees (give or take the refinement step) of the smallest enclosing
 * rectangle of the outline: coarse sweep, then ten times finer around the best. */
static double min_area_yaw(const rim_t *rim) {
    const double step = WFS_FIT_YAW_STEP_DEG * WFS_GEOM_PI / 180.0;
    double best = 0.0, best_area = 1e30;
    for (double th = 0.0; th < 0.5 * WFS_GEOM_PI - 1e-9; th += step) {
        double a = rim_area(rim, th);
        if (a < best_area * (1.0 - 1e-9)) {
            best_area = a; best = th;
        }
    }
    double c = best;
    for (int k = -10; k <= 10; k++) {
        double th = c + k * step / 10.0, a = rim_area(rim, th);
        if (a < best_area * (1.0 - 1e-9)) {
            best_area = a; best = th;
        }
    }
    return best;
}

static int fit_box(const wfs_pt_t *pts, uint32_t n, const frame_t *f, const top_t *t,
                   const rim_t *rim, box_t *b) {
    if (rim->n < 3) {
        return -1;
    }
    double th = min_area_yaw(rim), cs = cos(th), sn = sin(th);
    double u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30, l[3];
    for (uint32_t i = 0; i < n; i++) {                  /* exact extents over the whole top */
        to_local(f, &pts[i], l);
        if (l[2] < t->hmax - WFS_PLANE_TOL_M) {
            continue;
        }
        double u = l[0] * cs + l[1] * sn, v = -l[0] * sn + l[1] * cs;
        u0 = u < u0 ? u : u0; u1 = u > u1 ? u : u1;
        v0 = v < v0 ? v : v0; v1 = v > v1 ? v : v1;
    }
    double w = u1 - u0, d = v1 - v0;
    double uc = 0.5 * (u0 + u1), vc = 0.5 * (v0 + v1);
    b->c[0] = uc * cs - vc * sn;
    b->c[1] = uc * sn + vc * cs;
    if (d > w) {                                        /* w is the long side: yaw mod 180 */
        double s = w; w = d; d = s;
        th += 0.5 * WFS_GEOM_PI;
    }
    th = fmod(th, WFS_GEOM_PI);
    b->yaw = th < 0.0 ? th + WFS_GEOM_PI : th;
    b->cs = cos(b->yaw);
    b->sn = sin(b->yaw);
    b->w = w; b->d = d; b->h = t->H;
    return 0;
}

static double dist_box(const box_t *b, const double l[3]) {
    double dx = l[0] - b->c[0], dy = l[1] - b->c[1];
    double u = dx * b->cs + dy * b->sn, v = -dx * b->sn + dy * b->cs;
    double q[3] = { fabs(u) - 0.5 * b->w, fabs(v) - 0.5 * b->d,
                    fabs(l[2] - 0.5 * b->h) - 0.5 * b->h };
    double o[3], inside = fmax(q[0], fmax(q[1], q[2]));
    for (int i = 0; i < 3; i++) {
        o[i] = fmax(q[i], 0.0);
    }
    return fabs(sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) + fmin(inside, 0.0));
}

/* ---- Cylinder ----------------------------------------------------------------------------- */

/* Circle (Kasa): x^2 + y^2 = 2 a x + 2 b y + k, linear in a, b, k. Fitted to the visible wall
 * below the top band: those points lie on the cylinder and are many. The top's outline would
 * add the far side of the circle, but an outline of a sparsely sampled disc sits a millimetre
 * or two inside the true edge, and on a partial arc that bias moves the whole circle, so it
 * is only the fallback when the wall gives too little. Not every top point: a filled disc
 * would fit a circle of radius R / sqrt(2). */
static int fit_cylinder(const wfs_pt_t *pts, uint32_t n, const frame_t *f, const top_t *t,
                        const rim_t *rim, cyl_t *c) {
    double A[4][5], x[4];
    /* The visible wall is half a circle at best, and depth noise moves a circle fitted to half
     * an arc by millimetres; a complete outline holds the circle in place. */
    const int outline_first = t->sigma > WFS_FIT_NOISY_M && rim->n >= WFS_FIT_RIM_FULL;
    for (int use_wall = outline_first ? 0 : 1; use_wall >= 0; use_wall--) {
        uint32_t used = 0;
        for (int r = 0; r < 4; r++) {
            for (int q = 0; q < 5; q++) {
                A[r][q] = 0.0;
            }
        }
        uint32_t count = use_wall ? n : (uint32_t)rim->n;
        for (uint32_t i = 0; i < count; i++) {
            double px, py, l[3];
            if (use_wall) {
                to_local(f, &pts[i], l);
                if (l[2] >= t->hmax - WFS_PLANE_TOL_M) {
                    continue;                           /* the top face is not wall */
                }
                px = l[0] - t->cx; py = l[1] - t->cy;
            } else {
                px = rim->x[i] - t->cx; py = rim->y[i] - t->cy;
            }
            double row[3] = { 2.0 * px, 2.0 * py, 1.0 }, rhs = px * px + py * py;
            for (int r = 0; r < 3; r++) {
                for (int q = 0; q < 3; q++) {
                    A[r][q] += row[r] * row[q];
                }
                A[r][3] += row[r] * rhs;
            }
            used++;
        }
        double r2 = 0.0;
        if (used >= 3 && geom_solve_lin(3, A, x) == 0 &&
            (r2 = x[2] + x[0] * x[0] + x[1] * x[1]) > 0.0) {
            c->c[0] = x[0] + t->cx;
            c->c[1] = x[1] + t->cy;
            c->r = sqrt(r2);
            c->h = t->H;
            return 0;
        }
    }
    return -1;
}

static double dist_cyl(const cyl_t *c, const double l[3]) {
    double rho = hypot(l[0] - c->c[0], l[1] - c->c[1]);
    double q[2] = { rho - c->r, fabs(l[2] - 0.5 * c->h) - 0.5 * c->h };
    double inside = fmax(q[0], q[1]);
    return fabs(hypot(fmax(q[0], 0.0), fmax(q[1], 0.0)) + fmin(inside, 0.0));
}

/* ---- Sphere ------------------------------------------------------------------------------- */

/* |p|^2 = 2 c . p + k with k = r^2 - |c|^2: linear least squares in (c, k), on points
 * centred on their mean so the normal equations stay well conditioned. */
static int fit_sphere(const wfs_pt_t *pts, uint32_t n, const frame_t *f, sph_t *s) {
    double mean[3] = { 0, 0, 0 }, l[3];
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        for (int a = 0; a < 3; a++) {
            mean[a] += l[a] / n;
        }
    }
    double A[4][5] = { { 0 } }, x[4];
    for (uint32_t i = 0; i < n; i++) {
        to_local(f, &pts[i], l);
        double p[3] = { l[0] - mean[0], l[1] - mean[1], l[2] - mean[2] };
        double row[4] = { 2.0 * p[0], 2.0 * p[1], 2.0 * p[2], 1.0 };
        double rhs = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
        for (int r = 0; r < 4; r++) {
            for (int q = 0; q < 4; q++) {
                A[r][q] += row[r] * row[q];
            }
            A[r][4] += row[r] * rhs;
        }
    }
    if (geom_solve_lin(4, A, x) != 0) {
        return -1;
    }
    double r2 = x[3] + x[0] * x[0] + x[1] * x[1] + x[2] * x[2];
    if (!(r2 > 0.0)) {
        return -1;
    }
    for (int a = 0; a < 3; a++) {
        s->c[a] = x[a] + mean[a];
    }
    s->r = sqrt(r2);
    return 0;
}

static double dist_sph(const sph_t *s, const double l[3]) {
    double d[3] = { l[0] - s->c[0], l[1] - s->c[1], l[2] - s->c[2] };
    return fabs(sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - s->r);
}

/* ---- Choice ------------------------------------------------------------------------------- */

static int plausible(double size) {
    return size >= 0.5 * WFS_OBJ_MIN_M && size <= WFS_OBJ_MAX_M;
}

/* A ball stands on its support, so the lowest point of a sphere is on the plane: the height of its
 * centre is its radius. How far off it may be, metres. CONFIG-REQUEST: move to config.h; 2.5
 * times WFS_PLANE_TOL_M, which is what a plane's own points are trusted to. */
#define WFS_FIT_SPHERE_REST_M  0.01

/* The sphere fit is free to put its centre anywhere, and the top of a flat object (a gear 2 cm
 * tall, the top 6 cm across) is a cap that a sphere of the same width fits about as well as a
 * cylinder does, with its centre sunk below the very plane the object stands on. That is not an
 * object that can exist, so it is not a candidate: the cylinder is judged instead. */
static int sphere_rests(const sph_t *s) {
    return fabs(s->c[2] - s->r) <= WFS_FIT_SPHERE_REST_M;
}

typedef struct {
    box_t box; cyl_t cyl; sph_t sph;
    int   have_box, have_cyl, have_sph;       /* the fit exists and is a plausible object */
    double noise, rim_circ, rim_rect;         /* see wfs_fit_t */
} shapes_t;

/* Residual of the top face's outline to a circle (Kasa, on points centred on their mean) and to
 * the box's rectangle: RMS distance, metres. A round top leaves the circle a fraction of a
 * millimetre and the rectangle millimetres; a rectangular top does the reverse. Depth noise
 * moves the heights, not the outline, so these two keep their gap when the residuals over all
 * the points (mostly top-face points, equal for both shapes) lose it. INFINITY if no fit. */
static double rim_circle_rms(const rim_t *rim) {
    double mx = 0.0, my = 0.0, A[4][5] = { { 0 } }, x[4];
    for (int i = 0; i < rim->n; i++) {
        mx += rim->x[i] / rim->n; my += rim->y[i] / rim->n;
    }
    for (int i = 0; i < rim->n; i++) {
        double px = rim->x[i] - mx, py = rim->y[i] - my;
        double row[3] = { 2.0 * px, 2.0 * py, 1.0 }, rhs = px * px + py * py;
        for (int r = 0; r < 3; r++) {
            for (int q = 0; q < 3; q++) {
                A[r][q] += row[r] * row[q];
            }
            A[r][3] += row[r] * rhs;
        }
    }
    double r2;
    if (geom_solve_lin(3, A, x) != 0 || !((r2 = x[2] + x[0] * x[0] + x[1] * x[1]) > 0.0)) {
        return INFINITY;
    }
    double ss = 0.0;
    for (int i = 0; i < rim->n; i++) {
        double e = hypot(rim->x[i] - mx - x[0], rim->y[i] - my - x[1]) - sqrt(r2);
        ss += e * e;
    }
    return sqrt(ss / rim->n);
}

static double rim_rect_rms(const rim_t *rim) {
    const double th = min_area_yaw(rim), cs = cos(th), sn = sin(th);
    double u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30, ss = 0.0;
    for (int i = 0; i < rim->n; i++) {
        double u = rim->x[i] * cs + rim->y[i] * sn, v = -rim->x[i] * sn + rim->y[i] * cs;
        u0 = u < u0 ? u : u0; u1 = u > u1 ? u : u1;
        v0 = v < v0 ? v : v0; v1 = v > v1 ? v : v1;
    }
    for (int i = 0; i < rim->n; i++) {                 /* distance in to the nearest edge */
        double u = rim->x[i] * cs + rim->y[i] * sn, v = -rim->x[i] * sn + rim->y[i] * cs;
        double e = fmin(fmin(u - u0, u1 - u), fmin(v - v0, v1 - v));
        ss += e * e;
    }
    return sqrt(ss / rim->n);
}

static void fit_all(const wfs_pt_t *pts, uint32_t n, const frame_t *f, shapes_t *s) {
    top_t top;
    rim_t rim;
    find_top(pts, n, f, &top);
    find_rim(pts, n, f, &top, &rim);
    s->have_box = top.nt >= 8 && fit_box(pts, n, f, &top, &rim, &s->box) == 0 &&
                  plausible(s->box.w) && plausible(s->box.d) && plausible(s->box.h);
    s->have_cyl = top.nt >= 8 && fit_cylinder(pts, n, f, &top, &rim, &s->cyl) == 0 &&
                  plausible(2.0 * s->cyl.r) && plausible(s->cyl.h);
    s->have_sph = fit_sphere(pts, n, f, &s->sph) == 0 && plausible(2.0 * s->sph.r) &&
                  sphere_rests(&s->sph);
    s->noise = top.sigma;
    s->rim_circ = s->rim_rect = INFINITY;
    if (rim.n >= WFS_FIT_RIM_MIN) {
        s->rim_circ = rim_circle_rms(&rim);
        s->rim_rect = rim_rect_rms(&rim);
    }
}

/* Mean point-to-surface distance of each shape; INFINITY for one that does not exist. */
static void score_all(const wfs_pt_t *pts, uint32_t n, const frame_t *f, const shapes_t *s,
                      wfs_fit_t *out) {
    double rb = 0.0, rc = 0.0, rs = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double l[3];
        to_local(f, &pts[i], l);
        rb += s->have_box ? dist_box(&s->box, l) : 0.0;
        rc += s->have_cyl ? dist_cyl(&s->cyl, l) : 0.0;
        rs += s->have_sph ? dist_sph(&s->sph, l) : 0.0;
    }
    out->res_box_m = s->have_box ? rb / n : INFINITY;
    out->res_cyl_m = s->have_cyl ? rc / n : INFINITY;
    out->res_sph_m = s->have_sph ? rs / n : INFINITY;
}

int fit_cluster_shape(const wfs_pt_t *pts, uint32_t n, const wfs_plane_t *planes, int nplanes,
                      wfs_fit_t *out) {
    if (pts == NULL || planes == NULL || out == NULL || nplanes <= 0 ||
        n < WFS_CLUSTER_MIN_PTS) {
        return -1;
    }
    int support = plane_pick_support(pts, n, planes, nplanes);
    if (support < 0) {
        return -1;
    }
    frame_t f;
    shapes_t s = { .have_box = 0 };
    frame_init(&f, &planes[support]);
    fit_all(pts, n, &f, &s);
    score_all(pts, n, &f, &s, out);
    out->noise_m = s.noise;
    out->rim_circ_m = s.rim_circ;
    out->rim_rect_m = s.rim_rect;
    int round_is_sphere = out->res_sph_m < out->res_cyl_m;
    double round_res = round_is_sphere ? out->res_sph_m : out->res_cyl_m;
    if (!isfinite(out->res_box_m) && !isfinite(round_res)) {
        return -1;
    }
    out->npts = n;
    out->support = support;
    /* Under depth noise every shape's residual sits on the same floor (the top face's heights),
     * so a cylinder no longer beats the box by the bias. The outline still tells round from
     * square, by more than the noise, but may only overturn a box verdict that is not clear: a
     * box WFS_FIT_BOX_CLEAR times better than the round shapes stays a box. */
    const int outline_round = isfinite(round_res) && isfinite(s.rim_rect) &&
                              s.rim_circ + WFS_FIT_NOISE_K * s.noise < s.rim_rect;
    const int box_clear = out->res_box_m * WFS_FIT_BOX_CLEAR <= round_res;
    double c[3], yaw = 0.0;
    if (out->res_box_m <= WFS_FIT_BOX_BIAS * round_res && (box_clear || !outline_round)) {
        out->shape = SHAPE_BOX;
        out->residual_m = out->res_box_m;
        out->size[0] = s.box.w; out->size[1] = s.box.d; out->size[2] = s.box.h;
        c[0] = s.box.c[0]; c[1] = s.box.c[1]; c[2] = 0.5 * s.box.h;
        yaw = s.box.yaw;
    } else if (round_is_sphere) {
        out->shape = SHAPE_SPHERE;
        out->residual_m = out->res_sph_m;
        out->size[0] = out->size[1] = out->size[2] = s.sph.r;
        math3d_copy_v3(s.sph.c, c);
    } else {
        out->shape = SHAPE_CYLINDER;
        out->residual_m = out->res_cyl_m;
        out->size[0] = out->size[1] = s.cyl.r; out->size[2] = s.cyl.h;
        c[0] = s.cyl.c[0]; c[1] = s.cyl.c[1]; c[2] = 0.5 * s.cyl.h;
    }
    const double up[3] = { 0.0, 0.0, 1.0 };
    double qyaw[4];
    math3d_make_quat(up, yaw, qyaw);
    math3d_mul_quat(f.q, qyaw, out->pose.q);
    from_local(&f, c, out->pose.p);
    return 0;
}
