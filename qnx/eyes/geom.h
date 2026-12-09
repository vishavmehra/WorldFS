/* qnx/eyes/geom.h -- perception geometry, the whole pure API (D-32).
 *
 * Pipeline, each step a separate pure function over caller-provided buffers:
 *   backproject_depth_image  depth image -> points in the bench frame        (backproject.c)
 *   armmask_remove_points    drop points inside the arm's capsules           (armmask.c)
 *   plane_find_supports      RANSAC support planes, removes their points     (plane.c)
 *   cluster_find_objects     voxel grid + 26-neighbour clusters above planes (cluster.c)
 *   fit_cluster_shape        box / cylinder / sphere from one cluster        (fit.c)
 * No QNX header, no allocation, no globals, no printf. Everything is deterministic.
 *
 * Frames and conventions (lane L7's plant must render the same way):
 *   - Camera frame (_c) is the OpenCV one: x right, y down, z forward (along the optical axis).
 *   - A depth pixel holds the z coordinate in the camera frame (planar depth, NOT ray length),
 *     as uint16 millimetres; 0 means no reading. Byte order is the caller's business.
 *   - Pixel (u, v) is a centre sample: u = 0 is the middle of the first column.
 *   - cam_to_bench is the wfs_frame_hdr_t.cam_pose: it maps camera-frame points to the bench
 *     frame (X forward, Y left, Z up, origin at the arm base). Every point output is bench.
 *   - Supports are horizontal: a plane normal points up (n[2] > 0).
 */
#ifndef WFS_GEOM_H
#define WFS_GEOM_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "shm.h"

/* The algorithm constants (WFS_PLANE_*, WFS_FIT_*) are in config.h section 4. */

/* Not in config.h yet; this lane may not edit it, so the define sits here until it moves. */
#ifndef WFS_PLANE_CONFIDENCE
#define WFS_PLANE_CONFIDENCE     0.999 /* CONFIG-REQUEST: move to config.h; chance that a search
                                        * has drawn an all-inlier trio of the best plane before
                                        * it stops short of WFS_PLANE_ITERS */
#endif
#ifndef WFS_CLUSTER_ZGAP_M
#define WFS_CLUSTER_ZGAP_M       0.01  /* CONFIG-REQUEST: move to config.h; two touching columns
                                        * join when their height ranges come within this: two
                                        * voxels, the gap a sampled vertical face can leave */
#endif
/* Shape decision under depth noise (fit.c). Each moves to config.h with the other constants. */
#ifndef WFS_FIT_NOISE_K
#define WFS_FIT_NOISE_K          0.5   /* CONFIG-REQUEST: a top face is round when its outline is
                                        * closer to a circle than to a rectangle by more than
                                        * this many top-face height spreads (the depth noise the
                                        * fit measures). The 25 mm vial's two outlines differ by
                                        * 1.1 mm at 1 mm noise, where the measured spread is
                                        * 1.3 to 1.4 mm */
#endif
#ifndef WFS_FIT_BOX_CLEAR
#define WFS_FIT_BOX_CLEAR        1.5   /* CONFIG-REQUEST: a box whose residual is this many times
                                        * under the round shapes' is a box whatever the outline
                                        * says: 25 mm cubes sit at 0.2 to 0.5 of it at 0 to 1 mm
                                        * noise, a misread gear or vial at 0.75 to 0.9 */
#endif
#ifndef WFS_FIT_NOISY_M
#define WFS_FIT_NOISY_M          0.0005 /* CONFIG-REQUEST: a top face whose heights spread more
                                         * than this is read through depth noise (under 0.1 mm
                                         * without noise, about 1.3 mm at 1 mm) */
#endif
#ifndef WFS_FIT_RIM_FULL
#define WFS_FIT_RIM_FULL         (WFS_FIT_RIM_BINS * 9 / 10) /* CONFIG-REQUEST: outline bins
                                         * that make an outline complete */
#endif
#ifndef WFS_FIT_RIM_MIN
#define WFS_FIT_RIM_MIN          16    /* CONFIG-REQUEST: outline points needed to compare a
                                        * circle with a rectangle */
#endif

