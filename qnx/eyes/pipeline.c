/* qnx/eyes/pipeline.c -- one camera frame through lane L3's geometry.
 *
 * frame_find_objects() (frame.h) is the whole chain: back-project, arm mask, planes, clusters,
 * fits, colour, crop box. This file does the I/O around it: the arm pose in, the decoded colour
 * in, the label cache, and the cluster block and the pulse out. The pipeline thread never waits
 * for the coprocessor: unknown objects go to the labeler's mailbox and the frame is published at
 * once, label or not.
 *
 * Frames that cannot be judged are NOT published: without an arm pose the arm's own points would
 * become phantom objects, and without a support plane "no detections" would mean "everything
 * vanished". Silence makes the scene stale, which is the honest state (technical-doc 3.4).
 */
#include <stdio.h>
#include <string.h>

#include "eyes_priv.h"
#include "frame.h"
#include "handpub.h"
#include "rgbrec.h"
#include "sockio.h"
#include "thumbpub.h"

/* CONFIG-REQUEST: tunable, an arm pose older than this is treated as unknown */
#define WFS_EYES_POSE_MAX_AGE_NS  1000000000ULL

/* Static: about 10 MB and 20 KB (frame.h). */
static wfs_frame_scratch_t g_scratch;
static wfs_frame_out_t g_out;
static wfs_cluster_rec_t recs[WFS_MAX_OBJECTS];
/* The site's place table as wfs-scene last published it (places_refresh). */
static wfs_place_t g_places[WFS_MAX_PLACES];
static uint32_t g_nplaces;

static void log_once(int *flag, const char *msg) {
    if (!*flag) { *flag = 1; fprintf(stderr, "wfs-eyes: %s\n", msg); }
}

/* The places of the site (shelf boards, totes, bench), from wfs-scene's block, for the frame's
 * supports (frame.h, plane_find_supports_known). They are fixtures: configuration, not something
 * the camera finds. A shelf board 12 cm wide is far narrower than the 35 cm plane_find_supports
 * needs to tell a support from an object's top, so without the table the objects standing on it
 * are measured against the wrong plane (a gear then fits a sphere) or are lost altogether.
 * A read that fails keeps the last good table; no block, or none that has places, gives 0 and the
 * supports are only discovered, as before. */
static uint32_t places_refresh(eyes_ctx_t *c) {
    int log_now = 0;
    if (c->scene == NULL) return g_nplaces;
    if (wfs_seqlock_read_checked(&c->scene_gate, c->scene, &c->scene_copy, eyes_now_ns(),
                                 &log_now) == 0) {
        g_nplaces = c->scene_copy.n_places < WFS_MAX_PLACES ? c->scene_copy.n_places
                                                            : WFS_MAX_PLACES;
        memcpy(g_places, c->scene_copy.places, g_nplaces * sizeof g_places[0]);
    }
    if (log_now) fprintf(stderr, "wfs-eyes: the scene block has another version, no places\n");
    return g_nplaces;
}

/* The arm's joint angles, 0, or -1 when they are unknown (the frame is dropped). */
static int arm_pose(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS]) {
    static int logged;
    uint64_t t_pose = 0;
    if (eyes_arm_pose_read(c, q, &t_pose) != 0 ||
        eyes_now_ns() > t_pose + WFS_EYES_POSE_MAX_AGE_NS) {
        log_once(&logged, "arm pose unknown, frames are dropped until wfs-safety publishes it");
        return -1;
    }
    logged = 0;
    return 0;
}

static const char *shape_word(uint32_t shape) {
    switch (shape) {                                    /* the words coproc_format_label accepts */
        case SHAPE_BOX:      return "box";
        case SHAPE_CYLINDER: return "cylinder";
        case SHAPE_SPHERE:   return "sphere";
        default:             return NULL;
    }
}

/* d and info are the same detection: the tracker's record and what it has no field for. */
static void make_record(wfs_cluster_rec_t *r, const wfs_detection_t *d,
                        const frame_detection_t *info) {
    memset(r, 0, sizeof *r);
    r->shape = info->fit.shape;
    r->npts = info->fit.npts;
    memcpy(r->size, info->fit.size, sizeof r->size);
    r->pose = info->fit.pose;
    r->residual_m = info->fit.residual_m;
    if (info->has_color) {
        memcpy(r->color_rgb, d->color_rgb, sizeof r->color_rgb);
        r->has_color = 1;
    }
}

