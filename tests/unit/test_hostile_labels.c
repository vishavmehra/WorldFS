// SOURCES: qnx/eyes/pipeline.c qnx/eyes/handpub.c qnx/eyes/hand.c qnx/eyes/thumbpub.c qnx/eyes/thumb.c qnx/eyes/jpeg_enc.c qnx/eyes/jpeg_enc_tab.c qnx/eyes/label_cache.c qnx/eyes/label_accept.c qnx/eyes/labeler.c qnx/eyes/rgbrec.c qnx/eyes/frame_rgb.c qnx/eyes/plane_ray.c qnx/eyes/framerec.c qnx/eyes/sanitize.c qnx/eyes/frame.c qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/color.c qnx/eyes/crop.c qnx/eyes/detect.c qnx/eyes/coproc_client.c qnx/eyes/coproc_detect.c qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/sockline.c qnx/plan/kin.c qnx/common/math3d.c tests/synth/synth.c tests/synth/scene.c qnx/scene/world.c qnx/scene/places.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/verify.c qnx/scene/names.c
/* tests/unit/test_hostile_labels.c -- SEC: a label comes from a model on another machine, so it is
 * untrusted text, and it ends up as a directory name under /world, a line of the names file and a
 * by-class entry. This drives HOSTILE bytes through the real path, with nothing between the layers
 * replaced but the OS (socket, clock, arm pose, pulse):
 *
 *   coprocessor reply text -> eyes_labeler_job (parse, label_accept, sanitize) -> label cache
 *   -> eyes_run_frame (attach to the cluster record) -> wfs_cluster_block_t
 *   -> scene_world_frame (tracker, names_assign) -> scene image and the names file text
 *
 * For every hostile reply the invariants are: no record, object name, class or names-file line
 * carries a path separator, "..", a control byte, a byte above 0x7e, an upper case letter, a
 * reserved name or more than the allowed length; the names file has exactly one line per name
 * (nothing was injected), parses back, and the object stands in the scene under a valid name
 * (an unusable label means "unknown.N", never a refused or missing object). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/eyes/eyes_priv.h"
#include "../../qnx/eyes/frame.h"
#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/scene.h"
#include "../synth/scene.h"
#include "ut.h"

#define W WFS_CAM_W
#define H WFS_CAM_H

static eyes_ctx_t g_ctx;                          /* about 1.4 MB: static */
static wfs_cluster_block_t g_clusters, g_blk;
static synth_scene_t g_world;
static uint16_t g_depth[W * H];
static uint8_t g_ids[W * H];
static uint8_t g_rgb[W * H * 3];
static eyes_frame_t g_frame;
static scene_world_t g_w;
static char g_names_text[WFS_NAMES_FILE_MAX];

static const double ARM_Q[WFS_ARM_NJOINTS] = { 0.9, 0.2, 0.0, -1.9, 0.0, 2.0, 0.785 };

/* The seams the OS fills on the target (loop.c). */
int eyes_arm_pose_read(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS], uint64_t *t_pose_ns) {
    (void)c;
    memcpy(q, ARM_Q, sizeof ARM_Q);
    *t_pose_ns = g_net.now_ns - 1000000ULL;
    return 0;
}

void eyes_pulse_scene(eyes_ctx_t *c) { (void)c; }

static void build_world(void) {
    wfs_capsule_t caps[WFS_FRAME_ARM_NCAPS];
    synth_scene_spec_t sp = { 3, 3, 1, 0.15, -0.15, NULL, 0, 1.0 };
    sp.narm = frame_arm_capsules(ARM_Q, caps, WFS_FRAME_ARM_NCAPS);
    sp.arm = caps;
    CHECK_EQ_INT(synth_scene_build(&sp, &g_world), 0);
    synth_render_depth(g_depth, g_ids, W, H, &SYNTH_K, &g_world.cam, g_world.prims, g_world.nprims,
                       0.0, 1);
    synth_paint_rgb(g_rgb, g_ids, W, H, g_world.color, g_world.nprims,
                    (const uint8_t[3]){ 255, 0, 255 });
}

