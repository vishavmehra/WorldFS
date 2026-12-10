// SOURCES: qnx/whatif/whatif.c qnx/eyes/sanitize.c
/* The /whatif overlay (P1-1): edits laid over the live scene, copy-on-write behaviour, edits that
 * go stale, the name checks of FS-6, FS-10 and FS-53, the per-user set, and pruning. The referee
 * is not involved here; test_whatif_move.c covers the judged way in. */
#include <errno.h>
#include <string.h>

#include "ut.h"
#include "whatif_world.h"
#include "../../qnx/whatif/whatif.h"

static wfs_scene_t g_base, g_view;

static void test_empty_overlay_is_the_world(void) {
    wfs_whatif_t w;
    ww_world(&g_base);
    g_base.seq = 6;
    whatif_init(&w, 1001);
    CHECK_EQ_INT(whatif_count(&w), 0);
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_EQ_INT(g_view.seq, 0);                         /* a view is a plain copy */
    g_view.seq = g_base.seq;
    CHECK(memcmp(&g_view, &g_base, sizeof g_view) == 0);
    CHECK_EQ_INT(whatif_view(NULL, &g_base, &g_view), -1);
    CHECK_EQ_INT(whatif_view(&w, NULL, &g_view), -1);
    CHECK_EQ_INT(whatif_view(&w, &g_base, NULL), -1);
}

static void test_move_edit_and_copy_on_write(void) {
    wfs_whatif_t w;
    wfs_scene_t pristine;
    ww_world(&g_base);
    memcpy(&pristine, &g_base, sizeof pristine);
    whatif_init(&w, 1001);
    wfs_pose_t at = ww_pose(0.20, -0.30, 0.325);
    CHECK_EQ_INT(whatif_set_move(&w, W_GEAR, W_TOTE, &at, NULL), 0);
    CHECK_EQ_INT(whatif_count(&w), 1);

    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_EQ_INT(ww_obj(&g_view, W_GEAR)->parent_id, W_TOTE);
    CHECK_NEAR(ww_obj(&g_view, W_GEAR)->pose.p[2], 0.325, 1e-12);
    CHECK_STR_EQ(ww_obj(&g_view, W_GEAR)->name, "gear");
    CHECK_EQ_INT(ww_obj(&g_view, W_NUT)->parent_id, W_SHELF);       /* untouched */
    CHECK(memcmp(&g_base, &pristine, sizeof g_base) == 0);          /* the live scene is not */

    /* copy on write: an object nobody edited follows the world as it changes */
    ww_obj(&g_base, W_NUT)->pose.p[0] = 0.45;
    ww_obj(&g_base, W_BOLT)->parent_id = W_SHELF;
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_NEAR(ww_obj(&g_view, W_NUT)->pose.p[0], 0.45, 1e-12);
    CHECK_EQ_INT(ww_obj(&g_view, W_BOLT)->parent_id, W_SHELF);
    CHECK_EQ_INT(ww_obj(&g_view, W_GEAR)->parent_id, W_TOTE);       /* the edit stays */

    /* a second move of the same object replaces the first, it does not add an edit */
    wfs_pose_t at2 = ww_pose(0.45, 0.0, 0.33);
    CHECK_EQ_INT(whatif_set_move(&w, W_GEAR, W_BENCH, &at2, NULL), 0);
    CHECK_EQ_INT(whatif_count(&w), 1);
    CHECK_EQ_INT(whatif_edit_of(&w, W_GEAR)->parent_id, W_BENCH);
    CHECK(whatif_edit_of(&w, W_NUT) == NULL);

    CHECK_EQ_INT(whatif_set_move(NULL, W_GEAR, W_BENCH, &at2, NULL), EINVAL);
    CHECK_EQ_INT(whatif_set_move(&w, 0, W_BENCH, &at2, NULL), EINVAL);
    CHECK_EQ_INT(whatif_set_move(&w, W_GEAR, 0, &at2, NULL), EINVAL);
    CHECK_EQ_INT(whatif_set_move(&w, W_GEAR, W_BENCH, NULL, NULL), EINVAL);
}

