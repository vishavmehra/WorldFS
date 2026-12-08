/* qnx/eyes/frame_rgb.h -- detections from a frame with no depth (pure, no allocation, no state).
 *
 * The real camera (D-104, option A) sends a JPEG and no depth. Objects cannot be found by
 * clustering points, so the coprocessor finds them: its DETECT reply is a list of labelled boxes
 * in the image. This module turns those boxes into the detections the tracker consumes, placing
 * each on the desk plane with plane_ray.h. It is the depth-less twin of frame_find_objects();
 * the glue picks between them with frame_has_depth().
 *
 * What a box gives, and what it cannot.
 *   position  The point where the bottom-centre of the box meets the desk (z = z0). That is the
 *             contact point of the object's NEAR bottom edge, not the middle of its footprint:
 *             the true centre is farther from the camera by about half the object's depth,
 *             which one camera cannot see. centre[2] is z0, the desk height. For a box whose
 *             bottom-centre is a point on the desk the error is only the pixel grid's: 0.8 to
 *             2.9 mm worst case in the test's four desk cameras, 6.7 mm for one 0.12 m above
 *             the desk. For a whole object the contact is also shifted by the perspective of
 *             its height (up to 17 mm in the test's scenes).
 *   size      Only the width is measured: the distance on the desk between the box's two bottom
 *             corners. Treat it as an UPPER bound. The box also holds the top of the object, which
 *             a camera above the desk sees shifted sideways, and the width is read at the depth
 *             of the bottom edge. In the synthetic scenes of tests/unit/test_frame_rgb.c (objects
 *             30 to 80 mm tall) it was never narrower than the object and up to 2.7 times as
 *             wide; the worst case is a tall object seen from nearly overhead and well off the
 *             camera's axis (the test prints the figures per camera). The depth is not seen at
 *             all and is set equal to the width, an assumption (a square footprint).
 *             The HEIGHT IS UNKNOWN: size[2] is exactly FRAME_RGB_HEIGHT_UNKNOWN (0.0).
 *   label     From the box, through sanitize_label(): lower case, a-z 0-9 and single hyphens,
 *             at most WFS_CLASS_LEN - 1 characters. "../x" becomes "x" and "../.." becomes "",
 *             which the tracker reads as "no model named it". So the class is always one the
 *             name table accepts; it is still the glue's job to make the NAME with
 *             sanitize_make_name() (numbered, unique, never reserved).
 *   colour    {0, 0, 0}: this module sees no pixels. The glue may fill it from the decoded JPEG.
 *
 * INTERFACE NOTE FOR THE SCENE (not handled by this lane): neither wfs_detection_t, the tracker
 * nor wfs_object_t has a flag for "size not measured", and D-104 says `.size` must say so rather
 * than show a made-up number. size[2] == 0 is the marker this module uses; whoever prints `.size`
 * (lane L6) and builds the mass prior (volume 0 gives mass 0) must read it that way.
 *
 * Both this header and frame.h define a type called wfs_detection_t. This one is the tracker's
 * (scene/tracker.h); frame.h's is the depth path's richer record. One translation unit cannot
 * include both frame.h and this header.
 *
 * Box coordinates are those of wfs_coproc_det_t (lane L4, not on main yet): pixel EDGE
 * coordinates, 0 <= x0 < x1 <= w and 0 <= y0 < y1 <= h, the right and bottom edges exclusive.
 * A box that reaches the bottom of the image has y1 == h. Pixel centres are half a pixel in from
 * the edges, which is the convention of plane_ray.h; the conversion is done here. */
#ifndef WFS_FRAME_RGB_H
#define WFS_FRAME_RGB_H

#include <stdint.h>

#include "../scene/tracker.h"      /* wfs_detection_t, the tracker's */
#include "framerec.h"
#include "plane_ray.h"

/* size[2] of a detection whose height was not measured. */
#define FRAME_RGB_HEIGHT_UNKNOWN  0.0

