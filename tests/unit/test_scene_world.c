// SOURCES: qnx/scene/world.c qnx/scene/places.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/verify.c qnx/scene/names.c qnx/eyes/sanitize.c
/* tests/unit/test_scene_world.c -- wfs-scene's world (world.c, places.c): everything main.c does
 * that is not an OS call. Covers
 *   - the places file parser (a hostile or broken file is skipped line by line, never half read);
 *   - cluster frames in, scene out: the tracker confirms, the name table names, the object stands
 *     on its shelf, and carries the camera's own "last seen" time (staleness, N4);
 *   - a hostile label reaching the scene (defence in depth: wfs-eyes sanitises first);
 *   - VERIFY parked and answered (verify-after-move, N3): confirmed, slipped, lost, unknown id,
 *     no free slot; the reply carries where the camera has the object;
 *   - RENAME and SETATTR, with the same refusals as the tree's checks (I-11).
 * Time is the test's own clock, in nanoseconds, passed in like main.c passes CLOCK_MONOTONIC. */
#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/scene.h"
#include "ut.h"

#define MS        1000000ULL
#define FRAME_MS  50ULL
#define T0        (1000ULL * MS)
#define SHELF     1u
#define BENCH     2u
#define BOX_Z     0.215          /* a 3 cm box standing on the shelf top at z = 0.20 */

static scene_world_t  g_w;       /* about 0.4 MB: static */
static wfs_cluster_block_t g_blk;
static uint64_t g_t;             /* the test clock: the time of the last frame given */

static const char PLACES[] =
    "# the site\n"
    "place 1 0 shelf 0.40 0.30 0.20 0.50 0.30 20 0 0\n"
    "place 2 0 bench 0.40 -0.30 0.10 0.50 0.30 20 0 0   # trailing comment\n";

static void world_up(void) {
    static wfs_place_t pl[WFS_MAX_PLACES + 1];
    char why[128];
    scene_world_init(&g_w);
    int n = scene_places_parse(PLACES, sizeof PLACES - 1, pl, WFS_MAX_PLACES + 1);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, (uint32_t)n, why, sizeof why), 0);
    scene_world_start(&g_w);
    memset(&g_blk, 0, sizeof g_blk);
    g_blk.version = WFS_CLUSTER_VERSION;
    g_t = T0;
}

static void rec(uint32_t i, double x, double y, double z, const char *label) {
    wfs_cluster_rec_t *r = &g_blk.rec[i];
    memset(r, 0, sizeof *r);
    r->shape = SHAPE_BOX;
    r->size[0] = r->size[1] = 0.04;
    r->size[2] = 0.03;
    r->pose.p[0] = x;
    r->pose.p[1] = y;
    r->pose.p[2] = z;
    r->pose.q[0] = 1.0;
    snprintf(r->label, sizeof r->label, "%s", label);
    r->confidence = label[0] != '\0' ? 0.9f : 0.0f;
}

/* One frame at the next 50 ms step with the first n records of g_blk. */
static int frame(uint32_t n) {
    g_t += FRAME_MS * MS;
    g_blk.t_frame_ns = g_t;
    g_blk.n = n;
    int rc = scene_world_frame(&g_w, &g_blk, NULL, g_t);
    CHECK(scene_world_build(&g_w) == 0);
    return rc;
}

static void frames(uint32_t n, uint32_t count) {
    for (uint32_t k = 0; k < count; k++) frame(n);
}

/* Enough frames for the track to confirm and the 3 s boot-name window to close. */
static void settle_names(uint32_t n) { frames(n, 70); }

static const wfs_object_t *find_obj(const char *name) {
    for (uint32_t i = 0; i < g_w.image.n_objects; i++) {
        if (strcmp(g_w.image.objects[i].name, name) == 0) return &g_w.image.objects[i];
    }
    return NULL;
}

/* ---- the places file ---------------------------------------------------------------------- */

