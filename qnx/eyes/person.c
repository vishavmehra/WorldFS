/* qnx/eyes/person.c -- a hand or a body in the view, from depth geometry. See person.h. */
#include <math.h>
#include <string.h>

#include "person.h"
#include "math3d.h"

#define EDGE_BIT  1u     /* a point of the cell lies at the image border                     */
#define SEEN_BIT  2u     /* the cell belongs to a component already measured                 */

/* A tracked object as an upright cylinder, a little fatter than it is: the volume cut out. */
typedef struct { double x, y, r2, zlo, zhi; } cutout_t;

static int intrinsics_ok(const wfs_intrinsics_t *k, int w, int h) {
    return k->fx >= WFS_FRAME_FOCAL_MIN_PX && k->fx <= WFS_FRAME_FOCAL_MAX_PX &&
           k->fy >= WFS_FRAME_FOCAL_MIN_PX && k->fy <= WFS_FRAME_FOCAL_MAX_PX &&
           k->cx >= 0.0 && k->cx <= (double)w && k->cy >= 0.0 && k->cy <= (double)h;
}

person_kind_e person_classify(const wfs_person_t *c) {
    if (c == NULL || !c->at_edge) {
        return PERSON_NONE;
    }
    if (c->area_m2 >= WFS_PERSON_BODY_AREA_M2 &&
        (c->top_m >= WFS_PERSON_BODY_TOP_M || c->width_m >= WFS_PERSON_BODY_WID_M)) {
        return PERSON_BODY;
    }
    if (c->length_m >= WFS_PERSON_HAND_LEN_MIN_M && c->width_m > 0.0 &&
        c->width_m <= WFS_PERSON_HAND_WID_MAX_M &&
        c->length_m >= WFS_PERSON_HAND_ASPECT * c->width_m &&
        c->top_m <= WFS_PERSON_HAND_TOP_MAX_M) {
        return PERSON_HAND;
    }
    return PERSON_NONE;
}

static int cutouts_of(const wfs_object_t *known, uint32_t n_known, cutout_t *cut) {
    int n = 0;
    for (uint32_t i = 0; known != NULL && i < n_known && n < WFS_MAX_OBJECTS; i++) {
        const wfs_object_t *o = &known[i];
        if (o->state == ST_LOST) {
            continue;
        }
        const double rxy = o->shape == SHAPE_BOX ? 0.5 * hypot(o->size[0], o->size[1])
                                                 : o->size[0];
        const double hz = o->shape == SHAPE_SPHERE ? o->size[2] : 0.5 * o->size[2];
        const double r = rxy + WFS_PERSON_KNOWN_PAD_M;
        if (!(r > 0.0) || !(hz >= 0.0)) {
            continue;                                   /* NaN or negative: no cut-out at all */
        }
        cut[n].x = o->pose.p[0];
        cut[n].y = o->pose.p[1];
        cut[n].r2 = r * r;
        cut[n].zlo = o->pose.p[2] - hz - WFS_PERSON_KNOWN_PAD_M;
        cut[n].zhi = o->pose.p[2] + hz + WFS_PERSON_KNOWN_PAD_M;
        n++;
    }
    return n;
}

static int is_known(const cutout_t *cut, int n, const wfs_pt_t *p) {
    for (int i = 0; i < n; i++) {
        const double dx = p->x - cut[i].x, dy = p->y - cut[i].y;
        if (dx * dx + dy * dy <= cut[i].r2 && p->z >= cut[i].zlo && p->z <= cut[i].zhi) {
            return 1;
        }
    }
    return 0;
}

/* Height of p above the nearest support under it; 0 when no support lies under it. */
static int height_above_support(const wfs_plane_t *pl, int np, const wfs_pt_t *p, double *h) {
    int found = 0;
    double best = 0.0;
    for (int i = 0; i < np; i++) {
        if (pl[i].bounded && (p->x < pl[i].lo[0] || p->x > pl[i].hi[0] ||
                              p->y < pl[i].lo[1] || p->y > pl[i].hi[1])) {
            continue;
        }
        const double hh = plane_get_height(&pl[i], p);
        if (hh >= -2.0 * WFS_PLANE_TOL_M && (!found || hh < best)) {
            best = hh;
            found = 1;
        }
    }
    *h = best;
    return found;
}

/* How many planes the search may return. With a place table: one for each place that is not a
 * zone, so that the search finds the table's surfaces and, as a rule, discovers none: a big flat
 * top (a chest, a shoulder, a hand held flat) is no table, and a discovered plane would take its
 * points out of the cloud. Without a table, all the planes the search can find. */
