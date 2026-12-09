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
#include <string.h>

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

/* A rectangle on the bench, by centre and half extents: a place's footprint. */
typedef struct { double cx, cy, hx, hy; } rect_t;

/* Inside r grown by margin (shrunk when it is negative). */
static int in_rect(const rect_t *r, double margin, const wfs_pt_t *p) {
    return fabs(p->x - r->cx) <= r->hx + margin && fabs(p->y - r->cy) <= r->hy + margin;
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
    pl->bounded = 0;
    pl->lo[0] = pl->lo[1] = pl->hi[0] = pl->hi[1] = 0.0;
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
        memset(&c, 0, sizeof c);                      /* every byte defined (SEC-61) */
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

/* Least-squares refit of z = a x + b y + c on the current inliers among every step-th point
 * (those inside `only`, when it is given), closed form on centred sums. Vertical distance stands
 * in for perpendicular distance: the normal is within 10 degrees of up, so the two differ by
 * under 2 percent. */
static int refit_plane(const wfs_pt_t *pts, size_t n, size_t step, wfs_plane_t *pl,
                       const rect_t *only) {
    const double r[3] = { pl->d * pl->n[0], pl->d * pl->n[1], pl->d * pl->n[2] };
    double m = 0, sx = 0, sy = 0, sz = 0, sxx = 0, sxy = 0, syy = 0, sxz = 0, syz = 0;
    for (size_t i = 0; i < n; i += step) {
        if ((only != NULL && !in_rect(only, 0.0, &pts[i])) ||
            fabs(plane_get_height(pl, &pts[i])) > WFS_PLANE_TOL_M) {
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
        /* Range-check in double, then cast: a double outside int's range is undefined when cast,
         * and on x86-64 it comes out as INT_MIN, which an upper-bound test lets through (SEC-57).
         * NaN fails both comparisons. Beyond 3.2 m is ignored. */
        const double gx = floor(((double)pts[i].x - x0) / WFS_PLANE_CELL_M);
        const double gy = floor(((double)pts[i].y - y0) / WFS_PLANE_CELL_M);
        if (gx >= 0.0 && gx < (double)GRID_N && gy >= 0.0 && gy < (double)GRID_N) {
            occ[(int)gy][(int)gx] = 1;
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
        memset(&pl, 0, sizeof pl);            /* same input, same bytes in planes[] (SEC-61) */
        if (ransac_best(pts, *n, &rng, &pl) != 0) {
            break;
        }
        for (int pass = 0; pass < WFS_PLANE_REFINE_PASSES; pass++) {
            if (refit_plane(pts, *n, 1, &pl, NULL) != 0) {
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

/* ---- Known supports: the place table says where the surfaces are ------------------------------
 *
 * A shelf board 12 cm wide or a tote floor 20 x 30 cm is a surface the camera sees plainly, but
 * it is narrower than the window plane_find_supports needs to tell a support from an object's
 * top. The site's places are fixed, like fixtures in a warehouse, so the table (shm.h, the one
 * the tree serves) is trusted for where to look and the camera for what is there: a plane is
 * fitted only to the points inside the footprint and near the tabled height, and checked.
 * A place is taken to be solid from the ground up to its surface, so nothing stands under it. */

#define KNOWN_BIN_M   0.001           /* height histogram bin: finds the level of the surface */
#define KNOWN_BINS    64              /* room for a window of KNOWN_BINS * KNOWN_BIN_M */
#define KNOWN_GRID    128             /* cells of the area count per side: 1.28 m at 1 cm */
/* How far the far edges of a known footprint may stand off the level plane through its middle for
 * the fitted plane to be taken as level. CONFIG-REQUEST: WFS_KNOWN_LEVEL_M, half of
 * WFS_PLANE_TOL_M. PLACEHOLDER. */
#ifndef WFS_KNOWN_LEVEL_M
#define WFS_KNOWN_LEVEL_M (0.5 * WFS_PLANE_TOL_M)
#endif

typedef struct {
    rect_t      face;      /* what things stand on: a surface's top, a container's opening */
    rect_t      core;      /* the face less the edge margin: where the plane is measured */
    rect_t      outer;     /* the fixture's outline: the face, or the walls round a container */
    double      z0;        /* height of the face by the table */
    double      rim;       /* top of a container's walls; z0 for a surface */
    int         ring;      /* a container: walls round the face */
    int         found;     /* pl is a measured plane */
    wfs_plane_t pl;
} fixture_t;

/* 0 and f filled in, or -1: a zone, a place with no extent, numbers that are not numbers. */
static int make_fixture(const wfs_place_t *p, fixture_t *f) {
    const double *c = p->pose.p, *o = p->opening;
    const double ex = p->extent[0], ey = p->extent[1];
    if (p->is_zone || !(ex > 0.0 && ey > 0.0 && ex < 10.0 && ey < 10.0) ||
        !isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2])) {
        return -1;
    }
    memset(f, 0, sizeof *f);
    f->outer = (rect_t){ c[0], c[1], 0.5 * ex, 0.5 * ey };
    f->face = f->outer;
    f->z0 = f->rim = c[2];
    if (p->is_container && o[0] > 0.0 && o[1] > 0.0 && o[2] > 0.0 &&
        o[0] < 10.0 && o[1] < 10.0 && o[2] < 10.0) {
        f->ring = 1;
        f->face.hx = 0.5 * o[0];
        f->face.hy = 0.5 * o[1];
        f->outer.hx = fmax(f->outer.hx, f->face.hx);
        f->outer.hy = fmax(f->outer.hy, f->face.hy);
        f->z0 = c[2] - o[2];                      /* the pose is the rim; the floor is below */
    }
    f->core = f->face;
    f->core.hx -= WFS_KNOWN_EDGE_M;
    f->core.hy -= WFS_KNOWN_EDGE_M;
    return 0;
}

/* A stride through the points that samples about WFS_KNOWN_SAMPLE_PTS of them, evenly: it shares
 * no factor with the image width, or every row would give the same columns. */
static size_t sample_step(size_t n) {
    size_t s = n / WFS_KNOWN_SAMPLE_PTS + 1;
    for (;;) {
        size_t a = s, b = WFS_CAM_W;
        while (b != 0) {
            const size_t t = a % b;
            a = b;
            b = t;
        }
        if (a == 1) {
            return s;
        }
        s++;
    }
}

/* Fits the surface of f to every step-th point, and keeps it in f when it passes the checks. */
static void measure_fixture(const wfs_pt_t *pts, size_t n, size_t step, fixture_t *f) {
    const rect_t *core = &f->core;
    if (!(core->hx > 0.0 && core->hy > 0.0)) {
        return;
    }
    uint32_t hist[KNOWN_BINS] = { 0 };
    int nb = (int)(2.0 * WFS_KNOWN_Z_WIN_M / KNOWN_BIN_M) + 1;
    nb = nb > KNOWN_BINS ? KNOWN_BINS : nb;
    const double z_lo = f->z0 - WFS_KNOWN_Z_WIN_M;
    for (size_t i = 0; i < n; i += step) {            /* the fullest height in the window */
        const double b = ((double)pts[i].z - z_lo) * (1.0 / KNOWN_BIN_M);
        if (b >= 0.0 && b < (double)nb && in_rect(core, 0.0, &pts[i])) {
            hist[(int)b]++;
        }
    }
    int best = 0;
    for (int b = 1; b < nb; b++) {
        best = hist[b] > hist[best] ? b : best;
    }
    if (hist[best] == 0) {
        return;
    }
    wfs_plane_t pl = { { 0.0, 0.0, 1.0 }, z_lo + ((double)best + 0.5) * KNOWN_BIN_M, 0, 1,
                       { f->face.cx - f->face.hx, f->face.cy - f->face.hy },
                       { f->face.cx + f->face.hx, f->face.cy + f->face.hy } };
    for (int pass = 0; pass < WFS_PLANE_REFINE_PASSES; pass++) {
        if (refit_plane(pts, n, step, &pl, core) != 0) {
            return;
        }
    }
    uint8_t occ[KNOWN_GRID][KNOWN_GRID] = { { 0 } };  /* 16 KB of stack */
    const double x0 = core->cx - core->hx, y0 = core->cy - core->hy;
    size_t cnt = 0;
    int cells = 0;
    double ss = 0.0;
    for (size_t i = 0; i < n; i += step) {
        const double h = plane_get_height(&pl, &pts[i]);
        if (!in_rect(core, 0.0, &pts[i]) || fabs(h) > WFS_PLANE_TOL_M) {
            continue;
        }
        cnt++;
        ss += h * h;
        const double gx = floor(((double)pts[i].x - x0) / WFS_KNOWN_CELL_M);   /* double first */
        const double gy = floor(((double)pts[i].y - y0) / WFS_KNOWN_CELL_M);   /* (SEC-57)    */
        if (gx >= 0.0 && gy >= 0.0 && gx < (double)KNOWN_GRID && gy < (double)KNOWN_GRID &&
            !occ[(int)gy][(int)gx]) {
            occ[(int)gy][(int)gx] = 1;
            cells++;
        }
    }
    const double zc = (pl.d - pl.n[0] * core->cx - pl.n[1] * core->cy) / pl.n[2];
    if (cnt == 0 || (double)cells * WFS_KNOWN_CELL_M * WFS_KNOWN_CELL_M < WFS_KNOWN_MIN_AREA_M2 ||
        sqrt(ss / (double)cnt) > WFS_KNOWN_RMS_M ||
        pl.n[2] < cos(WFS_PLANE_NORMAL_DEG * WFS_GEOM_PI / 180.0) ||
        fabs(zc - f->z0) > WFS_KNOWN_Z_WIN_M) {
        return;
    }
    /* A tilt the footprint cannot show is noise, and d = n . p carries it to the origin: a 12 cm
     * shelf 0.7 m out, tilted 0.002 by the noise, moves d by 1.5 mm with the surface right where
     * it is. When the far edges of the footprint stand within WFS_KNOWN_LEVEL_M of a level plane
     * the surface is level, at the height it has in the middle. */
    if ((fabs(pl.n[0]) * core->hx + fabs(pl.n[1]) * core->hy) / pl.n[2] <= WFS_KNOWN_LEVEL_M) {
        pl.d = zc;
        pl.n[0] = pl.n[1] = 0.0;
        pl.n[2] = 1.0;
    }
    pl.inliers = (uint32_t)(cnt * step);               /* of all the points, estimated */
    f->pl = pl;
    f->found = 1;
}

/* True when p belongs to the fixture. A container's walls with their faces and rim always do. A
 * surface that was measured is solid: it takes the points on it and under it, the sides it
 * stands on the edge of included, by the measured plane, so a slightly tilted camera still
 * removes all of it. One that was not seen at the tabled height may be hidden, or the table may
 * be wrong, so it takes only the points at that height and, for a surface, its sides. */
static int fixture_claims(const fixture_t *f, const wfs_pt_t *p) {
    if (!in_rect(&f->outer, WFS_KNOWN_EDGE_M, p)) {
        return 0;
    }
    if (f->ring && !in_rect(&f->face, -WFS_KNOWN_EDGE_M, p)) {
        return (double)p->z <= f->rim + WFS_PLANE_TOL_M;
    }
    const double h = f->found ? plane_get_height(&f->pl, p) : (double)p->z - f->z0;
    if (f->found) {
        return h <= WFS_PLANE_TOL_M;
    }
    return fabs(h) <= WFS_PLANE_TOL_M ||
           (!f->ring && h <= WFS_PLANE_TOL_M && !in_rect(&f->outer, -WFS_KNOWN_EDGE_M, p));
}

static int known_supports(wfs_pt_t *pts, size_t *n, const wfs_place_t *places, uint32_t n_places,
                          wfs_plane_t *planes, int max_planes) {
    fixture_t fx[WFS_MAX_PLACES];
    const size_t step = sample_step(*n);
    int nf = 0;
    for (uint32_t k = 0; k < n_places && nf < WFS_MAX_PLACES; k++) {
        if (make_fixture(&places[k], &fx[nf]) == 0) {
            measure_fixture(pts, *n, step, &fx[nf]);   /* all before any removal: no order effect */
            nf++;
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < *n; i++) {
        int claimed = 0;
        for (int k = 0; k < nf && !claimed; k++) {
            claimed = fixture_claims(&fx[k], &pts[i]);
        }
        if (!claimed) {
            pts[kept++] = pts[i];
        }
    }
    *n = kept;
    int found = 0;
    for (int k = 0; k < nf && found < max_planes; k++) {
        if (fx[k].found) {
            planes[found++] = fx[k].pl;
        }
    }
    return found;
}

int plane_find_supports_known(wfs_pt_t *pts, size_t *n, const wfs_place_t *places,
                              uint32_t n_places, uint64_t seed, wfs_plane_t *planes,
                              int max_planes) {
    if (pts == NULL || n == NULL || planes == NULL || max_planes <= 0) {
        return 0;
    }
    int found = 0;
    if (places != NULL && n_places > 0) {
        found = known_supports(pts, n, places, n_places, planes, max_planes);
    }
    return found + plane_find_supports(pts, n, seed, &planes[found], max_planes - found);
}

/* The plane a cluster stands on: of the planes whose height is under its lowest point (within
 * two WFS_PLANE_TOL_M) the closest, a known place's plane only when the cluster's centre is over
 * its footprint: planes 1 cm apart, a tote floor over the bench, must not be mixed up. */
int plane_pick_support(const wfs_pt_t *pts, uint32_t n, const wfs_plane_t *planes, int np) {
    double cx = 0.0, cy = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        cx += pts[i].x;
        cy += pts[i].y;
    }
    cx /= n > 0 ? (double)n : 1.0;
    cy /= n > 0 ? (double)n : 1.0;
    int best = -1;
    double best_min = 1e30;
    for (int k = 0; k < np; k++) {
        const wfs_plane_t *pl = &planes[k];
        if (pl->bounded && (cx < pl->lo[0] || cx > pl->hi[0] || cy < pl->lo[1] || cy > pl->hi[1])) {
            continue;
        }
        double lo = 1e30;
        for (uint32_t i = 0; i < n; i++) {
            double h = plane_get_height(pl, &pts[i]);
            lo = h < lo ? h : lo;
        }
        if (lo >= -2.0 * WFS_PLANE_TOL_M && lo < best_min) {
            best_min = lo;
            best = k;
        }
    }
    return best;
}