/* Build one job item for detection d: crop, shape word, colour word, full extents, request id.
 * -1 when the object cannot be asked about (no colour, no crop that fits, a shape the protocol
 * has no word for). */
static int fill_item(eyes_job_item_t *it, const eyes_frame_t *f, const frame_detection_t *d,
                     uint32_t slot) {
    const char *cls = shape_word(d->fit.shape);
    if (cls == NULL || !d->has_color || d->color[0] == '\0' || f->rgb == NULL) return -1;
    if (coproc_sizes_from_shape(d->fit.shape, d->fit.size, it->full_m) != 0) return -1;
    int w = (int)f->rec.hdr.width, h = (int)f->rec.hdr.height;
    it->png_len = frame_crop_png(d, f->rgb, w, h, 3 * w, it->png, sizeof it->png);
    if (it->png_len == 0) return -1;
    snprintf(it->cls, sizeof it->cls, "%s", cls);
    snprintf(it->color, sizeof it->color, "%s", d->color);
    it->key.shape = d->fit.shape;
    memcpy(it->key.size, d->fit.size, sizeof it->key.size);
    memcpy(it->key.pos, d->fit.pose.p, sizeof it->key.pos);
    /* ids are 1..WFS_COPROC_ID_MAX; one frame uses WFS_COPROC_BATCH consecutive ones */
    it->id = 1u + (uint32_t)(((uint64_t)f->rec.hdr.seq * WFS_COPROC_BATCH + slot) %
                             WFS_COPROC_ID_MAX);
    return 0;
}

/* Fill known labels; collect up to WFS_COPROC_BATCH unknown objects for one coprocessor job. The
 * cheap reasons not to ask (no colour, no crop that fits) are checked BEFORE the rate limit is
 * charged, so an object that can never be asked about does not use up the questions. */
static void attach_labels(eyes_ctx_t *c, const eyes_frame_t *f, uint32_t nrec) {
    uint64_t now = eyes_now_ns();
    int n = 0;
    pthread_mutex_lock(&c->lock);
    for (uint32_t i = 0; i < nrec; i++) {
        wfs_cluster_rec_t *r = &recs[i];
        const frame_detection_t *d = &g_out.info[i];
        eyes_cache_entry_t *e = eyes_cache_match(&c->cache, r->shape, r->size, r->pose.p);
        if (e != NULL && e->state == CACHE_ANSWERED) {
            snprintf(r->label, sizeof r->label, "%s", e->cls);
            r->confidence = e->confidence;
        } else if ((e == NULL || eyes_cache_retry_due(e, now)) && !c->job_ready &&
                   n < WFS_COPROC_BATCH && fill_item(&c->job_item[n], f, d, (uint32_t)n) == 0 &&
                   eyes_cache_rate_ok(&c->cache, now)) {
            if (e == NULL) {
                (void)eyes_cache_claim(&c->cache, r->shape, r->size, r->pose.p, now);
            } else {
                e->state = CACHE_PENDING;               /* ask again about the failed one */
                e->t_ns = now;
            }
            n++;
        }
    }
    if (n > 0) {
        c->job_n = n;
        c->job_ready = 1;
        pthread_cond_signal(&c->cv);
    }
    pthread_mutex_unlock(&c->lock);
}

/* A frame without depth: the whole picture goes to the model (DETECT) and its boxes are cast onto
 * the desk (rgbrec.h). The connection belongs to this thread, apart from the labeler's. Blocks
 * for one round trip (WFS_COPROC_TIMEOUT_MS at most); frames queue in the TCP buffer meanwhile
 * and the scene goes stale if the server is slow, which is the honest state. Returns the number
 * of records, or -1 when the frame is not to be published (no connection, no answer). */
