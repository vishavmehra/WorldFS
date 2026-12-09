// SOURCES: qnx/whatif/past.c
/* The /past snapshot ring (P1-3): what is stored, what is skipped as unchanged, the same-second
 * rule, the lookup "newest at or before t", and the wrap when the ring is full. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/whatif/past.h"

static wfs_past_t g_past;
static wfs_scene_t g_sc;

static void world(void) {
    memset(&g_sc, 0, sizeof g_sc);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.n_places = 2;
    g_sc.places[0].id = 1;
    snprintf(g_sc.places[0].name, WFS_NAME_LEN, "shelf");
    g_sc.places[1].id = 2;
    snprintf(g_sc.places[1].name, WFS_NAME_LEN, "bench");
    g_sc.n_objects = 2;
    g_sc.objects[0].id = 10;
    g_sc.objects[0].parent_id = 1;
    snprintf(g_sc.objects[0].name, WFS_NAME_LEN, "gear");
    g_sc.objects[0].pose.p[0] = 0.30;
    g_sc.objects[1].id = 11;
    g_sc.objects[1].parent_id = 1;
    snprintf(g_sc.objects[1].name, WFS_NAME_LEN, "vial");
    g_sc.objects[1].pose.p[0] = 0.40;
}

static void test_same_arrangement(void) {
    wfs_scene_t b;
    world();
    memcpy(&b, &g_sc, sizeof b);
    CHECK(past_same_arrangement(&g_sc, &b));
    /* things that are not part of the arrangement */
    b.t_frame_ns = 5;
    b.seq = 4;
    b.objects[0].t_seen_ns = 99;
    b.objects[0].confidence = 0.5f;
    b.objects[0].state = ST_HELD;
    b.objects[0].pose.p[0] += 0.5 * WFS_MOVE_THRESH_M;             /* under the move threshold */
    CHECK(past_same_arrangement(&g_sc, &b));
    /* things that are */
    memcpy(&b, &g_sc, sizeof b);
    b.objects[0].pose.p[1] += 2.0 * WFS_MOVE_THRESH_M;
    CHECK(!past_same_arrangement(&g_sc, &b));
    memcpy(&b, &g_sc, sizeof b);
    b.objects[0].parent_id = 2;
    CHECK(!past_same_arrangement(&g_sc, &b));
    memcpy(&b, &g_sc, sizeof b);
    snprintf(b.objects[1].name, WFS_NAME_LEN, "phial");
    CHECK(!past_same_arrangement(&g_sc, &b));
    memcpy(&b, &g_sc, sizeof b);
    b.n_objects = 1;
    CHECK(!past_same_arrangement(&g_sc, &b));
    memcpy(&b, &g_sc, sizeof b);
    b.places[1].id = 3;
    CHECK(!past_same_arrangement(&g_sc, &b));
    /* the same set in another order is the same arrangement */
    memcpy(&b, &g_sc, sizeof b);
    b.objects[0] = g_sc.objects[1];
    b.objects[1] = g_sc.objects[0];
    CHECK(past_same_arrangement(&g_sc, &b));
    CHECK(!past_same_arrangement(NULL, &b));
    CHECK(!past_same_arrangement(&g_sc, NULL));
}

