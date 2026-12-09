// SOURCES: qnx/scene/names.c qnx/eyes/sanitize.c
/* tests/unit/test_names_assign.c -- deterministic names at boot. Every track confirmed inside
 * the settle window is named as one batch when the window closes, in the order of the demo
 * layout (place index, row, x, id); later tracks are named at once, in confirmation order. The
 * demo objects below are the 15 of docs/demo.md with their places' list order and positions. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/sanitize.h"
#include "../../qnx/scene/names.h"
#include "ut.h"

#define SEC 1000000000ULL
#define START (5 * SEC)
#define WINDOW ((uint64_t)WFS_NAMES_SETTLE_MS * 1000000ULL)
#define END (START + WINDOW)

enum { BENCH, ZONE, SHELF, LOWER, UPPER, ORDERS, T1042, T1043, T1044, INBOX, BIN };

typedef struct {
    const char *cls;
    uint32_t    place;
    double      x, y;
    const char *want;               /* the name the batch must give it */
} demo_t;

static const demo_t DEMO[] = {
    { "gear",         UPPER, 0.64, -0.15, "gear" },
    { "gear",         UPPER, 0.64, -0.05, "gear.2" },
    { "bracket",      UPPER, 0.64,  0.05, "bracket" },
    { "sensor-box",   UPPER, 0.64,  0.15, "sensor-box" },
    { "oil-bottle",   LOWER, 0.52, -0.15, "oil-bottle" },
    { "vial",         LOWER, 0.52, -0.05, "vial" },
    { "solvent",      LOWER, 0.52,  0.05, "solvent" },
    { "motor",        LOWER, 0.52,  0.15, "motor" },
    { "ball-bearing", BENCH, 0.30,  0.54, "ball-bearing" },
    { "apple",        BENCH, 0.30, -0.54, "apple" },
    { "gear",         T1042, 0.28,  0.25, "gear.3" },
    { "gear",         T1042, 0.36,  0.25, "gear.4" },
    { "gear",         T1042, 0.28,  0.33, "gear.5" },
    { "gear",         T1042, 0.36,  0.33, "gear.6" },
    { "gear",         T1042, 0.28,  0.41, "gear.7" },
};
#define ND ((int)(sizeof DEMO / sizeof DEMO[0]))

static uint64_t rng = 12345;

static unsigned rnd(void) {
    rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)(rng >> 33);
}

static const char *name_of(const wfs_name_table_t *t, uint32_t id) {
    const wfs_name_entry_t *e = names_find(t, id);
    return e == NULL ? "(none)" : e->name;
}

/* The demo objects in a random order, with random ids and confirmation times inside the window,
 * and a position error of +-jitter on x and y. id[i] is the id of DEMO[i]. */
static void shuffled(names_cand_t *c, uint32_t *id, double jitter) {
    int order[ND];

    for (int i = 0; i < ND; i++) {
        order[i] = i;
    }
    for (int i = ND - 1; i > 0; i--) {
        int j = (int)(rnd() % (unsigned)(i + 1)), k = order[i];
        order[i] = order[j];
        order[j] = k;
    }
    for (int i = 0; i < ND; i++) {
        id[i] = 100u + (rnd() % 1000u) * 16u + (uint32_t)i;      /* distinct, any order */
    }
    for (int i = 0; i < ND; i++) {
        int d = order[i];
        c[i] = (names_cand_t){ id[d], DEMO[d].cls, DEMO[d].place,
                               DEMO[d].x + jitter * ((double)(rnd() % 2001) / 1000.0 - 1.0),
                               DEMO[d].y + jitter * ((double)(rnd() % 2001) / 1000.0 - 1.0),
                               START + 1 + rnd() % (WINDOW - 2) };
    }
}

