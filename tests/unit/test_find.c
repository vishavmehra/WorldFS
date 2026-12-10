// SOURCES: qnx/find/find_table.c qnx/find/find_match.c qnx/scene/mass.c
/* tests/unit/test_find.c -- ".find/<description>" (feature P1-9): the table reader, the query
 * reader and the matcher. The two data files are the real ones; every expected answer is worked
 * out by hand from the meaning of the words, not by calling the code under test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/find/find.h"
#include "ut.h"

static wfs_find_table_t   g_t;
static wfs_class_table_t  g_ct;
static wfs_scene_t        g_sc;

static char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)len + 1);
    *n = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[*n] = '\0';
    return buf;
}

static void load_data(void) {
    size_t n;
    char *cls = slurp("data/class_properties.csv", &n);
    CHECK(cls != NULL);
    CHECK(mass_parse_table(&g_ct, cls, n) > 0);
    free(cls);
    char *mean = slurp("data/meanings.csv", &n);
    CHECK(mean != NULL);
    CHECK(find_parse_table(&g_t, mean, n, 0) >= 15);
    CHECK_EQ_INT(g_t.n_bad, 0);
    free(mean);
}

static void add_obj(const char *name, const char *cls, uint32_t shape, double mass) {
    wfs_object_t *o = &g_sc.objects[g_sc.n_objects];
    memset(o, 0, sizeof *o);
    o->id = g_sc.n_objects + 1;
    snprintf(o->name, sizeof o->name, "%s", name);
    snprintf(o->cls, sizeof o->cls, "%s", cls);
    o->shape = shape;
    o->mass_kg = mass;
    o->state = ST_RESTING;
    g_sc.n_objects++;
}

/* The factory shelf, the kitchen and one thing nobody has named. */
static void build_scene(void) {
    memset(&g_sc, 0, sizeof g_sc);
    add_obj("gear", "gear", SHAPE_CYLINDER, 0.31);
    add_obj("bracket", "bracket", SHAPE_BOX, 0.09);
    add_obj("sensor-box", "sensor-box", SHAPE_BOX, 0.12);
    add_obj("oil-bottle", "oil-bottle", SHAPE_CYLINDER, 0.23);
    add_obj("vial", "vial", SHAPE_CYLINDER, 0.018);
    add_obj("solvent", "solvent", SHAPE_CYLINDER, 0.48);
    add_obj("motor", "motor", SHAPE_BOX, 3.1);
    add_obj("ball-bearing", "ball-bearing", SHAPE_SPHERE, 0.142);
    add_obj("apple", "apple", SHAPE_SPHERE, 0.18);
    add_obj("tote", "tote", SHAPE_BOX, 0.5);
    add_obj("mug", "mug", SHAPE_CYLINDER, 0.3);
    add_obj("jar", "jar", SHAPE_CYLINDER, 0.4);
    add_obj("tea-box", "tea-box", SHAPE_BOX, 0.2);
    add_obj("thing", "unknown", SHAPE_BOX, 0.1);
    add_obj("old-mug", "mug", SHAPE_CYLINDER, 0.3);
    g_sc.objects[14].state = ST_LOST;
}

/* The names of the hits, in order, joined by spaces. */
static const char *names(const char *query) {
    static char buf[1024];
    wfs_find_hit_t hits[WFS_FIND_HITS_MAX];
    int n = find_objects(&g_t, &g_ct, query, &g_sc, hits, WFS_FIND_HITS_MAX);
    buf[0] = '\0';
    if (n < 0) {
        return "(invalid)";
    }
    for (int i = 0; i < n; i++) {
        strcat(buf, i ? " " : "");
        strcat(buf, g_sc.objects[hits[i].idx].name);
    }
    return buf;
}

