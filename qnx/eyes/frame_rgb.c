/* qnx/eyes/frame_rgb.c -- detections from a frame with no depth (pure). See frame_rgb.h. */
#include <math.h>
#include <string.h>

#include "frame_rgb.h"
#include "sanitize.h"

int frame_has_depth(const framerec_t *rec) {
    return rec != NULL && rec->has_depth != 0;
}

/* The label is a model's text. It becomes the class that the tracker, the name table and the
 * .class property hold, so it goes through sanitize_label: lower case, a-z 0-9 and single hyphens,
 * "" when nothing usable is left ("../.."). The source is a fixed array of WFS_LABEL_MAX + 1
 * bytes: never read past it, whether or not it is terminated. */
static void set_class(char *dst, size_t cap, const char *src) {
    size_t n = 0;
    while (n <= WFS_LABEL_MAX && src[n] != '\0') {
        n++;
    }
    sanitize_label(src, n, dst, cap);
}

static int box_in_image(const wfs_coproc_det_t *b, int w, int h) {
    return b->kind == WFS_COPROC_KIND_OK && b->x0 >= 0 && b->y0 >= 0 && b->x1 <= w &&
           b->y1 <= h && b->x0 < b->x1 && b->y0 < b->y1;
}

static int desk_ok(const wfs_desk_rect_t *r) {
    return isfinite(r->x0) && isfinite(r->y0) && isfinite(r->x1) && isfinite(r->y1) &&
           r->x0 <= r->x1 && r->y0 <= r->y1;
}

static int inside(const wfs_desk_rect_t *r, const double p[3]) {
    return p[0] >= r->x0 && p[0] <= r->x1 && p[1] >= r->y0 && p[1] <= r->y1;
}

static void write_det(wfs_detection_t *d, const wfs_coproc_det_t *b, const plane_footprint_t *f,
                      double z0) {
    memset(d, 0, sizeof *d);
    d->centre[0] = f->pos[0];
    d->centre[1] = f->pos[1];
    d->centre[2] = z0;                          /* the BOTTOM: the surface it stands on */
    d->size[0] = f->width_m;
    d->size[1] = f->width_m;                    /* depth is not seen: a square footprint */
    d->size[2] = 0.0;                           /* not read: height_unknown */
    d->height_unknown = 1;                      /* the camera gave no depth, so no height */
    d->shape = SHAPE_BOX;
    set_class(d->label, sizeof d->label, b->label);
    d->confidence = (float)fmin(b->conf, 1.0);
}

/* The first rule a footprint failure falls under. */
static void count_geometry_failure(frame_rgb_stats_t *s, int rc) {
    switch (rc) {
    case PLANE_E_BELOW:    s->n_drop_below++;    break;
    case PLANE_E_PARALLEL: s->n_drop_parallel++; break;
    case PLANE_E_BEHIND:   s->n_drop_behind++;   break;
    default:               s->n_drop_bad_box++;  break;   /* PLANE_E_ARG: not reachable after
                                                           * box_in_image and the probe; here so
                                                           * no failure goes uncounted */
    }
}

int frame_rgb_detect(const framerec_t *rec, double z0, const wfs_desk_rect_t *desk,
                     const wfs_coproc_det_t *boxes, int n_boxes, wfs_detection_t *out, int max_out,
                     frame_rgb_stats_t *stats) {
    frame_rgb_stats_t s;
    memset(&s, 0, sizeof s);
    if (stats != NULL) {
        *stats = s;
    }
    if (rec == NULL || desk == NULL || !desk_ok(desk) || !isfinite(z0) || n_boxes < 0 ||
        max_out < 0 || (boxes == NULL && n_boxes > 0) || (out == NULL && max_out > 0) ||
        rec->hdr.width == 0 || rec->hdr.height == 0) {
        return FRAME_RGB_ERR_ARGS;
    }
    if (rec->has_depth) {
        return FRAME_RGB_ERR_DEPTH;
    }
    const wfs_intrinsics_t k = {rec->hdr.fx, rec->hdr.fy, rec->hdr.cx, rec->hdr.cy};
    plane_ray_t probe;       /* rejects bad intrinsics or pose once, so a box error is the box's */
    if (plane_pixel_ray(&k, &rec->hdr.cam_pose, k.cx, k.cy, &probe) != PLANE_OK) {
        return FRAME_RGB_ERR_ARGS;
    }
    for (int i = 0; i < n_boxes; i++) {
        const wfs_coproc_det_t *b = &boxes[i];
        s.n_boxes++;
        if (!box_in_image(b, rec->hdr.width, rec->hdr.height)) {
            s.n_drop_bad_box++;
            continue;
        }
        if (!(b->conf >= WFS_LABEL_CONF_MIN)) {              /* also catches NaN */
            s.n_drop_low_conf++;
            continue;
        }
        /* Pixel edges to centre coordinates: the centre of pixel i is i + 0.5 from the edge. */
        const plane_box_t pb = {b->x0 - 0.5, b->y0 - 0.5, b->x1 - 0.5, b->y1 - 0.5};
        plane_footprint_t f;
        const int rc = plane_box_footprint(&k, &rec->hdr.cam_pose, &pb, z0, &f);
        if (rc != PLANE_OK) {
            count_geometry_failure(&s, rc);
        } else if (f.clipped & PLANE_CLIP_BOTTOM) {
            s.n_drop_clip_bottom++;
        } else if (!inside(desk, f.pos)) {
            s.n_drop_outside++;
        } else if (s.n_kept >= (uint32_t)max_out) {
            s.n_drop_over_max++;
        } else {
            write_det(&out[s.n_kept++], b, &f, z0);
            s.n_side_clipped += (f.clipped & (PLANE_CLIP_LEFT | PLANE_CLIP_RIGHT)) != 0;
        }
    }
    if (stats != NULL) {
        *stats = s;
    }
    return (int)s.n_kept;
}