static void reset(void) {
    script_net_reset();
    memset(&g_ctx, 0, sizeof g_ctx);
    pthread_mutex_init(&g_ctx.lock, NULL);
    pthread_cond_init(&g_ctx.cv, NULL);
    eyes_cache_init(&g_ctx.cache);
    memset(&g_clusters, 0, sizeof g_clusters);
    g_clusters.version = WFS_CLUSTER_VERSION;
    g_ctx.out = &g_clusters;
    g_ctx.host = "10.0.2.2";
    g_ctx.coproc_port = 47004;
    g_ctx.scene_coid = -1;
    g_net.step_ns = 1000;
    memset(&g_frame, 0, sizeof g_frame);
    g_frame.rec.has_depth = 1;
    g_frame.rec.hdr.width = W;
    g_frame.rec.hdr.height = H;
    g_frame.rec.hdr.fx = (float)SYNTH_K.fx;
    g_frame.rec.hdr.fy = (float)SYNTH_K.fy;
    g_frame.rec.hdr.cx = (float)SYNTH_K.cx;
    g_frame.rec.hdr.cy = (float)SYNTH_K.cy;
    g_frame.rec.hdr.cam_pose = g_world.cam;
    g_frame.rec.hdr.seq = 5;
    g_frame.depth_mm = g_depth;
    g_frame.rgb = g_rgb;
}

/* A byte is allowed in anything that can become a file name, a class or a names-file token. */
static int token_ok(const char *s, size_t max) {
    size_t n = strnlen(s, max + 1);
    if (n > max) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return 0;
    }
    return 1;
}

/* One hostile reply for item 0, the others unanswered ("NONE"). Returns 1 when an object came out
 * of the whole path and every invariant held. `expect_label` says whether the record must carry
 * some label (1), none (0), or either (-1). */
static void run_one(const char *hostile, int expect_label) {
    char reply[512];
    int fd = -1;
    reset();
    eyes_run_frame(&g_ctx, &g_frame);                       /* unknown objects go to the labeler */
    CHECK_EQ_INT(g_ctx.job_ready, 1);
    int n = g_ctx.job_n;
    CHECK_EQ_INT(n, g_world.nobj);
    if (n != g_world.nobj) return;
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        uint32_t id = g_ctx.job_item[i].id;
        if (i == 0) {
            len += (size_t)snprintf(reply + len, sizeof reply - len, "OK %u %s 0.9 0 -\n", id,
                                    hostile);
        } else {
            len += (size_t)snprintf(reply + len, sizeof reply - len, "NONE %u\n", id);
        }
    }
    script_net_script(reply, len);
    eyes_labeler_job(&g_ctx, &fd, n);
    CHECK_EQ_INT(g_ctx.job_ready, 0);
    g_frame.rec.hdr.seq = 6;
    eyes_run_frame(&g_ctx, &g_frame);                       /* the answer reaches the records */
    CHECK_EQ_INT(g_clusters.n, g_world.nobj);

    int labelled = 0;
    for (uint32_t i = 0; i < g_clusters.n; i++) {
        const char *l = g_clusters.rec[i].label;
        CHECK(l[0] == '\0' || token_ok(l, WFS_LABEL_MAX));
        CHECK(memchr(l, '\0', WFS_CLASS_LEN) != NULL);      /* terminated inside its field */
        if (l[0] != '\0') labelled++;
    }
    if (expect_label == 1) CHECK_EQ_INT(labelled, 1);
    if (expect_label == 0) CHECK_EQ_INT(labelled, 0);
    CHECK(labelled <= 1);

    /* the scene: the record repeated at 20 Hz for the 3.5 s the boot-name window needs */
    scene_world_init(&g_w);
    static wfs_place_t none[1];
    char why[64];
    CHECK_EQ_INT(scene_world_set_places(&g_w, none, 0, why, sizeof why), 0);
    scene_world_start(&g_w);
    g_blk = g_clusters;
    uint64_t t = 1000000000ULL;
    for (int k = 0; k < 75; k++) {
        t += 50000000ULL;
        g_blk.t_frame_ns = t;
        (void)scene_world_frame(&g_w, &g_blk, NULL, t);
    }
    CHECK_EQ_INT(scene_world_build(&g_w), 0);
    CHECK_EQ_INT(g_w.image.n_objects, g_world.nobj);        /* nothing was refused or dropped */
    int usable = 0;
    for (uint32_t i = 0; i < g_w.image.n_objects; i++) {
        const wfs_object_t *o = &g_w.image.objects[i];
        CHECK(sanitize_name_ok(o->name, WFS_NAME_LEN - 1));
        CHECK(!sanitize_is_reserved(o->name));
        CHECK(memchr(o->name, '\0', sizeof o->name) != NULL);
        CHECK(o->cls[0] == '\0' || token_ok(o->cls, WFS_LABEL_MAX));
        for (uint32_t j = 0; j < i; j++) {                  /* names are unique: nothing shadowed */
            CHECK(strcmp(o->name, g_w.image.objects[j].name) != 0);
        }
        if (o->cls[0] != '\0') usable++;
    }
    if (expect_label == 0) CHECK_EQ_INT(usable, 0);

    /* the names file: one line per name, nothing injected, and it parses back */
    int nl = names_format(&g_w.names, g_names_text, sizeof g_names_text);
    CHECK(nl > 0);
    if (nl <= 0) return;
    int lines = 0;
    for (int i = 0; i < nl; i++) if (g_names_text[i] == '\n') lines++;
    wfs_name_table_t empty;
    char head[WFS_NAMES_FILE_MAX];
    names_init(&empty);
    int hn = names_format(&empty, head, sizeof head);
    int head_lines = 0;
    for (int i = 0; i < hn; i++) if (head[i] == '\n') head_lines++;
    CHECK_EQ_INT(lines, head_lines + (int)g_w.names.n);       /* one line per name, none injected */
    for (int i = 0; i < nl; i++) {
        unsigned char c = (unsigned char)g_names_text[i];
        CHECK(c == '\n' || (c >= 0x20 && c <= 0x7e));
    }
    wfs_name_table_t back;
    int err_line = 0;
    names_init(&back);
    CHECK_EQ_INT(names_parse(&back, g_names_text, (size_t)nl, &err_line), (int)g_w.names.n);
    CHECK_EQ_INT(back.n, g_w.names.n);
    CHECK_EQ_INT(g_w.names.n, g_world.nobj);
}