/* Supports from the site's place table (plane_find_supports_known). Each moves to config.h. */
#ifndef WFS_KNOWN_Z_WIN_M
#define WFS_KNOWN_Z_WIN_M        0.008 /* CONFIG-REQUEST: a place's surface is looked for this far
                                        * above and below the height the table gives: twice
                                        * WFS_PLANE_TOL_M, so it never reaches the surface 1 cm
                                        * away (a tote floor over the bench) and still takes a
                                        * few millimetres of camera registration error */
#endif
#ifndef WFS_KNOWN_EDGE_M
#define WFS_KNOWN_EDGE_M         0.01  /* CONFIG-REQUEST: the margin round a place's footprint:
                                        * its side faces and walls stand on the edge of the
                                        * footprint and are removed to this far out, and the
                                        * fit uses only the footprint this far in, away from the
                                        * edge pixels that mix two surfaces */
#endif
#ifndef WFS_KNOWN_MIN_AREA_M2
#define WFS_KNOWN_MIN_AREA_M2    0.0010 /* CONFIG-REQUEST: the least visible area (10 cm x 10 cm)
                                         * of a place's surface for it to count as a support; a
                                         * 12 cm shelf top or a tote floor with a few parts in
                                         * it is far above this, a place the arm hides is not */
#endif
#ifndef WFS_KNOWN_RMS_M
#define WFS_KNOWN_RMS_M          0.0025 /* CONFIG-REQUEST: the largest RMS residual of a place's
                                         * surface points about the fitted plane. 1 mm of depth
                                         * noise gives 1.1 mm; a window of object tops does not */
#endif
#ifndef WFS_KNOWN_SAMPLE_PTS
#define WFS_KNOWN_SAMPLE_PTS     65536 /* CONFIG-REQUEST: a place's plane is fitted to about this
                                        * many points of the frame (every n-th, evenly), so the
                                        * cost does not grow with the image; the removal of
                                        * what stands on the fixtures looks at every point */
#endif
#ifndef WFS_KNOWN_CELL_M
#define WFS_KNOWN_CELL_M         0.01  /* CONFIG-REQUEST: cell of the area count */
#endif

/* Room for the planes of a frame: every place of the table, then the discovered ones. */
#define WFS_PLANE_CAP            (WFS_MAX_PLACES + WFS_PLANE_MAX)

#define WFS_GEOM_PI 3.14159265358979323846   /* c11 has no M_PI */

/* ---- Types -------------------------------------------------------------------------------- */

typedef struct { float x, y, z; } wfs_pt_t;               /* one point, metres */

typedef struct { double fx, fy, cx, cy; } wfs_intrinsics_t;   /* pixels */

/* A capsule: segment a-b swollen by r. Bench frame, metres. */
typedef struct { double a[3]; double b[3]; double r; } wfs_capsule_t;

/* A support plane: n . p = d, |n| = 1, n[2] > 0. Height of p above it is n . p - d.
 * bounded is 1 for a known place's surface, which holds only inside the footprint lo..hi (x, y);
 * a discovered plane is 0 and stretches as far as the scene goes. */
typedef struct {
    double   n[3];
    double   d;
    uint32_t inliers;
    uint32_t bounded;
    double   lo[2], hi[2];
} wfs_plane_t;
/* No padding: the planes a call returns are compared byte for byte (SEC-61). */
_Static_assert(sizeof(wfs_plane_t) == 9 * sizeof(double), "wfs_plane_t must have no padding");

/* One cluster of the output point array: out[first .. first + count). lo/hi: bounding box. */
typedef struct { uint32_t first; uint32_t count; float lo[3]; float hi[3]; } wfs_cluster_t;

/* One occupied cell of the hash table: a WFS_VOXEL_M column of the plane. key is 2 x 21 bits of
 * integer grid coordinates; zlo, zhi are the lowest and highest point above the cell. */
typedef struct { uint64_t key; int32_t cluster; uint32_t count; float zlo, zhi; } wfs_voxel_t;

/* Caller-owned scratch for cluster_find_objects. vox_cap is a power of two and should be at
 * least twice the number of occupied voxels expected; queue has vox_cap entries and holds each
 * point's voxel slot while clustering (when there are no more points than that). */
