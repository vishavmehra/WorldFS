/* qnx/referee/stability.c -- see stability.h. Pure. */
#include "stability.h"

#include <math.h>
#include <stddef.h>

#include "config.h"
#include "shm.h"

#define STAB_EPS 1e-9      /* float noise: a margin exactly at the limit counts as enough */

double stability_margin_m(double height_m) {
    if (!isfinite(height_m)) {
        return INFINITY;                  /* a height that cannot be read needs a margin no
                                           * footprint has; NaN would fall through to the minimum */
    }
    double m = WFS_STAB_HEIGHT_K * height_m;
    return (m > WFS_STAB_MIN_M) ? m : WFS_STAB_MIN_M;
}

static double min2(double a, double b) { return a < b ? a : b; }
static double max2(double a, double b) { return a > b ? a : b; }

int stability_on_surface(double ex, double ey, double cx, double cy, double sx, double sy,
                         double height_m, stability_result_t *res) {
    /* A length that cannot be read does not rest: min2 and max2 drop a NaN operand, so it would
     * otherwise vanish, and an infinite footprint would read as one that fills the support. */
    if (!(isfinite(ex) && ex >= 0.0 && isfinite(ey) && ey >= 0.0 && isfinite(cx) && isfinite(cy) &&
          isfinite(sx) && isfinite(sy) && isfinite(height_m))) {
        if (res != NULL) {
            res->need_m = stability_margin_m(height_m);
            res->margin_m = -INFINITY;
            res->overhang_m = INFINITY;
        }
        return 0;
    }
    /* Contact footprint: the overlap of the object's footprint and the support. */
    double xlo = max2(cx - ex, -sx), xhi = min2(cx + ex, sx);
    double ylo = max2(cy - ey, -sy), yhi = min2(cy + ey, sy);
    double margin = min2(min2(cx - xlo, xhi - cx), min2(cy - ylo, yhi - cy));
    double over = max2(max2((cx + ex) - sx, -sx - (cx - ex)),
                       max2((cy + ey) - sy, -sy - (cy - ey)));
    stability_result_t r;
    r.need_m = stability_margin_m(height_m);
    r.margin_m = margin;
    r.overhang_m = over > 0.0 ? over : 0.0;
    if (res != NULL) {
        *res = r;
    }
    if (sx <= 0.0 || sy <= 0.0) {
        return 0;
    }
    return margin >= r.need_m - STAB_EPS;
}

int stability_stack_ok(uint32_t support_shape, int support_fragile, double support_top_m2,
                       double footprint_m2) {
    if (support_shape == SHAPE_SPHERE || support_fragile) {
        return 0;
    }
    if (!isfinite(support_top_m2) || !isfinite(footprint_m2) || footprint_m2 < 0.0) {
        return 0;                         /* an area that cannot be read supports nothing */
    }
    return support_top_m2 >= WFS_STACK_AREA_FRAC * footprint_m2 - STAB_EPS;
}

double stability_top_area_m2(const wfs_object_t *s) {
    if (s->shape == SHAPE_BOX) {
        return s->size[0] * s->size[1];
    }
    return s->shape == SHAPE_CYLINDER ? 3.14159265358979323846 * s->size[0] * s->size[0] : 0.0;
}