/* The same names on every boot, however the tracks were confirmed and however the ids fell. */
static void test_demo_names_do_not_depend_on_order(void) {
    for (int run = 0; run < 300; run++) {
        wfs_name_table_t t;
        names_cand_t c[ND];
        uint32_t id[ND];

        names_init(&t);
        shuffled(c, id, run % 2 ? 0.004 : 0.0);                  /* half the runs with noise */
        CHECK_EQ_INT(names_assign(&t, c, ND, START, END, 1001, 100, 0664), ND);
        CHECK_EQ_INT((int)t.n, ND);
        for (int i = 0; i < ND; i++) {
            CHECK_STR_EQ(name_of(&t, id[i]), DEMO[i].want);
        }
    }
}

/* Nothing is named before the window closes; on its last nanosecond still nothing; on the
 * first nanosecond after it, everything. */
static void test_window_closes_exactly(void) {
    wfs_name_table_t t;
    names_cand_t c[ND];
    uint32_t id[ND];

    names_init(&t);
    shuffled(c, id, 0.0);
    CHECK_EQ_INT(names_assign(&t, c, ND, START, START, 1001, 100, 0664), 0);
    CHECK_EQ_INT(names_assign(&t, c, ND, START, END - 1, 1001, 100, 0664), 0);
    CHECK_EQ_INT((int)t.n, 0);
    CHECK_EQ_INT(names_assign(&t, c, ND, START, END, 1001, 100, 0664), ND);
    CHECK_EQ_INT(names_assign(&t, c, ND, START, END + SEC, 1001, 100, 0664), 0);   /* once only */
    CHECK_EQ_INT((int)t.n, ND);
    CHECK_STR_EQ(name_of(&t, id[0]), "gear");
}

/* A track confirmed after the window is named at once, in confirmation order (not in batch
 * order), after the batch; it gets the next free number. */
static void test_late_tracks_in_confirmation_order(void) {
    wfs_name_table_t t;
    names_cand_t c[4] = {
        { 7, "gear", UPPER, 0.64, -0.15, START + SEC },          /* the batch's only gear */
        { 3, "gear", UPPER, 0.64, -0.40, END + 2 * SEC },        /* first by place, row, x: late */
        { 9, "gear", T1042, 0.90,  0.90, END + 1 * SEC }, /* last by place; confirmed first */
        { 5, "apple", BENCH, 0.1, 0.1, END },                    /* confirmed on the closing ns */
    };

    names_init(&t);
    /* at END: the batch, and the apple confirmed on that nanosecond; the others are not yet */
    CHECK_EQ_INT(names_assign(&t, c, 4, START, END, 1001, 100, 0664), 2);
    CHECK_STR_EQ(name_of(&t, 7), "gear");
    CHECK_STR_EQ(name_of(&t, 5), "apple");
    CHECK(names_find(&t, 9) == NULL && names_find(&t, 3) == NULL);
    CHECK_EQ_INT(names_assign(&t, c, 4, START, END + 3 * SEC, 1001, 100, 0664), 2);
    CHECK_STR_EQ(name_of(&t, 9), "gear.2");
    CHECK_STR_EQ(name_of(&t, 3), "gear.3");
    /* the batch and the late ones in one call: the batch first, so it gets the low numbers */
    names_init(&t);
    CHECK_EQ_INT(names_assign(&t, c, 4, START, END + 3 * SEC, 1001, 100, 0664), 4);
    CHECK_STR_EQ(name_of(&t, 7), "gear");
    CHECK_STR_EQ(name_of(&t, 9), "gear.2");
    CHECK_STR_EQ(name_of(&t, 3), "gear.3");
}

/* Order inside a place: rows by y in bands, then x, then id. Sensor noise within a band does not
 * swap two objects of one row. */