typedef struct {
    wfs_voxel_t *vox;
    uint32_t    *queue;
    uint32_t     vox_cap;
    uint32_t     nvox;       /* out: occupied voxels, i.e. the downsampled point count */
} wfs_cluster_ws_t;

/* Result of fitting one cluster. shape is a wfs_shape_e. size follows shm.h: box w,d,h with
 * w >= d and w along the yaw axis; cylinder r,r,h; sphere r,r,r. pose is the FULL object
 * centre and orientation in the bench frame. residual_m is the mean point-to-surface distance
 * of the chosen shape; the other two are kept for diagnosis. */
typedef struct {
    uint32_t   shape;
    uint32_t   npts;
    double     size[3];
    wfs_pose_t pose;
    double     residual_m;
    double     res_box_m, res_cyl_m, res_sph_m;   /* INFINITY when that shape could not be fit */
    double     noise_m;                            /* spread of the top face's heights */
    double     rim_circ_m, rim_rect_m;             /* outline residual to a circle / a rectangle,
                                                    * INFINITY when the outline is too short */
    int32_t    support;                            /* index of the plane the cluster stands on */
} wfs_fit_t;

/* ---- backproject.c ------------------------------------------------------------------------ */

/* Pixels with depth 0 or outside WFS_DEPTH_MIN_M..WFS_DEPTH_MAX_M are dropped. Only every
 * stride-th pixel in u and v is used (stride < 1 means 1). Order is row by row. Returns the
 * number of points written; it stops at cap, so a return of cap may mean truncation. */
size_t backproject_depth_image(const uint16_t *depth_mm, int w, int h,
                               const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                               int stride, wfs_pt_t *out, size_t cap);

/* The inverse: bench point -> pixel (u, v) and camera depth z_m. Returns -1 when the point is
 * behind the camera. Used by the tests; the pipeline does not need it. */
int backproject_project_point(const wfs_intrinsics_t *k, const wfs_pose_t *cam_to_bench,
                              const double p_bench[3], double *u, double *v, double *z_m);

/* ---- armmask.c ---------------------------------------------------------------------------- */

/* Removes, in place and keeping order, every point within r + WFS_ARMMASK_PAD_M of any
 * capsule's segment. Returns the new point count. */
size_t armmask_remove_points(wfs_pt_t *pts, size_t n, const wfs_capsule_t *caps, size_t ncaps);

/* ---- plane.c ------------------------------------------------------------------------------ */

/* RANSAC for up to min(max_planes, WFS_PLANE_MAX) support planes. A plane needs
 * WFS_PLANE_MIN_PTS inliers, a normal within WFS_PLANE_NORMAL_DEG of +Z, and a solid area
 * wider than any object (a window of cells, WFS_PLANE_FILL covered, a little wider than
 * WFS_OBJ_MAX_M: about 35 cm). Otherwise it is the top of one or more objects, not a support,
 * and its points stay in the cloud. Each plane
 * is refined by least squares on its inliers; its inliers are then removed from pts in place
 * and *n is updated. seed makes the run repeatable. Returns the number of planes found. */
int plane_find_supports(wfs_pt_t *pts, size_t *n, uint64_t seed,
                        wfs_plane_t *planes, int max_planes);

/* The supports of a frame: the surfaces the place table says exist, measured, then the ones
 * plane_find_supports discovers in what is left. A place is a rectangle at a height (a surface:
 * its top; a container: the floor of its opening, the walls round it are the rim): the points
 * of the cloud inside it, within WFS_KNOWN_Z_WIN_M of that height, give the plane, by a
 * least-squares fit about the fullest height. It counts when it is flat (WFS_KNOWN_RMS_M), near
 * level and covers WFS_KNOWN_MIN_AREA_M2 of the footprint. A zone, a place with no extent and a
 * place whose numbers are not finite are skipped. A place that yields a plane is taken to be
 * solid down to the ground: the points on it and under it leave pts, with its sides and, for a
 * container, the walls and rim. A place that does not (hidden, or the table is wrong) takes
 * only its sides, the walls of a container, and the points at its tabled height. The planes
 * are bounded, put first in place order; room for WFS_PLANE_CAP planes. places NULL or
 * n_places 0: the same as plane_find_supports. Returns the number of planes. */
