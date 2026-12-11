// SOURCES: qnx/tree/places.c qnx/eyes/sanitize.c
/* tests/unit/test_tree_places.c -- FS-4: the top-level places come from the places file and are
 * the same after every restart. The file is untrusted text (SEC-84): every bad line refuses the
 * whole file, with a message that never repeats the bad bytes. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/places.h"
#include "ut.h"

/* The warehouse layout is the shipped file, data/worldfs.places, measured from data/warehouse_scene.xml.
 * The tests run from the repository root; build/host is tried too. */
static char PLACES_TEXT[4096];

static void load_warehouse(void) {
    static const char *const paths[] = { "data/worldfs.places", "../../data/worldfs.places" };

    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        FILE *f = fopen(paths[i], "rb");
        if (f != NULL) {
            size_t n = fread(PLACES_TEXT, 1, sizeof PLACES_TEXT - 1, f);
            PLACES_TEXT[n] = '\0';
            fclose(f);
            return;
        }
    }
    CHECK(!"data/worldfs.places not found");
}

#define G "x=0 y=0 z=0 w=1 d=1"        /* a good geometry */

static const places_defaults_t DEF = { 1001, 100, 0775 };
static wfs_place_t pl[WFS_MAX_PLACES + 4];
static char err[160];

static int parse(const char *text) {
    memset(pl, 0xEE, sizeof pl);
    memset(err, 'Z', sizeof err);
    return places_parse(text, strlen(text), &DEF, pl, WFS_MAX_PLACES, err, sizeof err);
}

static const wfs_place_t *find(int n, const char *name) {
    for (int i = 0; i < n; i++) {
        if (strcmp(pl[i].name, name) == 0) {
            return &pl[i];
        }
    }
    return NULL;
}

static void test_places(void) {
    int n = parse(PLACES_TEXT);
    CHECK_EQ_INT(n, 10);
    CHECK_EQ_INT(err[0], 0);
    const wfs_place_t *shelf = find(n, "shelf"), *upper = find(n, "upper");
    const wfs_place_t *t = find(n, "1043"), *bin = find(n, "bin");
    CHECK(shelf != NULL && upper != NULL && t != NULL && bin != NULL);
    if (shelf == NULL || upper == NULL || t == NULL || bin == NULL) {
        return;
    }
    CHECK_STR_EQ(pl[0].name, "bench");                      /* file order is kept */
    CHECK_EQ_INT(pl[0].id, 1);                              /* id = line's place number */
    CHECK_EQ_INT(shelf->id, 2);
    CHECK_EQ_INT(shelf->parent_id, 0);
    CHECK_EQ_INT(upper->parent_id, shelf->id);              /* FS-4: nested places */
    CHECK_NEAR(upper->pose.p[2], 0.10, 1e-12);
    CHECK_NEAR(upper->extent[1], 0.76, 1e-12);
    CHECK_NEAR(pl[0].pose.q[0], 1.0, 0);                    /* the identity orientation */
    CHECK_NEAR(pl[0].pose.q[1], 0.0, 0);
    CHECK_EQ_INT(pl[0].is_container, 0);
    CHECK_EQ_INT(pl[0].is_zone, 0);
    CHECK_EQ_INT(t->is_container, 1);
    CHECK_EQ_INT(t->parent_id, find(n, "orders")->id);
    CHECK_NEAR(t->opening[0], 0.32, 1e-12);
    CHECK_NEAR(t->opening[2], 0.11, 1e-12);
    CHECK_EQ_INT(pl[0].uid, 1001);                          /* the caller's defaults */
    CHECK_EQ_INT(pl[0].gid, 100);
    CHECK_EQ_INT(pl[0].mode, 0775);
    CHECK_EQ_INT(bin->mode, 0770);                          /* a line overrides them */
    CHECK_EQ_INT(bin->uid, 0);
    CHECK_NEAR(bin->load_limit_kg, 5.0, 0);
    CHECK_NEAR(pl[0].load_limit_kg, 0.0, 0);                /* 0 = unlimited */
    CHECK_EQ_INT(bin->id, 10);
}

