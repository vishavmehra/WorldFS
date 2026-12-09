/* qnx/eyes/frame.h -- one frame in, the detections out (pure, no allocation, no state).
 *
 * Chains the geometry modules the way flow.md section 4 draws them: back-project, mask the arm,
 * find the support planes, cluster, fit a shape, then colour and a crop box for each detection.
 * wfs-eyes does only I/O around this call: it decodes the frame, calls frame_find_objects,
 * hands the detections to the tracker, and asks frame_crop_png for the picture that goes to the
 * coprocessor. All memory is the caller's (wfs_frame_scratch_t, wfs_frame_out_t); both are large
 * (about 10 MB and 20 KB), so they belong in static storage, never on a stack. Deterministic:
 * the same input and seed give the same output. Frames and sizes are those of geom.h and shm.h. */
#ifndef WFS_FRAME_H
#define WFS_FRAME_H

#include "geom.h"
#include "../scene/tracker.h"      /* wfs_detection_t: the scene's detection, which this outputs */

#define WFS_FRAME_MAX_DETS   WFS_MAX_OBJECTS         /* detections per frame: the scene's limit */
/* WFS_FRAME_VOX_CAP, the voxel table size, is in config.h section 4. */
#define WFS_FRAME_ARM_NCAPS  11                       /* = WFS_ARM_NCAPSULES; frame.c asserts it */

/* Focal lengths a 640 x 480 depth camera can have, in pixels: a 5 degree field of view is about
 * 3700 px across the width and a 170 degree one about 28. 10 to 20000 leaves room either side and
 * keeps (u - cx) / fx * z finite (SEC-57: a focal length of 4e-7 sent every point to 1e9 m).
 * CONFIG-REQUEST: both into config.h section 4; the principal point must lie inside the image. */
#ifndef WFS_FRAME_FOCAL_MIN_PX
#define WFS_FRAME_FOCAL_MIN_PX 10.0
#endif
#ifndef WFS_FRAME_FOCAL_MAX_PX
#define WFS_FRAME_FOCAL_MAX_PX 20000.0
#endif

#define WFS_FRAME_OK          0
#define WFS_FRAME_ERR_ARGS   (-1)    /* null pointer, bad size, or a frame over the camera size */
#define WFS_FRAME_ERR_VOXELS (-2)    /* the voxel table filled up: too many occupied voxels      */

/* The scratch memory of one call, sized from the camera macros. */
typedef struct {
    wfs_pt_t    pts[(size_t)WFS_CAM_W * WFS_CAM_H];   /* back-projected, then thinned in place */
    wfs_pt_t    obj[(size_t)WFS_CAM_W * WFS_CAM_H];   /* the points of the kept clusters       */
    wfs_voxel_t vox[WFS_FRAME_VOX_CAP];
    uint32_t    queue[WFS_FRAME_VOX_CAP];
} wfs_frame_scratch_t;

typedef struct {
    const uint16_t  *depth_mm;      /* w * h, row by row, 0 = no reading */
    const uint8_t   *rgb;           /* RGB24 registered to the depth (same w, h, intrinsics), or
                                     * NULL: then every detection has no colour */
    int              rgb_stride;    /* bytes per rgb row; 0 means 3 * w */
    int              w, h;          /* exactly WFS_CAM_W x WFS_CAM_H (frame_check_dims) */
    wfs_intrinsics_t k;
    wfs_pose_t       cam_to_bench;
    const double    *arm_q;         /* WFS_ARM_NJOINTS joint angles in rad, or NULL: no arm mask */
    const wfs_place_t *places;      /* the site's place table (wfs_scene_t.places), or NULL: the
                                     * supports are only discovered; plane_find_supports_known */
    uint32_t         n_places;
    uint64_t         seed;          /* for the plane search */
} wfs_frame_in_t;

/* What a detection carries that the tracker's wfs_detection_t has no field for. info[i] of
 * wfs_frame_out_t belongs to dets[i]. The colour mean itself is dets[i].color_rgb. */
typedef struct {
    wfs_fit_t fit;                  /* shape, size, full-centre pose, npts, residual, support */
    uint8_t   has_color;            /* 0: dets[i].color_rgb is {0,0,0} and means "unknown" */
    char      color[8];             /* one of the 11 words, or "" when has_color is 0 */
    uint32_t  ncolor_px;            /* pixels the mean was taken over */
    int32_t   bbox[4];              /* pixels of the cluster: x0, y0, x1, y1, inclusive */
    int32_t   crop[4];              /* x, y, w, h: bbox padded by WFS_COPROC_CROP_PAD_PX and
                                     * clipped to the frame; w = h = 0 when there is none */
} frame_detection_t;

typedef struct {
    uint32_t        npoints;        /* points after back-projection */
    uint32_t        n_arm_removed;  /* of them, removed by the arm mask */
    uint32_t        n_clusters;     /* clusters that passed the size filters */
    uint32_t        n_unfit;        /* clusters no shape could be fitted to (not in dets) */
    int32_t         nplanes;
    wfs_plane_t     planes[WFS_PLANE_CAP];      /* the known places', then the discovered */
    int32_t         ndets;
    wfs_detection_t   dets[WFS_FRAME_MAX_DETS];   /* the tracker's type: centre = fit pose, size,
                                                   * shape, colour mean; label "", confidence 0 */
    frame_detection_t info[WFS_FRAME_MAX_DETS];   /* the rest, same index as dets */
} wfs_frame_out_t;

/* The one gate on a frame's size, called before any w * h or 3 * w is formed: OK only for
 * w == WFS_CAM_W, h == WFS_CAM_H and a colour stride of 0 (3 * w) or at least 3 * w. Anything
 * else, including negative values and widths whose 3 * w would not fit an int, is
 * WFS_FRAME_ERR_ARGS. frame_find_objects and frame_crop_png call it first. */
int frame_check_dims(int w, int h, int rgb_stride);

/* Runs the chain. Returns WFS_FRAME_OK or a negative WFS_FRAME_ERR_*; out is filled in either
 * way as far as the chain got (ndets 0 on an error). An empty or all-holes depth image is not an
 * error: no planes, no detections. */
int frame_find_objects(const wfs_frame_in_t *in, wfs_frame_scratch_t *scratch,
                       wfs_frame_out_t *out);

/* The PNG crop of one detection (its info entry), for the coprocessor, into out (size it with
 * crop_png_size(info->crop[2], info->crop[3])). rgb, w, h, rgb_stride are the frame's, as in
 * wfs_frame_in_t. Returns the byte count, or 0: no crop, no rgb, or out too small. */
size_t frame_crop_png(const frame_detection_t *info, const uint8_t *rgb, int w, int h,
                      int rgb_stride, uint8_t *out, size_t out_sz);

/* The arm as capsules in the bench frame for joint angles q: the table of
 * plan/arm_capsules.gen.h (every link, the hand and both fingers) placed on the frames of
 * kin_compute_frames. Returns WFS_FRAME_ARM_NCAPS, or 0 when q or caps is NULL or cap is
 * smaller. This is the only place in eyes/ that knows the arm's shape. */
int frame_arm_capsules(const double q[WFS_ARM_NJOINTS], wfs_capsule_t *caps, int cap);

#endif /* WFS_FRAME_H */