static void test_places_parser(void) {
    wfs_place_t out[8];
    const char *good = "place 7 0 shelf 0.4 0.3 0.2 0.5 0.3 20 0 0\n";
    CHECK_EQ_INT(scene_places_parse(good, strlen(good), out, 8), 1);
    CHECK_EQ_INT(out[0].id, 7);
    CHECK_STR_EQ(out[0].name, "shelf");
    CHECK_NEAR(out[0].pose.p[2], 0.2, 1e-12);
    CHECK_NEAR(out[0].pose.q[0], 1.0, 0.0);
    CHECK_NEAR(out[0].load_limit_kg, 20.0, 0.0);
    CHECK_EQ_INT(out[0].mode, WFS_SCENE_PLACE_MODE);
    CHECK_EQ_INT(out[0].gid, WFS_GID_OPERATOR);

    /* No newline at the end, and CRLF line ends. */
    const char *crlf = "place 1 0 a 0 0 0 1 1 0 1 0\r\nplace 2 1 b 0 0 0 1 1 0 0 1";
    CHECK_EQ_INT(scene_places_parse(crlf, strlen(crlf), out, 8), 2);
    CHECK_EQ_INT(out[0].is_container, 1);
    CHECK_EQ_INT(out[1].is_zone, 1);
    CHECK_EQ_INT(out[1].parent_id, 1);

    /* Lines that are not places: skipped, the good one after them still read. */
    const char *junk =
        "\n"
        "   \n"
        "# place 5 0 hidden 0 0 0 1 1 0 0 0\n"
        "place 5 0 short 0 0 0 1 1\n"                    /* too few fields */
        "place 0 0 zero 0 0 0 1 1 0 0 0\n"               /* id 0 is no id */
        "place 6 0 nanpose nan 0 0 1 1 0 0 0\n"          /* a pose must be finite */
        "place 6 0 infext 0 0 0 inf 1 0 0 0\n"
        "thing 6 0 x 0 0 0 1 1 0 0 0\n"
        "place 9 0 ok 0 0 0 1 1 0 0 0\n";
    CHECK_EQ_INT(scene_places_parse(junk, strlen(junk), out, 8), 1);
    CHECK_EQ_INT(out[0].id, 9);

    /* A line over 255 bytes is skipped as one line, not read as two: its tail looks like a place. */
    char big[600];
    int len = snprintf(big, sizeof big, "# %0250d place 3 0 tail 0 0 0 1 1 0 0 0\n"
                                         "place 4 0 next 0 0 0 1 1 0 0 0\n", 0);
    CHECK(len > 256);
    CHECK_EQ_INT(scene_places_parse(big, (size_t)len, out, 8), 1);
    CHECK_EQ_INT(out[0].id, 4);

    /* A name token longer than a name is cut at 47, never past the buffer. */
    char longname[400];
    len = snprintf(longname, sizeof longname,
                   "place 1 0 %0100d 0 0 0 1 1 0 0 0\n", 0);
    CHECK_EQ_INT(scene_places_parse(longname, (size_t)len, out, 8), 1);
    CHECK_EQ_INT((long long)strlen(out[0].name), WFS_NAME_LEN - 1);

    /* cap is respected, and an empty text gives none. */
    const char *three = "place 1 0 a 0 0 0 1 1 0 0 0\nplace 2 0 b 0 0 0 1 1 0 0 0\n"
                        "place 3 0 c 0 0 0 1 1 0 0 0\n";
    CHECK_EQ_INT(scene_places_parse(three, strlen(three), out, 2), 2);
    CHECK_EQ_INT(scene_places_parse("", 0, out, 8), 0);
}

/* A hostile place name is parsed (it is one token) and then refused by the start-up check, which
 * does not echo it into the reason. */
