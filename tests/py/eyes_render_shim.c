/* tests/py/eyes_render_shim.c -- the real wfs-eyes frame path and wfs-scene's world, driven from
 * Python over a pipe, for tests/py/test_perception_script.py (host only, not part of the QNX build).
 *
 * What runs is the real code: eyes_run_frame (pipeline.c: geometry, label cache, crops, rate
 * limit), the labeler's own job routine (labeler.c: request line, reply parser, sanitising), the
 * frame record parser and JPEG decoder of intake, and then wfs-scene's world (world.c: tracker,
 * name table, scene model). Only the seams the OS fills are replaced:
 *   - the clock and the arm pose come from the command line of each frame;
 *   - the coprocessor socket is a pipe to Python, which forwards the request bytes to a real
 *     host/coproc/server.py --mode replay and sends the reply line back. The labeler thread is
 *     run in line: its job is settled right after the frame that posted it;
 *   - thumbnails are off (no shared blocks).
 *
 * Commands on stdin, one per line (all numbers decimal):
 *   FIND  <record> <q0> .. <q6>          frame_find_objects only; prints what it found
 *   FRAME <record> <t_ns> <q0> .. <q6>   the whole path: eyes, labeler, scene; prints the scene
 *   QUIT
 * <record> is one frame record as the plant sends it (framerec.h): header, JPEG, raw depth.
 * Replies on stdout, one line each, ending with "END". While a frame is processed the shim may
 * write "ASK <n>\n" and n request bytes, then waits for one stdin line "REPLY <text>" (or
 * "CLOSE": the connection is gone). Not a QNX file: it uses stdio on binary pipes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../../qnx/eyes/eyes_priv.h"
#include "../../qnx/eyes/frame.h"
#include "../../qnx/eyes/intake_colour.h"
#include "../../qnx/eyes/jpeg.h"
#include "../../qnx/eyes/sockio.h"
#include "../../qnx/eyes/thumbpub.h"
#include "../../qnx/scene/scene.h"
#include "../../qnx/tree/places.h"

#define NPIX ((size_t)WFS_CAM_W * (size_t)WFS_CAM_H)

static eyes_ctx_t g_ctx;
static wfs_cluster_block_t g_clusters, g_read;
static scene_world_t g_world;
static volatile wfs_scene_t g_shm;                  /* the block wfs-scene publishes */
static eyes_frame_t g_frame;
static uint8_t g_rec[FRAMEREC_MAX_RECORD_BYTES];
static uint8_t g_rgb[NPIX * 3u];
static jpeg_scratch_t g_jscratch;
static wfs_frame_scratch_t g_scratch;
static wfs_frame_out_t g_out;
static uint8_t g_png[WFS_EYES_CROP_MAX_BYTES];

static uint64_t g_now_ns = 1000000000ULL;
static double g_q[WFS_ARM_NJOINTS];
static uint8_t g_req[WFS_COPROC_REQ_MAX + WFS_EYES_CROP_MAX_BYTES + 64];
static size_t g_req_n;
static char g_reply[WFS_COPROC_REPLY_MAX + 8];
static size_t g_reply_n, g_reply_pos;
static int g_closed;
static int g_asks;
static int g_known;

/* ---- the seams ---------------------------------------------------------------------------- */

uint64_t eyes_now_ns(void) { return g_now_ns; }

int eyes_arm_pose_read(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS], uint64_t *t_pose_ns) {
    (void)c;
    memcpy(q, g_q, sizeof g_q);
    *t_pose_ns = g_now_ns;
    return 0;
}

void eyes_pulse_scene(eyes_ctx_t *c) { (void)c; }

int eyes_thumbs_store(eyes_ctx_t *c, const eyes_frame_t *f, const wfs_detection_t *dets,
                      const frame_detection_t *info, int n, uint64_t t_ns) {
    (void)c; (void)f; (void)dets; (void)info; (void)n; (void)t_ns;
    return 0;
}

int eyes_tcp_connect(const char *host, uint16_t port, uint64_t deadline_ns) {
    (void)host; (void)port; (void)deadline_ns;
    return g_closed ? -1 : 7;
}

void eyes_tcp_close(int fd) { (void)fd; }

int eyes_tcp_send_all(int fd, const void *p, size_t n, uint64_t deadline_ns) {
    (void)fd; (void)deadline_ns;
    if (g_req_n + n > sizeof g_req) return -1;
    memcpy(g_req + g_req_n, p, n);
    g_req_n += n;
    return 0;
}

/* The first read after a request is the exchange with the server: the request goes out, one
 * reply line comes back. The labeler reads it one byte at a time (eyes_tcp_read_line). */
static int exchange(void) {
    printf("ASK %zu\n", g_req_n);
    fwrite(g_req, 1, g_req_n, stdout);
    fflush(stdout);
    g_req_n = 0;
    g_asks++;
    char line[WFS_COPROC_REPLY_MAX + 64];
    if (fgets(line, sizeof line, stdin) == NULL) return -1;
    if (strncmp(line, "REPLY ", 6) != 0) return -1;
    size_t n = strlen(line + 6);
    if (n > 0 && line[6 + n - 1] == '\n') n--;
    if (n + 1 > sizeof g_reply) return -1;
    memcpy(g_reply, line + 6, n);
    g_reply[n++] = '\n';
    g_reply_n = n;
    g_reply_pos = 0;
    return 0;
}

