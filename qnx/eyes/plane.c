/* qnx/eyes/plane.c -- RANSAC support planes (pure). technical-doc 5.2.
 *
 * Why only near-horizontal planes: we want supports for objects, not object faces. Why an
 * extent test: the top of a 15 cm box has thousands of points and is also flat and level, so
 * point count alone would remove the box from the cloud. A support is wider than any object
 * (WFS_OBJ_MAX_M); a plane that is not is left in place as an object top. */
#include "geom.h"

/* SplitMix64: tiny, good enough for picking indices, and the same on every machine. */
static uint64_t rng_next(uint64_t *s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* Plane through three points, normal up. -1 if they are collinear or the plane is too steep. */
static int plane_from_points(const wfs_pt_t *a, const wfs_pt_t *b, const wfs_pt_t *c,
                             double cos_max, wfs_plane_t *pl) {
    double u[3] = { b->x - a->x, b->y - a->y, b->z - a->z };
    double v[3] = { c->x - a->x, c->y - a->y, c->z - a->z };
    double n[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                    u[0] * v[1] - u[1] * v[0] };
    double len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(len > 1e-12)) {
        return -1;
    }
    double sign = n[2] < 0.0 ? -1.0 : 1.0;
    for (int i = 0; i < 3; i++) {
        pl->n[i] = sign * n[i] / len;
    }
    if (pl->n[2] < cos_max) {
        return -1;
    }
    pl->d = pl->n[0] * a->x + pl->n[1] * a->y + pl->n[2] * a->z;
    pl->inliers = 0;
    return 0;
}

static size_t count_inliers(const wfs_pt_t *pts, size_t n, const wfs_plane_t *pl) {
    size_t cnt = 0;
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) <= WFS_PLANE_TOL_M) {
            cnt++;
        }
    }
    return cnt;
}

static int ransac_best(const wfs_pt_t *pts, size_t n, uint64_t *rng, wfs_plane_t *best) {
    const double cos_max = cos(WFS_PLANE_NORMAL_DEG * WFS_GEOM_PI / 180.0);
    size_t best_cnt = 0;
    for (int it = 0; it < WFS_PLANE_ITERS; it++) {
        size_t i = rng_next(rng) % n, j, k;
        do { j = rng_next(rng) % n; } while (j == i);
        do { k = rng_next(rng) % n; } while (k == i || k == j);
        wfs_plane_t c;
        if (plane_from_points(&pts[i], &pts[j], &pts[k], cos_max, &c) != 0) {
            continue;
        }
        size_t cnt = count_inliers(pts, n, &c);
        if (cnt > best_cnt) {
            best_cnt = cnt;
            *best = c;
        }
    }
    return best_cnt > 0 ? 0 : -1;
}

/* Least-squares refit of z = a x + b y + c on the current inliers, closed form on centred
 * sums. Vertical distance stands in for perpendicular distance: the normal is within 10
 * degrees of up, so the two differ by under 2 percent. */
static int refit_plane(const wfs_pt_t *pts, size_t n, wfs_plane_t *pl) {
    const double r[3] = { pl->d * pl->n[0], pl->d * pl->n[1], pl->d * pl->n[2] };
    double m = 0, sx = 0, sy = 0, sz = 0, sxx = 0, sxy = 0, syy = 0, sxz = 0, syz = 0;
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) > WFS_PLANE_TOL_M) {
            continue;
        }
        double x = pts[i].x - r[0], y = pts[i].y - r[1], z = pts[i].z - r[2];
        m += 1; sx += x; sy += y; sz += z;
        sxx += x * x; sxy += x * y; syy += y * y; sxz += x * z; syz += y * z;
    }
    if (m < 3) {
        return -1;
    }
    double cxx = sxx - sx * sx / m, cxy = sxy - sx * sy / m, cyy = syy - sy * sy / m;
    double cxz = sxz - sx * sz / m, cyz = syz - sy * sz / m;
    double det = cxx * cyy - cxy * cxy;
    if (!(fabs(det) > 1e-18)) {
        return -1;
    }
    double a = (cxz * cyy - cyz * cxy) / det, b = (cyz * cxx - cxz * cxy) / det;
    double c = sz / m - a * sx / m - b * sy / m;
    double s = sqrt(1.0 + a * a + b * b);
    double nn[3] = { -a / s, -b / s, 1.0 / s };
    pl->d = c / s + nn[0] * r[0] + nn[1] * r[1] + nn[2] * r[2];
    for (int i = 0; i < 3; i++) {
        pl->n[i] = nn[i];
    }
    return 0;
}

/* Inlier count and the larger horizontal span of the inliers. */
static size_t inlier_extent(const wfs_pt_t *pts, size_t n, const wfs_plane_t *pl, double *span) {
    size_t cnt = 0;
    double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 };
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) > WFS_PLANE_TOL_M) {
            continue;
        }
        cnt++;
        lo[0] = pts[i].x < lo[0] ? pts[i].x : lo[0];
        hi[0] = pts[i].x > hi[0] ? pts[i].x : hi[0];
        lo[1] = pts[i].y < lo[1] ? pts[i].y : lo[1];
        hi[1] = pts[i].y > hi[1] ? pts[i].y : hi[1];
    }
    double sx = hi[0] - lo[0], sy = hi[1] - lo[1];
    *span = cnt ? (sx > sy ? sx : sy) : 0.0;
    return cnt;
}

static size_t remove_inliers(wfs_pt_t *pts, size_t n, const wfs_plane_t *pl) {
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) > WFS_PLANE_TOL_M) {
            pts[kept++] = pts[i];
        }
    }
    return kept;
}

int plane_find_supports(wfs_pt_t *pts, size_t *n, uint64_t seed,
                        wfs_plane_t *planes, int max_planes) {
    if (pts == NULL || n == NULL || planes == NULL || max_planes <= 0) {
        return 0;
    }
    if (max_planes > WFS_PLANE_MAX) {
        max_planes = WFS_PLANE_MAX;
    }
    const double cos_max = cos(WFS_PLANE_NORMAL_DEG * WFS_GEOM_PI / 180.0);
    uint64_t rng = seed;
    int found = 0;
    while (found < max_planes && *n >= WFS_PLANE_MIN_PTS) {
        wfs_plane_t pl;
        if (ransac_best(pts, *n, &rng, &pl) != 0) {
            break;
        }
        for (int pass = 0; pass < WFS_PLANE_REFINE_PASSES; pass++) {
            if (refit_plane(pts, *n, &pl) != 0) {
                break;
            }
        }
        double span;
        pl.inliers = (uint32_t)inlier_extent(pts, *n, &pl, &span);
        /* The best plane left is not a support: nothing better exists, so stop. */
        if (pl.inliers < WFS_PLANE_MIN_PTS || pl.n[2] < cos_max || !(span > WFS_OBJ_MAX_M)) {
            break;
        }
        planes[found++] = pl;
        *n = remove_inliers(pts, *n, &pl);
    }
    return found;
}