static void test_row_bands_and_x(void) {
    wfs_name_table_t t;
    names_cand_t c[] = {
        { 1, "gear", T1042, 0.36, 0.2505, START + 1 },           /* same row as 2 and 3 */
        { 2, "gear", T1042, 0.28, 0.2495, START + 2 },           /* smaller x: first */
        { 3, "gear", T1042, 0.44, 0.2502, START + 3 },
        { 4, "gear", T1042, 0.10, 0.2701, START + 4 },           /* the next row */
        { 5, "gear", T1042, 0.99, 0.2300, START + 5 },           /* the row before: first of all */
        { 6, "gear", T1042, 0.28, 0.2495, START + 6 },           /* a tie on place, row and x: id */
    };

    names_init(&t);
    CHECK_EQ_INT(names_assign(&t, c, 6, START, END, 1001, 100, 0664), 6);
    CHECK_STR_EQ(name_of(&t, 5), "gear");
    CHECK_STR_EQ(name_of(&t, 2), "gear.2");
    CHECK_STR_EQ(name_of(&t, 6), "gear.3");
    CHECK_STR_EQ(name_of(&t, 1), "gear.4");
    CHECK_STR_EQ(name_of(&t, 3), "gear.5");
    CHECK_STR_EQ(name_of(&t, 4), "gear.6");
    /* negative y: the bands are floors, so -0.001 and -0.019 share one band (-1), -0.021 is in
     * the one before it, and 0.019 is in band 0: 4 (-0.019, x 0.9) comes before 5 (0.019, x 0.1) */
    names_cand_t n[] = {
        { 1, "vial", BENCH, 0.9, -0.001, START },
        { 2, "vial", BENCH, 0.1, -0.019, START },
        { 3, "vial", BENCH, 0.5, -0.021, START },
        { 4, "vial", ORDERS, 0.9, -0.019, START },
        { 5, "vial", ORDERS, 0.1, 0.019, START },
    };
    names_init(&t);
    CHECK_EQ_INT(names_assign(&t, n, 5, START, END, 1001, 100, 0664), 5);
    CHECK_STR_EQ(name_of(&t, 3), "vial");
    CHECK_STR_EQ(name_of(&t, 2), "vial.2");
    CHECK_STR_EQ(name_of(&t, 1), "vial.3");
    CHECK_STR_EQ(name_of(&t, 4), "vial.4");
    CHECK_STR_EQ(name_of(&t, 5), "vial.5");
}

/* An unknown place, a NaN and a huge value sort last; nothing sorts before a real place. */
static void test_unplaced_and_odd_positions_last(void) {
    wfs_name_table_t t;
    names_cand_t c[] = {
        { 1, "gear", NAMES_NO_PLACE, 0.0, 0.0, START },
        { 2, "gear", UPPER, NAN, 0.1, START },
        { 3, "gear", UPPER, 0.5, NAN, START },
        { 4, "gear", UPPER, 0.5, 1e300, START },
        { 5, "gear", UPPER, 0.5, -1e300, START },
        { 6, "gear", UPPER, 0.5, 0.1, START },
    };

    names_init(&t);
    CHECK_EQ_INT(names_assign(&t, c, 6, START, END, 1001, 100, 0664), 6);
    CHECK_STR_EQ(name_of(&t, 5), "gear");                        /* the lowest finite row */
    CHECK_STR_EQ(name_of(&t, 6), "gear.2");
    CHECK_STR_EQ(name_of(&t, 2), "gear.3");                      /* same row as 6, x NaN last */
    CHECK_STR_EQ(name_of(&t, 4), "gear.4");                      /* the clamped high row */
    CHECK_STR_EQ(name_of(&t, 3), "gear.5");                      /* NaN row after every real row */
    CHECK_STR_EQ(name_of(&t, 1), "gear.6");                      /* no place at all: last */
}