static void test_record_and_find(void) {
    past_init(&g_past);
    world();
    CHECK_EQ_INT(past_count(&g_past), 0);
    CHECK(past_at(&g_past, 0) == NULL);
    CHECK(past_find(&g_past, 1000) == NULL);

    g_sc.seq = 8;                                           /* a seqlock copy mid-write is 0 */
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 1000), PAST_STORED);
    CHECK_EQ_INT(past_at(&g_past, 0)->scene.seq, 0);
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 1010), PAST_NOT_STORED);   /* nothing changed */
    CHECK_EQ_INT(past_count(&g_past), 1);

    g_sc.objects[0].parent_id = 2;                           /* gear to the bench */
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 1100), PAST_STORED);
    g_sc.objects[1].parent_id = 2;
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 1200), PAST_STORED);
    CHECK_EQ_INT(past_count(&g_past), 3);

    CHECK(past_find(&g_past, 999) == NULL);                  /* before the first snapshot */
    CHECK_EQ_INT(past_find(&g_past, 1000)->t_s, 1000);
    CHECK_EQ_INT(past_find(&g_past, 1099)->t_s, 1000);
    CHECK_EQ_INT(past_find(&g_past, 1100)->t_s, 1100);
    CHECK_EQ_INT(past_find(&g_past, 5000)->t_s, 1200);
    CHECK_EQ_INT(past_find(&g_past, 1099)->scene.objects[0].parent_id, 1);   /* gear still on the shelf */
    CHECK_EQ_INT(past_find(&g_past, 1150)->scene.objects[0].parent_id, 2);
    CHECK_EQ_INT(past_find(&g_past, 1150)->scene.objects[1].parent_id, 1);
    CHECK_EQ_INT(past_at(&g_past, 0)->t_s, 1000);            /* oldest first */
    CHECK_EQ_INT(past_at(&g_past, 2)->t_s, 1200);
    CHECK(past_at(&g_past, 3) == NULL);

    CHECK_EQ_INT(past_record(NULL, &g_sc, 1), -1);
    CHECK_EQ_INT(past_record(&g_past, NULL, 1), -1);
}

static void test_same_second(void) {
    past_init(&g_past);
    world();
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 500), PAST_STORED);
    g_sc.objects[0].parent_id = 2;
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 500), PAST_STORED);   /* same second: replaces */
    CHECK_EQ_INT(past_count(&g_past), 1);
    CHECK_EQ_INT(past_at(&g_past, 0)->scene.objects[0].parent_id, 2);
    g_sc.objects[0].parent_id = 1;
    CHECK_EQ_INT(past_record(&g_past, &g_sc, 400), PAST_STORED);   /* clock went back: same slot */
    CHECK_EQ_INT(past_count(&g_past), 1);
    CHECK_EQ_INT(past_at(&g_past, 0)->t_s, 500);
    CHECK_EQ_INT(past_at(&g_past, 0)->scene.objects[0].parent_id, 1);
}

static void test_wrap(void) {
    past_init(&g_past);
    world();
    const int total = WFS_PAST_MAX + 7;
    for (int i = 0; i < total; i++) {
        g_sc.objects[0].pose.p[0] = 0.10 * (i % 2) + 0.05 + 0.03 * (double)i;   /* always new */
        g_sc.objects[0].parent_id = (uint32_t)(1 + (i % 2));
        g_sc.objects[1].pose.p[1] = 0.03 * (double)i;
        CHECK_EQ_INT(past_record(&g_past, &g_sc, 1000 + i), PAST_STORED);
    }
    CHECK_EQ_INT(past_count(&g_past), WFS_PAST_MAX);
    CHECK_EQ_INT(past_at(&g_past, 0)->t_s, 1000 + 7);                  /* the 7 oldest are gone */
    CHECK_EQ_INT(past_at(&g_past, WFS_PAST_MAX - 1)->t_s, 1000 + total - 1);
    for (uint32_t i = 1; i < past_count(&g_past); i++) {
        CHECK(past_at(&g_past, i)->t_s > past_at(&g_past, i - 1)->t_s);
    }
    CHECK(past_find(&g_past, 1000 + 6) == NULL);
    CHECK_EQ_INT(past_find(&g_past, 1000 + 7)->t_s, 1000 + 7);
    CHECK_NEAR(past_find(&g_past, 1000 + 50)->scene.objects[1].pose.p[1], 0.03 * 50.0, 1e-12);
}

int main(void) {
    test_same_arrangement();
    test_record_and_find();
    test_same_second();
    test_wrap();
    return UT_DONE();
}
