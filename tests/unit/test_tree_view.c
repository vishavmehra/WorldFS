// SOURCES: qnx/tree/tl_view.c qnx/tree/tl_whatif.c qnx/tree/tl_past.c qnx/tree/tl_plan.c
// SOURCES: qnx/tree/tl_adapter.c qnx/tree/tl_path.c qnx/tree/views.c qnx/tree/resolve.c
// SOURCES: qnx/tree/views_logic.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/queue_logic.c
// SOURCES: qnx/whatif/whatif.c qnx/whatif/whatif_move.c qnx/whatif/past.c qnx/whatif/commit.c
// SOURCES: qnx/whatif/commit_plan.c qnx/whatif/commit_text.c qnx/eyes/sanitize.c qnx/eyes/color.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c
// SOURCES: qnx/referee/payload.c qnx/plan/kin.c qnx/plan/ik.c qnx/plan/segments.c
// SOURCES: qnx/plan/grasp.c qnx/plan/collide.c qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
// SOURCES: qnx/common/math3d.c qnx/common/matn.c
/* /whatif and /past as wfs-tree serves them (tl_view.h): the pure half, with the clocks, the scene
 * block and the why text standing in for main.c and ctx.c. Checked: what a listing of each mount
 * shows; the plan file in place of the live control files; a mv in /whatif is judged, recorded
 * and shown to its owner only, and never reaches the live scene; the words of each refusal;
 * /past keeps a scene as it was, finds it by name and by time word, and refuses every change;
 * and a snapshot is not taken while a move runs. */
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/tree/tl_log.h"
#include "../../qnx/tree/tl_view.h"
#include "../../qnx/whatif/commit.h"
#include "../../qnx/whatif/whatif.h"

/* ---- stands in for main.c and ctx.c ------------------------------------------------------ */

static tree_ctx_t g_c;
static wfs_scene_t g_live;
static uint64_t g_mono_ns = WW_NOW_NS;
static uint64_t g_wall_ns = 1765000000ULL * 1000000000ULL;
static char g_why[WFS_WHY_LEN];

uint64_t tree_now_ns(void) { return g_wall_ns; }
uint64_t tree_mono_ns(void) { return g_mono_ns; }
int tree_user_name(uint32_t uid, char *buf, size_t cap) {
    (void)uid; (void)buf; (void)cap; return -1;
}
int tree_group_name(uint32_t gid, char *buf, size_t cap) {
    (void)gid; (void)buf; (void)cap; return -1;
}

int tree_civil_of(uint64_t t_ns, wfs_civil_t *c, uint32_t *ms_of_day) {
    (void)t_ns;
    memset(c, 0, sizeof *c);
    c->year = 2026; c->mon = 12; c->day = 10;
    c->utc_off_min = 330;                                   /* India: UTC+5:30 */
    *ms_of_day = 0;
    return 0;
}

int tree_snapshot(tree_ctx_t *c, wfs_scene_t *out) {
    (void)c;
    memcpy(out, &g_live, sizeof *out);
    return 0;
}

void tree_why_set(tree_ctx_t *c, uint32_t uid, const char *text) {
    (void)c; (void)uid;
    snprintf(g_why, sizeof g_why, "%s", text);
}

void tree_why_clear(tree_ctx_t *c, uint32_t uid) {
    (void)c; (void)uid;
    g_why[0] = '\0';
}

/* ---- helpers ------------------------------------------------------------------------------ */

static tl_cred_t cred(uint32_t uid) {
    tl_cred_t c;
    memset(&c, 0, sizeof c);
    c.uid = uid;
    c.gid = 100;
    c.pid = 77;
    return c;
}

/* The world ages by s seconds: the clocks and every stamp in the scene move together. */
static void age_world(uint64_t s) {
    g_mono_ns += s * WW_SEC;
    g_wall_ns += s * WW_SEC;
    g_live.t_frame_ns += s * WW_SEC;
    for (uint32_t i = 0; i < g_live.n_objects; i++) g_live.objects[i].t_seen_ns += s * WW_SEC;
}

static void setup(void) {
    ww_world(&g_live);
    g_why[0] = '\0';
}

static void close_open(tree_open_t *o) {
    free(o->snap);
    free(o->val);
    memset(o, 0, sizeof *o);
}

/* Names of a directory open, in listing order. Returns how many (at most max). */
static int list(const tree_open_t *o, char names[][WFS_NAME_LEN + 8], int max) {
    tl_node_t e;
    int n = 0;
    while (n < max && tv_dir_entry(o, (uint32_t)n, names[n], WFS_NAME_LEN + 8, &e)) n++;
    return n;
}

static int has(char names[][WFS_NAME_LEN + 8], int n, const char *want) {
    for (int i = 0; i < n; i++) if (strcmp(names[i], want) == 0) return 1;
    return 0;
}

