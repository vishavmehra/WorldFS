/* qnx/eyes/plane.c -- RANSAC support planes (pure). technical-doc 5.2.
 *
 * Why only near-horizontal planes: we want supports for objects, not object faces.
 *
 * Why an area test: the top of a 15 cm box has thousands of points and is also flat and level,
 * so a point count alone would remove the box from the cloud. Worse, three boxes of the same
 * height have tops in one plane, and together they pass any test on extent or count. A support
 * is a surface that is solid over an area wider than any object: some window of WFS_PLANE_FILL
 * of the plane's grid cells, wider than WFS_OBJ_MAX_M, is mostly covered. Object tops, alone
 * or in a row, never fill such a window; a bench or a shelf board does. */
#include "geom.h"

/* Coarse grid over the inliers. 64 cells x WFS_PLANE_CELL_M (5 cm) = 3.2 m, which covers the
 * camera footprint on the bench; inliers further out are ignored. */
#define GRID_N 64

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

/* Inliers among every step-th point. */
static size_t count_inliers(const wfs_pt_t *pts, size_t n, size_t step, const wfs_plane_t *pl) {
    size_t cnt = 0;
    for (size_t i = 0; i < n; i += step) {
        if (fabs(plane_get_height(pl, &pts[i])) <= WFS_PLANE_TOL_M) {
            cnt++;
        }
    }
    return cnt;
}

/* Like count_inliers, but gives up with 0 as soon as the plane cannot reach `need` inliers
 * even if every point left were one. Same winner as counting in full: only a count of at
 * least `need` is ever used. */
static size_t count_inliers_reaching(const wfs_pt_t *pts, size_t n, size_t step,
                                     const wfs_plane_t *pl, size_t need) {
    size_t cnt = 0, left = (n + step - 1) / step;
    for (size_t i = 0; i < n; i += step) {
        cnt += fabs(plane_get_height(pl, &pts[i])) <= WFS_PLANE_TOL_M;
        left--;
        if (cnt + left < need) {
            return 0;
        }
    }
    return cnt;
}

/* Trials still worth making once the best plane holds `w` of the scored points: enough that
 * a trio of inliers of a plane that good has been drawn with probability
 * WFS_PLANE_CONFIDENCE. Never more than WFS_PLANE_ITERS. */
static int trials_for(double w) {
    const double p3 = w * w * w;
    if (!(p3 < 1.0 - 1e-9)) {
        return 1;
    }
    if (!(p3 > 1e-9)) {
        return WFS_PLANE_ITERS;
    }
    const double need = ceil(log(1.0 - WFS_PLANE_CONFIDENCE) / log(1.0 - p3));
    return need < WFS_PLANE_ITERS ? (int)need : WFS_PLANE_ITERS;
}

/* Candidates are scored on at most about WFS_PLANE_SCORE_PTS points, so the cost of the trials
 * does not grow with the image; only the few full passes after it do. The search stops early
 * once the best plane so far makes another draw unlikely to beat it. */
static int ransac_best(const wfs_pt_t *pts, size_t n, uint64_t *rng, wfs_plane_t *best) {
    const double cos_max = cos(WFS_PLANE_NORMAL_DEG * WFS_GEOM_PI / 180.0);
    const size_t step = n / WFS_PLANE_SCORE_PTS + 1;
    const double scored = (double)((n + step - 1) / step);
    size_t best_cnt = 0;
    int trials = WFS_PLANE_ITERS;
    for (int it = 0; it < trials; it++) {
        size_t i = rng_next(rng) % n, j, k;
        do { j = rng_next(rng) % n; } while (j == i);
        do { k = rng_next(rng) % n; } while (k == i || k == j);
        wfs_plane_t c;
        if (plane_from_points(&pts[i], &pts[j], &pts[k], cos_max, &c) != 0) {
            continue;
        }
        size_t cnt = count_inliers_reaching(pts, n, step, &c, best_cnt + 1);
        if (cnt > best_cnt) {
            best_cnt = cnt;
            *best = c;
            trials = trials_for((double)cnt / scored);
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

/* True if the inliers fill some window of cells wider than any object. About 12 KB of stack. */
static int has_support_area(const wfs_pt_t *pts, size_t n, const wfs_plane_t *pl) {
    uint8_t occ[GRID_N][GRID_N] = { { 0 } };
    uint16_t sum[GRID_N + 1][GRID_N + 1];
    double x0 = 1e30, y0 = 1e30;
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) <= WFS_PLANE_TOL_M) {
            x0 = pts[i].x < x0 ? pts[i].x : x0;
            y0 = pts[i].y < y0 ? pts[i].y : y0;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (fabs(plane_get_height(pl, &pts[i])) > WFS_PLANE_TOL_M) {
            continue;
        }
        /* x - x0 and y - y0 are >= 0, so truncating is flooring */
        int cx = (int)((pts[i].x - x0) / WFS_PLANE_CELL_M);
        int cy = (int)((pts[i].y - y0) / WFS_PLANE_CELL_M);
        if (cx < GRID_N && cy < GRID_N) {               /* beyond 3.2 m is ignored */
            occ[cy][cx] = 1;
        }
    }
    for (int j = 0; j <= GRID_N; j++) {                  /* integral image of the cells */
        for (int i = 0; i <= GRID_N; i++) {
            sum[j][i] = (j == 0 || i == 0) ? 0 : (uint16_t)(occ[j - 1][i - 1] +
                        sum[j - 1][i] + sum[j][i - 1] - sum[j - 1][i - 1]);
        }
    }
    int win = (int)ceil(WFS_OBJ_MAX_M / WFS_PLANE_CELL_M) + 2;   /* an object touches fewer */
    for (int j = 0; j + win <= GRID_N; j++) {
        for (int i = 0; i + win <= GRID_N; i++) {
            int filled = sum[j + win][i + win] - sum[j][i + win] - sum[j + win][i] + sum[j][i];
            if (filled >= WFS_PLANE_FILL * win * win) {
                return 1;
            }
        }
    }
    return 0;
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
        pl.inliers = (uint32_t)count_inliers(pts, *n, 1, &pl);
        /* The best plane left is not a support: nothing better exists, so stop. */
        if (pl.inliers < WFS_PLANE_MIN_PTS || pl.n[2] < cos_max ||
            !has_support_area(pts, *n, &pl)) {
            break;
        }
        planes[found++] = pl;
        *n = remove_inliers(pts, *n, &pl);
    }
    return found;
}