static void test_stable(void) {          /* FS-4: the same file, the same places, every start */
    static wfs_place_t a[WFS_MAX_PLACES], b[WFS_MAX_PLACES];
    memset(a, 0, sizeof a);
    memset(b, 0xFF, sizeof b);
    int na = places_parse(PLACES_TEXT, strlen(PLACES_TEXT), &DEF, a, WFS_MAX_PLACES, NULL, 0);
    int nb = places_parse(PLACES_TEXT, strlen(PLACES_TEXT), &DEF, b, WFS_MAX_PLACES, NULL, 0);
    CHECK_EQ_INT(na, 10);
    CHECK_EQ_INT(nb, 10);
    CHECK(na == nb && memcmp(a, b, (size_t)na * sizeof a[0]) == 0);
    /* a text without the last newline, and with Windows line ends, is the same file */
    static char plain[sizeof PLACES_TEXT];
    int w = 0;
    for (size_t i = 0; PLACES_TEXT[i] != '\0'; i++) {
        if (PLACES_TEXT[i] != '\r') {
            plain[w++] = PLACES_TEXT[i];
        }
    }
    while (w > 0 && plain[w - 1] == '\n') {
        w--;
    }
    memset(b, 0, sizeof b);
    CHECK_EQ_INT(places_parse(plain, (size_t)w, &DEF, b, WFS_MAX_PLACES, NULL, 0), 10);
    CHECK(memcmp(a, b, 10 * sizeof a[0]) == 0);
    static char crlf[2 * sizeof PLACES_TEXT];                      /* Windows line ends: the same file */
    size_t c = 0;
    for (size_t i = 0; PLACES_TEXT[i] != '\0'; i++) {
        if (PLACES_TEXT[i] == '\n') {
            crlf[c++] = '\r';
        }
        crlf[c++] = PLACES_TEXT[i];
    }
    memset(b, 0, sizeof b);
    CHECK_EQ_INT(places_parse(crlf, c, &DEF, b, WFS_MAX_PLACES, NULL, 0), 10);
    CHECK(memcmp(a, b, 10 * sizeof a[0]) == 0);
}

static void test_defaults_and_pins(void) {
    CHECK_EQ_INT(places_parse("", 0, NULL, pl, WFS_MAX_PLACES, err, sizeof err), 0);
    CHECK_EQ_INT(parse("# only a comment\n   \n\t# and another\n"), 0);
    char one[] = "place a - surface x=0 y=0 z=0 w=1 d=1\n";
    CHECK_EQ_INT(places_parse(one, strlen(one), NULL, pl, 4, NULL, 0), 1);
    CHECK_EQ_INT(pl[0].uid, 0);                             /* no defaults: root, mode 0775 */
    CHECK_EQ_INT(pl[0].mode, 0775);
    CHECK_EQ_INT(parse("place a - surface x=0 y=0 z=0 w=1 d=1 id=40 uid=7 gid=8 mode=0700\n"), 1);
    CHECK_EQ_INT(pl[0].id, 40);
    CHECK_EQ_INT(pl[0].uid, 7);
    CHECK_EQ_INT(pl[0].gid, 8);
    CHECK_EQ_INT(pl[0].mode, 0700);
    CHECK_EQ_INT(parse("place a - surface x=-0.5 y=1e-2 z=+0.1 w=1.5e0 d=.25\n"), 1);
    CHECK_NEAR(pl[0].pose.p[0], -0.5, 0);
    CHECK_NEAR(pl[0].pose.p[1], 0.01, 1e-15);
    CHECK_NEAR(pl[0].extent[1], 0.25, 0);
    CHECK_EQ_INT(parse("place z - surface " G "\nplace n z zone " G "\n"), 2);
    CHECK_EQ_INT(pl[1].is_zone, 1);                         /* a zone restored from the file */
    CHECK_EQ_INT(pl[1].is_container, 0);
    CHECK_EQ_INT(parse("place t - surface x=0 y=0 z=0 w=1 d=1\n"
                       "place t t surface x=0 y=0 z=0 w=1 d=1\n"), 2);   /* same name, new parent */
}

/* One bad file: -1, and a message that starts with the line number. */
static void bad(const char *text, int line) {
    char want[16];
    snprintf(want, sizeof want, "line %d:", line);
    int n = parse(text);
    if (n != -1 || strncmp(err, want, strlen(want)) != 0) {
        fprintf(stderr, "wanted line %d refused, got n=%d err=\"%s\" for:\n%s\n", line, n, err,
                text);
    }
    CHECK_EQ_INT(n, -1);
    CHECK(strncmp(err, want, strlen(want)) == 0);
}