/* The parent id of object id as an open of the given mount sees it. */
static uint32_t parent_in(const tree_open_t *o, uint32_t id) {
    wfs_scene_t *s = malloc(sizeof *s);
    uint32_t parent = 0;
    if (s != NULL && tv_snapshot(&g_c, o, s) == 0) parent = ww_obj(s, id)->parent_id;
    free(s);
    return parent;
}

static int open_dir(int mount, uint32_t uid, const char *path, tree_open_t *o) {
    tl_cred_t cr = cred(uid);
    memset(o, 0, sizeof *o);
    return tv_open(&g_c, mount, &cr, path, TL_R, 0, o);
}

/* ---- /whatif ------------------------------------------------------------------------------ */

static void test_whatif_listing_and_plan_file(void) {
    setup();
    tree_open_t o;
    char names[32][WFS_NAME_LEN + 8];
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "", &o), 0);
    CHECK_EQ_INT(o.view, TV_WHATIF);
    CHECK(o.snap != NULL);
    int n = list(&o, names, 32);
    CHECK(has(names, n, "shelf"));
    CHECK(has(names, n, "orders"));
    CHECK(has(names, n, ".wfs"));
    close_open(&o);

    /* .wfs holds the plan and nothing else */
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, ".wfs", &o), 0);
    n = list(&o, names, 32);
    CHECK_EQ_INT(n, 1);
    CHECK_STR_EQ(names[0], "commit");
    tl_node_t e;
    CHECK_EQ_INT(tv_dir_entry(&o, 0, names[0], WFS_NAME_LEN + 8, &e), 1);
    CHECK_EQ_INT(e.kind, TK_CTRL_FILE);
    CHECK_EQ_INT(e.mode, 0444);
    CHECK(!e.writable);
    close_open(&o);

    tl_cred_t cr = cred(1001);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, ".wfs/status", TL_R, 0, &o), ENOENT);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, ".wfs/estop", TL_W, 0, &o), EROFS);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, ".wfs/commit", TL_W, 0, &o), EROFS);
    memset(&o, 0, sizeof o);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, ".wfs/commit", TL_R, 0, &o), 0);
    CHECK_EQ_INT(o.node.sel, TC_VIEW_PLAN);
    CHECK(!o.val_taken);                       /* the plan is made at the first read */
    close_open(&o);

    /* no write, no create, nothing streams */
    memset(&o, 0, sizeof o);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, "shelf/gear/.class", TL_W, 0, &o), EROFS);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, "shelf/new", TL_W, 1, &o), EROFS);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, "shelf", TL_W, 0, &o), EISDIR);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, "shelf/nothing", TL_R, 0, &o), ENOENT);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &cr, "shelf/gear/.pose", TL_R, 0, &o), 0);
    CHECK_EQ_INT(o.node.streaming, 0);
    close_open(&o);
}

static void test_a_move_is_private_and_never_reaches_the_world(void) {
    setup();
    tl_cred_t me = cred(1001), other = cred(2002);
    wfs_scene_t before;
    memcpy(&before, &g_live, sizeof before);

    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "orders/1042/gear"), 0);
    CHECK_STR_EQ(g_why, "");
    CHECK(memcmp(&before, &g_live, sizeof before) == 0);              /* /world untouched */

    tree_open_t mine, theirs;
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "", &mine), 0);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 2002, "", &theirs), 0);
    CHECK_EQ_INT(parent_in(&mine, W_GEAR), W_TOTE);
    CHECK_EQ_INT(parent_in(&theirs, W_GEAR), W_SHELF);               /* another user's copy */
    close_open(&mine);
    close_open(&theirs);

    /* the listing of the destination shows it, the one it left does not */
    char names[32][WFS_NAME_LEN + 8];
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "orders/1042", &mine), 0);
    CHECK(has(names, list(&mine, names, 32), "gear"));
    close_open(&mine);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "shelf", &mine), 0);
    CHECK(!has(names, list(&mine, names, 32), "gear"));
    close_open(&mine);
    (void)other;

    /* mv back where it was: the copy and the world agree again, and the copy is empty */
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "orders/1042/gear", "shelf/gear"), 0);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "", &mine), 0);
    CHECK_EQ_INT(parent_in(&mine, W_GEAR), W_SHELF);
    close_open(&mine);
}

static void test_relabel_and_move_with_a_name(void) {
    setup();
    tl_cred_t me = cred(1001);
    tree_open_t o;
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "shelf/cog"), 0);     /* FS-56 */
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "shelf/cog", &o), 0);
    close_open(&o);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "shelf/gear", &o), ENOENT);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/cog", "orders/1042/wheel"), 0); /* FS-52 */
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "orders/1042/wheel", &o), 0);
    close_open(&o);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 2002, "shelf/gear", &o), 0);    /* nobody else's copy moved */
    close_open(&o);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "orders/1042/wheel", "shelf/gear"), 0);
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "shelf/gear", &o), 0);  /* back: the copy is empty */
    close_open(&o);
}