static void test_stale_edits_are_skipped(void) {
    wfs_whatif_t w;
    ww_world(&g_base);
    whatif_init(&w, 1001);
    wfs_pose_t at = ww_pose(0.20, -0.30, 0.325);
    whatif_set_move(&w, W_GEAR, W_TOTE, &at, NULL);
    whatif_set_move(&w, W_NUT, W_BENCH, &at, NULL);
    whatif_set_move(&w, W_BOLT, W_BIN, &at, NULL);

    g_base.objects[0].id = 99;                        /* the gear leaves the scene */
    g_base.n_places = 4;                              /* the bin is not a place any more */
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 2);
    CHECK_EQ_INT(ww_obj(&g_view, W_NUT)->parent_id, W_BENCH);        /* the one that still applies */
    CHECK_EQ_INT(ww_obj(&g_view, W_BOLT)->parent_id, W_BENCH);       /* skipped: bolt stays */
    CHECK_EQ_INT(whatif_count(&w), 3);                               /* a view never edits */
}

static void test_container_object_is_a_parent(void) {
    wfs_whatif_t w;
    ww_world(&g_base);
    ww_obj(&g_base, W_BOLT)->container = 1;
    whatif_init(&w, 1001);
    wfs_pose_t at = ww_pose(0.40, 0.0, 0.34);
    whatif_set_move(&w, W_NUT, W_BOLT, &at, NULL);                   /* nut into the container */
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_EQ_INT(ww_obj(&g_view, W_NUT)->parent_id, W_BOLT);
    ww_obj(&g_base, W_BOLT)->container = 0;                          /* no longer holds anything */
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 1);
    CHECK_EQ_INT(ww_obj(&g_view, W_NUT)->parent_id, W_SHELF);
}

static void test_names(void) {
    wfs_whatif_t w;
    ww_world(&g_base);
    whatif_init(&w, 1001);
    CHECK_EQ_INT(whatif_set_name(&w, &g_base, W_GEAR, "cog"), 0);
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_STR_EQ(ww_obj(&g_view, W_GEAR)->name, "cog");
    CHECK_STR_EQ(ww_obj(&g_base, W_GEAR)->name, "gear");

    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, ".hidden"), EINVAL);     /* FS-10 */
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, "Upper"), EINVAL);       /* FS-6 */
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, "a b"), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, ""), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, "x/y"), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT,
                                 "a2345678901234567890123456789012345678901234567890"), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, "cog"), EEXIST);         /* FS-53: a sibling */
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, "gear"), 0);             /* the name is free now */
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, 12345, "free"), ENOENT);
    CHECK_EQ_INT(whatif_set_name(NULL, &g_view, W_NUT, "free"), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, NULL, W_NUT, "free"), EINVAL);
    CHECK_EQ_INT(whatif_set_name(&w, &g_view, W_NUT, NULL), EINVAL);
    CHECK_EQ_INT(whatif_count(&w), 2);

    /* the same name under another parent is fine; a place with that name there is not */
    CHECK_EQ_INT(whatif_name_check(&g_view, W_BOLT, W_SHELF, "gear"), 0);     /* gear is now "cog" */
    CHECK_EQ_INT(whatif_name_check(&g_view, W_BOLT, W_SHELF, "cog"), EEXIST);
    CHECK_EQ_INT(whatif_name_check(&g_view, W_BOLT, W_ORDERS, "1042"), EEXIST);   /* the tote */
    CHECK_EQ_INT(whatif_name_check(&g_view, W_BOLT, 0, "bolt"), 0);               /* own name */
    /* a name that does not fit is cut at the pattern, never overflows */
    CHECK_EQ_INT(whatif_name_check(&g_view, W_BOLT, 0, "a2345678901234567890123456789012345678901234567"),
                 0);                                                          /* 47 characters */
}

