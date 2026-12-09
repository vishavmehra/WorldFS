/* qnx/eyes/color.c -- colour naming and mean colour (pure, no allocation, no state). */
#include "color.h"
#include "math3d.h"

static void rgb_to_hsv(const uint8_t rgb[3], double *h, double *s, double *v) {
    int mx = rgb[0], mn = rgb[0];
    for (int i = 1; i < 3; i++) {
        mx = rgb[i] > mx ? rgb[i] : mx;
        mn = rgb[i] < mn ? rgb[i] : mn;
    }
    const int d = mx - mn;
    *v = mx / 255.0;
    *s = mx > 0 ? (double)d / mx : 0.0;
    double deg = 0.0;
    if (d > 0) {
        if (mx == rgb[0]) {
            deg = 60.0 * ((double)(rgb[1] - rgb[2]) / d);
        } else if (mx == rgb[1]) {
            deg = 60.0 * (2.0 + (double)(rgb[2] - rgb[0]) / d);
        } else {
            deg = 60.0 * (4.0 + (double)(rgb[0] - rgb[1]) / d);
        }
        if (deg < 0.0) {
            deg += 360.0;
        }
    }
    *h = deg;
}

const char *color_name_rgb(const uint8_t rgb[3]) {
    double h, s, v;
    rgb_to_hsv(rgb, &h, &s, &v);
    if (v < WFS_COLOR_BLACK_V) {
        return "black";
    }
    if (s < WFS_COLOR_GREY_S) {
        return v >= WFS_COLOR_WHITE_V ? "white" : "grey";
    }
    const int warm = h >= WFS_COLOR_HUE_PURPLE_DEG || h < WFS_COLOR_HUE_ORANGE_DEG;
    if (warm && v >= WFS_COLOR_PINK_V && s < WFS_COLOR_PINK_S) {
        return "pink";                                   /* pale red or pale purple */
    }
    if (h >= WFS_COLOR_HUE_PURPLE_DEG && h < WFS_COLOR_HUE_RED_DEG) {
        return (h >= WFS_COLOR_HUE_ROSE_DEG && v >= WFS_COLOR_PINK_V) ? "pink" : "purple";
    }
    if (v < WFS_COLOR_BROWN_V && (h >= WFS_COLOR_HUE_RED_DEG || h < WFS_COLOR_HUE_YELLOW_DEG)) {
        return "brown";                                  /* dark red or dark orange */
    }
    if (h >= WFS_COLOR_HUE_RED_DEG || h < WFS_COLOR_HUE_ORANGE_DEG) {
        return "red";
    }
    if (h < WFS_COLOR_HUE_YELLOW_DEG) {
        return "orange";
    }
    if (h < WFS_COLOR_HUE_GREEN_DEG) {
        return "yellow";
    }
    return h < WFS_COLOR_HUE_BLUE_DEG ? "green" : "blue";
}

/* True when the pixel has no depth, or any of its 8 neighbours has none or is far in depth. */
static int on_depth_edge(const uint16_t *depth_mm, int w, int u, int v, int edge_mm) {
    const int d0 = depth_mm[(size_t)v * (size_t)w + (size_t)u];
    if (d0 == 0) {
        return 1;
    }
    for (int dv = -1; dv <= 1; dv++) {
        for (int du = -1; du <= 1; du++) {
            const int dn = depth_mm[(size_t)(v + dv) * (size_t)w + (size_t)(u + du)];
            if (dn == 0 || dn - d0 > edge_mm || d0 - dn > edge_mm) {
                return 1;
            }
        }
    }
    return 0;
}

int color_mean_rgb(const uint8_t *rgb, int w, int h, int stride, const uint16_t *depth_mm,
                   const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                   const wfs_pt_t *pts, size_t npts, uint8_t out_rgb[3]) {
    if (out_rgb == NULL) {
        return 0;
    }
    out_rgb[0] = out_rgb[1] = out_rgb[2] = 0;
    if (rgb == NULL || depth_mm == NULL || k == NULL || cam_to_bench == NULL ||
        (pts == NULL && npts > 0) || w < 3 || h < 3 || (int64_t)stride < 3 * (int64_t)w ||
        !(k->fx > 0.0) || !(k->fy > 0.0)) {
        return 0;
    }
    wfs_pose_t inv;
    math3d_invert_pose(cam_to_bench, &inv);
    const int edge_mm = (int)(WFS_COLOR_EDGE_DEPTH_M * 1000.0 + 0.5);
    uint64_t sum[3] = { 0, 0, 0 };
    uint32_t n = 0;
    for (size_t i = 0; i < npts; i++) {
        const double pb[3] = { pts[i].x, pts[i].y, pts[i].z };
        double pc[3];
        math3d_apply_pose(&inv, pb, pc);
        if (!(pc[2] > 0.0)) {
            continue;
        }
        const double uf = floor(k->fx * pc[0] / pc[2] + k->cx + 0.5);
        const double vf = floor(k->fy * pc[1] / pc[2] + k->cy + 0.5);
        if (!(uf >= 1.0 && uf <= w - 2 && vf >= 1.0 && vf <= h - 2)) {
            continue;                                    /* border: no full neighbourhood */
        }
        const int u = (int)uf, v = (int)vf;
        if (on_depth_edge(depth_mm, w, u, v, edge_mm)) {
            continue;
        }
        const uint8_t *px = rgb + (size_t)v * (size_t)stride + 3 * (size_t)u;
        sum[0] += px[0]; sum[1] += px[1]; sum[2] += px[2];
        n++;
    }
    if (n == 0) {
        return 0;
    }
    for (int c = 0; c < 3; c++) {
        out_rgb[c] = (uint8_t)((sum[c] + n / 2) / n);
    }
    return (int)n;
}