static void test_refusals_have_words(void) {
    setup();
    tl_cred_t me = cred(1001), stranger = cred(3003);
    stranger.gid = 3003;

    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "shelf/nut"), EEXIST);
    CHECK(strstr(g_why, "already there") != NULL);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "shelf/Bad_Name"), EINVAL);
    CHECK(strstr(g_why, "not valid") != NULL);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "bench/bolt/gear"), ENOTDIR);
    CHECK(g_why[0] != '\0');
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf", "bench/shelf"), EPERM);       /* FS-29 */
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/nothing", "bench/nothing"), ENOENT);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, ".wfs/status", "bench/status"), EPERM);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &stranger, "shelf/gear", "bench/gear"), EACCES);
    CHECK(strstr(g_why, "shelf") != NULL || strstr(g_why, "gear") != NULL);

    /* a move the referee refuses: the tote carries 2 kg at most */
    wfs_object_t *brick = ww_box(&g_live, 90, W_SHELF, "brick", 0.05, 0.05, 0.03, 0.40, 0.20, 0.415,
                                 5.0);
    (void)brick;
    CHECK(tv_rename(&g_c, TV_WHATIF, &me, "shelf/brick", "orders/1042/brick") != 0);
    CHECK(g_why[0] != '\0');
    tree_open_t o;
    CHECK_EQ_INT(open_dir(TV_WHATIF, 1001, "", &o), 0);
    CHECK_EQ_INT(parent_in(&o, 90), W_SHELF);                        /* the refusal left no edit */
    close_open(&o);
    CHECK_EQ_INT(tv_refuse(&g_c, TV_WHATIF, &me), EROFS);
    CHECK(strstr(g_why, "copy") != NULL);
}

static void test_the_plan_reads_the_moves_made(void) {
    setup();
    tl_cred_t me = cred(1001);
    tree_open_t o;
    memset(&o, 0, sizeof o);
    char text[WFS_COMMIT_TEXT_MAX + 1];
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "shelf/gear", "orders/1042/gear"), 0);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &me, ".wfs/commit", TL_R, 0, &o), 0);
    long n = tv_plan_read(&g_c, &o, text, sizeof text);
    CHECK(n > 0);
    text[n > 0 ? n : 0] = '\0';
    CHECK(strstr(text, "commit: 1 move\n1. mv shelf/gear orders/1042\n") == text);
    CHECK(strstr(text, "would succeed") != NULL || strstr(text, "would be refused") != NULL);
    close_open(&o);

    /* another user has nothing staged: nothing to do */
    tl_cred_t other = cred(2002);
    CHECK_EQ_INT(tv_open(&g_c, TV_WHATIF, &other, ".wfs/commit", TL_R, 0, &o), 0);
    n = tv_plan_read(&g_c, &o, text, sizeof text);
    CHECK(n > 0);
    text[n > 0 ? n : 0] = '\0';
    CHECK(strstr(text, "commit: nothing to do\n") == text);
    close_open(&o);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &me, "orders/1042/gear", "shelf/gear"), 0);
}

static void test_every_slot_taken(void) {
    setup();
    for (uint32_t u = 5001; u <= 5000 + WFS_WHATIF_USERS; u++) {
        tl_cred_t c = cred(u);
        CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &c, "shelf/gear", "bench/gear"), 0);
    }
    tl_cred_t late = cred(6006);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &late, "shelf/gear", "bench/gear"), EBUSY);
    CHECK(strstr(g_why, "staging") != NULL);
    for (uint32_t u = 5001; u <= 5000 + WFS_WHATIF_USERS; u++) {          /* put them all back */
        tl_cred_t c = cred(u);
        CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &c, "bench/gear", "shelf/gear"), 0);
    }
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &late, "shelf/gear", "bench/gear"), 0);
    CHECK_EQ_INT(tv_rename(&g_c, TV_WHATIF, &late, "bench/gear", "shelf/gear"), 0);
}

/* ---- /past -------------------------------------------------------------------------------- */

