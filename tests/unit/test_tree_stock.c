// SOURCES: qnx/tree/props_place.c qnx/tree/events.c qnx/tree/audit.c qnx/eyes/sanitize.c
/* tests/unit/test_tree_stock.c -- .min of a stock place (feature W4): the text round-trips, bad
 * writes are EINVAL, and the `low` event fires once per crossing, never on a read. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props_place.h"
#include "props_scene.h"
#include "ut.h"

#define BIN 5u       /* place id of the stock place under test */
#define OTHER 6u
#define T(h, m, s, ms) ((((uint32_t)(h) * 60 + (m)) * 60 + (s)) * 1000 + (ms))

static int write_str(wfs_stock_t *k, const char *s) {
    return props_write_min(k, s, strlen(s));
}

static const char *text(const wfs_stock_t *k) {
    static char buf[16];
    return props_format_min(k, buf, sizeof buf) < 0 ? "<error>" : buf;
}

static void test_round_trip(void) {
    wfs_stock_t k;
    char buf[16];

    props_init_stock(&k);
    CHECK_STR_EQ(text(&k), "0\n");                       /* never set: no threshold */
    CHECK_EQ_INT(write_str(&k, "2\n"), 0);                /* `echo 2 > .min`, spec example */
    CHECK_STR_EQ(text(&k), "2\n");
    CHECK_EQ_INT(k.min, 2);
    CHECK_EQ_INT(write_str(&k, "17"), 0);                 /* no newline */
    CHECK_STR_EQ(text(&k), "17\n");
    CHECK_EQ_INT(write_str(&k, "007\n"), 0);              /* leading zeros are the same number */
    CHECK_STR_EQ(text(&k), "7\n");
    CHECK_EQ_INT(write_str(&k, "0\n"), 0);                /* off */
    CHECK_STR_EQ(text(&k), "0\n");

    /* What was read can be written back unchanged. */
    write_str(&k, "9\n");
    props_format_min(&k, buf, sizeof buf);
    CHECK_EQ_INT(props_write_min(&k, buf, strlen(buf)), 0);
    CHECK_EQ_INT(k.min, 9);
}

static void test_limits(void) {
    wfs_stock_t k;
    char s[16];

    props_init_stock(&k);
    snprintf(s, sizeof s, "%d\n", WFS_STOCK_MIN_MAX);
    CHECK_EQ_INT(write_str(&k, s), 0);                    /* the largest count the scene can hold */
    CHECK_EQ_INT(k.min, WFS_STOCK_MIN_MAX);
    snprintf(s, sizeof s, "%d\n", WFS_STOCK_MIN_MAX + 1);
    CHECK_EQ_INT(write_str(&k, s), EINVAL);
    CHECK_EQ_INT(k.min, WFS_STOCK_MIN_MAX);               /* refused: unchanged */
}

static void refuse(const char *s, size_t len) {
    wfs_stock_t k;

    props_init_stock(&k);
    write_str(&k, "3\n");
    k.low = 1;
    CHECK_EQ_INT(props_write_min(&k, s, len), EINVAL);
    CHECK_EQ_INT(k.min, 3);
    CHECK_EQ_INT(k.low, 1);
}

static void test_refusals(void) {
    wfs_stock_t k;

    refuse("", 0);                       /* empty */
    refuse("\n", 1);                     /* only a newline */
    refuse("-1\n", 3);                   /* a sign */
    refuse("+2\n", 3);
    refuse("2.5\n", 4);                  /* a fraction */
    refuse("two\n", 4);
    refuse(" 2\n", 3);                   /* a space */
    refuse("2 \n", 3);
    refuse("2\r\n", 3);                  /* a carriage return */
    refuse("2\n3\n", 4);                 /* a second line */
    refuse("2\n\n", 3);
    refuse("0x10\n", 5);
    refuse("12345\n", 6);                /* more digits than the largest count has */
    refuse("99999999999999999999\n", 21);
    refuse("65\n", 3);                   /* one past WFS_STOCK_MIN_MAX */
    refuse("2\0" "3", 3);                /* a NUL byte */

    props_init_stock(&k);
    CHECK_EQ_INT(props_write_min(&k, NULL, 2), EINVAL);
    CHECK_EQ_INT(props_write_min(NULL, "2\n", 2), EINVAL);
}

static void test_format_buffer(void) {
    wfs_stock_t k;
    char b[4];

    props_init_stock(&k);
    k.min = 12;                                           /* "12\n" is 3 bytes */
    CHECK_EQ_INT(props_format_min(&k, b, sizeof b), 3);
    CHECK_EQ_INT(props_format_min(&k, b, 3), -1);
    CHECK_EQ_INT(props_format_min(&k, NULL, 4), -1);
    CHECK_EQ_INT(props_format_min(NULL, b, 4), -1);
}

/* Counts objects of the bin one by one, as a script emptying the bin would. */
static void fill(int n) {
    scene_clear();
    for (int i = 0; i < n; i++) {
        scene_add(BIN, "bolt", ST_RESTING);
    }
}

static int fires(wfs_stock_t *k) {
    return props_update_stock(k, &g_scene, BIN) == PROPS_EV_LOW;
}

