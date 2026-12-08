/* qnx/eyes/color.h -- colour naming and the mean colour of one object (pure, no state).
 *
 * The 11 words are fixed by decision D-72 and are user-facing (.color, by-color/<color>) and
 * the coprocessor stub key: black white grey red orange yellow green blue purple pink brown.
 * Every threshold below is an HSV cut and a CONFIG-REQUEST. Hue is in degrees, saturation and
 * value in 0..1. Known limits of eleven words: light, low-saturation orange (tan, peach) reads
 * as orange, and dark red (maroon) reads as brown. */
#ifndef WFS_COLOR_H
#define WFS_COLOR_H

#include "geom.h"

#define WFS_COLOR_BLACK_V      0.18   /* CONFIG-REQUEST: value below this is black              */
#define WFS_COLOR_GREY_S       0.18   /* CONFIG-REQUEST: saturation below this is achromatic    */
#define WFS_COLOR_WHITE_V      0.85   /* CONFIG-REQUEST: achromatic and at least this is white  */
#define WFS_COLOR_PINK_V       0.70   /* CONFIG-REQUEST: pink needs at least this value         */
#define WFS_COLOR_PINK_S       0.60   /* CONFIG-REQUEST: pale red or purple has less than this  */
#define WFS_COLOR_BROWN_V      0.62   /* CONFIG-REQUEST: dark red/orange below this is brown    */
#define WFS_COLOR_HUE_ORANGE_DEG  15.0   /* CONFIG-REQUEST: red ends, orange begins            */
#define WFS_COLOR_HUE_YELLOW_DEG  45.0   /* CONFIG-REQUEST                                     */
#define WFS_COLOR_HUE_GREEN_DEG   70.0   /* CONFIG-REQUEST                                     */
#define WFS_COLOR_HUE_BLUE_DEG   165.0   /* CONFIG-REQUEST: cyan counts as blue                */
#define WFS_COLOR_HUE_PURPLE_DEG 255.0   /* CONFIG-REQUEST                                     */
#define WFS_COLOR_HUE_ROSE_DEG   315.0   /* CONFIG-REQUEST: bright rose and magenta-red: pink  */
#define WFS_COLOR_HUE_RED_DEG    345.0   /* CONFIG-REQUEST: red begins (wraps through 0)       */
#define WFS_COLOR_EDGE_DEPTH_M   0.015   /* CONFIG-REQUEST: neighbour depth jump = depth edge  */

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