int eyes_tcp_recv_all(int fd, void *p, size_t n, uint64_t deadline_ns) {
    (void)fd; (void)deadline_ns;
    if (g_reply_pos >= g_reply_n && g_req_n > 0 && exchange() != 0) return -1;
    if (n > g_reply_n - g_reply_pos) return -1;
    memcpy(p, g_reply + g_reply_pos, n);
    g_reply_pos += n;
    return 0;
}

/* ---- the frame ---------------------------------------------------------------------------- */

static int load_frame(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return -1;
    size_t n = fread(g_rec, 1, sizeof g_rec, f);
    fclose(f);
    memset(&g_frame, 0, sizeof g_frame);
    if (framerec_parse(g_rec, n, &g_frame.rec) != FRAMEREC_OK) return -2;
    g_frame.jpeg = g_rec + g_frame.rec.jpeg_off;
    g_frame.jpeg_len = g_frame.rec.jpeg_len;
    g_frame.depth_mm = g_frame.rec.has_depth ? (const uint16_t *)(const void *)
                       (g_rec + g_frame.rec.depth_off) : NULL;
    if (eyes_colour_decode(g_frame.jpeg, g_frame.jpeg_len, &g_jscratch, g_rgb, sizeof g_rgb,
                           g_frame.rec.hdr.width, g_frame.rec.hdr.height, g_frame.rec.has_depth,
                           &g_frame.rgb) == EYES_COLOUR_REFUSE) {
        return -3;
    }
    return 0;
}

static void say_obj_line(const wfs_object_t *o, const wfs_place_t *places, uint32_t np) {
    const char *parent = "-";
    for (uint32_t i = 0; i < np; i++) {
        if (places[i].id == o->parent_id) { parent = places[i].name; break; }
    }
    printf("OBJ %u %s %s %u %.4f %.4f %.4f %s %.4f %.4f %.4f %u\n", o->id, o->name, o->cls,
           o->state, o->pose.p[0], o->pose.p[1], o->pose.p[2], parent, o->size[0], o->size[1],
           o->size[2], (unsigned)o->shape);
}

static void say_scene(void) {
    const wfs_scene_t *s = &g_world.image;
    printf("SCENE %u\n", s->n_objects);
    for (uint32_t i = 0; i < s->n_objects; i++) say_obj_line(&s->objects[i], s->places,
                                                              s->n_places);
}

static void say_records(void) {
    printf("RECS %u\n", g_read.n);
    for (uint32_t i = 0; i < g_read.n; i++) {
        const wfs_cluster_rec_t *r = &g_read.rec[i];
        printf("REC %u %.4f %.4f %.4f %.4f %.4f %.4f '%s' %.2f %u\n", r->shape, r->pose.p[0],
               r->pose.p[1], r->pose.p[2], r->size[0], r->size[1], r->size[2], r->label,
               (double)r->confidence, r->npts);
    }
}

static int run_full(const char *path, uint64_t t_ns) {
    int rc = load_frame(path);
    if (rc != 0) return rc;
    g_now_ns = t_ns;
    uint32_t seq0 = atomic_load(&g_clusters.seq);
    eyes_run_frame(&g_ctx, &g_frame);
    if (atomic_load(&g_clusters.seq) == seq0) { printf("NOPUB\n"); return 0; }
    if (g_ctx.job_ready) {                     /* the labeler thread's turn, in line */
        int fd = -1;
        eyes_labeler_job(&g_ctx, &fd, g_ctx.job_n);
    }
    if (wfs_cluster_read(&g_clusters, &g_read) != 0) return -4;
    int named = scene_world_frame(&g_world, &g_read, NULL, t_ns);
    if (scene_world_build(&g_world) != 0) return -5;
    wfs_seqlock_write_scene(&g_shm, &g_world.image);
    printf("NAMED %d\n", named);
    say_records();
    say_scene();
    return 0;
}

