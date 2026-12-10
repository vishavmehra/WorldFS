/* qnx/eyes/person.h -- a hand or a body in the camera's view, from depth geometry (feature P1-19).
 *
 * Replaces the blob heuristic of A13 ("an unnamed blob of WFS_SAFE_INTRUDER_MIN_PTS points"), which
 * cannot tell a motor from a forearm and fires on both. A person is not an object: nobody moves
 * a person with mv. What gives one away is where it comes from and what it looks like:
 *
 *   - it enters from outside. Everything the site owns (the bench, the shelf, the totes, the
 *     things in them) lies inside the camera's view; a hand or a body is attached to something
 *     beyond the picture, so what stands above the support and runs into the edge of the image
 *     is a person. An object standing on the bench never touches the edge.
 *   - a hand with its forearm is long and narrow (a hand is 8 to 10 cm wide, a forearm 6 to 8),
 *     lies low over the bench and is much longer than wide.
 *   - a body is wide (shoulders, a torso, a leaning chest) or tall (a head above the bench).
 *
 * Same chain as frame_find_objects up to the support planes (back-project, arm mask, supports
 * from the place table, so the shelf, the totes and what is on them leave the cloud), then, instead
 * of the object clusters, a raster of the bench: one cell per WFS_PERSON_CELL_M, holding the
 * highest point above the support under it. Connected cells are a component; each is measured
 * (area, long and short side along its own axis, top above the support, whether it reaches the
 * image edge) and classified. Tracked objects, when the caller has them, are cut out first, so a
 * hand that reaches for a gear is the hand and not the gear.
 *
 * Pure: no QNX header, no allocation, no globals, no printf; all memory is the caller's.
 * Deterministic: the same frame and seed give the same answer. Frames and units are geom.h's
 * and frame.h's (metres, the bench frame, planar depth in millimetres).
 *
 * Limits, said plainly: it sees only what the camera sees above a known support, so a person who
 * stays outside the picture or behind the arm is not seen; a long thin thing that someone left on
 * the bench and that reaches the image edge is a hand to it; two people are two components only
 * if their cells do not touch. It is a heuristic, not a safety function (config-thresholds.md).
 */
#ifndef WFS_PERSON_H
#define WFS_PERSON_H

#include "frame.h"   /* wfs_frame_in_t, and through it geom.h and shm.h */

/* CONFIG-REQUEST: move to config.h (section 4, "person"). Every number of this module. */
#define WFS_PERSON_STRIDE           1       /* every pixel: the plane search is tuned to it      */
#define WFS_PERSON_CELL_MIN_PTS     3       /* a cell holds this many points or it is noise       */
#define WFS_PERSON_CELL_M           0.01    /* raster cell, metres                                */
#define WFS_PERSON_X0_M            (-0.60)  /* raster corner, bench frame                         */
#define WFS_PERSON_Y0_M            (-1.00)
#define WFS_PERSON_NX               180     /* x from -0.60 to 1.20 m                             */
#define WFS_PERSON_NY               200     /* y from -1.00 to 1.00 m                             */
#define WFS_PERSON_H_MIN_M          0.025   /* a point counts when this far above its support     */
#define WFS_PERSON_BORDER_PX        4       /* a point this near the image edge "reaches" it      */
#define WFS_PERSON_MIN_AREA_M2      0.004   /* a smaller component is noise, not returned         */
#define WFS_PERSON_HAND_LEN_MIN_M   0.12    /* hand and forearm: at least this long               */
#define WFS_PERSON_HAND_WID_MAX_M   0.16    /*   and no wider than this                           */
#define WFS_PERSON_HAND_ASPECT      1.4     /*   and this much longer than wide                   */
#define WFS_PERSON_HAND_TOP_MAX_M   0.30    /*   and no higher above the support than this        */
#define WFS_PERSON_BODY_AREA_M2     0.05    /* body: at least this much floor area                */
#define WFS_PERSON_BODY_TOP_M       0.15    /*   and this tall, or                                */
#define WFS_PERSON_BODY_WID_M       0.20    /*   this wide                                        */
#define WFS_PERSON_KNOWN_PAD_M      0.02    /* a tracked object is cut out this much bigger      */
#define WFS_PERSON_MAX              8       /* components returned                                */

#define WFS_PERSON_CELLS            ((size_t)WFS_PERSON_NX * (size_t)WFS_PERSON_NY)
#define WFS_PERSON_NPIX             ((size_t)WFS_CAM_W * (size_t)WFS_CAM_H)

typedef enum { PERSON_NONE = 0, PERSON_HAND = 1, PERSON_BODY = 2 } person_kind_e;

/* One component of what stands above the supports. */
typedef struct {
    uint32_t kind;          /* person_kind_e: PERSON_NONE for a component that is not a person   */
    double   centre[2];     /* x, y of the centroid, bench frame, metres                         */
    double   axis[2];       /* unit vector of the long side, in x, y; (1, 0) when it is round    */
    double   length_m;      /* extent along the axis                                             */
    double   width_m;       /* extent across it                                                  */
    double   top_m;         /* the highest point above the support under it                      */
    double   area_m2;
    uint32_t pts;           /* points the component has, counted as if every pixel were used     */
    uint8_t  at_edge;       /* 1: it reaches the edge of the image                               */
} wfs_person_t;

/* The memory of one call: about 4.3 MB. Static storage, never a stack. */
typedef struct {
    wfs_pt_t pts[WFS_PERSON_NPIX / (WFS_PERSON_STRIDE * WFS_PERSON_STRIDE)];
    float    top[WFS_PERSON_CELLS];       /* highest height above support per cell, -1 empty      */
    uint16_t cnt[WFS_PERSON_CELLS];
    uint8_t  edge[WFS_PERSON_CELLS];
    uint32_t queue[WFS_PERSON_CELLS];     /* the cells of each component, one after the other     */
    wfs_plane_t planes[WFS_PLANE_CAP];
} wfs_person_scratch_t;

/* The kind a component of this shape is. Takes the measured fields of c (length, width, top,
 * area, at_edge) and ignores kind. A component that does not reach the image edge is never a
 * person: NONE. At the edge: BODY if it is large and (tall or wide), else HAND if it is long,
 * narrow, low and elongated, else NONE (a small thing cut by the edge is not a hand). */
person_kind_e person_classify(const wfs_person_t *c);

/* Finds the components in one frame and classifies them, biggest first. known / n_known are the
 * tracked objects (or NULL, 0): points inside their volume, grown by WFS_PERSON_KNOWN_PAD_M, are
 * left out. Writes at most max (and at most WFS_PERSON_MAX) components of WFS_PERSON_MIN_AREA_M2 or
 * more, kind NONE included, so a caller can see what else stands there. Returns the count, or -1
 * for a bad argument or a frame of the wrong size, intrinsics or pose. An empty image, or one
 * with no support, gives 0. */
int person_find(const wfs_frame_in_t *in, const wfs_object_t *known, uint32_t n_known,
                wfs_person_scratch_t *s, wfs_person_t *out, int max);

#endif /* WFS_PERSON_H */