static void test_place_rank(void) {
    wfs_place_t p[3];

    memset(p, 0, sizeof p);
    p[0].id = 10;
    p[1].id = 20;
    p[2].id = 30;
    CHECK_EQ_INT(names_place_rank(p, 3, 10), 0);
    CHECK_EQ_INT(names_place_rank(p, 3, 30), 2);
    CHECK_EQ_INT((long long)names_place_rank(p, 3, 99), (long long)NAMES_NO_PLACE);
    CHECK_EQ_INT((long long)names_place_rank(p, 3, 0), (long long)NAMES_NO_PLACE);
    CHECK_EQ_INT((long long)names_place_rank(p, 2, 30), (long long)NAMES_NO_PLACE);
    CHECK_EQ_INT((long long)names_place_rank(NULL, 3, 10), (long long)NAMES_NO_PLACE);
}

/* Names that the table already holds (a restart that loaded it) are kept; a track that has a
 * name is skipped; new ones take the next free number. Owner, mode and class are applied. */
static void test_existing_names_and_fields(void) {
    wfs_name_table_t t;
    wfs_name_entry_t e;
    names_cand_t c[] = {
        { 5, "gear", UPPER, 0.64, -0.15, START },                /* already named, "gear" */
        { 6, "gear", UPPER, 0.64, -0.05, START },
        { 7, "", BENCH, 0.1, 0.1, START },                       /* the model said nothing */
        { 8, "../Ev il\x01", BENCH, 0.2, 0.1, START },           /* a hostile word */
    };
    const wfs_name_entry_t *f;

    names_init(&t);
    memset(&e, 0, sizeof e);
    e.id = 5;
    snprintf(e.name, sizeof e.name, "gear");
    snprintf(e.cls, sizeof e.cls, "gear");
    e.uid = 1;
    e.gid = 2;
    e.mode = 0600;
    e.user_named = 1;
    CHECK_EQ_INT(names_set(&t, &e), 0);
    CHECK_EQ_INT(names_assign(&t, c, 4, START, END, 1001, 100, 0664), 3);
    f = names_find(&t, 5);
    CHECK(f != NULL && f->uid == 1 && f->gid == 2 && f->mode == 0600 && f->user_named == 1);
    CHECK_STR_EQ(name_of(&t, 6), "gear.2");
    f = names_find(&t, 6);
    CHECK(f != NULL && f->uid == 1001 && f->gid == 100 && f->mode == 0664 && f->user_named == 0);
    CHECK_STR_EQ(f != NULL ? f->cls : "(none)", "gear");
    CHECK_STR_EQ(name_of(&t, 7), "unknown");
    f = names_find(&t, 7);
    CHECK_STR_EQ(f != NULL ? f->cls : "(none)", "unknown");
    CHECK(sanitize_name_ok(name_of(&t, 8), WFS_NAME_LEN - 1));
}

static void test_errors(void) {
    wfs_name_table_t t;
    names_cand_t c[WFS_MAX_OBJECTS + 1];
    wfs_name_entry_t e;

    names_init(&t);
    memset(c, 0, sizeof c);
    CHECK_EQ_INT(names_assign(NULL, c, 1, START, END, 1, 1, 1), NAMES_E_ARG);
    CHECK_EQ_INT(names_assign(&t, NULL, 1, START, END, 1, 1, 1), NAMES_E_ARG);
    CHECK_EQ_INT(names_assign(&t, c, WFS_MAX_OBJECTS + 1, START, END, 1, 1, 1), NAMES_E_ARG);
    CHECK_EQ_INT(names_assign(&t, NULL, 0, START, END, 1, 1, 1), 0);     /* nothing to do */
    CHECK_EQ_INT(names_assign(&t, c, 0, START, END, 1, 1, 1), 0);
    /* a full table of user-named identities: the error comes back, the table is untouched */
    memset(&e, 0, sizeof e);
    for (uint32_t i = 1; i <= WFS_NAMES_MAX; i++) {
        e.id = i;
        snprintf(e.name, sizeof e.name, "n%u", (unsigned)i);
        snprintf(e.cls, sizeof e.cls, "x");
        e.mode = 0664;
        e.user_named = 1;
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    names_cand_t one = { 1000, "gear", UPPER, 0, 0, START };
    CHECK_EQ_INT(names_assign(&t, &one, 1, START, END, 1, 1, 0664), NAMES_E_FULL);
    CHECK_EQ_INT((int)t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 1000) == NULL);
    /* an end past the top of the clock does not wrap: the batch just waits */
    names_init(&t);
    CHECK_EQ_INT(names_assign(&t, &one, 1, UINT64_MAX - 5, UINT64_MAX - 1, 1, 1, 0664), 0);
    one.confirmed_ns = UINT64_MAX;
    CHECK_EQ_INT(names_assign(&t, &one, 1, UINT64_MAX - 5, UINT64_MAX, 1, 1, 0664), 1);
}