/* AT-W4: empty a bin below .min -> one `low`. */
static void test_low_once_per_crossing(void) {
    wfs_stock_t k;

    props_init_stock(&k);
    write_str(&k, "3\n");
    fill(5);
    CHECK_EQ_INT(fires(&k), 0);                           /* 5 >= 3 */
    fill(3);
    CHECK_EQ_INT(fires(&k), 0);                           /* at the minimum is not below it */
    fill(2);
    CHECK_EQ_INT(fires(&k), 1);                           /* 2 < 3: crossed */
    CHECK_EQ_INT(k.low, 1);
    for (int i = 0; i < 5; i++) {                         /* reads and scene changes: silent */
        CHECK_EQ_INT(fires(&k), 0);
    }
    fill(0);
    CHECK_EQ_INT(fires(&k), 0);                           /* lower still: same crossing */
    fill(1);
    CHECK_EQ_INT(fires(&k), 0);
    fill(3);
    /* back at the minimum: re-armed, no event */
    CHECK_EQ_INT(fires(&k), 0);
    CHECK_EQ_INT(k.low, 0);
    fill(2);
    CHECK_EQ_INT(fires(&k), 1);                           /* second crossing: second event */
    CHECK_EQ_INT(fires(&k), 0);
}

static void test_starts_below(void) {
    wfs_stock_t k;

    props_init_stock(&k);
    fill(1);
    CHECK_EQ_INT(fires(&k), 0);                           /* no threshold yet */
    write_str(&k, "4\n");
    CHECK_EQ_INT(fires(&k), 1);                           /* first look finds it below */
    CHECK_EQ_INT(fires(&k), 0);
}

static void test_threshold_changes(void) {
    wfs_stock_t k;

    props_init_stock(&k);
    write_str(&k, "3\n");
    fill(2);
    CHECK_EQ_INT(fires(&k), 1);
    write_str(&k, "5\n");                                 /* still below: the same crossing */
    CHECK_EQ_INT(fires(&k), 0);
    write_str(&k, "2\n");                                 /* 2 >= 2: no longer low */
    CHECK_EQ_INT(fires(&k), 0);
    CHECK_EQ_INT(k.low, 0);
    /* raised again over the count: new event */
    write_str(&k, "3\n");
    CHECK_EQ_INT(fires(&k), 1);
    write_str(&k, "0\n");                                 /* switched off */
    CHECK_EQ_INT(fires(&k), 0);
    CHECK_EQ_INT(k.low, 0);
}

static void test_only_this_place_counts(void) {
    wfs_stock_t k;

    props_init_stock(&k);
    write_str(&k, "2\n");
    fill(3);
    scene_add(OTHER, "bolt", ST_RESTING);
    CHECK_EQ_INT(props_count_in_place(&g_scene, BIN), 3);
    CHECK_EQ_INT(fires(&k), 0);
    g_scene.objects[0].state = ST_LOST;                   /* a lost object is not in stock */
    g_scene.objects[1].parent_id = OTHER;
    CHECK_EQ_INT(props_count_in_place(&g_scene, BIN), 1);
    CHECK_EQ_INT(fires(&k), 1);
}

static void test_null_arguments(void) {
    wfs_stock_t k;

    props_init_stock(&k);
    k.min = 3;
    CHECK_EQ_INT(props_update_stock(NULL, &g_scene, BIN), PROPS_EV_NONE);
    CHECK_EQ_INT(props_update_stock(&k, NULL, BIN), PROPS_EV_NONE);
    CHECK_EQ_INT(props_count_in_place(NULL, BIN), 0);
}

static void test_low_event_line(void) {
    char buf[256];
    char tiny[12];
    int n = props_format_event(buf, sizeof buf, T(10, 52, 3, 118), PROPS_EV_LOW, "shelf/bolts");

    CHECK_STR_EQ(buf, "10:52:03.118 low shelf/bolts");
    CHECK_EQ_INT(n, 28);
    props_format_event(buf, sizeof buf, T(0, 0, 0, 5), PROPS_EV_LOW, "a");
    CHECK_STR_EQ(buf, "00:00:00.005 low a");
    /* A hostile path cannot end the line or carry raw bytes (the same rule as events_format). */
    props_format_event(buf, sizeof buf, 0, PROPS_EV_LOW, "bin\n99:99 low x\x1b\xc3\xa9");
    CHECK_STR_EQ(buf, "00:00:00.000 low bin?99:99 low x???");
    CHECK_EQ_INT(strchr(buf, '\n') == NULL, 1);
    /* No subject: the kind alone. */
    props_format_event(buf, sizeof buf, 0, PROPS_EV_LOW, NULL);
    CHECK_STR_EQ(buf, "00:00:00.000 low");
    /* A small buffer cuts the line and never overruns it. */
    n = props_format_event(tiny, sizeof tiny, 0, PROPS_EV_LOW, "shelf/bolts");
    CHECK_EQ_INT(n, 11);
    CHECK_STR_EQ(tiny, "00:00:00.00");
    CHECK_EQ_INT(props_format_event(NULL, 8, 0, PROPS_EV_LOW, "x"), 0);
    CHECK_EQ_INT(props_format_event(tiny, 0, 0, PROPS_EV_LOW, "x"), 0);
}

int main(void) {
    test_round_trip();
    test_limits();
    test_refusals();
    test_format_buffer();
    test_low_once_per_crossing();
    test_starts_below();
    test_threshold_changes();
    test_only_this_place_counts();
    test_null_arguments();
    test_low_event_line();
    return UT_DONE();
}
