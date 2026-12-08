/* qnx/eyes/armmask.c -- remove the arm's own points from a cloud (pure). */
#include "geom.h"
#include "math3d.h"

/* Squared distance from point p to the segment a-b. */
static double dist2_to_segment(const double p[3], const double a[3], const double b[3]) {
    double ab[3], ap[3], c[3];
    math3d_sub_v3(b, a, ab);
    math3d_sub_v3(p, a, ap);
    double len2 = math3d_dot_v3(ab, ab);
    double t = len2 > 0.0 ? math3d_dot_v3(ap, ab) / len2 : 0.0;
    if (t < 0.0) {
        t = 0.0;
    } else if (t > 1.0) {
        t = 1.0;
    }
    math3d_axpy_v3(a, t, ab, c);
    math3d_sub_v3(p, c, ap);
    return math3d_dot_v3(ap, ap);
}

size_t armmask_remove_points(wfs_pt_t *pts, size_t n, const wfs_capsule_t *caps, size_t ncaps) {
    if (caps == NULL || ncaps == 0) {
        return n;
    }
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
        const double p[3] = { pts[i].x, pts[i].y, pts[i].z };
        int inside = 0;
        for (size_t c = 0; c < ncaps && !inside; c++) {
            double reach = caps[c].r + WFS_ARMMASK_PAD_M;
            inside = dist2_to_segment(p, caps[c].a, caps[c].b) <= reach * reach;
        }
        if (!inside) {
            pts[kept++] = pts[i];
        }
    }
    return kept;
}