/* SEC-85 (FS-8): a full table gives up only the name of an id that is not in the scene. */
static void test_full_table_spares_live_names(void) {
    static wfs_name_table_t t;
    wfs_name_entry_t e;
    names_cand_t c[WFS_MAX_OBJECTS];
    uint32_t i;

    names_init(&t);
    memset(&e, 0, sizeof e);
    for (i = 1; i <= WFS_NAMES_MAX; i++) {
        e.id = i;
        snprintf(e.name, sizeof e.name, "n%u", (unsigned)i);
        snprintf(e.cls, sizeof e.cls, "x");
        e.mode = 0664;
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    /* The scene has ids 1..WFS_MAX_OBJECTS-1, all named, and one new track. The oldest entries
     * are live, so the first idle one, WFS_MAX_OBJECTS, goes. */
    memset(c, 0, sizeof c);
    for (i = 0; i + 1 < WFS_MAX_OBJECTS; i++) {
        c[i] = (names_cand_t){ i + 1, "x", 0, 0, 0, START };
    }
    c[WFS_MAX_OBJECTS - 1] = (names_cand_t){ 1000, "gear", 0, 0, 0, START };
    CHECK_EQ_INT(names_assign(&t, c, WFS_MAX_OBJECTS, START, END, 1, 1, 0664), 1);
    CHECK_EQ_INT((int)t.n, WFS_NAMES_MAX);
    for (i = 1; i < WFS_MAX_OBJECTS; i++) {
        CHECK(names_find(&t, i) != NULL);
    }
    CHECK(names_find(&t, WFS_MAX_OBJECTS) == NULL);
    CHECK(names_find(&t, WFS_MAX_OBJECTS + 1) != NULL);
    CHECK_STR_EQ(name_of(&t, 1000), "gear");

    /* Now every idle one is user-named (id WFS_MAX_OBJECTS-1 leaves the scene when 1000 takes
     * its place in the list): nothing may go, the table is untouched. */
    for (i = 0; i < t.n; i++) {
        t.e[i].user_named = t.e[i].id >= WFS_MAX_OBJECTS - 1;
    }
    c[WFS_MAX_OBJECTS - 1] = (names_cand_t){ 2000, "gear", 0, 0, 0, START };
    c[WFS_MAX_OBJECTS - 2] = (names_cand_t){ 1000, "gear", 0, 0, 0, START };   /* 1000 is user's */
    CHECK_EQ_INT(names_assign(&t, c, WFS_MAX_OBJECTS, START, END, 1, 1, 0664), NAMES_E_FULL);
    CHECK_EQ_INT((int)t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 2000) == NULL);
    for (i = 1; i < WFS_MAX_OBJECTS - 1; i++) {
        CHECK(names_find(&t, i) != NULL);
    }
}

int main(void) {
    test_demo_names_do_not_depend_on_order();
    test_window_closes_exactly();
    test_late_tracks_in_confirmation_order();
    test_row_bands_and_x();
    test_unplaced_and_odd_positions_last();
    test_place_rank();
    test_existing_names_and_fields();
    test_errors();
    test_full_table_spares_live_names();
    return UT_DONE();
}
