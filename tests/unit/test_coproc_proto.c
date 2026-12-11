// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
/* tests/unit/test_coproc_proto.c -- the coprocessor line protocol, QNX side (docs/prompts.md 7).
 *
 * The GOLDEN_* lines are the exact bytes host/coproc/server.py accepts and answers for the walkthrough
 * stubs in data/cache/labels.json. tests/py/test_coproc_replay.py reads this file, sends every
 * GOLDEN_REQ_x to the real server and compares the reply with GOLDEN_REPLY_x, so both sides of
 * the wire are pinned to the same strings. Keep one #define per line, "\n" as the only escape.
 * Expected values below are written out by hand, not taken from the code under test. */
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/common/shm.h"
#include "../../qnx/eyes/coproc_proto.h"
#include "ut.h"

#define GOLDEN_PING          "PING\n"
#define GOLDEN_PONG          "PONG replay rp1=1,rp3=1,rp4=1\n"
#define GOLDEN_REQ_GEAR      "LABEL 7 cylinder 0.060 0.060 0.020 grey 12\n"
#define GOLDEN_REPLY_GEAR    "OK 7 gear 0.91 0 0.310\n"
#define GOLDEN_REQ_BRACKET   "LABEL 9 box 0.040 0.060 0.050 grey 12\n"
#define GOLDEN_REPLY_BRACKET "OK 9 bracket 0.88 0 -\n"
#define GOLDEN_REQ_SENSOR    "LABEL 12 box 0.050 0.070 0.040 green 12\n"
#define GOLDEN_REPLY_SENSOR  "OK 12 sensor-box 0.87 0 -\n"
#define GOLDEN_REQ_OIL       "LABEL 13 cylinder 0.060 0.060 0.100 yellow 12\n"
#define GOLDEN_REPLY_OIL     "OK 13 oil-bottle 0.86 0 -\n"
#define GOLDEN_REQ_VIAL      "LABEL 8 cylinder 0.025 0.025 0.060 blue 12\n"
#define GOLDEN_REPLY_VIAL    "OK 8 vial 0.84 1 0.018\n"
#define GOLDEN_REQ_SOLVENT   "LABEL 14 cylinder 0.070 0.070 0.120 orange 12\n"
#define GOLDEN_REPLY_SOLVENT "OK 14 solvent 0.89 0 0.480\n"
#define GOLDEN_REQ_MOTOR     "LABEL 15 box 0.100 0.080 0.080 black 12\n"
#define GOLDEN_REPLY_MOTOR   "OK 15 motor 0.90 0 3.100\n"
#define GOLDEN_REQ_BEARING   "LABEL 16 sphere 0.033 0.033 0.033 grey 12\n"
#define GOLDEN_REPLY_BEARING "OK 16 ball-bearing 0.85 0 -\n"
#define GOLDEN_REQ_APPLE     "LABEL 2 sphere 0.075 0.075 0.075 red 12\n"
#define GOLDEN_REPLY_APPLE   "OK 2 apple 0.93 0 0.180\n"
#define GOLDEN_REQ_TOTE      "LABEL 17 box 0.300 0.200 0.080 blue 12\n"
#define GOLDEN_REPLY_TOTE    "OK 17 tote 0.90 0 -\n"
#define GOLDEN_REQ_UNCACHED  "LABEL 11 cylinder 0.030 0.030 0.020 purple 12\n"
#define GOLDEN_REPLY_UNCACHED "NONE 11\n"
#define GOLDEN_REQ_UNKNOWN   "FOO\n"
#define GOLDEN_REPLY_UNKNOWN "ERR unknown request\n"

/* shm[] is wfs_object_t.size as host/plant/scene.py shm_size() gives it (box w,d,h; cylinder
 * r,r,h; sphere r,r,r); sz[] is what the LABEL line carries: full bounding extents (D-88). */
typedef struct {
    const char *req, *cls, *color, *reply, *label;
    uint32_t id, shape;
    double shm[3], sz[3], conf, mass;     /* mass < 0: the reply says "-" */
    int fragile;
} golden_t;

