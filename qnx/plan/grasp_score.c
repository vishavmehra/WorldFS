/* qnx/plan/grasp_score.c -- see grasp_score.h. Pure: standard C and our own headers only. */
#include <math.h>

#include "grasp_score.h"
#include "math3d.h"

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int positive(double v) {
    return isfinite(v) && v > 0.0;
}

/* The order of grasp_fit.py:NAMES. A change here is a change of the model version. */
int graspq_features(const wfs_graspq_in_t *in, double f[WFS_GRASPQ_NFEAT]) {
    if (!in || !f || in->shape > SHAPE_SPHERE || !positive(in->size[0]) || !positive(in->size[2])
        || !positive(in->width_m) || !positive(in->depth_m) || !positive(in->force_n)
        || !isfinite(in->mass_kg) || !isfinite(in->fill) || !isfinite(in->margin_m)
        || !isfinite(in->pos_sd_m) || !isfinite(in->skew)) {
        return -1;
    }
    const double h = in->shape == SHAPE_SPHERE ? 2.0 * in->size[0] : in->size[2];
    const double fill = clampd(in->fill, WFS_GRASPQ_FILL_MIN, 1.0);
    const double sd = clampd(in->pos_sd_m, 0.0, WFS_GRASPQ_SIGMA_MAX_M);
    const double frac = in->depth_m / h;
    /* How much of the pad's face is on the object: the pad is centred on the tool point, which is
     * depth_m below the top of the object. */
    const double top = fmin(in->depth_m + WFS_GRASPQ_PAD_HALF_M, h);
    const double bot = fmax(in->depth_m - WFS_GRASPQ_PAD_HALF_M, 0.0);
    const double overlap = fmax(0.0, top - bot) / (2.0 * WFS_GRASPQ_PAD_HALF_M);
    const double load = fmin(fmax(in->mass_kg, 0.0) * WFS_GRASPQ_G
                             / (2.0 * WFS_GRASPQ_MU * in->force_n), WFS_GRASPQ_LOAD_MAX);
    const double hollow = 1.0 - fill;
    const double w = in->width_m / WFS_GRASPQ_GRIP_MAX_M;
    int i = 0;
    f[i++] = 1.0;
    f[i++] = in->shape == SHAPE_BOX ? 1.0 : 0.0;
    f[i++] = in->shape == SHAPE_CYLINDER ? 1.0 : 0.0;
    f[i++] = w;
    f[i++] = in->margin_m / 0.04;
    f[i++] = frac;
    f[i++] = 4.0 * (frac - 0.5) * (frac - 0.5);
    f[i++] = overlap;
    f[i++] = log1p(load);
    f[i++] = fill;
    f[i++] = hollow * w;
    f[i++] = fmin(h / in->width_m, 6.0) / 6.0;
    f[i++] = in->skew;
    f[i++] = sd / 0.01;
    f[i++] = hollow * sd / 0.01;
    f[i++] = in->force_n / WFS_GRASPQ_FORCE_REF_N;
    f[i++] = in->shape == SHAPE_SPHERE ? frac : 0.0;
    f[i++] = hollow * frac;
    return 0;
}

double graspq_prob_in(const wfs_graspq_in_t *in) {
    double f[WFS_GRASPQ_NFEAT];
    if (graspq_features(in, f) != 0) {
        return NAN;
    }
    double z = 0.0;
    for (int i = 0; i < WFS_GRASPQ_NFEAT; i++) {
        z += WFS_GRASPQ_W[i] * f[i];
    }
    return 1.0 / (1.0 + exp(-clampd(z, -35.0, 35.0)));
}

static int make_input(const wfs_object_t *o, double fill, double force_n, const wfs_grasp_t *g,
                      wfs_graspq_in_t *in) {
    if (!o || !g || o->shape > SHAPE_SPHERE || grasp_height_unknown(o)) {
        return -1;
    }
    in->shape = o->shape;
    for (int i = 0; i < 3; i++) {
        in->size[i] = o->size[i];
    }
    in->mass_kg = o->mass_kg;
    in->fill = fill;
    in->force_n = force_n;
    in->pos_sd_m = o->pos_var > 0.0 ? sqrt(o->pos_var) : 0.0;
    in->width_m = g->width_m;
    in->margin_m = g->margin_m;
    in->depth_m = g->depth_m;
    in->skew = 0.0;
    if (o->shape == SHAPE_BOX) {
        double R[3][3];
        math3d_mat3_from_quat(o->pose.q, R);
        in->skew = fabs(sin(2.0 * (g->yaw_rad - atan2(R[1][0], R[0][0]))));
    }
    return 0;
}

double graspq_prob(const wfs_object_t *o, double fill, double force_n, const wfs_grasp_t *g) {
    wfs_graspq_in_t in;
    return make_input(o, fill, force_n, g, &in) == 0 ? graspq_prob_in(&in) : NAN;
}

int graspq_rank(const wfs_object_t *o, double fill, double force_n, wfs_grasp_t *g, int n,
                double *prob_out) {
    if (!o || (!g && n > 0) || n < 0) {
        return -1;
    }
    double p[2 * WFS_GRASP_CANDIDATES];
    if (n > (int)(sizeof p / sizeof p[0])) {
        return -1;                       /* more than grasp.h plus its raised copies can give */
    }
    int judged = 0;
    for (int i = 0; i < n; i++) {
        p[i] = graspq_prob(o, fill, force_n, &g[i]);
        judged += isnan(p[i]) ? 0 : 1;
    }
    if (judged == 0) {                   /* nothing to go on: leave the order alone */
        for (int i = 0; i < n && prob_out; i++) {
            prob_out[i] = NAN;
        }
        return n;
    }
    /* A pinch the model could not judge sorts as the worst, behind every judged one. */
    for (int i = 1; i < n; i++) {        /* insertion sort, stable */
        wfs_grasp_t gi = g[i];
        double pi = p[i], key = isnan(pi) ? -1.0 : pi;
        int j = i;
        for (; j > 0 && (isnan(p[j - 1]) ? -1.0 : p[j - 1]) < key; j--) {
            g[j] = g[j - 1];
            p[j] = p[j - 1];
        }
        g[j] = gi;
        p[j] = pi;
    }
    int likely = 0;
    for (int i = 0; i < n; i++) {
        likely += (!isnan(p[i]) && p[i] >= WFS_GRASPQ_MIN_PROB) ? 1 : 0;
        if (prob_out) {
            prob_out[i] = p[i];
        }
    }
    return likely;
}