static void test_prune(void) {
    wfs_whatif_t w;
    ww_world(&g_base);
    whatif_init(&w, 1001);
    wfs_pose_t at = ww_pose(0.20, -0.30, 0.325);
    whatif_set_move(&w, W_GEAR, W_TOTE, &at, "cog");     /* move and relabel */
    whatif_set_move(&w, W_NUT, W_BENCH, &at, NULL);
    whatif_set_move(&w, W_BOLT, W_BIN, &at, NULL);
    CHECK_EQ_INT(whatif_count(&w), 3);
    CHECK_EQ_INT(whatif_prune(&w, &g_base), 0);          /* nothing has caught up */
    CHECK_EQ_INT(whatif_count(&w), 3);

    ww_obj(&g_base, W_NUT)->parent_id = W_BENCH;         /* the world did it: satisfied */
    ww_obj(&g_base, W_GEAR)->parent_id = W_TOTE;         /* parent done, the name is not */
    g_base.objects[2].id = 77;                           /* the bolt is gone */
    CHECK_EQ_INT(whatif_prune(&w, &g_base), 2);          /* nut whole, bolt whole */
    CHECK_EQ_INT(whatif_count(&w), 1);
    const wfs_whatif_edit_t *e = whatif_edit_of(&w, W_GEAR);
    CHECK(e != NULL);
    if (e != NULL) {
        CHECK_EQ_INT(e->parent_id, 0);                   /* the move part is gone ... */
        CHECK_STR_EQ(e->name, "cog");                    /* ... the rename stays */
    }
    CHECK_EQ_INT(whatif_view(&w, &g_base, &g_view), 0);
    CHECK_STR_EQ(ww_obj(&g_view, W_GEAR)->name, "cog");
    CHECK_EQ_INT(ww_obj(&g_view, W_GEAR)->parent_id, W_TOTE);

    ww_obj(&g_base, W_GEAR)->name[0] = 'c';              /* now called cog in the world too */
    ww_obj(&g_base, W_GEAR)->name[1] = 'o';
    ww_obj(&g_base, W_GEAR)->name[2] = 'g';
    ww_obj(&g_base, W_GEAR)->name[3] = '\0';
    CHECK_EQ_INT(whatif_prune(&w, &g_base), 1);
    CHECK_EQ_INT(whatif_count(&w), 0);
    CHECK_EQ_INT(whatif_prune(NULL, &g_base), 0);
}

static void test_reset_and_set(void) {
    wfs_whatif_set_t set;
    whatif_set_init(&set);
    wfs_whatif_t *a = whatif_set_get(&set, 1001);
    wfs_whatif_t *b = whatif_set_get(&set, 1002);
    CHECK(a != NULL && b != NULL && a != b);
    CHECK(whatif_set_get(&set, 1001) == a);              /* the same user, the same overlay */
    wfs_pose_t at = ww_pose(0, 0, 0.3);
    whatif_set_move(a, W_GEAR, W_TOTE, &at, NULL);
    CHECK_EQ_INT(whatif_count(b), 0);                    /* private */

    CHECK(whatif_set_get(&set, 1003) != NULL);
    CHECK(whatif_set_get(&set, 1004) != NULL);
    CHECK(whatif_set_get(&set, 1005) == NULL);           /* full: nobody is evicted */
    CHECK_EQ_INT(whatif_count(whatif_set_get(&set, 1001)), 1);

    whatif_reset(a);
    CHECK_EQ_INT(whatif_count(a), 0);
    CHECK_EQ_INT(a->uid, 1001);
    CHECK(whatif_set_get(&set, 1001) == a);              /* still theirs after a reset */

    whatif_set_release(&set, 1002);
    CHECK(whatif_set_get(&set, 1005) != NULL);           /* the freed slot is reusable */
    CHECK_EQ_INT(whatif_count(whatif_set_get(&set, 1005)), 0);
    CHECK(whatif_set_get(NULL, 1) == NULL);
    whatif_reset(NULL);
    whatif_init(NULL, 1);
    whatif_set_release(NULL, 1);
    CHECK_EQ_INT(whatif_count(NULL), 0);
    CHECK(whatif_edit_of(NULL, 1) == NULL);
}

int main(void) {
    test_empty_overlay_is_the_world();
    test_move_edit_and_copy_on_write();
    test_stale_edits_are_skipped();
    test_container_object_is_a_parent();
    test_names();
    test_prune();
    test_reset_and_set();
    return UT_DONE();
}