static int run_find(const char *path) {
    int rc = load_frame(path);
    if (rc != 0) return rc;
    wfs_frame_in_t in;
    memset(&in, 0, sizeof in);
    const wfs_frame_hdr_t *hd = &g_frame.rec.hdr;
    in.depth_mm = g_frame.depth_mm;
    in.rgb = g_frame.rgb;
    in.w = (int)hd->width;
    in.h = (int)hd->height;
    in.k.fx = hd->fx; in.k.fy = hd->fy; in.k.cx = hd->cx; in.k.cy = hd->cy;
    in.cam_to_bench = hd->cam_pose;
    in.arm_q = g_q;
    in.seed = hd->seq;
    if (g_known) { in.places = g_world.places; in.n_places = g_world.n_places; }
    if (frame_find_objects(&in, &g_scratch, &g_out) != WFS_FRAME_OK) return -6;
    printf("FOUND npoints %u arm_removed %u clusters %u unfit %u planes %d dets %d\n",
           g_out.npoints, g_out.n_arm_removed, g_out.n_clusters, g_out.n_unfit, g_out.nplanes,
           g_out.ndets);
    for (int i = 0; i < g_out.nplanes; i++) {
        const wfs_plane_t *p = &g_out.planes[i];
        printf("PLANE %d n %.3f %.3f %.3f d %.4f\n", i, p->n[0], p->n[1], p->n[2], p->d);
    }
    for (int i = 0; i < g_out.ndets; i++) {
        const wfs_detection_t *d = &g_out.dets[i];
        const frame_detection_t *f = &g_out.info[i];
        size_t png = frame_crop_png(f, g_frame.rgb, (int)hd->width, (int)hd->height, 0, g_png,
                                    sizeof g_png);
        printf("DET %d shape %u pos %.4f %.4f %.4f size %.4f %.4f %.4f npts %u colour '%s' "
               "rgb %u %u %u crop %d %d %d %d png %zu\n", i, d->shape, d->centre[0],
               d->centre[1], d->centre[2], d->size[0], d->size[1], d->size[2], f->fit.npts,
               f->color, d->color_rgb[0], d->color_rgb[1], d->color_rgb[2], f->crop[0],
               f->crop[1], f->crop[2], f->crop[3], png);
        printf("FIT %d res box %.5f cyl %.5f sph %.5f noise %.5f rim circ %.5f rect %.5f "
               "support %d\n", i, f->fit.res_box_m, f->fit.res_cyl_m, f->fit.res_sph_m,
               f->fit.noise_m, f->fit.rim_circ_m, f->fit.rim_rect_m, f->fit.support);
    }
    return 0;
}

static int read_file(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return -1;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return (int)n;
}

static int world_up(const char *places_path, const char *classes_path) {
    static char text[WFS_SCENE_CLASSES_MAX + 8192];
    static wfs_place_t pl[WFS_MAX_PLACES + 1];
    char why[128];
    scene_world_init(&g_world);
    int n = read_file(places_path, text, 8192);
    if (n < 0) return -1;
    places_defaults_t def = { 0, WFS_GID_OPERATOR, 0775 };
    int np = places_parse(text, (size_t)n, &def, pl, WFS_MAX_PLACES + 1, why, sizeof why);
    if (np < 0) { fprintf(stderr, "places: %s\n", why); return -2; }
    if (scene_world_set_places(&g_world, pl, (uint32_t)np, why, sizeof why) != 0) {
        fprintf(stderr, "places refused: %s\n", why);
        return -3;
    }
    n = read_file(classes_path, text, WFS_SCENE_CLASSES_MAX);
    if (n < 0 || scene_world_set_classes(&g_world, text, (size_t)n) != 0) return -4;
    scene_world_start(&g_world);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: eyes_render_shim <places file> <class table csv>\n");
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (world_up(argv[1], argv[2]) != 0) return 3;
    pthread_mutex_init(&g_ctx.lock, NULL);
    pthread_cond_init(&g_ctx.cv, NULL);
    eyes_cache_init(&g_ctx.cache);
    g_ctx.scene_coid = -1;
    wfs_seqlock_init_gate(&g_ctx.scene_gate);
    g_ctx.scene = &g_shm;
    if (scene_world_build(&g_world) != 0) return 3;     /* wfs-scene's first, empty publish */
    wfs_seqlock_write_scene(&g_shm, &g_world.image);
    g_ctx.out = &g_clusters;
    g_ctx.host = "127.0.0.1";
    g_clusters.version = WFS_CLUSTER_VERSION;
    char line[1024];
    while (fgets(line, sizeof line, stdin) != NULL) {
        char cmd[16], path[768];
        unsigned long long t_ns = 0;
        int rc = -9;
        int k;
        if (sscanf(line, "%15s", cmd) != 1) continue;
        if (strcmp(cmd, "QUIT") == 0) break;
        if (strcmp(cmd, "KNOWN") == 0) {
            g_known = atoi(line + 6);
            printf("END\n");
            fflush(stdout);
            continue;
        }
        if (strcmp(cmd, "FRAME") == 0) {
            k = sscanf(line, "FRAME %767s %llu %lf %lf %lf %lf %lf %lf %lf", path, &t_ns, &g_q[0],
                       &g_q[1], &g_q[2], &g_q[3], &g_q[4], &g_q[5], &g_q[6]);
            if (k == 9) rc = run_full(path, t_ns);
        } else if (strcmp(cmd, "FIND") == 0) {
            k = sscanf(line, "FIND %767s %lf %lf %lf %lf %lf %lf %lf", path, &g_q[0], &g_q[1],
                       &g_q[2], &g_q[3], &g_q[4], &g_q[5], &g_q[6]);
            if (k == 8) rc = run_find(path);
        }
        if (rc != 0) printf("ERR %d\n", rc);
        printf("ASKS %d\nEND\n", g_asks);
        fflush(stdout);
    }
    return 0;
}
