/* qnx/referee/placement.c -- see placement.h. Pure: no OS call, no allocation. */
#include "placement.h"

#include <math.h>
#include <string.h>

#include "config.h"
#include "math3d.h"

#define PL_PI   3.14159265358979323846
#define PL_EPS  1e-9       /* in cell units: float noise must not grow a rectangle by a cell */

void placement_foot_of(const wfs_object_t *o, placement_foot_t *f) {
    switch (o->shape) {
    case SHAPE_BOX:
        f->hx = 0.5 * o->size[0];
        f->hy = 0.5 * o->size[1];
        f->height = o->size[2];
        f->round = 0;
        break;
    case SHAPE_CYLINDER:
        f->hx = f->hy = o->size[0];
        f->height = o->size[2];
        f->round = 1;
        break;
    default:     /* sphere: radius in size[0] */
        f->hx = f->hy = o->size[0];
        f->height = 2.0 * o->size[0];
        f->round = 1;
        break;
    }
}

double placement_foot_area_m2(const placement_foot_t *f) {
    return f->round ? PL_PI * f->hx * f->hx : 4.0 * f->hx * f->hy;
}

void placement_foot_box(const placement_foot_t *f, double yaw_rad, double *ex, double *ey) {
    if (f->round) {
        *ex = f->hx;
        *ey = f->hy;
        return;
    }
    double c = fabs(cos(yaw_rad)), s = fabs(sin(yaw_rad));
    *ex = c * f->hx + s * f->hy;
    *ey = s * f->hx + c * f->hy;
}

double placement_yaw_of(const double q[4]) {
    return atan2(2.0 * (q[0] * q[3] + q[1] * q[2]), 1.0 - 2.0 * (q[2] * q[2] + q[3] * q[3]));
}

void placement_to_local(const wfs_pose_t *surface, const double world_p[3], double *x, double *y) {
    double d[3], qc[4], l[3];
    math3d_sub_v3(world_p, surface->p, d);
    math3d_conj_quat(surface->q, qc);
    math3d_rotate_v3(qc, d, l);
    *x = l[0];
    *y = l[1];
}

void placement_to_world(const wfs_pose_t *surface, double x, double y, double z_above,
                        double yaw_rad, wfs_pose_t *out) {
    double l[3] = {x, y, z_above}, w[3], qz[4], axis[3] = {0.0, 0.0, 1.0};
    math3d_rotate_v3(surface->q, l, w);
    math3d_add_v3(surface->p, w, out->p);
    math3d_make_quat(axis, yaw_rad, qz);
    math3d_mul_quat(surface->q, qz, out->q);
}

void placement_rect_of(const wfs_object_t *o, const wfs_pose_t *surface, placement_rect_t *r) {
    placement_foot_t f;
    placement_foot_of(o, &f);
    placement_to_local(surface, o->pose.p, &r->cx, &r->cy);
    placement_foot_box(&f, placement_yaw_of(o->pose.q) - placement_yaw_of(surface->q),
                       &r->hx, &r->hy);
}

/* A length that can be read: a real number, not below zero. */
static int plain(double x) {
    return isfinite(x) && x >= 0.0;
}

/* Cell range a rectangle [lo, hi] (surface frame, relative to the region's low corner)
 * covers, rounded outward. Returns 0 if it misses the grid entirely. The bounds are clamped as
 * doubles first: a far or huge rectangle must not be cast to an int out of range. lo and hi are
 * finite here; a NaN would read as a miss, so callers rule it out first. */
static int cell_span(double lo, double hi, double cell, int n, int *c0, int *c1) {
    double a = floor(lo / cell + PL_EPS);
    double b = ceil(hi / cell - PL_EPS) - 1.0;
    if (!(a <= n - 1) || !(b >= 0.0)) {
        return 0;
    }
    *c0 = a < 0.0 ? 0 : (int)a;
    *c1 = b > n - 1 ? n - 1 : (int)b;
    return *c1 >= *c0;
}

static void mark_obstacle(placement_grid_t *g, int nx, int ny, double cell, double w, double d,
                          const placement_rect_t *o, double clear) {
    int x0, x1, y0, y1;
    if (!(isfinite(o->cx) && isfinite(o->cy) && plain(o->hx) && plain(o->hy))) {
        memset(g->occ, 1, (size_t)(nx * ny));      /* it may be anywhere: the whole region */
        return;
    }
    if (!cell_span(o->cx - o->hx - clear + 0.5 * w, o->cx + o->hx + clear + 0.5 * w, cell, nx,
                   &x0, &x1) ||
        !cell_span(o->cy - o->hy - clear + 0.5 * d, o->cy + o->hy + clear + 0.5 * d, cell, ny,
                   &y0, &y1)) {
        return;
    }
    for (int y = y0; y <= y1; y++) {
        memset(&g->occ[y * nx + x0], 1, (size_t)(x1 - x0 + 1));
    }
}

