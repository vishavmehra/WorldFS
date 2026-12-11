// SOURCES: qnx/tree/props_place.c qnx/tree/events.c qnx/tree/audit.c qnx/eyes/sanitize.c
/* tests/unit/test_tree_status.c -- .status of a tote (feature W3): `complete` when the tote holds
 * the pick list, `short` when a complete tote loses an item, `open` otherwise, and the `short`
 * event once per shortfall. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props_place.h"
#include "props_scene.h"
#include "ut.h"

#define TOTE 7u      /* place id of the tote under test */
#define OTHER 8u     /* another place */
#define T(h, m, s, ms) ((((uint32_t)(h) * 60 + (m)) * 60 + (s)) * 1000 + (ms))

static wfs_order_t order_with(const char *list) {
    wfs_order_t o;
    props_init_order(&o);
    CHECK_EQ_INT(props_write_picklist(&o, list, strlen(list)), 0);
    return o;
}

static wfs_order_status_e status_of(wfs_order_t *o) {
    wfs_order_status_e st = (wfs_order_status_e)99;
    props_update_order(o, &g_scene, TOTE, &st);
    return st;
}

static const char *word(wfs_order_status_e st) {
    static char buf[16];
    return props_format_status(st, buf, sizeof buf) < 0 ? "<error>" : buf;
}

static void test_words(void) {
    char buf[16];

    CHECK_STR_EQ(word(ORDER_OPEN), "open\n");
    CHECK_STR_EQ(word(ORDER_COMPLETE), "complete\n");
    CHECK_STR_EQ(word(ORDER_SHORT), "short\n");
    CHECK_EQ_INT(props_format_status(ORDER_COMPLETE, buf, sizeof buf), 9);
    CHECK_EQ_INT(props_format_status(ORDER_COMPLETE, buf, 9), -1);   /* no room for the NUL */
    CHECK_EQ_INT(props_format_status(ORDER_OPEN, NULL, 16), -1);
}

/* walkthrough.md: both totes read `open` before anything is packed. */
static void test_open_then_complete(void) {
    wfs_order_t o;

    scene_clear();
    o = order_with("gear\nbracket\nsensor-box\n");
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* empty tote */
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* one of three */
    scene_add(TOTE, "bracket", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* two of three */
    scene_add(TOTE, "sensor-box", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);                  /* AT-W1: open, then complete */
    CHECK_EQ_INT(o.was_complete, 1);
}

static void test_short_after_complete(void) {
    wfs_order_t o;
    wfs_order_status_e st;
    uint32_t bracket;

    scene_clear();
    o = order_with("gear\nbracket\n");
    scene_add(TOTE, "gear", ST_RESTING);
    bracket = scene_add(TOTE, "bracket", ST_RESTING);
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_COMPLETE);

    scene_move_out(bracket);                                      /* AT-W3: take one out */
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_SHORT);
    CHECK_EQ_INT(st, ORDER_SHORT);
    /* Reading again, or the scene changing elsewhere, does not raise it a second time. */
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_SHORT);
    scene_add(OTHER, "gear", ST_RESTING);
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_SHORT);

    g_scene.objects[bracket].parent_id = TOTE;                    /* put it back */
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_COMPLETE);
    /* a second shortfall: second event */
    scene_move_out(bracket);
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_SHORT);
    CHECK_EQ_INT(st, ORDER_SHORT);
}

/* A tote that never matched is not "short": it is still being filled. */
static void test_never_complete_stays_open(void) {
    wfs_order_t o;
    wfs_order_status_e st;

    scene_clear();
    o = order_with("gear\nbracket\n");
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_OPEN);
    g_scene.objects[0].parent_id = OTHER;                         /* even after it was taken out */
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_OPEN);
}

/* A loss between two reads is still seen, because the latch is set by the update, not the read. */
static void test_loss_between_reads(void) {
    wfs_order_t o;
    wfs_order_status_e st;
    uint32_t g;

    scene_clear();
    o = order_with("gear\n");
    g = scene_add(TOTE, "gear", ST_RESTING);
    props_update_order(&o, &g_scene, TOTE, NULL);                 /* scene change: complete */
    scene_move_out(g);
    CHECK_EQ_INT(status_of(&o), ORDER_SHORT);                     /* the first read is `short` */
    CHECK_EQ_INT(props_update_order(&o, &g_scene, TOTE, &st), PROPS_EV_NONE);
}

