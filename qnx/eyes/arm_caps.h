/* qnx/eyes/arm_caps.h -- the arm as capsules for armmask (pure). The layout of eyes_segment_t is
 * the same as lane L3's wfs_capsule_t (a, b, r, all double), checked by a static assert in
 * main.c where both headers are visible.
 *
 * Each capsule joins two neighbouring frames of kin_compute_frames(). The model has no link radii,
 * so one radius is used for the whole arm: a PLACEHOLDER, set generously because a point left on
 * the arm becomes a phantom object while a point removed from the table only shrinks an object.
 */
#ifndef WFS_EYES_ARM_CAPS_H
#define WFS_EYES_ARM_CAPS_H

#include <stddef.h>

#include "config.h"

#define WFS_EYES_ARM_RADIUS_M  0.07        /* CONFIG-REQUEST: no link radii in the arm model */
#define WFS_EYES_ARM_MAX_SEGS  (WFS_ARM_NJOINTS + 1)

typedef struct { double a[3]; double b[3]; double r; } eyes_segment_t;

/* Fills out[] (room for WFS_EYES_ARM_MAX_SEGS) from the joint angles; returns the count.
 * Zero-length links (two frames at one point) are skipped. */
size_t eyes_arm_segments(const double q[WFS_ARM_NJOINTS], eyes_segment_t *out);

#endif /* WFS_EYES_ARM_CAPS_H */