static void test_hostile_place_names_refused(void) {
    static wfs_place_t pl[WFS_MAX_PLACES + 1];
    char why[128];
    const char *evil = "place 1 0 ../etc 0 0 0 1 1 0 0 0\nplace 2 0 by-class 0 0 0 1 1 0 0 0\n";
    int n = scene_places_parse(evil, strlen(evil), pl, WFS_MAX_PLACES + 1);
    CHECK_EQ_INT(n, 2);
    scene_world_init(&g_w);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, 1, why, sizeof why), -1);
    CHECK(strstr(why, "..") == NULL && strstr(why, "etc") == NULL);
    scene_world_init(&g_w);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl + 1, 1, why, sizeof why), -1);    /* reserved */
    /* A list longer than the scene holds is refused, not cut. */
    for (uint32_t i = 0; i < WFS_MAX_PLACES + 1; i++) {
        memset(&pl[i], 0, sizeof pl[i]);
        pl[i].id = i + 1;
        snprintf(pl[i].name, sizeof pl[i].name, "p%u", i);
        pl[i].pose.q[0] = 1.0;
    }
    scene_world_init(&g_w);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, WFS_MAX_PLACES + 1, why, sizeof why), -1);
    CHECK_EQ_INT(scene_world_set_places(&g_w, pl, WFS_MAX_PLACES, why, sizeof why), 0);
}

/* ---- frames in, scene out ---------------------------------------------------------------- */

static void test_object_confirmed_named_and_placed(void) {
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    CHECK_EQ_INT(g_w.image.n_objects, 0);
    frames(1, 3);
    CHECK_EQ_INT(g_w.image.n_objects, 0);            /* three sightings: still tentative */
    settle_names(1);
    CHECK_EQ_INT(g_w.image.n_objects, 1);
    const wfs_object_t *o = find_obj("gear");
    CHECK(o != NULL);
    if (o == NULL) return;
    CHECK_STR_EQ(o->cls, "gear");
    CHECK_EQ_INT(o->parent_id, SHELF);               /* it stands on the shelf */
    CHECK_EQ_INT(o->uid, WFS_SCENE_OBJ_UID);
    CHECK_EQ_INT(o->mode, WFS_SCENE_OBJ_MODE);
    CHECK(o->id > BENCH);                            /* object ids lie above every place id */
    CHECK_EQ_INT(g_w.names_dirty, 1);                /* main.c writes the table within 10 s */
    CHECK_EQ_INT(scene_world_save_due(&g_w, g_t, g_t), 0);
    CHECK_EQ_INT(scene_world_save_due(&g_w, g_t + 11000ULL * MS, g_t), 1);
    CHECK_EQ_INT(g_w.image.t_frame_ns == g_t, 1);
}

/* N4: the scene carries, per object, the time the camera last confirmed it. When the camera stops
 * seeing it t_seen_ns stays where it was while t_frame_ns moves on: wfs-tree reads the gap. */
static void test_seen_time_is_per_object(void) {
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    const wfs_object_t *o = find_obj("gear");
    CHECK(o != NULL);
    if (o == NULL) return;
    uint64_t seen = o->t_seen_ns;
    CHECK_EQ_INT(seen == g_t, 1);                    /* seen in the very last frame */
    frames(0, 10);                                   /* ten empty frames: 0.5 s */
    o = find_obj("gear");
    CHECK(o != NULL);
    if (o == NULL) return;
    CHECK_EQ_INT(o->t_seen_ns == seen, 1);
    CHECK_EQ_INT(g_w.image.t_frame_ns == seen + 10 * FRAME_MS * MS, 1);
    CHECK(o->state != ST_RESTING);                   /* not confirmed any more: not "resting" */
    frame(1);                                        /* the camera sees it again */
    o = find_obj("gear");
    CHECK(o != NULL);
    if (o != NULL) CHECK_EQ_INT(o->t_seen_ns == g_t, 1);
}

/* wfs-eyes sanitises a label before it publishes it (label_accept.c). The scene must not depend
 * on that: the tracker and the name table sanitise again, so a record that reaches the block with
 * a hostile label still cannot name a file or a by-class directory outside FS-6. */
