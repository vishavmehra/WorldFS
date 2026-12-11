/* qnx/eyes/hand.c -- a hand or a body in the work area, from one depth frame (pure; hand.h). */
#include <string.h>

#include "hand.h"
#include "math3d.h"

#define ARM_CAPS_MAX 32      /* capsules the arm mask copies; more are ignored */

typedef struct {
    const wfs_hand_in_t *in;
    double R[3][3];
} cam_t;

/* The bench-frame point of pixel (u, v) at depth z_m, as backproject_depth_image places it. */
static void to_bench(cam_t *c, int u, int v, double z_m, double out[3]) {
    const wfs_intrinsics_t *k = &c->in->k;
    double pc[3] = { (u - k->cx) / k->fx * z_m, (v - k->cy) / k->fy * z_m, z_m };
    math3d_mulv_mat3(c->R, pc, out);
    math3d_add_v3(out, c->in->cam_to_bench.p, out);
}

void hand_init(wfs_hand_t *s) {
    memset(s, 0, sizeof *s);
}

/* Learns the background and marks the foreground (fg = 1). A reading outside the sensor's range
 * is no reading, so a pixel that never had one (the floor beyond the bench) is foreground the first
 * time it has. While warming up nothing is marked. */
static void classify(wfs_hand_t *s, const wfs_hand_in_t *in, int learn_only) {
    const size_t n = (size_t)in->w * (size_t)in->h;
    const uint32_t lo = (uint32_t)(WFS_DEPTH_MIN_M * 1000.0);
    const uint32_t hi = (uint32_t)(WFS_DEPTH_MAX_M * 1000.0);
    for (size_t i = 0; i < n; i++) {
        uint32_t d = in->depth_mm[i];
        s->fg[i] = 0;
        if (d < lo || d > hi) continue;
        if (learn_only || (s->bg[i] != 0 && d + WFS_HAND_MARGIN_MM >= s->bg[i])) {
            if (d > s->bg[i]) s->bg[i] = (uint16_t)d;          /* the background only recedes */
        } else {
            s->fg[i] = 1;     /* nearer than the background, or a reading where there was none */
        }
    }
}

/* Clears the foreground the arm explains; returns what is left. */
static uint32_t drop_arm(wfs_hand_t *s, cam_t *c) {
    const wfs_hand_in_t *in = c->in;
    wfs_capsule_t fat[ARM_CAPS_MAX];
    int nc = in->caps == NULL ? 0 : (in->ncaps < ARM_CAPS_MAX ? in->ncaps : ARM_CAPS_MAX);
    uint32_t left = 0;
    for (int i = 0; i < nc; i++) {
        fat[i] = in->caps[i];
        fat[i].r += WFS_HAND_ARM_PAD_M;
    }
    for (int v = 0; v < in->h; v++) {
        for (int u = 0; u < in->w; u++) {
            size_t i = (size_t)v * (size_t)in->w + (size_t)u;
            if (s->fg[i] == 0) continue;
            double p[3];
            to_bench(c, u, v, in->depth_mm[i] / 1000.0, p);
            wfs_pt_t pt = { (float)p[0], (float)p[1], (float)p[2] };
            if (nc > 0 && armmask_remove_points(&pt, 1, fat, (size_t)nc) == 0) {
                s->fg[i] = 0;
            } else {
                left++;
            }
        }
    }
    return left;
}

typedef struct { uint32_t px, in_px, out_px; int border; } blob_t;

static int in_rect(const double p[3], double edge) {
    return p[0] >= WFS_HAND_AREA_X0_M - edge && p[0] <= WFS_HAND_AREA_X1_M + edge &&
           p[1] >= WFS_HAND_AREA_Y0_M - edge && p[1] <= WFS_HAND_AREA_Y1_M + edge;
}

/* Visits the blob that holds pixel `start` (4-connected), marking its pixels 2. */
static blob_t flood(wfs_hand_t *s, cam_t *c, uint32_t start) {
    const wfs_hand_in_t *in = c->in;
    blob_t b = { 0, 0, 0, 0 };
    uint32_t head = 0, tail = 0;
    s->queue[tail++] = start;
    s->fg[start] = 2;
    while (head < tail) {
        uint32_t i = s->queue[head++];
        int u = (int)(i % (uint32_t)in->w), v = (int)(i / (uint32_t)in->w);
        double p[3];
        to_bench(c, u, v, in->depth_mm[i] / 1000.0, p);
        b.px++;
        if (in_rect(p, 0.0)) b.in_px++;
        if (!in_rect(p, WFS_HAND_EDGE_M)) b.out_px++;
        if (u == 0 || v == 0 || u == in->w - 1 || v == in->h - 1) b.border = 1;
        const int du[4] = { 1, -1, 0, 0 }, dv[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; k++) {
            int nu = u + du[k], nv = v + dv[k];
            if (nu < 0 || nv < 0 || nu >= in->w || nv >= in->h) continue;
            uint32_t j = (uint32_t)nv * (uint32_t)in->w + (uint32_t)nu;
            if (s->fg[j] != 1) continue;
            s->fg[j] = 2;
            s->queue[tail++] = j;
        }
    }
    return b;
}

int hand_observe(wfs_hand_t *s, const wfs_hand_in_t *in, wfs_hand_stats_t *st) {
    wfs_hand_stats_t none = { 0, 0, 0 };
    if (st != NULL) *st = none;
    if (s == NULL || in == NULL || in->depth_mm == NULL || in->w != WFS_CAM_W ||
        in->h != WFS_CAM_H || !(in->k.fx > 0.0) || !(in->k.fy > 0.0)) {
        return -1;
    }
    cam_t c = { in, { { 0 } } };
    math3d_mat3_from_quat(in->cam_to_bench.q, c.R);
    int warm = s->frames < WFS_HAND_WARMUP_FRAMES;
    if (s->frames < UINT32_MAX) s->frames++;
    classify(s, in, warm);
    if (warm) return -1;

    wfs_hand_stats_t r = none;
    r.fg_px = drop_arm(s, &c);
    for (size_t i = 0; i < (size_t)in->w * (size_t)in->h && r.fg_px >= WFS_HAND_MIN_PX; i++) {
        if (s->fg[i] != 1) continue;
        blob_t b = flood(s, &c, (uint32_t)i);
        if (b.px < WFS_HAND_MIN_PX) continue;
        r.blobs++;
        if (b.in_px >= WFS_HAND_IN_MIN_PX && (b.border || b.out_px >= WFS_HAND_OUT_MIN_PX) &&
            b.px > r.px_max) {
            r.px_max = b.px;
        }
    }
    if (st != NULL) *st = r;
    return r.px_max > 0;
}