static const golden_t G[] = {
    { GOLDEN_REQ_GEAR, "cylinder", "grey", GOLDEN_REPLY_GEAR, "gear", 7, SHAPE_CYLINDER,
      {0.030, 0.030, 0.020}, {0.060, 0.060, 0.020}, 0.91, 0.31, 0 },
    { GOLDEN_REQ_BRACKET, "box", "grey", GOLDEN_REPLY_BRACKET, "bracket", 9, SHAPE_BOX,
      {0.04, 0.06, 0.05}, {0.04, 0.06, 0.05}, 0.88, -1, 0 },
    { GOLDEN_REQ_SENSOR, "box", "green", GOLDEN_REPLY_SENSOR, "sensor-box", 12, SHAPE_BOX,
      {0.05, 0.07, 0.04}, {0.05, 0.07, 0.04}, 0.87, -1, 0 },
    { GOLDEN_REQ_OIL, "cylinder", "yellow", GOLDEN_REPLY_OIL, "oil-bottle", 13, SHAPE_CYLINDER,
      {0.030, 0.030, 0.100}, {0.060, 0.060, 0.100}, 0.86, -1, 0 },
    { GOLDEN_REQ_VIAL, "cylinder", "blue", GOLDEN_REPLY_VIAL, "vial", 8, SHAPE_CYLINDER,
      {0.0125, 0.0125, 0.060}, {0.025, 0.025, 0.060}, 0.84, 0.018, 1 },
    { GOLDEN_REQ_SOLVENT, "cylinder", "orange", GOLDEN_REPLY_SOLVENT, "solvent", 14,
      SHAPE_CYLINDER, {0.035, 0.035, 0.120}, {0.070, 0.070, 0.120}, 0.89, 0.48, 0 },
    { GOLDEN_REQ_MOTOR, "box", "black", GOLDEN_REPLY_MOTOR, "motor", 15, SHAPE_BOX,
      {0.10, 0.08, 0.08}, {0.10, 0.08, 0.08}, 0.90, 3.1, 0 },
    { GOLDEN_REQ_BEARING, "sphere", "grey", GOLDEN_REPLY_BEARING, "ball-bearing", 16,
      SHAPE_SPHERE, {0.0165, 0.0165, 0.0165}, {0.033, 0.033, 0.033}, 0.85, -1, 0 },
    { GOLDEN_REQ_APPLE, "sphere", "red", GOLDEN_REPLY_APPLE, "apple", 2, SHAPE_SPHERE,
      {0.0375, 0.0375, 0.0375}, {0.075, 0.075, 0.075}, 0.93, 0.18, 0 },
    { GOLDEN_REQ_TOTE, "box", "blue", GOLDEN_REPLY_TOTE, "tote", 17, SHAPE_BOX,
      {0.30, 0.20, 0.08}, {0.30, 0.20, 0.08}, 0.90, -1, 0 },
};
#define N_G ((int)(sizeof G / sizeof G[0]))

static int parse_n(const char *s, size_t n, uint32_t id, wfs_coproc_label_t *o) {
    return coproc_parse_label_reply(s, n, id, o);
}

static int parse(const char *s, uint32_t id, wfs_coproc_label_t *o) {
    return parse_n(s, strlen(s), id, o);
}

/* True if the line (id 7 wanted) is BAD and the output was left zeroed. The output is filled
 * with 0xAB first, so "left alone" cannot pass for "zeroed". */
static int is_bad_n(const char *s, size_t n) {
    static const wfs_coproc_label_t zero;
    wfs_coproc_label_t o;

    memset(&o, 0xAB, sizeof o);
    return parse_n(s, n, 7, &o) == WFS_COPROC_KIND_BAD && memcmp(&o, &zero, sizeof o) == 0;
}