static int plane_budget(const wfs_frame_in_t *in) {
    int cap = 0;
    for (uint32_t i = 0; in->places != NULL && i < in->n_places && cap < WFS_PLANE_CAP; i++) {
        cap += in->places[i].is_zone ? 0 : 1;
    }
    return cap > 0 ? cap : WFS_PLANE_MAX;
}

/* Is the bench point within WFS_PERSON_BORDER_PX of the picture's edge (or outside it)? */
static int at_image_border(const wfs_pose_t *inv, const wfs_intrinsics_t *k, int w, int h,
                           const wfs_pt_t *p) {
    const double pb[3] = { p->x, p->y, p->z };
    double pc[3];
    math3d_apply_pose(inv, pb, pc);
    if (!(pc[2] > 0.0)) {
        return 0;
    }
    const double u = k->fx * pc[0] / pc[2] + k->cx, v = k->fy * pc[1] / pc[2] + k->cy;
    return u < WFS_PERSON_BORDER_PX || v < WFS_PERSON_BORDER_PX ||
           u > (double)(w - 1 - WFS_PERSON_BORDER_PX) ||
           v > (double)(h - 1 - WFS_PERSON_BORDER_PX);
}

/* The leftover cloud into the raster: highest point above its support, point count, edge flag. */
static void rasterise(const wfs_frame_in_t *in, const wfs_pt_t *pts, size_t n,
                      const wfs_plane_t *planes, int np, const cutout_t *cut, int ncut,
                      wfs_person_scratch_t *s) {
    wfs_pose_t inv;
    math3d_invert_pose(&in->cam_to_bench, &inv);
    for (size_t i = 0; i < WFS_PERSON_CELLS; i++) {
        s->top[i] = -1.0f;
    }
    memset(s->cnt, 0, sizeof s->cnt);
    memset(s->edge, 0, sizeof s->edge);
    for (size_t i = 0; i < n; i++) {
        double h;
        if (!height_above_support(planes, np, &pts[i], &h) || h < WFS_PERSON_H_MIN_M ||
            is_known(cut, ncut, &pts[i])) {
            continue;
        }
        const double fx = floor(((double)pts[i].x - WFS_PERSON_X0_M) / WFS_PERSON_CELL_M);
        const double fy = floor(((double)pts[i].y - WFS_PERSON_Y0_M) / WFS_PERSON_CELL_M);
        if (!(fx >= 0.0 && fx < WFS_PERSON_NX && fy >= 0.0 && fy < WFS_PERSON_NY)) {
            continue;
        }
        const size_t c = (size_t)fy * WFS_PERSON_NX + (size_t)fx;
        if ((float)h > s->top[c]) {
            s->top[c] = (float)h;
        }
        if (s->cnt[c] < UINT16_MAX) {
            s->cnt[c]++;
        }
        if (at_image_border(&inv, &in->k, in->w, in->h, &pts[i])) {
            s->edge[c] |= EDGE_BIT;
        }
    }
}

/* Flood fill (8 neighbours) from one occupied cell; the cells of the component are left in
 * queue[0 .. n). Returns n. */
static uint32_t flood(wfs_person_scratch_t *s, size_t start) {
    uint32_t head = 0, tail = 0;
    s->queue[tail++] = (uint32_t)start;
    s->edge[start] |= SEEN_BIT;
    while (head < tail) {
        const uint32_t c = s->queue[head++];
        const int ix = (int)(c % WFS_PERSON_NX), iy = (int)(c / WFS_PERSON_NX);
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                const int jx = ix + dx, jy = iy + dy;
                if ((dx == 0 && dy == 0) || jx < 0 || jx >= WFS_PERSON_NX || jy < 0 ||
                    jy >= WFS_PERSON_NY) {
                    continue;
                }
                const size_t j = (size_t)jy * WFS_PERSON_NX + (size_t)jx;
                if (s->cnt[j] >= WFS_PERSON_CELL_MIN_PTS && !(s->edge[j] & SEEN_BIT)) {
                    s->edge[j] |= SEEN_BIT;
                    s->queue[tail++] = (uint32_t)j;
                }
            }
        }
    }
    return tail;
}