static void test_hostile_label_in_cluster_block(void) {
    static const char *evil[] = {
        "../../etc/passwd", "a/b", "..", ".", "by-class", "lost+found", "x\x01y", "UPPER case",
        "\xff\xfe\xfd", "caf\xc3\xa9", "a\nb", "-gear", "gear-", "g--ear", "",
    };
    for (size_t k = 0; k < sizeof evil / sizeof evil[0]; k++) {
        world_up();
        rec(0, 0.40, 0.30, BOX_Z, "");
        /* rec() copies up to WFS_CLASS_LEN-1 bytes; the over-long label is built separately. */
        snprintf(g_blk.rec[0].label, sizeof g_blk.rec[0].label, "%s", evil[k]);
        g_blk.rec[0].confidence = 0.9f;
        settle_names(1);
        CHECK_EQ_INT(g_w.image.n_objects, 1);
        for (uint32_t i = 0; i < g_w.image.n_objects; i++) {
            const wfs_object_t *o = &g_w.image.objects[i];
            CHECK(sanitize_name_ok(o->name, WFS_NAME_LEN - 1));
            CHECK(!sanitize_is_reserved(o->name));
            CHECK(strchr(o->name, '/') == NULL && strstr(o->name, "..") == NULL);
            CHECK(o->cls[0] == '\0' || sanitize_name_ok(o->cls, WFS_LABEL_MAX));
        }
    }
    /* A label with no NUL in its field (a corrupt block) is read as far as the field and no
     * further. */
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "");
    memset(g_blk.rec[0].label, 'a', sizeof g_blk.rec[0].label);
    g_blk.rec[0].confidence = 0.9f;
    settle_names(1);
    CHECK_EQ_INT(g_w.image.n_objects, 1);
    CHECK(strlen(g_w.image.objects[0].name) < WFS_NAME_LEN);
    CHECK(strlen(g_w.image.objects[0].cls) < WFS_CLASS_LEN);
}

/* An object with no label is named unknown.N at once, and takes the model's word when it comes. */
static void test_unknown_then_refined(void) {
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "");
    settle_names(1);
    CHECK_EQ_INT(g_w.image.n_objects, 1);
    CHECK(strncmp(g_w.image.objects[0].name, "unknown", 7) == 0);
    rec(0, 0.40, 0.30, BOX_Z, "washer");
    frames(1, 4);
    CHECK(find_obj("washer") != NULL);
    CHECK_EQ_INT(g_w.image.n_objects, 1);
}

/* ---- VERIFY ------------------------------------------------------------------------------ */

static wfs_msg_verify_req_t vreq(uint32_t id, uint32_t parent, uint32_t req_id) {
    wfs_msg_verify_req_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, WFS_MSG_VERIFY_REQ, req_id);
    r.object_id = id;
    r.expected_parent = parent;
    r.expected.p[0] = 0.40;
    r.expected.p[1] = 0.30;
    r.expected.p[2] = BOX_Z;
    r.expected.q[0] = 1.0;
    return r;
}

/* Gives the object to the gripper and lets it go again, as wfs-ctrl's HOLD pulses do. */
static uint32_t grasp_and_release(void) {
    const wfs_object_t *o = find_obj("gear");
    uint32_t id = o != NULL ? o->id : 0;
    CHECK(id != 0);
    CHECK_EQ_INT(scene_world_hold(&g_w, id | WFS_HOLD_HELD_BIT, NULL, g_t), 0);
    CHECK_EQ_INT(scene_world_hold(&g_w, id, NULL, g_t), 0);
    return id;
}

/* Frames until a parked request is decided, at most `max`. Returns the number settled (0 or 1). */
static int run_until_settled(uint32_t n, uint32_t max, scene_settled_t *out) {
    for (uint32_t k = 0; k < max; k++) {
        frame(n);
        if (scene_world_settle(&g_w, g_t, out, WFS_SCENE_PENDING_MAX) > 0) return 1;
    }
    return 0;
}