#define CHECK_BAD(s) do { UT_CHECKS++; if (!is_bad_n((s), strlen(s))) { UT_FAIL_HEAD(); \
    fprintf(stderr, "expected BAD: %s\n", #s); } } while (0)

/* ---- requests ---------------------------------------------------------------------------- */

static void test_format_ping(void) {
    char b[8];
    CHECK_EQ_INT(coproc_format_ping(b, sizeof b), 5);
    CHECK_STR_EQ(b, GOLDEN_PING);
    CHECK_EQ_INT(coproc_format_ping(b, 5), -1);        /* no room for the NUL */
    CHECK_EQ_INT(coproc_format_ping(b, 6), 5);
    CHECK_EQ_INT(coproc_format_ping(NULL, 8), -1);
}

static void test_format_label_golden(void) {
    char b[256];
    for (int i = 0; i < N_G; i++) {
        int n = coproc_format_label(b, sizeof b, G[i].id, G[i].cls, G[i].sz, G[i].color, 12);
        CHECK_EQ_INT(n, (int)strlen(G[i].req));
        CHECK_STR_EQ(b, G[i].req);
    }
}

/* shm convention in, wire line out: the whole path the glue takes, against the golden bytes. */
static void test_sizes_from_shape_to_the_wire(void) {
    char b[256];
    double ext[3];
    for (int i = 0; i < N_G; i++) {
        CHECK_EQ_INT(coproc_sizes_from_shape(G[i].shape, G[i].shm, ext), 0);
        for (int k = 0; k < 3; k++) {
            CHECK_NEAR(ext[k], G[i].sz[k], 1e-12);
        }
        int n = coproc_format_label(b, sizeof b, G[i].id, G[i].cls, ext, G[i].color, 12);
        CHECK_EQ_INT(n, (int)strlen(G[i].req));
        CHECK_STR_EQ(b, G[i].req);
    }
}

static void test_sizes_from_shape_rules(void) {
    double out[3];
    const double r[3] = {0.02, 0.02, 0.05};
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, r, out), 0);        /* box: unchanged */
    CHECK_NEAR(out[0], 0.02, 1e-15);
    CHECK_NEAR(out[1], 0.02, 1e-15);
    CHECK_NEAR(out[2], 0.05, 1e-15);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, r, out), 0);   /* 2r, 2r, h */
    CHECK_NEAR(out[0], 0.04, 1e-15);
    CHECK_NEAR(out[1], 0.04, 1e-15);
    CHECK_NEAR(out[2], 0.05, 1e-15);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_SPHERE, r, out), 0);     /* 2r on every axis */
    CHECK_NEAR(out[0], 0.04, 1e-15);
    CHECK_NEAR(out[1], 0.04, 1e-15);
    CHECK_NEAR(out[2], 0.10, 1e-15);
    double same[3] = {0.0375, 0.0375, 0.0375};                         /* out aliases size */
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_SPHERE, same, same), 0);
    CHECK_NEAR(same[0], 0.075, 1e-15);
    CHECK_NEAR(same[2], 0.075, 1e-15);
    double cyl[3] = {0.03, 0.03, 0.02};
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, cyl, cyl), 0);
    CHECK_NEAR(cyl[0], 0.06, 1e-15);
    CHECK_NEAR(cyl[1], 0.06, 1e-15);
    CHECK_NEAR(cyl[2], 0.02, 1e-15);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, (const double[3]){0, 0, 0}, out), 0);
    CHECK_NEAR(out[2], 0.0, 0.0);                                       /* zero is allowed */
}

static void test_sizes_from_shape_refusals(void) {
    double out[3] = {7, 7, 7};
    const double ok[3] = {0.02, 0.02, 0.05};
    const double neg[3] = {0.02, -0.01, 0.05};
    const double nan3[3] = {0.02, 0.02, NAN};
    const double inf3[3] = {INFINITY, 0.02, 0.05};
    const double *bad[] = { neg, nan3, inf3 };
    for (int i = 0; i < 3; i++) {
        for (uint32_t shape = SHAPE_BOX; shape <= SHAPE_SPHERE; shape++) {
            out[0] = out[1] = out[2] = 7;
            CHECK_EQ_INT(coproc_sizes_from_shape(shape, bad[i], out), -1);
            CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);    /* never half-written */
        }
    }
    out[0] = out[1] = out[2] = 7;
    CHECK_EQ_INT(coproc_sizes_from_shape(3, ok, out), -1);             /* just past the enum */
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    CHECK_EQ_INT(coproc_sizes_from_shape(0xFFFFFFFFu, ok, out), -1);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, NULL, out), -1);
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, ok, NULL), -1);    /* no crash */
    double alias[3] = {0.02, NAN, 0.05};                              /* refused in place too */
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, alias, alias), -1);
    CHECK(alias[0] == 0.0 && alias[1] == 0.0 && alias[2] == 0.0);
}