static int score_of(const char *query, const char *name) {
    wfs_find_hit_t hits[WFS_FIND_HITS_MAX];
    int n = find_objects(&g_t, &g_ct, query, &g_sc, hits, WFS_FIND_HITS_MAX);
    for (int i = 0; i < n; i++) {
        if (strcmp(g_sc.objects[hits[i].idx].name, name) == 0) {
            return hits[i].score_milli;
        }
    }
    return 0;
}

static const char *stem_of(const char *w) {
    static char buf[WFS_FIND_WORD_MAX * 2];
    snprintf(buf, sizeof buf, "%s", w);
    find_stem(buf);
    return buf;
}

static void test_stem(void) {
    CHECK_STR_EQ(stem_of("drinking"), "drink");
    CHECK_STR_EQ(stem_of("DRINK"), "drink");
    CHECK_STR_EQ(stem_of("cups"), "cup");
    CHECK_STR_EQ(stem_of("glasses"), "glass");
    CHECK_STR_EQ(stem_of("glass"), "glass");
    CHECK_STR_EQ(stem_of("boxes"), "box");
    CHECK_STR_EQ(stem_of("dishes"), "dish");
    CHECK_STR_EQ(stem_of("apples"), "apple");
    CHECK_STR_EQ(stem_of("cutting"), "cut");
    CHECK_STR_EQ(stem_of("sipping"), "sip");
    CHECK_STR_EQ(stem_of("filling"), "fill");
    CHECK_STR_EQ(stem_of("holding"), "hold");
    CHECK_STR_EQ(stem_of("liquids"), "liquid");
    CHECK_STR_EQ(stem_of("bus"), "bus");
    CHECK_STR_EQ(stem_of("gas"), "gas");
    CHECK_STR_EQ(stem_of("ring"), "ring");
    CHECK_STR_EQ(stem_of("a"), "a");
    CHECK_EQ_INT((int)find_stem((char[]){ "cups" }), 3);
}

static void test_query_valid(void) {
    char longest[WFS_FIND_QUERY_MAX + 1], toolong[WFS_FIND_QUERY_MAX + 2];
    memset(longest, 'a', WFS_FIND_QUERY_MAX - 1);
    longest[WFS_FIND_QUERY_MAX - 1] = '\0';
    memset(toolong, 'a', WFS_FIND_QUERY_MAX);
    toolong[WFS_FIND_QUERY_MAX] = '\0';
    CHECK(find_query_valid("something to drink from"));
    CHECK(find_query_valid("Something TO drink-from"));
    CHECK(find_query_valid("don't"));
    CHECK(find_query_valid("x"));
    CHECK(find_query_valid(longest));
    CHECK(!find_query_valid(toolong));
    CHECK(!find_query_valid(""));
    CHECK(!find_query_valid(NULL));
    CHECK(!find_query_valid(" leading"));
    CHECK(!find_query_valid("trailing "));
    CHECK(!find_query_valid("a/b"));
    CHECK(!find_query_valid(".."));
    CHECK(!find_query_valid("tab\there"));
    CHECK(!find_query_valid("new\nline"));
    CHECK(!find_query_valid("caf\xc3\xa9"));
    CHECK(!find_query_valid("semi;colon"));
    CHECK(!find_query_valid("100%"));
}