static int rgb_frame(eyes_ctx_t *c, const eyes_frame_t *f, uint32_t cap) {
    static int fd = -1, logged;
    static uint64_t next_try_ns;
    static wfs_coproc_det_t dets[WFS_COPROC_DET_MAX];
    uint64_t now = eyes_now_ns();
    if (fd < 0) {
        if (now < next_try_ns) return -1;
        next_try_ns = now + (uint64_t)WFS_EYES_RECONNECT_S * 1000000000ULL;
        fd = eyes_coproc_connect(c->host, c->coproc_port);
        if (fd < 0) {
            log_once(&logged, "no depth and no coprocessor: frames are not published");
            return -1;
        }
    }
    int n = 0;
    uint32_t id = 1u + f->rec.hdr.seq % WFS_COPROC_ID_MAX;
    int rc = eyes_coproc_detect(fd, id, f, dets, WFS_COPROC_DET_MAX, &n);
    if (rc == EYES_DETECT_FAIL) {
        eyes_tcp_close(fd);                         /* a bad reply leaves the stream unusable */
        fd = -1;
        return -1;
    }
    logged = 0;
    if (rc == EYES_DETECT_NONE) return -1;          /* the model gave no answer: say nothing */
    static const wfs_desk_rect_t desk = { WFS_EYES_DESK_X0_M, WFS_EYES_DESK_Y0_M,
                                          WFS_EYES_DESK_X1_M, WFS_EYES_DESK_Y1_M };
    return (int)eyes_rgb_records(&f->rec, dets, n, WFS_EYES_DESK_Z_M, &desk, recs, cap);
}

/* Runs the geometry; 0 with g_out filled, or -1 when the frame is not to be published. */
static int find_objects(eyes_ctx_t *c, const eyes_frame_t *f) {
    static int logged_chain, logged_plane;
    double q[WFS_ARM_NJOINTS];
    if (arm_pose(c, q) != 0) return -1;
    const wfs_frame_hdr_t *hd = &f->rec.hdr;
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    in.depth_mm = f->depth_mm;
    in.rgb = f->rgb;                                /* NULL: no colour, so no names asked */
    in.rgb_stride = 0;                              /* 3 * w */
    in.w = (int)hd->width;
    in.h = (int)hd->height;
    in.k.fx = hd->fx;
    in.k.fy = hd->fy;
    in.k.cx = hd->cx;
    in.k.cy = hd->cy;
    in.cam_to_bench = hd->cam_pose;
    in.arm_q = q;
    in.n_places = places_refresh(c);                /* 0: the supports are only discovered */
    in.places = in.n_places > 0 ? g_places : NULL;
    in.seed = hd->seq;
    eyes_hand_frame(&in, eyes_now_ns());            /* a hand in view: the verdict of this frame */
    if (frame_find_objects(&in, &g_scratch, &g_out) != WFS_FRAME_OK) {
        log_once(&logged_chain, "geometry refused the frame (voxel table full or bad size)");
        return -1;
    }
    logged_chain = 0;
    if (g_out.nplanes == 0) {
        log_once(&logged_plane, "no support plane in view, frames are not published");
        return -1;
    }
    logged_plane = 0;
    return 0;
}

void eyes_run_frame(eyes_ctx_t *c, const eyes_frame_t *f) {
    uint64_t t_ns = eyes_now_ns();                  /* the scene's time base, not the plant's */
    uint32_t nrec = 0;
    if (!frame_has_depth(&f->rec)) {
        /* The model's boxes carry their own label: no LABEL exchange for these. */
        int n = rgb_frame(c, f, WFS_MAX_OBJECTS);
        if (n < 0) return;
        wfs_cluster_publish(c->out, t_ns, recs, (uint32_t)n);
        eyes_pulse_scene(c);
        return;
    }
    if (find_objects(c, f) != 0) return;
    for (int i = 0; i < g_out.ndets && nrec < WFS_MAX_OBJECTS; i++) {
        make_record(&recs[nrec], &g_out.dets[i], &g_out.info[i]);
        nrec++;
    }
    attach_labels(c, f, nrec);
    wfs_cluster_publish(c->out, t_ns, recs, nrec);
    eyes_pulse_scene(c);
    /* After the pulse, so the scene does not wait for the encoder: a thumbnail lags its frame by
     * the time it takes to encode and is matched against the scene as published until then. A
     * frame without colour or without objects stores none. */
    (void)eyes_thumbs_store(c, f, g_out.dets, g_out.info, (int)nrec, t_ns);
}
