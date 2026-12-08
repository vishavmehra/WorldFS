/* qnx/eyes/color.h -- colour naming and the mean colour of one object (pure, no state).
 *
 * The 11 words are fixed by decision D-72 and are user-facing (.color, by-color/<color>) and
 * the coprocessor stub key: black white grey red orange yellow green blue purple pink brown.
 * Every threshold is an HSV cut in config.h section 4. Hue is in degrees, saturation and
 * value in 0..1. Known limits of eleven words: light, low-saturation orange (tan, peach) reads
 * as orange, and dark red (maroon) reads as brown. */
#ifndef WFS_COLOR_H
#define WFS_COLOR_H

#include "config.h"
#include "geom.h"

/* The HSV cuts (WFS_COLOR_*) are in config.h section 4. */

/* One of the 11 words, always (a static string literal). */
const char *color_name_rgb(const uint8_t rgb[3]);

/* Mean colour of one object. pts are the object's cluster points (bench frame, as
 * cluster_find_objects returns them, back-projected from this very frame); each is projected to
 * its pixel with k and cam_to_bench. The colour image is registered to the depth image: same
 * w x h, same intrinsics. rgb is RGB24, stride bytes per row (>= 3 * w); depth_mm is w * h
 * packed. A pixel on a depth edge (no reading, or a neighbour of the 8 more than
 * WFS_COLOR_EDGE_DEPTH_M away in depth) or on the image border mixes with the background and is
 * skipped. Returns the number of pixels averaged and writes the rounded mean to out_rgb; with
 * 0 pixels (or a bad argument) it returns 0 and writes {0,0,0}. */
int color_mean_rgb(const uint8_t *rgb, int w, int h, int stride, const uint16_t *depth_mm,
                   const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                   const wfs_pt_t *pts, size_t npts, uint8_t out_rgb[3]);

#endif /* WFS_COLOR_H */