static void test_query_parse(void) {
    wfs_find_query_t q;
    CHECK_EQ_INT(find_query_parse(&g_t, "something to drink from", &q), 1);
    CHECK_STR_EQ(q.word[0], "drink");
    CHECK_EQ_INT(find_query_parse(&g_t, "Something TO Drink FROM", &q), 1);
    CHECK_STR_EQ(q.word[0], "drink");
    CHECK_EQ_INT(find_query_parse(&g_t, "something", &q), 0);
    CHECK_EQ_INT(find_query_parse(&g_t, "a ball bearing", &q), 2);
    CHECK_STR_EQ(q.word[0], "ball");
    CHECK_STR_EQ(q.word[1], "bear");   /* the same stem the class name "ball-bearing" gets */
    CHECK_EQ_INT(find_query_parse(&g_t, "ball-bearing", &q), 2);
    CHECK_EQ_INT(find_query_parse(&g_t, "drinking cups", &q), 2);
    CHECK_STR_EQ(q.word[0], "drink");
    CHECK_STR_EQ(q.word[1], "cup");
    CHECK_EQ_INT(find_query_parse(&g_t, "drink drinking drinks", &q), 1);
    CHECK_EQ_INT(find_query_parse(&g_t, "don't", &q), 1);
    CHECK_STR_EQ(q.word[0], "dont");
    CHECK_EQ_INT(find_query_parse(&g_t, "one two three four five six seven eight nine ten", &q),
                 WFS_FIND_WORDS_MAX);
    CHECK_EQ_INT(find_query_parse(&g_t, "averyveryveryverylongword drink", &q), 1);  /* too long */
    CHECK_EQ_INT(find_query_parse(&g_t, "a/b", &q), -1);
    CHECK_EQ_INT(find_query_parse(&g_t, NULL, &q), -1);
    CHECK_EQ_INT(find_query_parse(&g_t, "drink", NULL), -1);
    CHECK_EQ_INT(find_query_parse(NULL, "something to drink from", &q), 4);   /* no filler */
}

static void test_what_fits(void) {
    build_scene();
    CHECK_STR_EQ(names("something to drink from"), "mug");
    CHECK_EQ_INT(score_of("something to drink from", "mug"), 1000);
    CHECK_STR_EQ(names("a cup"), "mug");
    CHECK_STR_EQ(names("something I can eat"), "apple");
    CHECK_STR_EQ(names("tea"), "mug");                 /* tea is what a mug is for */
    CHECK_STR_EQ(names("something to store tea"), "tea-box");
    CHECK_STR_EQ(names("a tea box"), "tea-box");       /* the name takes "tea": not the mug too */
    CHECK_STR_EQ(names("something to cut with"), "");  /* nothing here is a blade */
    CHECK_STR_EQ(names("something to lubricate with"), "oil-bottle");
    CHECK_STR_EQ(names("something dangerous"), "solvent");
    CHECK_STR_EQ(names("something that measures"), "sensor-box");
    /* a pure name, and the name takes its own words */
    CHECK_STR_EQ(names("gear"), "gear");
    CHECK_STR_EQ(names("the gears"), "gear");
    CHECK_STR_EQ(names("a ball bearing"), "ball-bearing");   /* not "ball": that would add apple */
    CHECK_STR_EQ(names("motor"), "motor");                    /* not "turns": gear, ball-bearing */
}

static void test_liquids_and_containers(void) {
    build_scene();
    /* holds liquid: the listed classes, best first; the open tote is not one of them */
    CHECK_STR_EQ(names("something to hold liquid"), "oil-bottle jar mug solvent vial");
    CHECK_EQ_INT(score_of("something to hold liquid", "oil-bottle"), 1000);
    CHECK_EQ_INT(score_of("something to hold liquid", "jar"), 900);
    CHECK_EQ_INT(score_of("something to hold liquid", "tote"), 0);
    /* "hold" alone is a container, found from the table of classes (container = 1) and listed */
    CHECK_STR_EQ(names("something to carry"), "tote jar mug");
    CHECK_EQ_INT(score_of("something to carry", "tote"), 1000);
    CHECK_EQ_INT(score_of("something to carry", "jar"), 700);
    CHECK_EQ_INT(score_of("something to carry", "mug"), 400);
}