/* Measures the n cells in queue: centroid, long and short side along the principal axis. */
static void measure(const wfs_person_scratch_t *s, uint32_t n, wfs_person_t *c) {
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0, syy = 0.0, top = 0.0;
    uint64_t pts = 0;
    uint8_t edge = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t q = s->queue[i];
        const double x = WFS_PERSON_X0_M + ((double)(q % WFS_PERSON_NX) + 0.5) * WFS_PERSON_CELL_M;
        const double y = WFS_PERSON_Y0_M + ((double)(q / WFS_PERSON_NX) + 0.5) * WFS_PERSON_CELL_M;
        sx += x; sy += y; sxx += x * x; sxy += x * y; syy += y * y;
        top = s->top[q] > top ? (double)s->top[q] : top;
        pts += s->cnt[q];
        edge |= (uint8_t)(s->edge[q] & EDGE_BIT);
    }
    const double mx = sx / n, my = sy / n;
    const double cxx = sxx / n - mx * mx, cyy = syy / n - my * my, cxy = sxy / n - mx * my;
    const double th = 0.5 * atan2(2.0 * cxy, cxx - cyy);
    const double ax = cos(th), ay = sin(th);
    double a0 = 1e9, a1 = -1e9, b0 = 1e9, b1 = -1e9;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t q = s->queue[i];
        const double x = WFS_PERSON_X0_M + ((double)(q % WFS_PERSON_NX) + 0.5) * WFS_PERSON_CELL_M;
        const double y = WFS_PERSON_Y0_M + ((double)(q / WFS_PERSON_NX) + 0.5) * WFS_PERSON_CELL_M;
        const double a = (x - mx) * ax + (y - my) * ay, b = -(x - mx) * ay + (y - my) * ax;
        a0 = a < a0 ? a : a0; a1 = a > a1 ? a : a1;
        b0 = b < b0 ? b : b0; b1 = b > b1 ? b : b1;
    }
    c->length_m = a1 - a0 + WFS_PERSON_CELL_M;
    c->width_m = b1 - b0 + WFS_PERSON_CELL_M;
    c->axis[0] = ax;
    c->axis[1] = ay;
    if (c->width_m > c->length_m) {                     /* the long side is the axis */
        const double t = c->length_m;
        c->length_m = c->width_m;
        c->width_m = t;
        c->axis[0] = -ay;
        c->axis[1] = ax;
    }
    c->centre[0] = mx;
    c->centre[1] = my;
    c->top_m = top;
    c->area_m2 = (double)n * WFS_PERSON_CELL_M * WFS_PERSON_CELL_M;
    c->pts = (uint32_t)(pts * WFS_PERSON_STRIDE * WFS_PERSON_STRIDE);
    c->at_edge = (uint8_t)(edge ? 1 : 0);
    c->kind = (uint32_t)person_classify(c);
}

/* Keeps the lim biggest components in out, biggest first. Returns the new count. */
static int keep(wfs_person_t *out, int count, int lim, const wfs_person_t *c) {
    int at = count;
    if (count == lim) {
        if (out[count - 1].area_m2 >= c->area_m2) {
            return count;                               /* smaller than all of those kept */
        }
        at = count - 1;                                 /* it takes the place of the smallest */
    } else {
        count++;
    }
    while (at > 0 && out[at - 1].area_m2 < c->area_m2) {
        out[at] = out[at - 1];
        at--;
    }
    out[at] = *c;
    return count;
}

int person_find(const wfs_frame_in_t *in, const wfs_object_t *known, uint32_t n_known,
                wfs_person_scratch_t *s, wfs_person_t *out, int max) {
    if (in == NULL || s == NULL || out == NULL || max < 1 || in->depth_mm == NULL ||
        frame_check_dims(in->w, in->h, in->rgb_stride) != WFS_FRAME_OK ||
        !intrinsics_ok(&in->k, in->w, in->h)) {
        return -1;
    }
    const int lim = max < WFS_PERSON_MAX ? max : WFS_PERSON_MAX;
    size_t n = backproject_depth_image(in->depth_mm, in->w, in->h, &in->k, &in->cam_to_bench,
                                       WFS_PERSON_STRIDE, s->pts,
                                       sizeof s->pts / sizeof s->pts[0]);
    if (in->arm_q != NULL) {
        wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
        const int nc = frame_arm_capsules(in->arm_q, caps, WFS_FRAME_ARM_NCAPS);
        n = armmask_remove_points(s->pts, n, caps, (size_t)nc);
    }
    const int np = plane_find_supports_known(s->pts, &n, in->places, in->n_places, in->seed,
                                             s->planes, plane_budget(in));
    if (np <= 0) {
        return 0;                                       /* no support: nothing to stand above */
    }
    cutout_t cut[WFS_MAX_OBJECTS];
    const int ncut = cutouts_of(known, n_known, cut);
    rasterise(in, s->pts, n, s->planes, np, cut, ncut, s);
    int count = 0;
    for (size_t c = 0; c < WFS_PERSON_CELLS; c++) {
        if (s->cnt[c] < WFS_PERSON_CELL_MIN_PTS || (s->edge[c] & SEEN_BIT)) {
            continue;
        }
        wfs_person_t comp;
        memset(&comp, 0, sizeof comp);
        const uint32_t cells = flood(s, c);
        measure(s, cells, &comp);
        if (comp.area_m2 >= WFS_PERSON_MIN_AREA_M2) {
            count = keep(out, count, lim, &comp);
        }
    }
    return count;
}