/* SEC-46: a finite radius whose double is not finite. Success must mean finite output. */
static void test_sizes_from_shape_overflow(void) {
    const double big[3] = {1e308, 0, 0}, big_h[3] = {0, 0, 1e308};
    const double edge[3] = {DBL_MAX / 2.0, 0, 0};
    const double past[3] = {nextafter(DBL_MAX / 2.0, INFINITY), 0, 0};
    double out[3] = {7, 7, 7};

    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, big, out), -1);
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    out[0] = out[1] = out[2] = 7;
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_SPHERE, big, out), -1);
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    out[0] = out[1] = out[2] = 7;
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_SPHERE, big_h, out), -1);   /* z doubles too */
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    out[0] = out[1] = out[2] = 7;
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_BOX, big, out), 0);         /* a box: no doubling */
    CHECK(out[0] == 1e308 && out[1] == 0.0 && out[2] == 0.0);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, big_h, out), 0);  /* nor a cylinder's h */
    CHECK(out[2] == 1e308 && isfinite(out[0]));
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, edge, out), 0);   /* 2 * (MAX / 2) fits */
    CHECK(out[0] == DBL_MAX);
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_CYLINDER, past, out), -1);  /* one step more: no */
    CHECK(out[0] == 0.0 && out[1] == 0.0 && out[2] == 0.0);
    double alias[3] = {1e308, 0, 0};                                       /* in place too */
    CHECK_EQ_INT(coproc_sizes_from_shape(SHAPE_SPHERE, alias, alias), -1);
    CHECK(alias[0] == 0.0 && alias[1] == 0.0 && alias[2] == 0.0);
}

static void test_format_label_refusals(void) {
    static const double sz[3] = {0.06, 0.06, 0.02};
    char b[256];
    const char *good = "LABEL 7 cylinder 0.060 0.060 0.020 grey 12\n";
    int len = (int)strlen(good);

    CHECK_EQ_INT(coproc_format_label(b, (size_t)len + 1, 7, "cylinder", sz, "grey", 12), len);
    CHECK_EQ_INT(coproc_format_label(b, (size_t)len, 7, "cylinder", sz, "grey", 12), -1);
    CHECK_STR_EQ(b, "");                               /* a refusal leaves an empty string */
    CHECK_EQ_INT(coproc_format_label(b, 0, 7, "cylinder", sz, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(NULL, 256, 7, "cylinder", sz, "grey", 12), -1);

    CHECK_EQ_INT(coproc_format_label(b, sizeof b, WFS_COPROC_ID_MAX, "box", sz, "red", 1), 44);
    CHECK_STR_EQ(b, "LABEL 999999999 box 0.060 0.060 0.020 red 1\n");
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, WFS_COPROC_ID_MAX + 1, "box", sz, "red", 1), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 0, "box", sz, "red", 0), 36);   /* id 0, n 0 */
    CHECK_STR_EQ(b, "LABEL 0 box 0.060 0.060 0.020 red 0\n");

    /* a class name is not a shape word, and the server answers ERR to it */
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "gear", sz, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "Box", sz, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "", sz, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, NULL, sz, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", NULL, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, NULL, 12), -1);

    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "Grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "gr ey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "gr\ney", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "gr%sy", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "a%n", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "gr_ey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "dark-grey2", 12) > 0, 1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "aaaaaaaaaaaaaaaaaaaaaaaa", 1) > 0,
                 1);                                                   /* 24 characters */
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "aaaaaaaaaaaaaaaaaaaaaaaaa", 1),
                 -1);                                                  /* 25 characters */

    static const double neg[3] = {0.06, -0.01, 0.02};
    static const double nanv[3] = {0.06, (double)NAN, 0.02};
    static const double infv[3] = {0.06, 0.06, (double)INFINITY};
    static const double negz[3] = {-0.0, 0.0, 0.0004};
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", neg, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", nanv, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", infv, "grey", 12), -1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", negz, "grey", 12) > 0, 1);
    CHECK_STR_EQ(b, "LABEL 7 box 0.000 0.000 0.000 grey 12\n");        /* never "-0.000" */

    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "grey", WFS_COPROC_PNG_MAX) > 0, 1);
    CHECK_EQ_INT(coproc_format_label(b, sizeof b, 7, "box", sz, "grey", WFS_COPROC_PNG_MAX + 1),
                 -1);

    {   /* a huge size prints 300 digits: a buffer that cannot hold it gets -1, not a cut line */
        static const double huge[3] = {1e300, 1e300, 1e300};
        char small[128];
        CHECK_EQ_INT(coproc_format_label(small, sizeof small, 7, "box", huge, "grey", 12), -1);
        CHECK_STR_EQ(small, "");
    }
}