static void test_verify_confirmed(void) {
    scene_settled_t done[WFS_SCENE_PENDING_MAX];
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    uint32_t id = grasp_and_release();
    wfs_msg_verify_req_t req = vreq(id, SHELF, 77);
    CHECK_EQ_INT(scene_world_verify(&g_w, 5, &req, g_t), 0);        /* parked: no reply yet */
    CHECK_EQ_INT(scene_world_settle(&g_w, g_t, done, WFS_SCENE_PENDING_MAX), 0);
    CHECK_EQ_INT(run_until_settled(1, 20, done), 1);
    CHECK_EQ_INT(done[0].rcvid, 5);
    CHECK_EQ_INT(done[0].failed, 0);
    CHECK_EQ_INT(done[0].reply.confirmed, 1);
    CHECK_EQ_INT(done[0].reply.actual_parent, SHELF);
    CHECK_NEAR(done[0].reply.actual.p[0], 0.40, 0.02);
    CHECK_EQ_INT(done[0].reply.hdr.type, WFS_MSG_VERIFY_REQ | WFS_MSG_REPLY_BIT);
    CHECK_EQ_INT(done[0].reply.hdr.req_id, 77);
    /* The slot is free again and nothing is answered twice. */
    CHECK_EQ_INT(scene_world_settle(&g_w, g_t + 10000ULL * MS, done, WFS_SCENE_PENDING_MAX), 0);
}

static void test_verify_slipped(void) {
    scene_settled_t done[WFS_SCENE_PENDING_MAX];
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    uint32_t id = grasp_and_release();
    /* The move was meant to end on the bench; the camera has it on the shelf. */
    wfs_msg_verify_req_t req = vreq(id, BENCH, 78);
    req.expected.p[1] = -0.30;
    req.expected.p[2] = 0.115;
    CHECK_EQ_INT(scene_world_verify(&g_w, 6, &req, g_t), 0);
    CHECK_EQ_INT(run_until_settled(1, 60, done), 1);
    CHECK_EQ_INT(done[0].rcvid, 6);
    CHECK_EQ_INT(done[0].failed, 1);
    CHECK_EQ_INT(done[0].reply.confirmed, 0);
    CHECK_EQ_INT(done[0].why, WFS_VERIFY_WHY_SLIPPED);
    CHECK_EQ_INT(done[0].reply.actual_parent, SHELF);                /* where it really is */
    CHECK_NEAR(done[0].reply.actual.p[1], 0.30, 0.02);
}

static void test_verify_lost(void) {
    scene_settled_t done[WFS_SCENE_PENDING_MAX];
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    uint32_t id = grasp_and_release();
    wfs_msg_verify_req_t req = vreq(id, SHELF, 79);
    CHECK_EQ_INT(scene_world_verify(&g_w, 7, &req, g_t), 0);
    /* The camera never sees it again: empty frames until the window closes. */
    CHECK_EQ_INT(run_until_settled(0, 60, done), 1);
    CHECK_EQ_INT(done[0].failed, 1);
    CHECK_EQ_INT(done[0].reply.confirmed, 0);
    CHECK_EQ_INT(done[0].why, WFS_VERIFY_WHY_LOST);
    CHECK(g_t >= T0 + (uint64_t)WFS_VERIFY_TIMEOUT_MS * MS);        /* not before the window */
}