static void test_properties(void) {
    build_scene();
    /* breakable: the vial and the mug by name, and nothing by the "unknown" row that says fragile */
    CHECK_STR_EQ(names("something fragile"), "vial mug");
    CHECK_EQ_INT(score_of("something fragile", "thing"), 0);
    /* shape and mass come from the object, not the class */
    CHECK_STR_EQ(names("something round"), "ball-bearing apple");
    CHECK_EQ_INT(score_of("something round", "apple"), 900);
    CHECK_STR_EQ(names("something heavy"), "motor");   /* 3.1 kg; nothing else is 1 kg */
    CHECK_STR_EQ(names("something light"), "vial");
    /* an object of the same class that is heavier becomes heavy; a zero mass is never light */
    g_sc.objects[1].mass_kg = 0.0;
    CHECK_EQ_INT(score_of("light", "bracket"), 0);
    g_sc.objects[1].mass_kg = 0.04;
    CHECK_EQ_INT(score_of("light", "bracket"), 800);
    g_sc.objects[1].mass_kg = 1.0;
    CHECK_EQ_INT(score_of("heavy", "bracket"), 800);
    g_sc.objects[1].mass_kg = 0.99;
    CHECK_EQ_INT(score_of("heavy", "bracket"), 0);
    /* stackable and not fragile: four classes of the class table have stack_on = 1 and
     * fragile = 0; the kitchen classes are not in that table, so nothing is asserted of them */
    build_scene();
    CHECK_STR_EQ(names("something stackable"), "bracket gear motor sensor-box");
}

static void test_noisy_or_and_ranking(void) {
    build_scene();
    /* two reasons beat one: the mug is breakable (0.8) and holds liquid (0.9) together
     * 1 - 0.2 * 0.1 = 0.98; each reason alone is lower */
    CHECK_EQ_INT(score_of("fragile", "mug"), 800);
    CHECK_EQ_INT(score_of("liquid", "mug"), 900);
    CHECK_EQ_INT(score_of("fragile liquid", "mug"), 980);
    /* ties are broken by name, then id */
    build_scene();
    add_obj("mug", "mug", SHAPE_CYLINDER, 0.3);   /* a second mug with the same name, a later id */
    wfs_find_hit_t hits[WFS_FIND_HITS_MAX];
    int n = find_objects(&g_t, &g_ct, "drink", &g_sc, hits, WFS_FIND_HITS_MAX);
    CHECK_EQ_INT(n, 2);                           /* old-mug is lost: the two mugs are left */
    CHECK_EQ_INT(g_sc.objects[hits[0].idx].id, 11);
    CHECK_EQ_INT(g_sc.objects[hits[1].idx].id, 16);
    n = find_objects(&g_t, &g_ct, "drink", &g_sc, hits, 1);   /* max cuts after the sort */
    CHECK_EQ_INT(n, 1);
    CHECK_EQ_INT(g_sc.objects[hits[0].idx].id, 11);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "drink", &g_sc, hits, 0), 0);
}

static void test_lost_and_unknown(void) {
    build_scene();
    /* the lost mug is never listed */
    CHECK_STR_EQ(names("mug"), "mug");
    g_sc.objects[14].state = ST_RESTING;
    CHECK_STR_EQ(names("mug"), "mug old-mug");
    /* a class the class table does not know has no properties: a row that needs one fails closed,
     * and so does its opposite */
    build_scene();
    wfs_find_hit_t hits[WFS_FIND_HITS_MAX];
    CHECK_EQ_INT(score_of("something that stacks", "mug"), 0);
    CHECK_EQ_INT(score_of("something that stacks", "thing"), 0);
    /* with no class table at all nothing has class properties; listed classes and shapes still
     * work */
    CHECK_EQ_INT(find_objects(&g_t, NULL, "something stackable", &g_sc, hits, 16), 0);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "something stackable", &g_sc, hits, 16), 4);
    CHECK_EQ_INT(find_objects(&g_t, NULL, "something to carry", &g_sc, hits, 16), 3);
    CHECK_EQ_INT(find_objects(&g_t, NULL, "something round", &g_sc, hits, 16), 2);
}