static void test_bad_lines(void) {
    bad("place a - surface x=0 y=0 z=0 w=1\n", 1);                  /* d missing */
    bad("place a - surface y=0 z=0 w=1 d=1\n", 1);                  /* x missing */
    bad("place a - surface x=0 y=0 z=0 w=0 d=1\n", 1);              /* w not above 0 */
    bad("place a - surface x=0 y=0 z=0 w=1 d=-1\n", 1);
    bad("place a - surface " G " color=red\n", 1);                  /* unknown key */
    bad("place a - surface " G " junk\n", 1);                       /* not key=value */
    bad("plaice a - surface " G "\n", 1);
    bad("place a - surface\n", 1);                                  /* too short */
    bad("place a - slab " G "\n", 1);                               /* bad kind */
    bad("place a nowhere surface " G "\n", 1);                      /* parent not declared */
    bad("place b a surface " G "\nplace a - surface " G "\n", 1);   /* parent comes later */
    bad("place a - surface " G "\nplace a - surface " G "\n", 2);   /* the name twice */
    bad("place b - surface " G "\nplace a b surface " G "\nplace a b surface " G "\n", 3);
    bad("place by-class - surface " G "\n", 1);                     /* FS-5: a reserved name */
    bad("place by-color - surface " G "\n", 1);
    bad("place lost+found - surface " G "\n", 1);
    bad("place .wfs - surface " G "\n", 1);
    bad("place Bench - surface " G "\n", 1);                        /* FS-6: lower case only */
    bad("place a.b/c - surface " G "\n", 1);
    bad("place aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa - surface " G "\n", 1);  /* 48 */
    bad("place a - container " G "\n", 1);                          /* a container needs open= */
    bad("place a - surface " G " open=1,1,1\n", 1);                 /* and only a container */
    bad("place a - container " G " open=1,1\n", 1);
    bad("place a - container " G " open=1,1,1,1\n", 1);
    bad("place a - container " G " open=1,0,1\n", 1);
    bad("place a - container " G " open=1,,1\n", 1);
    bad("place a - surface " G " load=-1\n", 1);
    bad("place a - surface " G " mode=0800\n", 1);                  /* 8 is not an octal digit */
    bad("place a - surface " G " mode=17777\n", 1);                 /* above 7777 */
    bad("place a - surface " G " uid=-1\n", 1);                     /* no sign */
    bad("place a - surface " G " gid=4294967296\n", 1);             /* above 32 bits */
    bad("place a - surface " G " id=0\n", 1);
    bad("place a - surface " G " id=3\nplace b - surface " G " id=3\n", 2);  /* pinned twice */
    bad("place a - surface " G " id=2\nplace b - surface " G "\n", 2);        /* auto id meets it */
    bad("place a - surface x=nan y=0 z=0 w=1 d=1\n", 1);
    bad("place a - surface x=inf y=0 z=0 w=1 d=1\n", 1);
    bad("place a - surface x=0x10 y=0 z=0 w=1 d=1\n", 1);          /* no hex floats */
    bad("place a - surface x=1.0abc y=0 z=0 w=1 d=1\n", 1);
    bad("place a - surface x= y=0 z=0 w=1 d=1\n", 1);
    bad("place c - container " G " open=1,1,1\nplace z c zone " G "\n", 2);   /* zone in a tote */
    bad("place z - zone " G "\n", 1);                               /* a zone has a surface */
    bad("# fine\n\nplace a - surface\n", 3);                        /* the line number counts */
}

static void test_hostile(void) {
    char big[WFS_PLACES_LINE_MAX + 64];
    memset(big, ' ', sizeof big);
    memcpy(big, "place a - surface " G, strlen("place a - surface " G));
    big[sizeof big - 1] = '\0';
    bad(big, 1);                                                    /* a line over the limit */

    CHECK_EQ_INT(parse("place evil;rm - surface " G "\n"), -1);     /* its bytes are not echoed */
    CHECK(strstr(err, "evil") == NULL && strstr(err, "rm") == NULL);
    CHECK_EQ_INT(parse("place a evil;rm surface " G "\n"), -1);
    CHECK(strstr(err, "evil") == NULL);

    char nul[] = "place a - surface x=0 y=0 z=0 w=1 d=1\n\0place b - surface x=0 y=0 z=0 w=1 d=1\n";
    CHECK_EQ_INT(places_parse(nul, sizeof nul - 1, &DEF, pl, 8, err, sizeof err), -1);
    CHECK(strstr(err, "NUL") != NULL);

    CHECK_EQ_INT(parse("place a - surface " G " k1=1 k2=1 k3=1 k4=1 k5=1 k6=1 k7=1 k8=1 k9=1 "
                       "k10=1 k11=1 k12=1\n"), -1);                  /* too many words */

    char tiny[8];
    CHECK_EQ_INT(places_parse("place a\n", 8, &DEF, pl, 8, tiny, sizeof tiny), -1);
    CHECK(strlen(tiny) < sizeof tiny);                              /* never overruns */
    CHECK_EQ_INT(places_parse("place a\n", 8, &DEF, pl, 8, NULL, 0), -1);   /* no buffer is fine */
    CHECK_EQ_INT(places_parse(NULL, 5, &DEF, pl, 8, err, sizeof err), -1);
    CHECK_EQ_INT(places_parse("", 0, &DEF, NULL, 8, err, sizeof err), -1);
    CHECK_EQ_INT(places_parse("", 0, &DEF, pl, -1, err, sizeof err), -1);
    CHECK_EQ_INT(places_parse(NULL, 0, &DEF, pl, 8, err, sizeof err), 0);
}