static void test_past_keeps_the_scene_as_it_was(void) {
    setup();
    tl_cred_t me = cred(1001);
    char names[32][WFS_NAME_LEN + 8];
    tree_open_t o;

    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    CHECK_EQ_INT(o.view, TV_PAST_ROOT);
    CHECK_EQ_INT(list(&o, names, 32), 0);                            /* nothing taken yet */
    close_open(&o);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "-1m", &o), ENOENT);        /* and nothing to find */

    tv_tick(&g_c);                                                    /* the gear is on the shelf */
    age_world(60);
    ww_obj(&g_live, W_GEAR)->parent_id = W_TOTE;
    tv_tick(&g_c);                                                    /* the gear is in the tote */

    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    int n = list(&o, names, 32);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(strlen(names[0]), 15);                               /* YYYYMMDD-HHMMSS */
    CHECK(strcmp(names[0], names[1]) < 0);                           /* oldest first */
    char first[WFS_NAME_LEN + 8];
    snprintf(first, sizeof first, "%s", names[0]);
    close_open(&o);

    /* by the name the listing gave, and by a time word: 30 s ago is still the first one */
    char path[128];
    snprintf(path, sizeof path, "%s", first);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, path, &o), 0);
    CHECK_EQ_INT(o.view, TV_PAST);
    CHECK_EQ_INT(parent_in(&o, W_GEAR), W_SHELF);                    /* as it was */
    close_open(&o);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "-30s", &o), 0);
    CHECK_EQ_INT(parent_in(&o, W_GEAR), W_SHELF);
    close_open(&o);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "now", &o), 0);
    CHECK_EQ_INT(parent_in(&o, W_GEAR), W_TOTE);                     /* the newest */
    close_open(&o);

    /* a place of that moment lists what was in it then */
    snprintf(path, sizeof path, "%s/shelf", first);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, path, &o), 0);
    CHECK(has(names, list(&o, names, 32), "gear"));
    close_open(&o);

    /* the same arrangement is not stored twice; a running move is not stored at all */
    age_world(60);
    tv_tick(&g_c);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    CHECK_EQ_INT(list(&o, names, 32), 2);
    close_open(&o);
    age_world(60);
    ww_obj(&g_live, W_GEAR)->parent_id = W_BENCH;
    g_c.exec_job = 7;
    tv_tick(&g_c);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    CHECK_EQ_INT(list(&o, names, 32), 2);
    close_open(&o);
    g_c.exec_job = 0;
    age_world(2);
    tv_tick(&g_c);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    CHECK_EQ_INT(list(&o, names, 32), 3);
    close_open(&o);

    /* the restore plan of the first snapshot: the gear goes back to the shelf */
    char text[WFS_COMMIT_TEXT_MAX + 1];
    snprintf(path, sizeof path, "%s/.wfs/restore", first);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, path, TL_R, 0, &o), 0);
    long len = tv_plan_read(&g_c, &o, text, sizeof text);
    CHECK(len > 0);
    text[len > 0 ? len : 0] = '\0';
    CHECK(strstr(text, "restore: 1 move\n1. mv bench/gear shelf\n") == text);
    close_open(&o);
    snprintf(path, sizeof path, "%s/.wfs", first);
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, path, &o), 0);
    CHECK_EQ_INT(list(&o, names, 32), 1);
    CHECK_STR_EQ(names[0], "restore");
    close_open(&o);
}

static void test_past_refuses_every_change(void) {
    tl_cred_t me = cred(1001);
    tree_open_t o;
    char first[WFS_NAME_LEN + 8], path[128];
    char names[32][WFS_NAME_LEN + 8];
    CHECK_EQ_INT(open_dir(TV_PAST, 1001, "", &o), 0);
    CHECK(list(&o, names, 32) > 0);
    snprintf(first, sizeof first, "%s", names[0]);
    close_open(&o);

    snprintf(path, sizeof path, "%s/shelf/gear/.class", first);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, path, TL_W, 0, &o), EROFS);
    CHECK(strstr(g_why, "cannot be changed") != NULL);
    snprintf(path, sizeof path, "%s/shelf/new", first);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, path, TL_W, 1, &o), EROFS);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, first, TL_W, 0, &o), EISDIR);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, "", TL_W, 0, &o), EISDIR);
    CHECK_EQ_INT(tv_rename(&g_c, TV_PAST, &me, "x/shelf/gear", "x/bench/gear"), EROFS);
    CHECK_EQ_INT(tv_refuse(&g_c, TV_PAST, &me), EROFS);
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, "20200101-000000", TL_R, 0, &o),
                 ENOENT); /* too old */
    CHECK_EQ_INT(tv_open(&g_c, TV_PAST, &me, "not-a-time", TL_R, 0, &o), ENOENT);
    char target[64];
    size_t len = 0;
    CHECK_EQ_INT(tv_readlink(&g_c, TV_PAST, &me, "", target, sizeof target, &len), EINVAL);
}

int main(void) {
    pthread_mutex_init(&g_c.lock, NULL);
    test_whatif_listing_and_plan_file();
    test_a_move_is_private_and_never_reaches_the_world();
    test_relabel_and_move_with_a_name();
    test_refusals_have_words();
    test_the_plan_reads_the_moves_made();
    test_every_slot_taken();
    test_past_keeps_the_scene_as_it_was();
    test_past_refuses_every_change();
    return UT_DONE();
}