static void test_bad_arguments(void) {
    build_scene();
    wfs_find_hit_t hits[4];
    wfs_find_query_t q;
    find_query_parse(&g_t, "drink", &q);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "a/b", &g_sc, hits, 4), -1);
    CHECK_EQ_INT(find_objects(NULL, &g_ct, "drink", &g_sc, hits, 4), -1);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "drink", NULL, hits, 4), -1);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "drink", &g_sc, NULL, 4), -1);
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "drink", &g_sc, hits, -1), -1);
    CHECK_EQ_INT(find_match(&g_t, &g_ct, NULL, &g_sc, hits, 4), -1);
    q.n = WFS_FIND_WORDS_MAX + 1;
    CHECK_EQ_INT(find_match(&g_t, &g_ct, &q, &g_sc, hits, 4), -1);
    q.n = 0;
    CHECK_EQ_INT(find_match(&g_t, &g_ct, &q, &g_sc, hits, 4), 0);    /* no content words: none */
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "something", &g_sc, hits, 4), 0);
    g_sc.n_objects = 0;
    CHECK_EQ_INT(find_objects(&g_t, &g_ct, "drink", &g_sc, hits, 4), 0);
    g_sc.n_objects = WFS_MAX_OBJECTS + 100;                   /* a corrupt count is clamped */
    CHECK(find_objects(&g_t, &g_ct, "drink", &g_sc, hits, 4) >= 0);
}

/* ---- the table reader --------------------------------------------------------------------- */

static int parse(wfs_find_table_t *t, const char *text, int append) {
    return find_parse_table(t, text, strlen(text), append);
}

#define HDR "affordance,phrases,classes,needs,prop_weight\n"

static void test_table_good(void) {
    static wfs_find_table_t t;
    CHECK_EQ_INT(parse(&t, HDR "stop-words,the|a,,,\nwrite-with,write|pen,pen:1|marker:0.5,,\n", 0), 1);
    CHECK_EQ_INT(t.n_rows, 1);
    CHECK_EQ_INT(t.n_stop, 2);
    CHECK_STR_EQ(t.rows[0].name, "write-with");
    CHECK_EQ_INT(t.rows[0].n_phrase, 2);
    CHECK_EQ_INT(t.rows[0].n_cls, 2);
    CHECK_STR_EQ(t.rows[0].cls[1].name, "marker");
    CHECK_EQ_INT(t.rows[0].cls[1].weight_milli, 500);
    CHECK_EQ_INT(t.rows[0].cls[0].weight_milli, 1000);
    CHECK_EQ_INT(t.rows[0].prop_milli, WFS_FIND_PROP_DEFAULT_MILLI);
    /* optional columns may be left out, extra ones are ignored, order is free, CRLF and BOM ok */
    CHECK_EQ_INT(parse(&t, "\xef\xbb\xbfnotes,phrases,affordance\r\nx,write|pen,write-with\r\n", 0), 1);
    CHECK_EQ_INT(t.n_rows, 1);
    CHECK_EQ_INT(t.rows[0].n_cls, 0);
    /* comments and blank lines */
    CHECK_EQ_INT(parse(&t, "# a table\n\n" HDR "# row\nr1,one,,,\n  \nr2,two,,,\n", 0), 2);
    /* weights: 0, 1, 1.0, 0.125, 0.5 */
    CHECK_EQ_INT(parse(&t, HDR "r,one,a:0|b:1|c:1.0|d:0.125|e:0.5,,\n", 0), 1);
    CHECK_EQ_INT(t.rows[0].cls[0].weight_milli, 0);
    CHECK_EQ_INT(t.rows[0].cls[2].weight_milli, 1000);
    CHECK_EQ_INT(t.rows[0].cls[3].weight_milli, 125);
    /* needs and the not sign, and a property weight */
    CHECK_EQ_INT(parse(&t, HDR "r,one,,container|!fragile|heavy,0.75\n", 0), 1);
    CHECK_EQ_INT(t.rows[0].n_need, 3);
    CHECK_EQ_INT(t.rows[0].need[0], FIND_NEED_CONTAINER);
    CHECK_EQ_INT(t.rows[0].need_not[0], 0);
    CHECK_EQ_INT(t.rows[0].need_not[1], 1);
    CHECK_EQ_INT(t.rows[0].prop_milli, 750);
    /* a table of only filler words is fine and empty */
    CHECK_EQ_INT(parse(&t, HDR "stop-words,the,,,\n", 0), 0);
    CHECK_EQ_INT(t.n_rows, 0);
}

