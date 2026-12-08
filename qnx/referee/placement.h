/* qnx/referee/placement.h -- occupancy grid and footprint search (pure; technical-doc 5.8).
 *
 * The search runs in the place frame: origin at the centre of the surface, X and Y along the
 * surface's own axes. Footprints are axis-aligned rectangles (the bounding box of the object
 * at its yaw), so the grid answer is conservative: it never reports a free spot that is not.
 *
 * Search order, fixed so the same scene always gives the same pose (constraints 3.2):
 *   1. Orientations k = 0 .. WFS_PLACE_ORIENTS-1 at yaw k*pi/WFS_PLACE_ORIENTS (0, 45, 90, 135
 *      degrees for 4). A round footprint needs only k = 0.
 *   2. Candidate centres lie on a lattice of WFS_GRID_M anchored at the surface centre, so the
 *      centre itself is a candidate.
 *   3. The winner is the free candidate with the smallest distance to the surface centre. A
 *      tie goes to the lowest k, then the lowest y, then the lowest x.
 * A candidate is free when its footprint lies inside the region (edge margin kept) and
 * overlaps no neighbour inflated by the clearance.
 */
#ifndef WFS_PLACEMENT_H
#define WFS_PLACEMENT_H

#include <stdint.h>

#include "shm.h"

/* Grid size limit. A larger region is searched with a coarser cell (still conservative). */
#define WFS_PLACEMENT_MAX_NX 256
#define WFS_PLACEMENT_MAX_NY 192

/* Caller-provided work space, about 250 kB: declare it static in the process. */
typedef struct {
    uint32_t sat[(WFS_PLACEMENT_MAX_NY + 1) * (WFS_PLACEMENT_MAX_NX + 1)];
    uint8_t  occ[WFS_PLACEMENT_MAX_NX * WFS_PLACEMENT_MAX_NY];
} placement_grid_t;

typedef struct { double cx, cy, hx, hy; } placement_rect_t;   /* centre, half extents */

typedef struct {
    double hx, hy;       /* half extents at yaw 0                               */
    double height;       /* metres                                              */
    int    round;        /* cylinder or sphere: orientation does not matter     */
} placement_foot_t;

typedef struct {
    double extent[2];       /* usable region: width along X, depth along Y         */
    double edge_margin_m;   /* footprint edge stays this far inside the region     */
    double clearance_m;     /* gap kept to every neighbour                         */
} placement_region_t;

typedef struct {
    double cx, cy;          /* footprint centre in the place frame */
    double yaw_rad;         /* rotation about the surface normal   */
    int    orient;          /* k of the orientation list           */
} placement_pose_t;

/* ---- Footprints ------------------------------------------------------------------------ */

void   placement_foot_of(const wfs_object_t *o, placement_foot_t *f);
double placement_foot_area_m2(const placement_foot_t *f);
/* Half extents of the bounding box when the footprint is turned by yaw. */
void   placement_foot_box(const placement_foot_t *f, double yaw_rad, double *ex, double *ey);

/* ---- Frames ---------------------------------------------------------------------------- */

double placement_yaw_of(const double q[4]);                      /* about +Z, upright poses */
void   placement_to_local(const wfs_pose_t *surface, const double world_p[3],
                          double *x, double *y);
/* World pose of an object whose centre is z_above the surface, at (x, y) with yaw. */
void   placement_to_world(const wfs_pose_t *surface, double x, double y, double z_above,
                          double yaw_rad, wfs_pose_t *out);
/* Bounding rectangle of an object, in the surface frame (an obstacle for the search). */
void   placement_rect_of(const wfs_object_t *o, const wfs_pose_t *surface, placement_rect_t *r);

/* ---- Search ---------------------------------------------------------------------------- */

/* Returns 0 and fills *out, or -1 when no free spot exists, or -2 on a NULL argument. */
int placement_find(placement_grid_t *g, const placement_region_t *reg,
                   const placement_rect_t *obstacles, uint32_t n_obstacles,
                   const placement_foot_t *foot, placement_pose_t *out);

#endif /* WFS_PLACEMENT_H */
