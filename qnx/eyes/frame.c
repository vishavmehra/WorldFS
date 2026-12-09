/* qnx/eyes/frame.c -- depth + registered colour in, detections out (pure). See frame.h. */
#include <string.h>

#include "color.h"
#include "crop.h"
#include "frame.h"
#include "math3d.h"
#include "../plan/arm_capsules.gen.h"
#include "../plan/kin.h"

_Static_assert(WFS_FRAME_ARM_NCAPS == WFS_ARM_NCAPSULES, "frame.h WFS_FRAME_ARM_NCAPS");

int frame_check_dims(int w, int h, int rgb_stride) {
    if (w != WFS_CAM_W || h != WFS_CAM_H || rgb_stride < 0 ||
        (rgb_stride > 0 && (int64_t)rgb_stride < 3 * (int64_t)w)) {
        return WFS_FRAME_ERR_ARGS;
    }
    return WFS_FRAME_OK;
}

/* A focal length in range and a principal point inside the image; NaN fails every test. */
static int intrinsics_ok(const wfs_intrinsics_t *k, int w, int h) {
    return k->fx >= WFS_FRAME_FOCAL_MIN_PX && k->fx <= WFS_FRAME_FOCAL_MAX_PX &&
           k->fy >= WFS_FRAME_FOCAL_MIN_PX && k->fy <= WFS_FRAME_FOCAL_MAX_PX &&
           k->cx >= 0.0 && k->cx <= (double)w && k->cy >= 0.0 && k->cy <= (double)h;
}

int frame_arm_capsules(const double q[WFS_ARM_NJOINTS], wfs_capsule_t *caps, int cap) {
    if (q == NULL || caps == NULL || cap < WFS_FRAME_ARM_NCAPS) {
        return 0;
    }
    wfs_pose_t f[WFS_KIN_NFRAMES];
    kin_compute_frames(q, f);
    for (int i = 0; i < WFS_FRAME_ARM_NCAPS; i++) {
        const wfs_arm_capsule_def_t *def = &WFS_ARM_CAPSULES[i];
        math3d_apply_pose(&f[def->frame], def->a, caps[i].a);
        math3d_apply_pose(&f[def->frame], def->b, caps[i].b);
        caps[i].r = def->r;
    }
    return WFS_FRAME_ARM_NCAPS;
}

/* Pixel box of a cluster's points, and the crop rectangle round it. */
static void box_of_points(const wfs_pt_t *pts, uint32_t n, const wfs_frame_in_t *in,
                          frame_detection_t *d) {
    wfs_pose_t inv;
    math3d_invert_pose(&in->cam_to_bench, &inv);
    int x0 = in->w, y0 = in->h, x1 = -1, y1 = -1;
    for (uint32_t i = 0; i < n; i++) {
        const double pb[3] = { pts[i].x, pts[i].y, pts[i].z };
        double pc[3];
        math3d_apply_pose(&inv, pb, pc);
        if (!(pc[2] > 0.0)) {
            continue;
        }
        /* Range-check in double, then cast: a double outside int's range is undefined (SEC-58). */
        const double uf = floor(in->k.fx * pc[0] / pc[2] + in->k.cx + 0.5);
        const double vf = floor(in->k.fy * pc[1] / pc[2] + in->k.cy + 0.5);
        if (!(uf >= 0.0 && vf >= 0.0 && uf < (double)in->w && vf < (double)in->h)) {
            continue;
        }
        const int u = (int)uf, v = (int)vf;
        x0 = u < x0 ? u : x0; x1 = u > x1 ? u : x1;
        y0 = v < y0 ? v : y0; y1 = v > y1 ? v : y1;
    }
    memset(d->crop, 0, sizeof d->crop);
    if (x1 < 0) {
        memset(d->bbox, 0, sizeof d->bbox);
        return;
    }
    d->bbox[0] = x0; d->bbox[1] = y0; d->bbox[2] = x1; d->bbox[3] = y1;
    const int cx0 = x0 - WFS_COPROC_CROP_PAD_PX < 0 ? 0 : x0 - WFS_COPROC_CROP_PAD_PX;
    const int cy0 = y0 - WFS_COPROC_CROP_PAD_PX < 0 ? 0 : y0 - WFS_COPROC_CROP_PAD_PX;
    const int cx1 = x1 + WFS_COPROC_CROP_PAD_PX >= in->w ? in->w - 1 : x1 + WFS_COPROC_CROP_PAD_PX;
    const int cy1 = y1 + WFS_COPROC_CROP_PAD_PX >= in->h ? in->h - 1 : y1 + WFS_COPROC_CROP_PAD_PX;
    d->crop[0] = cx0; d->crop[1] = cy0;
    d->crop[2] = cx1 - cx0 + 1; d->crop[3] = cy1 - cy0 + 1;
}