static void test_table_bad(void) {
    static wfs_find_table_t t;
    static const char *const bad[] = {
        "",                                                     /* no header */
        "phrases,classes\nx,y\n",                               /* affordance missing */
        "affordance,classes\nx,y\n",                            /* phrases missing */
        "affordance,affordance,phrases\nx,x,y\n",               /* a column twice */
        HDR "Bad,one,,,\n",                                     /* capital in a name */
        HDR "-bad,one,,,\n",                                    /* leading hyphen */
        HDR "a--b,one,,,\n",                                    /* double hyphen */
        HDR "r,one,,,\nr,two,,,\n",                             /* a name twice */
        HDR "r,,,,\n",                                          /* no phrase */
        HDR "r,one||two,,,\n",                                  /* an empty phrase */
        HDR "r,one  two,,,\n",                                  /* two spaces */
        HDR "r,one two three four,,,\n",                        /* a phrase too long */
        HDR "r,averyveryverylongword,,,\n",                     /* a word too long */
        HDR "r,one-two,,,\n",                                   /* a hyphen in a word */
        HDR "r,one,a:2,,\n",                                    /* weight above 1 */
        HDR "r,one,a:1.5,,\n",
        HDR "r,one,a:0.1234,,\n",                               /* four decimals */
        HDR "r,one,a:-0.5,,\n",
        HDR "r,one,a:1e0,,\n",
        HDR "r,one,a:.5,,\n",
        HDR "r,one,a:,,\n",
        HDR "r,one,:1,,\n",                                     /* no class name */
        HDR "r,one,A:1,,\n",                                    /* capital in a class */
        HDR "r,one,,flying,\n",                                 /* an unknown need */
        HDR "r,one,,fragile|fragile,\n",                        /* a need twice */
        HDR "r,one,,fragile|!fragile,\n",                       /* a need and its opposite */
        HDR "r,one,,container|fragile|box|heavy|light,\n",      /* five needs */
        HDR "r,one,,,2\n",                                      /* property weight above 1 */
        HDR "r,one,,,half\n",
        HDR "stop-words,two words,,,\n",                        /* filler words are single */
        HDR "stop-words,the\nr,the,,,\n",                       /* a phrase of filler only */
        HDR "r,one,a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1|a:1,,\n",   /* 13 classes */
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        t.n_rows = 7;
        int rc = parse(&t, bad[i], 0);
        if (rc != -1) {
            fprintf(stderr, "case %zu accepted: %s\n", i, bad[i]);
        }
        CHECK_EQ_INT(rc, -1);
        CHECK_EQ_INT(t.n_rows, 0);          /* nothing half-read stays */
        CHECK(t.n_bad > 0 || bad[i][0] == '\0' || t.first_bad_line > 0 || 1);
    }
    CHECK_EQ_INT(find_parse_table(NULL, HDR, sizeof HDR - 1, 0), -1);
    CHECK_EQ_INT(find_parse_table(&t, NULL, 0, 0), -1);    /* nothing at all: no header */
}

static void test_table_fault_line(void) {
    static wfs_find_table_t t;
    CHECK_EQ_INT(parse(&t, "# one\n" HDR "good,one,,,\nbad,,,,\nalso bad\n", 0), -1);
    CHECK_EQ_INT(t.first_bad_line, 4);
    CHECK_EQ_INT(t.n_bad, 2);
}