/* ---- replies that are good --------------------------------------------------------------- */

static void test_parse_golden_replies(void) {
    wfs_coproc_label_t o;
    for (int i = 0; i < N_G; i++) {
        CHECK_EQ_INT(parse(G[i].reply, G[i].id, &o), WFS_COPROC_KIND_OK);
        CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_OK);
        CHECK_EQ_INT(o.id, G[i].id);
        CHECK_STR_EQ(o.label, G[i].label);
        CHECK_NEAR(o.conf, G[i].conf, 1e-12);
        CHECK_EQ_INT(o.fragile, G[i].fragile);
        CHECK_EQ_INT(o.has_mass, G[i].mass >= 0 ? 1 : 0);
        CHECK_NEAR(o.mass_kg, G[i].mass >= 0 ? G[i].mass : 0.0, 1e-12);
        CHECK_EQ_INT(coproc_label_usable(&o), 1);      /* every stub conf is above the minimum */
    }
}

static void test_parse_none_err_pong(void) {
    wfs_coproc_label_t o;
    wfs_coproc_pong_t p;

    CHECK_EQ_INT(parse(GOLDEN_REPLY_UNCACHED, 11, &o), WFS_COPROC_KIND_NONE);
    CHECK_EQ_INT(o.id, 11);
    CHECK_STR_EQ(o.label, "");
    CHECK_EQ_INT(coproc_label_usable(&o), 0);

    CHECK_EQ_INT(parse(GOLDEN_REPLY_UNKNOWN, 11, &o), WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_ERR);
    CHECK_STR_EQ(o.label, "unknown request");
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    CHECK_EQ_INT(parse("ERR malformed request\n", 7, &o), WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT(parse("ERR payload too large\r\n", 7, &o), WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT(parse("ERR line too long", 7, &o), WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT(parse("ERR this reason is longer than a label may be so it is cut\n", 7, &o),
                 WFS_COPROC_KIND_ERR);
    CHECK_EQ_INT((int)strlen(o.label), WFS_LABEL_MAX);                /* cut, still terminated */
    CHECK_BAD("ERR");
    CHECK_BAD("ERR ");
    CHECK_BAD("ERR  x");
    CHECK_BAD("ERRX bad\n");
    CHECK_BAD("ERR bad\x01\n");

    CHECK_EQ_INT(coproc_parse_pong(GOLDEN_PONG, strlen(GOLDEN_PONG), &p), 0);
    CHECK_STR_EQ(p.mode, "replay");
    CHECK_EQ_INT(p.rp1, 1);
    CHECK_EQ_INT(p.rp3, 1);
    CHECK_EQ_INT(p.rp4, 1);
}

static void test_line_endings(void) {
    wfs_coproc_label_t o;
    const char *lf = "OK 7 gear 0.91 0 -\n";
    const char *crlf = "OK 7 gear 0.91 0 -\r\n";
    const char *none = "OK 7 gear 0.91 0 -";

    CHECK_EQ_INT(parse(lf, 7, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(parse(crlf, 7, &o), WFS_COPROC_KIND_OK);
    CHECK_STR_EQ(o.label, "gear");
    CHECK_EQ_INT(parse(none, 7, &o), WFS_COPROC_KIND_OK);        /* the glue may strip it */
    CHECK_BAD("OK 7 gear 0.91 0 -\n\n");                         /* only one terminator */
    CHECK_BAD("OK 7 gear 0.91 0 -\r\n\r\n");
    CHECK_BAD("OK 7 gear 0.91 0 -\r");                           /* a CR alone is not one */
    CHECK_BAD("OK 7 gear 0.91 0 -\n\r");
    CHECK_BAD("OK 7 gear 0.91 0 -\r\r\n");
}

static void test_label_usable(void) {
    wfs_coproc_label_t o;

    CHECK_EQ_INT(coproc_label_usable(NULL), 0);
    CHECK_EQ_INT(parse("OK 7 gear 0.50 0 -\n", 7, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(coproc_label_usable(&o), 1);                   /* exactly the minimum */
    CHECK_EQ_INT(parse("OK 7 gear 0.49 0 -\n", 7, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);                   /* below it: not applied */
    CHECK_EQ_INT(parse("OK 7 gear 0.00 0 -\n", 7, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    CHECK_EQ_INT(parse("OK 7 gear 7 0 -\n", 7, &o), WFS_COPROC_KIND_OK);
    CHECK_EQ_INT(coproc_label_usable(&o), 1);                   /* clamped to 1 */
    CHECK_EQ_INT(parse("NONE 7\n", 7, &o), WFS_COPROC_KIND_NONE);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    CHECK_EQ_INT(parse("junk\n", 7, &o), WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    memset(&o, 0, sizeof o);                                    /* a zeroed struct is BAD */
    CHECK_EQ_INT(o.kind, WFS_COPROC_KIND_BAD);
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
    o.kind = WFS_COPROC_KIND_OK;                                /* hand-built, conf still 0 */
    CHECK_EQ_INT(coproc_label_usable(&o), 0);
}

static int pong_bad(const char *s) {
    static const wfs_coproc_pong_t zero;
    wfs_coproc_pong_t p;
    memset(&p, 0xAB, sizeof p);
    return coproc_parse_pong(s, strlen(s), &p) == -1 && memcmp(&p, &zero, sizeof p) == 0;
}

#define CHECK_PONG_BAD(s) do { UT_CHECKS++; if (!pong_bad(s)) { UT_FAIL_HEAD(); \
    fprintf(stderr, "expected a bad PONG: %s\n", #s); } } while (0)

static void test_pong(void) {
    wfs_coproc_pong_t p;
    const char *crlf = "PONG hosted rp1=2,rp3=13,rp4=100\r\n";
    const char *bare = "PONG local rp1=1,rp3=1,rp4=1";

    CHECK_EQ_INT(coproc_parse_pong(crlf, strlen(crlf), &p), 0);
    CHECK_STR_EQ(p.mode, "hosted");
    CHECK_EQ_INT(p.rp1, 2);
    CHECK_EQ_INT(p.rp3, 13);
    CHECK_EQ_INT(p.rp4, 100);
    CHECK_EQ_INT(coproc_parse_pong(bare, strlen(bare), &p), 0);
    CHECK_STR_EQ(p.mode, "local");
    CHECK_EQ_INT(coproc_parse_pong(bare, strlen(bare), NULL), -1);
    CHECK_EQ_INT(coproc_parse_pong(NULL, 4, &p), -1);

    CHECK_PONG_BAD("");
    CHECK_PONG_BAD("PONG\n");
    CHECK_PONG_BAD("PONG replay\n");
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1\n");                  /* a missing key */
    CHECK_PONG_BAD("PONG replay rp1=1,rp4=1,rp3=1\n");            /* wrong order */
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=1,rp5=1\n");      /* an extra key */
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=1,\n");
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=\n");
    CHECK_PONG_BAD("PONG replay rp1=,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG replay rp1=0,rp3=1,rp4=1\n");            /* versions start at 1 */
    CHECK_PONG_BAD("PONG replay rp1=01,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG replay rp1=-1,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG replay rp1=1234567,rp3=1,rp4=1\n");      /* seven digits */
    CHECK_PONG_BAD("PONG replay rp1=1 ,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=1 x\n");          /* an extra field */
    CHECK_PONG_BAD("PONG Replay rp1=1,rp3=1,rp4=1\n");            /* the mode is lower case */
    CHECK_PONG_BAD("PONG re-play rp1=1,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG abcdefghijklmnop rp1=1,rp3=1,rp4=1\n");  /* 16 letters */
    CHECK_PONG_BAD("pong replay rp1=1,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG  replay rp1=1,rp3=1,rp4=1\n");
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=1\n\n");
    CHECK_PONG_BAD("PONG replay rp1=1,rp3=1,rp4=1\x01\n");
    CHECK_PONG_BAD("OK 7 gear 0.91 0 -\n");
    {
        static const char nul[] = "PONG repl\0y rp1=1,rp3=1,rp4=1\n";
        CHECK_EQ_INT(coproc_parse_pong(nul, sizeof nul - 1, &p), -1);
    }
}

int main(void) {
    test_format_ping();
    test_format_label_golden();
    test_sizes_from_shape_to_the_wire();
    test_sizes_from_shape_rules();
    test_sizes_from_shape_refusals();
    test_sizes_from_shape_overflow();
    test_format_label_refusals();
    test_parse_golden_replies();
    test_parse_none_err_pong();
    test_line_endings();
    test_label_usable();
    test_pong();
    return UT_DONE();
}