int plane_find_supports_known(wfs_pt_t *pts, size_t *n, const wfs_place_t *places,
                              uint32_t n_places, uint64_t seed, wfs_plane_t *planes,
                              int max_planes);

/* The plane a cluster of n points stands on: of the planes whose height is under its lowest
 * point (within two WFS_PLANE_TOL_M) the closest. A bounded plane counts only when the cluster's
 * centre is over its footprint. -1 when there is none. fit_cluster_shape uses it. */
int plane_pick_support(const wfs_pt_t *pts, uint32_t n, const wfs_plane_t *planes, int np);

/* Signed height of p above the plane, metres. */
static inline double plane_get_height(const wfs_plane_t *pl, const wfs_pt_t *p) {
    return pl->n[0] * p->x + pl->n[1] * p->y + pl->n[2] * p->z - pl->d;
}

/* ---- cluster.c ---------------------------------------------------------------------------- */

/* Takes the points left after plane_find_supports (or _known). Keeps those more than
 * WFS_PLANE_TOL_M above at least one plane and sorts them into WFS_VOXEL_M columns of the
 * footprint, each with the height range of its points. Touching columns (8 neighbours) join
 * when their ranges come within WFS_CLUSTER_ZGAP_M, so a box's sides and top are one cluster.
 * Returns the clusters with WFS_CLUSTER_MIN_PTS..WFS_CLUSTER_MAX_PTS points and a longest
 * bounding-box side within WFS_OBJ_MIN_M..WFS_OBJ_MAX_M. Two things closer than WFS_VOXEL_M
 * merge into one cluster: a documented limit. Points of kept clusters are copied, grouped by
 * cluster, into out (room for n points). The size filter comes first, then the cap: clusters
 * beyond max_clusters are dropped. Returns the number of clusters, 0 when nplanes is 0, -1 when
 * the voxel table is full and -2 on a bad argument. */
int cluster_find_objects(const wfs_pt_t *pts, size_t n, const wfs_plane_t *planes, int nplanes,
                         wfs_cluster_ws_t *ws, wfs_pt_t *out, wfs_cluster_t *clusters,
                         int max_clusters);

/* ---- fit.c -------------------------------------------------------------------------------- */

/* Fits a box, an upright cylinder and a sphere to one cluster (its n points) and keeps the
 * one with the lowest mean residual; a cylinder or sphere must beat the box by
 * WFS_FIT_BOX_BIAS. The support plane is the one the cluster stands on: of the planes whose
 * height is under the cluster's lowest point, the closest. Returns 0, or -1 when the cluster
 * has under WFS_CLUSTER_MIN_PTS points, stands on no plane, or no shape is plausible. */
int fit_cluster_shape(const wfs_pt_t *pts, uint32_t n, const wfs_plane_t *planes, int nplanes,
                      wfs_fit_t *out);

/* ---- Small helper used by fit.c ------------------------------------------------------------ */

/* Solves the n x n system whose augmented rows are a[i][0..n-1 | n], n <= 4, by Gauss-Jordan
 * with partial pivoting. Returns -1 if the matrix is singular relative to its own scale. */
static inline int geom_solve_lin(int n, double a[4][5], double x[4]) {
    double scale = 0.0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            if (fabs(a[i][j]) > scale) {
                scale = fabs(a[i][j]);
            }
        }
    }
    for (int c = 0; c < n; c++) {
        int piv = c;
        for (int r = c + 1; r < n; r++) {
            if (fabs(a[r][c]) > fabs(a[piv][c])) {
                piv = r;
            }
        }
        if (!(fabs(a[piv][c]) > 1e-12 * scale)) {
            return -1;
        }
        for (int j = 0; j <= n; j++) {
            double t = a[c][j]; a[c][j] = a[piv][j]; a[piv][j] = t;
        }
        for (int r = 0; r < n; r++) {
            if (r == c) {
                continue;
            }
            double f = a[r][c] / a[c][c];
            for (int j = c; j <= n; j++) {
                a[r][j] -= f * a[c][j];
            }
        }
    }
    for (int i = 0; i < n; i++) {
        x[i] = a[i][n] / a[i][i];
    }
    return 0;
}

#endif /* WFS_GEOM_H */