static void test_verify_refusals(void) {
    scene_settled_t done[WFS_SCENE_PENDING_MAX];
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    uint32_t id = find_obj("gear")->id;
    wfs_msg_verify_req_t req = vreq(9999, SHELF, 1);
    CHECK_EQ_INT(scene_world_verify(&g_w, 1, &req, g_t), ENOENT);   /* no such object */
    req = vreq(id, SHELF, 2);
    for (int i = 0; i < WFS_SCENE_PENDING_MAX; i++) {
        CHECK_EQ_INT(scene_world_verify(&g_w, 10 + i, &req, g_t), 0);
    }
    CHECK_EQ_INT(scene_world_verify(&g_w, 20, &req, g_t), EBUSY);   /* every slot is taken */
    wfs_msg_verify_req_t ghost = vreq(9999, SHELF, 3);
    CHECK_EQ_INT(scene_world_verify(&g_w, 21, &ghost, g_t), ENOENT);
    /* Past the window every parked request is answered, none stays parked for ever. */
    int n = scene_world_settle(&g_w, g_t + 10000ULL * MS, done, WFS_SCENE_PENDING_MAX);
    CHECK_EQ_INT(n, WFS_SCENE_PENDING_MAX);
    CHECK_EQ_INT(scene_world_verify(&g_w, 22, &req, g_t), 0);       /* a slot is free again */
}

/* A refused VERIFY is answered as a verify reply with confirmed 0. A status reply would carry the
 * errno at byte 8, where `confirmed` is, and a reader of a verify reply would take it for yes. */
static void test_refusal_is_a_verify_no(void) {
    wfs_msg_verify_reply_t no;
    memset(&no, 0xAA, sizeof no);
    scene_verify_reply_no(&no, 41);
    CHECK_EQ_INT(no.hdr.type, WFS_MSG_VERIFY_REQ | WFS_MSG_REPLY_BIT);
    CHECK_EQ_INT(no.hdr.version, WFS_IPC_VERSION);
    CHECK_EQ_INT(no.hdr.req_id, 41);
    CHECK_EQ_INT(no.confirmed, 0);
    CHECK_EQ_INT(no.actual_parent, 0);
    CHECK_NEAR(no.actual.p[0], 0.0, 0.0);
    wfs_msg_status_t st;
    memset(&st, 0, sizeof st);
    st.err = ENOENT;
    uint32_t as_confirmed;
    memcpy(&as_confirmed, (const unsigned char *)&st + offsetof(wfs_msg_verify_reply_t, confirmed),
           sizeof as_confirmed);
    CHECK(as_confirmed != 0);                    /* the reason the status reply is not used */
}

/* The release time of an earlier move must not start the window of the next one: a grasp ends it. */
static void test_grasp_drops_the_old_release(void) {
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    settle_names(1);
    uint32_t id = grasp_and_release();
    uint64_t t_release = g_t;
    frames(1, 20);                                   /* a second later, still no VERIFY */
    CHECK_EQ_INT(scene_world_hold(&g_w, id | WFS_HOLD_HELD_BIT, NULL, g_t), 0);
    /* the release pulse of this second move is lost; VERIFY arrives */
    wfs_msg_verify_req_t req = vreq(id, SHELF, 5);
    CHECK_EQ_INT(scene_world_verify(&g_w, 3, &req, g_t), 0);
    int found = 0;
    for (int i = 0; i < WFS_SCENE_PENDING_MAX; i++) {
        if (!g_w.pending[i].used) continue;
        found = 1;
        CHECK_EQ_INT(g_w.pending[i].verify.start_ns == g_t, 1);      /* now, not the old release */
        CHECK_EQ_INT(g_w.pending[i].verify.start_ns > t_release, 1);
    }
    CHECK_EQ_INT(found, 1);
}

static void test_hold_unknown_track(void) {
    world_up();
    CHECK_EQ_INT(scene_world_hold(&g_w, 12345u | WFS_HOLD_HELD_BIT, NULL, T0), -1);
    CHECK_EQ_INT(scene_world_hold(&g_w, 12345u, NULL, T0), -1);
}

/* ---- RENAME and SETATTR ------------------------------------------------------------------- */

static wfs_msg_rename_req_t rreq(uint32_t id, const char *name, int user) {
    wfs_msg_rename_req_t r;
    memset(&r, 0, sizeof r);
    wfs_hdr_init(&r.hdr, WFS_MSG_RENAME_REQ, 1);
    r.object_id = id;
    r.user_named = (uint32_t)user;
    snprintf(r.name, sizeof r.name, "%s", name);
    return r;
}

