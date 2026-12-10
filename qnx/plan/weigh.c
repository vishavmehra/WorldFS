/* qnx/plan/weigh.c -- see weigh.h. Pure: no allocation, no OS call. */
#include "weigh.h"

#include <math.h>
#include <string.h>

#include "kin.h"

#define NJ WFS_ARM_NJOINTS

static int finite_all(const double *v, int n) {
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i])) {
            return 0;
        }
    }
    return 1;
}

/* A sample counts when its numbers are finite and the arm is holding still. */
static int usable(const weigh_sample_t *s) {
    if (!finite_all(s->q, NJ) || !finite_all(s->qd, NJ) || !finite_all(s->tau, NJ)) {
        return 0;
    }
    for (int i = 0; i < NJ; i++) {
        if (fabs(s->qd[i]) > WFS_WEIGH_QD_MAX_RAD_S) {
            return 0;
        }
    }
    return 1;
}

/* The arm's own gravity torque at q, and what 1 kg at com_tool adds on each joint. */
static void per_kg_of(const weigh_sample_t *s, const double com_tool[3], double arm[NJ],
                      double per_kg[NJ]) {
    double with_kg[NJ];
    kin_compute_gravity(s->q, 0.0, NULL, arm);
    kin_compute_gravity(s->q, 1.0, com_tool, with_kg);
    for (int i = 0; i < NJ; i++) {
        per_kg[i] = with_kg[i] - arm[i];
    }
}

int weigh_estimate(const weigh_sample_t *s, size_t n, const double com_tool[3],
                   weigh_result_t *out) {
    if (out == NULL) {
        return WEIGH_ARGS;
    }
    memset(out, 0, sizeof *out);
    if ((s == NULL && n > 0) || (com_tool != NULL && !finite_all(com_tool, 3))) {
        out->status = WEIGH_ARGS;
        return out->status;
    }
    /* Pass 1: the normal equations for one unknown, so only s.s and s.r are kept and no sample
     * array is needed. */
    double sss = 0.0, ssr = 0.0;
    for (size_t k = 0; k < n; k++) {
        double arm[NJ], per_kg[NJ];
        if (!usable(&s[k])) {
            out->n_skipped++;
            continue;
        }
        per_kg_of(&s[k], com_tool, arm, per_kg);
        for (int i = 0; i < NJ; i++) {
            sss += per_kg[i] * per_kg[i];
            ssr += per_kg[i] * (s[k].tau[i] - arm[i]);
        }
        out->n_used++;
    }
    if (out->n_used < WFS_WEIGH_MIN_SAMPLES) {
        out->status = WEIGH_FEW;
        return out->status;
    }
    if (!(sqrt(sss / (double)out->n_used) >= WFS_WEIGH_SENS_MIN_NM_KG)) {   /* false for NaN too */
        out->status = WEIGH_WEAK;
        return out->status;
    }
    double m = ssr / sss;
    /* Pass 2: the residual of the fit, summed directly. Taking it as r.r - m*s.r from pass 1
     * would cancel to about 1e-7 N*m on exact data and show a false sigma of nothing real. */
    double rss = 0.0;
    for (size_t k = 0; k < n; k++) {
        double arm[NJ], per_kg[NJ];
        if (!usable(&s[k])) {
            continue;
        }
        per_kg_of(&s[k], com_tool, arm, per_kg);
        for (int i = 0; i < NJ; i++) {
            double e = s[k].tau[i] - arm[i] - m * per_kg[i];
            rss += e * e;
        }
    }
    out->raw_kg = m;
    out->mass_kg = m > 0.0 ? m : 0.0;
    out->rms_nm = sqrt(rss / (double)(NJ * out->n_used - 1));
    out->sigma_kg = out->rms_nm / sqrt(sss);
    out->status = WEIGH_OK;
    return out->status;
}

int weigh_accept(const weigh_result_t *r, wfs_object_t *obj) {
    if (r == NULL || obj == NULL || r->status != WEIGH_OK || !(r->mass_kg > 0.0) ||
        !(r->sigma_kg <= WFS_WEIGH_SIGMA_MAX_KG)) {
        return 0;
    }
    obj->mass_kg = r->mass_kg;
    obj->mass_src = MASS_MEASURED;
    return 1;
}
