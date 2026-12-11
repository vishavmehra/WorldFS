/* qnx/eyes/hand.h -- is a hand or a body in the work area? One depth frame in, a verdict out
 * (pure: no OS call, no allocation, no clock).
 *
 * The rule, in the order the code applies it:
 *   1. A per-pixel background: the farthest depth ever seen at that pixel (the bench, the totes,
 *      the shelf, as they stand). Anything that comes between the camera and it by more than
 *      WFS_HAND_MARGIN_MM is foreground. The background only ever moves away from the camera, so
 *      a hand that left heals itself and nothing needs a "scene is empty" command.
 *   2. The arm's own pixels are not foreground: a back-projected foreground point within
 *      WFS_HAND_ARM_PAD_M + the arm mask's pad of a capsule of the arm is dropped. The arm also
 *      moves things (it never moves a hand), so a held object next to the gripper goes with it.
 *   3. What is left is cut into 4-connected blobs. A blob is a hand or a body when it is big
 *      (WFS_HAND_MIN_PX), has WFS_HAND_IN_MIN_PX of its pixels inside the work area, and CAME
 *      FROM OUTSIDE it: it touches the image border or has WFS_HAND_OUT_MIN_PX pixels beyond the
 *      area's edge. A thing that stands inside the area and does not reach out of it (a part put
 *      down, a tote moved by hand) is not a hand.
 *
 * What it cannot do, so nobody has to find out in a walkthrough: a hand that is already in view while
 * the background is learned is part of the background until it moves away; a big object left
 * reaching beyond the area's edge counts as a hand until wfs-eyes restarts; a forearm held
 * exactly still in front of the arm's own capsules is the arm's. A pixel that never had a
 * reading (the floor beyond the bench is out of range) is foreground as soon as it has one, which
 * is how a hand over the bench's edge is seen; a sensor that flickers there makes specks, and the
 * size rule drops them. It judges one frame; the debounce is wfs-scene's (scene_hand.h).
 *
 * The seam for a better person detector (P1-19) is in handpub.h, not here.
 */
#ifndef WFS_HAND_H
#define WFS_HAND_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "geom.h"

/* CONFIG-REQUESTs: each moves to config.h (CLAUDE.md 4.2). The area is the warehouse bench's top. */
#ifndef WFS_HAND_WARMUP_FRAMES
#define WFS_HAND_WARMUP_FRAMES 3        /* CONFIG-REQUEST: move to config.h. Frames that learn */
#endif
#ifndef WFS_HAND_MARGIN_MM
#define WFS_HAND_MARGIN_MM     40       /* CONFIG-REQUEST: move to config.h. Nearer than bg */
#endif
#ifndef WFS_HAND_ARM_PAD_M
#define WFS_HAND_ARM_PAD_M     0.06     /* CONFIG-REQUEST: move to config.h. Added to arm mask */
#endif
#ifndef WFS_HAND_MIN_PX
#define WFS_HAND_MIN_PX        600      /* CONFIG-REQUEST: move to config.h. Pixels of a blob */
#endif
#ifndef WFS_HAND_IN_MIN_PX
#define WFS_HAND_IN_MIN_PX     150      /* CONFIG-REQUEST: move to config.h. Of them in the area */
#endif
#ifndef WFS_HAND_OUT_MIN_PX
#define WFS_HAND_OUT_MIN_PX    30       /* CONFIG-REQUEST: move to config.h. Of them beyond it */
#endif
#ifndef WFS_HAND_AREA_X0_M
#define WFS_HAND_AREA_X0_M     (-0.20)  /* CONFIG-REQUEST: move to config.h. Bench frame, metres */
#define WFS_HAND_AREA_X1_M     0.82     /* CONFIG-REQUEST: move to config.h */
#define WFS_HAND_AREA_Y0_M     (-0.70)  /* CONFIG-REQUEST: move to config.h */
#define WFS_HAND_AREA_Y1_M     0.70     /* CONFIG-REQUEST: move to config.h */
#endif
#ifndef WFS_HAND_EDGE_M
#define WFS_HAND_EDGE_M        0.05     /* CONFIG-REQUEST: move to config.h. Slack at the edge */
#endif

/* One frame: the depth image, how to place it, and the arm to leave out. */
typedef struct {
    const uint16_t     *depth_mm;   /* w * h, row by row, 0 = no reading */
    int                 w, h;       /* exactly WFS_CAM_W x WFS_CAM_H */
    wfs_intrinsics_t    k;
    wfs_pose_t          cam_to_bench;
    const wfs_capsule_t *caps;      /* the arm in the bench frame, or NULL: nothing is masked */
    int                 ncaps;
} wfs_hand_in_t;

/* What one call saw, for the log and the tests; none of it is a rule. */
typedef struct {
    uint32_t fg_px;                 /* foreground pixels after the arm was left out */
    uint32_t blobs;                 /* blobs of at least WFS_HAND_MIN_PX */
    uint32_t px_max;                /* pixels of the largest blob that counted as a hand, or 0 */
} wfs_hand_stats_t;

/* The state across frames: the background and the working memory. About 1.8 MB: static storage,
 * never a stack. */
typedef struct {
    uint32_t frames;                /* frames seen, warm-up included */
    uint16_t bg[(size_t)WFS_CAM_W * WFS_CAM_H];
    uint8_t  fg[(size_t)WFS_CAM_W * WFS_CAM_H];       /* 0 none, 1 foreground, 2 visited */
    uint32_t queue[(size_t)WFS_CAM_W * WFS_CAM_H];
} wfs_hand_t;

void hand_init(wfs_hand_t *s);

/* 1: a hand or body is in the work area in this frame. 0: not. -1: no verdict (the background is
 * still being learned, or the frame is of the wrong size or has no depth). st may be NULL. */
int hand_observe(wfs_hand_t *s, const wfs_hand_in_t *in, wfs_hand_stats_t *st);

#endif /* WFS_HAND_H */