static void build_sat(placement_grid_t *g, int nx, int ny) {
    int s = nx + 1;
    memset(g->sat, 0, (size_t)(s * (ny + 1)) * sizeof g->sat[0]);
    for (int y = 0; y < ny; y++) {
        uint32_t row = 0;
        for (int x = 0; x < nx; x++) {
            row += g->occ[y * nx + x];
            g->sat[(y + 1) * s + (x + 1)] = g->sat[y * s + (x + 1)] + row;
        }
    }
}

static int rect_free(const placement_grid_t *g, int nx, int x0, int x1, int y0, int y1) {
    int s = nx + 1;
    uint32_t n = g->sat[(y1 + 1) * s + (x1 + 1)] - g->sat[y0 * s + (x1 + 1)] -
                 g->sat[(y1 + 1) * s + x0] + g->sat[y0 * s + x0];
    return n == 0;
}

int placement_find(placement_grid_t *g, const placement_region_t *reg,
                   const placement_rect_t *obstacles, uint32_t n_obstacles,
                   const placement_foot_t *foot, placement_pose_t *out) {
    if (g == NULL || reg == NULL || foot == NULL || out == NULL ||
        (obstacles == NULL && n_obstacles > 0)) {
        return -2;
    }
    double w = reg->extent[0], d = reg->extent[1];
    /* A number that cannot be read leaves no room: NaN fails every comparison below, and an
     * infinite or negative one would be cast to an int out of range. */
    if (!(isfinite(w) && isfinite(d) && w > 0.0 && d > 0.0 && plain(reg->edge_margin_m) &&
          plain(reg->clearance_m) && plain(foot->hx) && plain(foot->hy))) {
        return -1;
    }
    double cell = WFS_GRID_M;
    cell = fmax(cell, fmax(w / WFS_PLACEMENT_MAX_NX, d / WFS_PLACEMENT_MAX_NY));
    int nx = (int)ceil(w / cell - PL_EPS), ny = (int)ceil(d / cell - PL_EPS);
    nx = nx < 1 ? 1 : (nx > WFS_PLACEMENT_MAX_NX ? WFS_PLACEMENT_MAX_NX : nx);
    ny = ny < 1 ? 1 : (ny > WFS_PLACEMENT_MAX_NY ? WFS_PLACEMENT_MAX_NY : ny);
    memset(g->occ, 0, (size_t)(nx * ny));
    for (uint32_t i = 0; i < n_obstacles; i++) {
        mark_obstacle(g, nx, ny, cell, w, d, &obstacles[i], reg->clearance_m);
    }
    build_sat(g, nx, ny);

    int n_orient = foot->round ? 1 : (WFS_PLACE_ORIENTS < 1 ? 1 : WFS_PLACE_ORIENTS);
    double best = INFINITY;
    int found = 0;
    for (int k = 0; k < n_orient; k++) {
        double yaw = k * PL_PI / WFS_PLACE_ORIENTS, ex, ey;
        placement_foot_box(foot, yaw, &ex, &ey);
        double xmax = 0.5 * w - reg->edge_margin_m - ex;
        double ymax = 0.5 * d - reg->edge_margin_m - ey;
        if (xmax < -PL_EPS * cell || ymax < -PL_EPS * cell) {
            continue;                           /* this orientation does not fit the region */
        }
        int imax = (int)floor(xmax / cell + PL_EPS), jmax = (int)floor(ymax / cell + PL_EPS);
        for (int j = -jmax; j <= jmax; j++) {
            for (int i = -imax; i <= imax; i++) {
                double x = i * cell, y = j * cell, d2 = x * x + y * y;
                int x0, x1, y0, y1;
                if (d2 >= best - 1e-12) {
                    continue;                   /* not strictly closer: the earlier one wins */
                }
                if (cell_span(x - ex + 0.5 * w, x + ex + 0.5 * w, cell, nx, &x0, &x1) &&
                    cell_span(y - ey + 0.5 * d, y + ey + 0.5 * d, cell, ny, &y0, &y1) &&
                    !rect_free(g, nx, x0, x1, y0, y1)) {
                    continue;
                }
                best = d2;
                out->cx = x;
                out->cy = y;
                out->yaw_rad = yaw;
                out->orient = k;
                found = 1;
            }
        }
    }
    return found ? 0 : -1;
}