static void test_rename_and_setattr(void) {
    world_up();
    rec(0, 0.40, 0.30, BOX_Z, "gear");
    rec(1, 0.30, 0.30, BOX_Z, "washer");
    settle_names(2);
    CHECK_EQ_INT(g_w.image.n_objects, 2);
    uint32_t gear = find_obj("gear")->id;
    uint32_t washer = find_obj("washer")->id;
    wfs_msg_rename_req_t r = rreq(gear, "cog", 1);
    CHECK_EQ_INT(scene_world_rename(&g_w, &r), 0);
    CHECK_EQ_INT(scene_world_build(&g_w), 0);
    CHECK(find_obj("cog") != NULL && find_obj("gear") == NULL);
    CHECK_EQ_INT(names_find(&g_w.names, gear)->user_named, 1);

    r = rreq(washer, "cog", 1);
    CHECK_EQ_INT(scene_world_rename(&g_w, &r), EEXIST);              /* another identity has it */
    r = rreq(washer, "washer", 1);
    CHECK_EQ_INT(scene_world_rename(&g_w, &r), 0);                   /* its own name again */
    r = rreq(9999, "ghost", 1);
    CHECK_EQ_INT(scene_world_rename(&g_w, &r), ENOENT);
    const char *bad[] = { "", "..", ".", "a/b", "by-class", "by-color", "lost+found", ".wfs",
                          "Upper", "sp ace", "a\tb" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        r = rreq(washer, bad[i], 1);
        CHECK_EQ_INT(scene_world_rename(&g_w, &r), EINVAL);
    }
    r = rreq(washer, "x", 1);
    memset(r.name, 'a', sizeof r.name);                               /* no NUL in the field */
    CHECK_EQ_INT(scene_world_rename(&g_w, &r), EINVAL);
    CHECK_STR_EQ(names_find(&g_w.names, washer)->name, "washer");     /* nothing changed */

    wfs_msg_setattr_req_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_SETATTR_REQ, 2);
    s.object_id = washer;
    s.which = WFS_ATTR_MODE | WFS_ATTR_GID;
    s.mode = 0600;
    s.gid = 42;
    s.uid = 7;
    CHECK_EQ_INT(scene_world_setattr(&g_w, &s), 0);
    CHECK_EQ_INT(names_find(&g_w.names, washer)->mode, 0600);
    CHECK_EQ_INT(names_find(&g_w.names, washer)->gid, 42);
    CHECK_EQ_INT(names_find(&g_w.names, washer)->uid, WFS_SCENE_OBJ_UID);   /* not in `which` */
    CHECK_EQ_INT(scene_world_build(&g_w), 0);
    CHECK_EQ_INT(find_obj("washer")->mode, 0600);
    s.object_id = 9999;
    CHECK_EQ_INT(scene_world_setattr(&g_w, &s), ENOENT);
}

/* ---- the class table --------------------------------------------------------------------- */

static void test_class_table(void) {
    world_up();
    /* A table that is read but is not valid is fatal (the process does not start); one that is
     * valid is used. The format itself is mass.c's, tested in test_scene_model. */
    CHECK_EQ_INT(scene_world_set_classes(&g_w, "this is not a table\n@@@\n", 24), -1);
    CHECK_EQ_INT(g_w.have_classes, 0);
}

int main(void) {
    test_places_parser();
    test_hostile_place_names_refused();
    test_object_confirmed_named_and_placed();
    test_seen_time_is_per_object();
    test_hostile_label_in_cluster_block();
    test_unknown_then_refined();
    test_verify_confirmed();
    test_verify_slipped();
    test_verify_lost();
    test_verify_refusals();
    test_refusal_is_a_verify_no();
    test_grasp_drops_the_old_release();
    test_hold_unknown_track();
    test_rename_and_setattr();
    test_class_table();
    return UT_DONE();
}