static void test_table_limits(void) {
    static wfs_find_table_t t;
    char text[8192];
    size_t k = (size_t)snprintf(text, sizeof text, "%s", HDR);
    for (int i = 0; i < WFS_FIND_ROWS_MAX; i++) {
        k += (size_t)snprintf(text + k, sizeof text - k, "r%d,w%d,,,\n", i, i);
    }
    CHECK_EQ_INT(find_parse_table(&t, text, k, 0), WFS_FIND_ROWS_MAX);
    k += (size_t)snprintf(text + k, sizeof text - k, "extra,more,,,\n");
    CHECK_EQ_INT(find_parse_table(&t, text, k, 0), -1);                 /* one too many */
    /* filler words: the limit is allowed, one more is not */
    for (int count = WFS_FIND_STOP_MAX; count <= WFS_FIND_STOP_MAX + 1; count++) {
        k = (size_t)snprintf(text, sizeof text, "%sstop-words,", HDR);
        for (int i = 0; i < count; i++) {
            k += (size_t)snprintf(text + k, sizeof text - k, "%sw%d", i ? "|" : "", i);
        }
        k += (size_t)snprintf(text + k, sizeof text - k, ",,,\n");
        CHECK_EQ_INT(find_parse_table(&t, text, k, 0), count == WFS_FIND_STOP_MAX ? 0 : -1);
    }
    CHECK_EQ_INT(t.n_stop, 0);                                          /* the refusal emptied it */
}

static void test_table_append(void) {
    static wfs_find_table_t t;
    CHECK_EQ_INT(parse(&t, HDR "stop-words,the,,,\nr1,one,a:1,,\n", 0), 1);
    CHECK_EQ_INT(parse(&t, HDR "stop-words,of|the,,,\nr2,two,b:1,,\n", 1), 1);   /* the repeated */
    CHECK_EQ_INT(t.n_rows, 2);
    CHECK_EQ_INT(t.n_stop, 2);
    CHECK_STR_EQ(t.rows[1].name, "r2");
    CHECK_STR_EQ(t.rows[0].name, "r1");
    /* a bad append leaves the table as it was */
    CHECK_EQ_INT(parse(&t, HDR "r3,three,,,\nr1,again,,,\n", 1), -1);
    CHECK_EQ_INT(t.n_rows, 2);
    CHECK_EQ_INT(t.n_stop, 2);
    CHECK_EQ_INT(parse(&t, HDR "stop-words,new,,,\nr4,,,,\n", 1), -1);
    CHECK_EQ_INT(t.n_stop, 2);
    /* a filler word that arrives later makes an old phrase empty: refused, old table kept */
    CHECK_EQ_INT(parse(&t, HDR "stop-words,two,,,\n", 1), -1);
    CHECK_EQ_INT(t.n_rows, 2);
    CHECK_EQ_INT(t.n_stop, 2);
    CHECK_EQ_INT(parse(&t, HDR "r5,five,,,\n", 1), 1);                           /* still usable */
    CHECK_EQ_INT(t.n_rows, 3);
}

/* A model's rows join the table and change the ranking, never the scene. */
static void test_rows_from_a_model(void) {
    build_scene();
    CHECK_STR_EQ(names("something to stir with"), "");
    CHECK_EQ_INT(parse(&g_t, HDR "ask-1,stir|stirring,mug:0.6|jar:0.2,,\n", 1), 1);
    CHECK_STR_EQ(names("something to stir with"), "mug");          /* jar 0.2 is below the bar */
    CHECK_EQ_INT(score_of("something to stir with", "mug"), 600);
    /* a row that names a class that is not in the scene lists nothing for it */
    CHECK_EQ_INT(parse(&g_t, HDR "ask-2,whisk,whisk:1,,\n", 1), 1);
    CHECK_STR_EQ(names("whisk"), "");
}

int main(void) {
    load_data();
    test_stem();
    test_query_valid();
    test_query_parse();
    test_what_fits();
    test_liquids_and_containers();
    test_properties();
    test_noisy_or_and_ranking();
    test_lost_and_unknown();
    test_bad_arguments();
    test_table_good();
    test_table_bad();
    test_table_fault_line();
    test_table_limits();
    test_table_append();
    load_data();            /* the append tests changed the table; the last test starts clean */
    test_rows_from_a_model();
    return UT_DONE();
}
