/* qnx/referee/stability.h -- support and tipping tests (pure; technical-doc 5.9).
 *
 * Rule: project the centre of mass straight down. It must fall inside the contact footprint
 * (the object's footprint where it overlaps the support) shrunk by a margin
 *     m = max(WFS_STAB_MIN_M, WFS_STAB_HEIGHT_K * height).
 * It is conservative and explainable; a physics roll-out is a later improvement.
 * Footprints are axis-aligned rectangles (the bounding box at the object's yaw), the centre
 * of mass is the object's centre, and all lengths are metres in the support's own frame.
 */
#ifndef WFS_STABILITY_H
#define WFS_STABILITY_H

#include <stdint.h>

#include "shm.h"

/* Margin the centre of mass needs from the edge of the contact footprint. */
double stability_margin_m(double height_m);

typedef struct {
    double margin_m;      /* achieved: distance from the centre of mass to the nearest contact
                           * edge; negative when the centre of mass is off the support */
    double need_m;        /* required margin, stability_margin_m(height) */
    double overhang_m;    /* how far the footprint sticks out past the support; 0 if none */
} stability_result_t;

/* Footprint with half extents (ex, ey) centred at (cx, cy), resting on a support rectangle
 * with half extents (sx, sy) centred at the origin. Returns 1 if it rests stably. res may
 * be NULL. A support of zero size (a point) is allowed and never holds anything. */
int stability_on_surface(double ex, double ey, double cx, double cy, double sx, double sy,
                         double height_m, stability_result_t *res);

/* Can anything be stacked on this support? Its top must be flat (a box or the end of a
 * cylinder, never a sphere), the support must not be fragile, and its top area must be at
 * least WFS_STACK_AREA_FRAC times the footprint area of what goes on it. shape is
 * wfs_shape_e from shm.h. Returns 1 if stacking is allowed. */
int stability_stack_ok(uint32_t support_shape, int support_fragile, double support_top_m2,
                       double footprint_m2);

/* Area of the flat top of an object that something may be stacked on: its footprint for a box or
 * the end of a cylinder, 0 for any other shape. */
double stability_top_area_m2(const wfs_object_t *support);

#endif /* WFS_STABILITY_H */