static void test_hostile_replies(void) {
    static const struct { const char *label; int expect; } cases[] = {
        { "gear", 1 },                                 /* control: the plain case still works */
        { "../../etc/passwd", -1 },
        { "a/b", -1 },
        { "/etc/passwd", -1 },
        { "..", 0 },
        { ".", 0 },
        { "...", 0 },
        { "by-class", -1 },
        { "lost+found", -1 },
        { ".wfs", -1 },
        { "x\x01y", -1 },
        { "\x1b[31mred", -1 },
        { "UPPER", -1 },
        { "\xff\xfe\xfd", 0 },                         /* not UTF-8 */
        { "caf\xc3\xa9", -1 },                         /* valid UTF-8, still not [a-z0-9-] */
        { "\xe2\x80\xae" "gear", -1 },                 /* right-to-left override */
        { "gear;rm", -1 },
        { "gear$(id)", -1 },
        { "%s%s%n", -1 },
        { "a\tb", -1 },
        { "gear\r", -1 },
        { "-gear", -1 },
        { "gear-", -1 },
        { "g--ear", -1 },
        { "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", -1 },
    };
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        run_one(cases[k].label, cases[k].expect);
    }
}

/* A reply that is not even shaped like one: the object is simply not named, nothing else moves. */
static void test_malformed_replies(void) {
    static const char *bad[] = {
        "OK %u gear\n",                                /* fields missing */
        "OK %u gear 9.9 0 -\n",                        /* confidence above 1 */
        "OK %u gear nan 0 -\n",
        "OK %u gear 0.9 0 -\nOK %u gear 0.9 0 -\n",    /* the same id twice */
        "OK 999999 gear 0.9 0 -\n",                    /* an id nobody asked about */
        "OK %u two words 0.9 0 -\n",                   /* a space inside the label */
        "OK %u gear 0.9 0 ../../x\n",                  /* a hostile colour field */
        "GARBAGE\n",
    };
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        char reply[256];
        int fd = -1;
        reset();
        eyes_run_frame(&g_ctx, &g_frame);
        uint32_t id = g_ctx.job_item[0].id;
        int len = snprintf(reply, sizeof reply, bad[k], id, id);
        script_net_script(reply, (size_t)len);
        eyes_labeler_job(&g_ctx, &fd, g_ctx.job_n);
        CHECK_EQ_INT(g_ctx.job_ready, 0);                   /* the mailbox always comes back */
        g_frame.rec.hdr.seq = 6;
        eyes_run_frame(&g_ctx, &g_frame);
        CHECK_EQ_INT(g_clusters.n, g_world.nobj);           /* the objects are still published */
        for (uint32_t i = 0; i < g_clusters.n; i++) {
            const char *l = g_clusters.rec[i].label;
            CHECK(l[0] == '\0' || token_ok(l, WFS_LABEL_MAX));
        }
    }
}

int main(void) {
    build_world();
    test_hostile_replies();
    test_malformed_replies();
    return UT_DONE();
}