static void test_limit(void) {           /* D-125: too many places is refused, not cut */
    static char text[WFS_MAX_PLACES * 64 + 128];
    size_t used = 0;
    for (int i = 0; i < WFS_MAX_PLACES; i++) {
        used += (size_t)snprintf(text + used, sizeof text - used,
                                 "place p%d - surface " G "\n", i);
    }
    CHECK_EQ_INT(parse(text), WFS_MAX_PLACES);                      /* exactly full is fine */
    CHECK_EQ_INT(pl[WFS_MAX_PLACES - 1].id, WFS_MAX_PLACES);
    snprintf(text + used, sizeof text - used, "place extra - surface " G "\n");
    bad(text, WFS_MAX_PLACES + 1);
    CHECK_EQ_INT(places_parse(text, strlen(text), &DEF, pl, WFS_MAX_PLACES + 4, NULL, 0), -1);
    CHECK_EQ_INT(places_parse(PLACES_TEXT, strlen(PLACES_TEXT), &DEF, pl, 9, NULL, 0), -1);   /* max < count */
}

static void test_format(void) {          /* the zones survive a restart through this */
    static wfs_place_t a[WFS_MAX_PLACES], b[WFS_MAX_PLACES];
    static char buf[8192];
    int n = places_parse(PLACES_TEXT, strlen(PLACES_TEXT), &DEF, a, WFS_MAX_PLACES, NULL, 0);
    CHECK_EQ_INT(n, 10);
    /* a zone made by mkdir: not from the file, with awkward numbers */
    wfs_place_t z;
    memset(&z, 0, sizeof z);
    snprintf(z.name, sizeof z.name, "left");
    z.id = 77;
    z.parent_id = a[0].id;
    z.is_zone = 1;
    z.pose.q[0] = 1.0;
    z.pose.p[0] = 0.1 + 0.2;
    z.pose.p[1] = -1.0 / 3.0;
    z.pose.p[2] = 0.0;
    z.extent[0] = 0.3333333333333333;
    z.extent[1] = 0.7;
    z.load_limit_kg = 2.5;
    z.uid = 4000000000u;
    z.gid = 7;
    z.mode = 0750;
    a[n++] = z;
    int len = places_format(a, n, buf, sizeof buf);
    CHECK(len > 0 && (size_t)len == strlen(buf));
    CHECK_EQ_INT(places_parse(buf, (size_t)len, NULL, b, WFS_MAX_PLACES, err, sizeof err), n);
    CHECK(memcmp(a, b, (size_t)n * sizeof a[0]) == 0);              /* every bit, every double */
    CHECK(strstr(buf, "place left bench zone ") != NULL);
    CHECK(strstr(buf, "place upper shelf surface ") != NULL);
    CHECK(strstr(buf, "place 1043 orders container ") != NULL);
    CHECK(strstr(buf, "open=0.32") != NULL);

    CHECK_EQ_INT(places_format(a, n, buf, (size_t)len), -1);        /* one byte short */
    CHECK_EQ_INT(places_format(a, n, buf, 1), -1);
    CHECK_EQ_INT(places_format(a, 0, buf, sizeof buf), 0);          /* nothing: an empty file */
    CHECK_EQ_INT(places_format(NULL, 0, buf, sizeof buf), 0);
    CHECK_EQ_INT(places_format(a, 1, NULL, 10), -1);
    CHECK_EQ_INT(places_format(a, 1, buf, 0), -1);
    CHECK_EQ_INT(places_format(NULL, 1, buf, sizeof buf), -1);
    CHECK_EQ_INT(places_format(a, -1, buf, sizeof buf), -1);

    wfs_place_t swapped[2] = { a[2], a[1] };                        /* child before its parent */
    CHECK_EQ_INT(places_format(swapped, 2, buf, sizeof buf), -1);
    wfs_place_t orphan = a[0];
    orphan.parent_id = 9999;
    CHECK_EQ_INT(places_format(&orphan, 1, buf, sizeof buf), -1);
}

int main(void) {
    load_warehouse();
    test_places();
    test_stable();
    test_defaults_and_pins();
    test_bad_lines();
    test_hostile();
    test_limit();
    test_format();
    return UT_DONE();
}