static void test_counts_and_repeats(void) {
    wfs_order_t o;

    scene_clear();
    o = order_with("gear\ngear\nvial\n");                         /* two gears and a vial */
    scene_add(TOTE, "gear", ST_RESTING);
    scene_add(TOTE, "vial", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* one gear is not two */
    scene_add(OTHER, "gear", ST_RESTING);
    /* a gear elsewhere does not count */
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
}

/* W3 asks for what is missing; an object that is on no list does not undo a complete order. */
static void test_extras_ignored(void) {
    wfs_order_t o;

    scene_clear();
    o = order_with("gear\n");
    scene_add(TOTE, "gear", ST_RESTING);
    scene_add(TOTE, "apple", ST_RESTING);
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
}

static void test_object_states(void) {
    wfs_order_t o;
    uint32_t g;

    scene_clear();
    o = order_with("gear\n");
    g = scene_add(TOTE, "gear", ST_LOST);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* a lost object is not there */
    /* the arm hides it: still there */
    g_scene.objects[g].state = ST_OCCLUDED;
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
    g_scene.objects[g].state = ST_RESTING;
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
    g_scene.objects[g].state = ST_LOST;
    CHECK_EQ_INT(status_of(&o), ORDER_SHORT);
}

static void test_empty_list_is_open(void) {
    wfs_order_t o;

    scene_clear();
    props_init_order(&o);
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);                      /* nothing to check is not done */
    CHECK_EQ_INT(o.was_complete, 0);
}

/* A class is compared whole: "gear" is not "gearbox", and a full-width class works. */
static void test_class_compare(void) {
    wfs_order_t o;
    char longest[WFS_LABEL_MAX + 2];
    uint32_t i;

    scene_clear();
    o = order_with("gear\n");
    scene_add(TOTE, "gearbox", ST_RESTING);
    scene_add(TOTE, "gea", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);

    memset(longest, 'z', WFS_LABEL_MAX);
    longest[WFS_LABEL_MAX] = '\n';
    longest[WFS_LABEL_MAX + 1] = '\0';
    o = order_with(longest);
    i = scene_add(TOTE, "", ST_RESTING);
    memset(g_scene.objects[i].cls, 'z', WFS_LABEL_MAX);
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
    memset(g_scene.objects[i].cls, 'z', WFS_CLASS_LEN);           /* a field with no NUL at all */
    /* no match: it was complete before */
    CHECK_EQ_INT(status_of(&o), ORDER_SHORT);
}

/* A damaged block must not make the loop read past the array. */
static void test_damaged_count(void) {
    wfs_order_t o;

    scene_clear();
    o = order_with("gear\n");
    g_scene.n_objects = 0xFFFFFFF0u;
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);
    CHECK_EQ_INT(props_count_in_place(&g_scene, TOTE), 0);
}

static void test_picklist_write_resets(void) {
    wfs_order_t o;

    scene_clear();
    o = order_with("gear\n");
    scene_add(TOTE, "gear", ST_RESTING);
    CHECK_EQ_INT(status_of(&o), ORDER_COMPLETE);
    CHECK_EQ_INT(props_write_picklist(&o, "gear\nvial\n", 10), 0);   /* a longer list: open again */
    CHECK_EQ_INT(status_of(&o), ORDER_OPEN);
    CHECK_EQ_INT(o.was_complete, 0);
}

static void test_null_arguments(void) {
    wfs_order_status_e st = ORDER_COMPLETE;

    CHECK_EQ_INT(props_update_order(NULL, &g_scene, TOTE, &st), PROPS_EV_NONE);
    CHECK_EQ_INT(st, ORDER_OPEN);
    CHECK_EQ_INT(props_update_order(NULL, NULL, TOTE, NULL), PROPS_EV_NONE);
}

/* The event line is the events.c format with a lower-case kind (OP-7). */
static void test_short_event_line(void) {
    char buf[256];
    int n = props_format_event(buf, sizeof buf, T(10, 41, 7, 902), PROPS_EV_SHORT, "orders/1043");

    CHECK_STR_EQ(buf, "10:41:07.902 short orders/1043");
    CHECK_EQ_INT(n, 30);
    CHECK_EQ_INT(props_format_event(buf, sizeof buf, 0, PROPS_EV_NONE, "orders/1043"), 0);
    CHECK_STR_EQ(buf, "");
}

int main(void) {
    test_words();
    test_open_then_complete();
    test_short_after_complete();
    test_never_complete_stays_open();
    test_loss_between_reads();
    test_counts_and_repeats();
    test_extras_ignored();
    test_object_states();
    test_empty_list_is_open();
    test_class_compare();
    test_damaged_count();
    test_picklist_write_resets();
    test_null_arguments();
    test_short_event_line();
    return UT_DONE();
}