static void set_color(const wfs_pt_t *pts, uint32_t n, const wfs_frame_in_t *in,
                      frame_detection_t *d, wfs_detection_t *t) {
    d->has_color = 0;
    d->color[0] = '\0';
    memset(t->color_rgb, 0, sizeof t->color_rgb);
    d->ncolor_px = 0;
    if (in->rgb == NULL) {
        return;                                  /* content.md has no word for "unknown" */
    }
    const int stride = in->rgb_stride > 0 ? in->rgb_stride : 3 * in->w;
    const int used = color_mean_rgb(in->rgb, in->w, in->h, stride, in->depth_mm, &in->k,
                                    &in->cam_to_bench, pts, n, t->color_rgb);
    if (used > 0) {
        d->has_color = 1;
        d->ncolor_px = (uint32_t)used;
        strncpy(d->color, color_name_rgb(t->color_rgb), sizeof d->color - 1);
        d->color[sizeof d->color - 1] = '\0';
    }
}

/* The tracker's view of a fit. The colour mean is already in t; no model has named the object. */
static void to_tracker(const wfs_fit_t *f, wfs_detection_t *t) {
    for (int k = 0; k < 3; k++) {
        t->centre[k] = f->pose.p[k];
        t->size[k] = f->size[k];
    }
    t->shape = (uint32_t)f->shape;
    t->label[0] = '\0';
    t->confidence = 0.0f;
}

/* Runs the geometry chain up to the clusters; returns their count or a negative code. */
static int find_clusters(const wfs_frame_in_t *in, wfs_frame_scratch_t *s, wfs_frame_out_t *out,
                         wfs_cluster_t *cl) {
    size_t n = backproject_depth_image(in->depth_mm, in->w, in->h, &in->k, &in->cam_to_bench,
                                       1, s->pts, (size_t)in->w * (size_t)in->h);
    out->npoints = (uint32_t)n;
    if (in->arm_q != NULL) {
        wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
        const int nc = frame_arm_capsules(in->arm_q, caps, WFS_FRAME_ARM_NCAPS);
        const size_t kept = armmask_remove_points(s->pts, n, caps, (size_t)nc);
        out->n_arm_removed = (uint32_t)(n - kept);
        n = kept;
    }
    out->nplanes = plane_find_supports_known(s->pts, &n, in->places, in->n_places, in->seed,
                                             out->planes, WFS_PLANE_CAP);
    wfs_cluster_ws_t ws = { s->vox, s->queue, WFS_FRAME_VOX_CAP, 0 };
    const int nc = cluster_find_objects(s->pts, n, out->planes, out->nplanes, &ws, s->obj, cl,
                                        WFS_FRAME_MAX_DETS);
    return nc == -1 ? WFS_FRAME_ERR_VOXELS : (nc < 0 ? WFS_FRAME_ERR_ARGS : nc);
}

int frame_find_objects(const wfs_frame_in_t *in, wfs_frame_scratch_t *scratch,
                       wfs_frame_out_t *out) {
    if (out == NULL) {
        return WFS_FRAME_ERR_ARGS;
    }
    memset(out, 0, sizeof *out);
    if (in == NULL || scratch == NULL || in->depth_mm == NULL ||
        frame_check_dims(in->w, in->h, in->rgb_stride) != WFS_FRAME_OK ||
        !intrinsics_ok(&in->k, in->w, in->h)) {
        return WFS_FRAME_ERR_ARGS;
    }
    wfs_cluster_t cl[WFS_FRAME_MAX_DETS];
    const int nc = find_clusters(in, scratch, out, cl);
    if (nc < 0) {
        return nc;
    }
    out->n_clusters = (uint32_t)nc;
    for (int i = 0; i < nc; i++) {
        const wfs_pt_t *pts = &scratch->obj[cl[i].first];
        wfs_detection_t *t = &out->dets[out->ndets];
        frame_detection_t *d = &out->info[out->ndets];
        if (fit_cluster_shape(pts, cl[i].count, out->planes, out->nplanes, &d->fit) != 0) {
            memset(d, 0, sizeof *d);
            out->n_unfit++;
            continue;
        }
        box_of_points(pts, cl[i].count, in, d);
        set_color(pts, cl[i].count, in, d, t);
        to_tracker(&d->fit, t);
        out->ndets++;
    }
    return WFS_FRAME_OK;
}

size_t frame_crop_png(const frame_detection_t *det, const uint8_t *rgb, int w, int h,
                      int rgb_stride, uint8_t *out, size_t out_sz) {
    if (det == NULL || rgb == NULL || frame_check_dims(w, h, rgb_stride) != WFS_FRAME_OK ||
        det->crop[2] <= 0 || det->crop[3] <= 0) {
        return 0;
    }
    return crop_encode_png(rgb, w, h, rgb_stride > 0 ? rgb_stride : 3 * w, det->crop[0],
                           det->crop[1], det->crop[2], det->crop[3], out, out_sz);
}