#define FRAME_RGB_OK          0
#define FRAME_RGB_ERR_ARGS   (-1)   /* NULL, bad count or rectangle, or unusable intrinsics/pose */
#define FRAME_RGB_ERR_DEPTH  (-2)   /* the frame has depth: use frame_find_objects instead      */

/* One detection box, as the coprocessor's DET line gives it. PLACEHOLDER: when lane L4's
 * wfs_coproc_det_t is on main, the glue can pass its fields (label, conf, x0..y1) straight in;
 * only this struct changes, not the rules. */
typedef struct {
    char   label[WFS_LABEL_MAX + 1];   /* NUL-terminated */
    double conf;                       /* 0..1; anything else (NaN included) counts as low */
    int    x0, y0, x1, y1;             /* pixel edges, see above */
} wfs_rgb_box_t;

/* The part of the desk objects may stand on, in the bench frame, metres. A footprint position
 * on the boundary is inside. x0 <= x1 and y0 <= y1, all finite. */
typedef struct { double x0, y0, x1, y1; } wfs_desk_rect_t;

/* Where every box went. n_boxes == n_kept + the eight n_drop_* counters, always: each box is
 * counted once, under the first rule that applies, in the order the fields are listed. */
typedef struct {
    uint32_t n_boxes;            /* offered */
    uint32_t n_kept;             /* written to the output */
    uint32_t n_drop_bad_box;     /* x0 >= x1, y0 >= y1, or outside the image */
    uint32_t n_drop_low_conf;    /* conf below WFS_LABEL_CONF_MIN, or not a number */
    uint32_t n_drop_below;       /* the camera is not above the desk (plane_ray: E_BELOW) */
    uint32_t n_drop_parallel;    /* a bottom ray within WFS_PLANE_MIN_RAY_ANGLE_RAD of the desk */
    uint32_t n_drop_behind;      /* the desk lies behind a bottom ray (it points up and away) */
    uint32_t n_drop_clip_bottom; /* the box reaches the bottom of the image: no contact point */
    uint32_t n_drop_outside;     /* the footprint is outside the desk rectangle */
    uint32_t n_drop_over_max;    /* would have passed, but the caller's maximum was reached */
    uint32_t n_side_clipped;     /* of the KEPT: box touches the left or right edge, so size[0]
                                  * is a lower bound. Informational, not a drop reason. */
} frame_rgb_stats_t;

/* 1 if the record carries a depth section: the depth path (frame_find_objects) applies. 0 for a
 * JPEG-only record or NULL: use frame_rgb_detect. */
int frame_has_depth(const framerec_t *rec);

/* Boxes to detections, for a record without depth. K and the camera pose come from rec->hdr.
 * z0 is the desk height in the bench frame. Writes at most max_out detections to out, in the
 * order of the boxes (when the maximum is reached the later boxes are dropped, not the less
 * confident ones), and returns how many. stats may be NULL; otherwise it is zeroed first and
 * filled. Returns FRAME_RGB_ERR_ARGS (nothing written, stats zeroed) for: NULL rec or desk, NULL
 * boxes with n_boxes > 0, NULL out with max_out > 0, a negative n_boxes or max_out, a rectangle
 * that is inverted or not finite, a z0 that is not finite, an image size of zero or intrinsics
 * or pose in rec that plane_pixel_ray refuses; and FRAME_RGB_ERR_DEPTH for a record that has
 * depth.
 *
 * Every written detection: centre = (footprint x, footprint y, z0); shape SHAPE_BOX; size =
 * {width, width, FRAME_RGB_HEIGHT_UNKNOWN}; colour {0,0,0}; label and confidence from the box
 * (confidence clamped to 1). */
int frame_rgb_detect(const framerec_t *rec, double z0, const wfs_desk_rect_t *desk,
                     const wfs_rgb_box_t *boxes, int n_boxes, wfs_detection_t *out, int max_out,
                     frame_rgb_stats_t *stats);

#endif /* WFS_FRAME_RGB_H */
