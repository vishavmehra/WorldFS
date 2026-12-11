// SOURCES: qnx/scene/mass.c
/* tests/unit/test_mass_prior.c -- class table parsing and the mass prior. Expected masses are
 * worked out by hand from the table values, not by calling the code under test. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/mass.h"
#include "ut.h"

/* The sample from docs/datasets.md 7.1, plus a row whose notes contain a comma. */
static const char TABLE[] =
    "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,notes\n"
    "gear,7800,0.45,0,0,1,1,steel\n"
    "bracket,2700,0.30,0,0,1,1,aluminium\n"
    "oil-bottle,950,0.85,0,0,1,0,plastic with liquid\n"
    "vial,2500,0.20,1,0,1,0,glass\n"
    "ball-bearing,7800,1.00,0,0,1,0,sphere\n"
    "tote,950,0.08,0,1,1,0,open box, grey\n"
    "unknown,1000,0.50,1,0,1,0,conservative default\n";

static wfs_class_table_t g_t;

static void test_parse_sample(void) {
    CHECK_EQ_INT(mass_parse_table(&g_t, TABLE, sizeof TABLE - 1), 7);
    CHECK_EQ_INT(g_t.n_bad, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 0);
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "gear", &r), 1);
    CHECK_STR_EQ(r.name, "gear");
    CHECK_NEAR(r.density_kg_m3, 7800.0, 0.0);
    CHECK_NEAR(r.fill_factor, 0.45, 0.0);
    CHECK_EQ_INT(r.fragile, 0);
    CHECK_EQ_INT(r.graspable, 1);
    CHECK_EQ_INT(r.stack_on, 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "vial", &r), 1);
    CHECK_EQ_INT(r.fragile, 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "tote", &r), 1);
    CHECK_EQ_INT(r.container, 1);                       /* a comma inside the notes is harmless */
    CHECK_EQ_INT(mass_lookup_class(&g_t, "GEAR", &r), 1);   /* a model may capitalise */
}

static void test_prior_values(void) {
    wfs_class_row_t r;
    /* gear box 4 x 4 x 3 cm: 4.8e-5 m^3 * 7800 * 0.45 = 0.16848 kg */
    mass_lookup_class(&g_t, "gear", &r);
    double box[3] = { 0.04, 0.04, 0.03 };
    CHECK_NEAR(mass_prior_kg(&r, SHAPE_BOX, box), 0.16848, 1e-9);
    /* ball bearing sphere r = 1 cm: 4/3 pi 1e-6 * 7800 * 1.0 = 0.0326726 kg */
    mass_lookup_class(&g_t, "ball-bearing", &r);
    double sph[3] = { 0.01, 0.01, 0.01 };
    CHECK_NEAR(mass_prior_kg(&r, SHAPE_SPHERE, sph), 0.0326726, 1e-6);
    /* oil bottle cylinder r = 3 cm, h = 20 cm: pi 9e-4 0.2 * 950 * 0.85 = 0.45664 kg */
    mass_lookup_class(&g_t, "oil-bottle", &r);
    double cyl[3] = { 0.03, 0.03, 0.20 };
    CHECK_NEAR(mass_prior_kg(&r, SHAPE_CYLINDER, cyl), 0.456637, 1e-5);
    CHECK_NEAR(mass_volume_m3(SHAPE_BOX, box), 4.8e-5, 1e-15);
}

static void test_unknown_class(void) {
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "widget", &r), 0);   /* not in the table: its own row */
    CHECK_STR_EQ(r.name, "unknown");
    CHECK_EQ_INT(r.fragile, 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "", &r), 0);          /* no label at all */
    CHECK_STR_EQ(r.name, "unknown");
    double box[3] = { 0.04, 0.04, 0.03 };
    CHECK_NEAR(mass_prior_kg(&r, SHAPE_BOX, box), 4.8e-5 * 1000.0 * 0.50, 1e-12);

    /* No table at all, and a refused one (left empty), fall back to the built-in row. */
    static const char NO_UNKNOWN[] =
        "class,density_kg_m3,fill_factor,fragile\ngear,7800,0.45,0\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_UNKNOWN, sizeof NO_UNKNOWN - 1), -1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "widget", &r), 0);
    CHECK_NEAR(r.density_kg_m3, WFS_MASS_UNKNOWN_DENSITY, 0.0);
    CHECK_NEAR(r.fill_factor, WFS_MASS_UNKNOWN_FILL, 0.0);
    CHECK_EQ_INT(r.fragile, 1);
    CHECK_EQ_INT(mass_lookup_class(NULL, "gear", &r), 0);
    CHECK_STR_EQ(r.name, "unknown");
    /* The optional columns default when absent. */
    static const char OPTIONAL[] =
        "class,density_kg_m3,fill_factor,fragile\ngear,7800,0.45,0\nunknown,1000,0.5,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, OPTIONAL, sizeof OPTIONAL - 1), 2);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "gear", &r), 1);
    CHECK_EQ_INT(r.graspable, 1);
    CHECK_EQ_INT(r.container, 0);
    CHECK_EQ_INT(r.stack_on, 0);
    CHECK_EQ_INT(r.fragile, 0);
}

static void test_text_variants(void) {
    static const char CRLF[] = "class,density_kg_m3,fill_factor,fragile\r\n# a comment\r\n\r\n"
                               "gear,7800,0.45,0\r\nvial , 2500 , 0.2, 1\r\n"
                               "unknown,1000,0.5,1\r\nlast,1000,1,0";   /* no \n */
    CHECK_EQ_INT(mass_parse_table(&g_t, CRLF, sizeof CRLF - 1), 4);
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "vial", &r), 1);
    CHECK_NEAR(r.density_kg_m3, 2500.0, 0.0);
    CHECK_EQ_INT(r.fragile, 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "last", &r), 1);

    static const char BOM[] = "\xEF\xBB\xBF"
                              "class,density_kg_m3,fill_factor,fragile\n"
                              "gear,7800,0.45,0\nunknown,1000,0.5,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, BOM, sizeof BOM - 1), 2);

    /* Columns are found by name, so their order does not matter. */
    static const char SHUFFLED[] = "fill_factor,notes,class,fragile,density_kg_m3\n"
                                   "0.45,steel,gear,1,7800\n"
                                   "0.5,default,unknown,1,1000\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, SHUFFLED, sizeof SHUFFLED - 1), 2);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "gear", &r), 1);
    CHECK_NEAR(r.density_kg_m3, 7800.0, 0.0);
    CHECK_NEAR(r.fill_factor, 0.45, 0.0);
    CHECK_EQ_INT(r.fragile, 1);
}

/* SEC-66: a table is whole or refused. A bad line used to be skipped and counted, and its class
 * then fell back to the unknown row without a word: "gear,78OO,..." gave gear a mass 10.9 times
 * too low. Now the load returns -1, the table is empty, and first_bad_line says where. */
static const char HEAD[] = "class,density_kg_m3,fill_factor,fragile\n";

/* HEAD, a good row, `bad` (line 3), then the unknown row. */
static void expect_refused_at_line_3(const char *bad, size_t bad_len, const char *why) {
    static char text[512];
    size_t n = 0;
    memcpy(text, HEAD, sizeof HEAD - 1);
    n += sizeof HEAD - 1;
    n += (size_t)snprintf(text + n, sizeof text - n, "good,1000,0.5,0\n");
    memcpy(text + n, bad, bad_len);
    n += bad_len;
    n += (size_t)snprintf(text + n, sizeof text - n, "unknown,1000,0.5,1\n");
    int rc = mass_parse_table(&g_t, text, n);
    if (rc != -1 || g_t.n_bad != 1 || g_t.first_bad_line != 3 || g_t.n_rows != 0) {
        fprintf(stderr, "case: %s\n", why);
    }
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(g_t.n_bad, 1);
    CHECK_EQ_INT(g_t.first_bad_line, 3);
    CHECK_EQ_INT(g_t.n_rows, 0);
    wfs_class_row_t r;                              /* the good row is not served either */
    CHECK_EQ_INT(mass_lookup_class(&g_t, "good", &r), 0);
}

#define REFUSED(line, why) expect_refused_at_line_3(line, sizeof line - 1, why)

static void test_a_bad_line_refuses_the_table(void) {
    REFUSED("short,1000\n", "too few fields");
    REFUSED("words,heavy,0.5,0\n", "density is not a number");
    REFUSED("gear,78OO,0.7,0\n", "density 78OO: a letter O for a zero (L13 M2)");
    REFUSED("negative,-5,0.5,0\n", "negative density");
    REFUSED("zero,0,0.5,0\n", "zero density");
    REFUSED("nofill,1000,0,0\n", "zero fill");
    REFUSED("overfull,1000,1.5,0\n", "fill over 1");
    REFUSED("nan,nan,0.5,0\n", "density nan");
    REFUSED("inf,1000,inf,0\n", "fill inf");
    REFUSED("good,2000,0.5,0\n", "duplicate: no longer first-wins, it is a fault");
    REFUSED("Gear,2000,0.5,0\n", "a class is lower case: [a-z0-9]+(-[a-z0-9]+)*");
    REFUSED("a b,2000,0.5,0\n", "a space inside the name");
    REFUSED("-x,2000,0.5,0\n", "a leading hyphen");
    REFUSED("x-,2000,0.5,0\n", "a trailing hyphen");
    REFUSED("a--b,2000,0.5,0\n", "a doubled hyphen");
    REFUSED("a_b,2000,0.5,0\n", "an underscore");
    REFUSED("a.b,2000,0.5,0\n", "a dot");
    REFUSED("../x,2000,0.5,0\n", "a path");
    REFUSED(",1000,0.5,0\n", "no name");
    REFUSED("vial,2500,0.24,true\n", "fragile is not a number (L13 M5a)");
    REFUSED("name\twith tab,1000,0.5,0\n", "a control byte in the class name");
    REFUSED("nul\0zz,1000,0.5,0\n", "a NUL in the class name");
    REFUSED("\xc3\xa9t\xc3\xa9,1000,0.5,0\n", "a byte of 0x80 or above in the class name");
    REFUSED("unknown\0zz,1,1,0\n", "L13 M9: a NUL makes the name read as unknown");
    REFUSED("averyveryverylongclassnamethatcannotfit,1000,0.5,0\n", "name too long");
}

/* SEC-68: a number is a plain decimal and a flag is the text 0 or 1, as host/coproc/hosted.py
 * reads them. strtod would take every one of these. */
static void test_plain_decimals_and_flags_only(void) {
    REFUSED("hex,0x1F40,0.5,0\n", "hex integer");
    REFUSED("hexf,0x1p3,0.5,0\n", "hex float");
    REFUSED("exp,1e3,0.5,0\n", "exponent in the density");
    REFUSED("exp,1000,5e-1,0\n", "exponent in the fill");
    REFUSED("exp,1000,5E-1,0\n", "capital exponent");
    REFUSED("under,7_800,0.5,0\n", "underscore");
    REFUSED("plus,+1000,0.5,0\n", "leading plus");
    REFUSED("plus,1000,+0.5,0\n", "leading plus on the fill");
    REFUSED("lead,.5,0.5,0\n", "no digit before the point");
    REFUSED("trail,1000,5.,0\n", "no digit after the point");
    REFUSED("two,1.0.0,0.5,0\n", "two points");
    REFUSED("gap,1 000,0.5,0\n", "a space inside a number");
    REFUSED("comma,1000,0,5,0\n", "a comma where a point was meant: the fill reads 0");
    REFUSED("empty,,0.5,0\n", "empty density");
    REFUSED("empty,1000,,0\n", "empty fill");
    REFUSED("empty,1000,0.5,\n", "empty fragile");
    REFUSED("f01,1000,0.5,01\n", "01 is not the flag 1");
    REFUSED("f10,1000,0.5,1.0\n", "1.0 is a number, not the flag 1");
    REFUSED("f2,1000,0.5,2\n", "a flag other than 0 and 1 is refused, not rounded");
    REFUSED("fm,1000,0.5,-1\n", "a negative flag");
    REFUSED("fp,1000,0.5,+1\n", "a signed flag");
    REFUSED("fnz,1000,0.5,0.5\n", "a fraction was read as true");
    REFUSED("fyes,1000,0.5,yes\n", "a word");
    REFUSED("fy,1000,0.5,true\n", "true");
    REFUSED("fx,1000,0.5,0x1\n", "hex flag");
    REFUSED("fexp,1000,0.5,1e0\n", "exponent flag");
    REFUSED("fnan,1000,0.5,nan\n", "nan flag");
    REFUSED("fi,1000,0.5,0 1\n", "two characters");
}

/* The optional flag columns are held to the same grammar as fragile, and they keep their defaults
 * (container 0, graspable 1, stack_on 0) only when the column is absent. */
static void test_optional_flags_are_strict(void) {
    static const char HEAD7[] =
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on\n";
    static const char *const bad[] = {
        "x,1000,0.5,0,1.0,1,0\n", "x,1000,0.5,0,0,2,0\n", "x,1000,0.5,0,0,1,true\n",
        "x,1000,0.5,0,,1,0\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        static char text[512];
        int n = snprintf(text, sizeof text, "%sunknown,1000,0.5,1,0,1,0\n%s", HEAD7, bad[i]);
        CHECK_EQ_INT(mass_parse_table(&g_t, text, (size_t)n), -1);
        CHECK_EQ_INT(g_t.first_bad_line, 3);
    }
    static const char GOOD[] =
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on\n"
        "unknown,1000,0.5,1,0,1,0\n"
        "box,950,0.08,0,1,0,1\n"
        "pad,950,0.08,0\n";                      /* short row: the defaults */
    CHECK_EQ_INT(mass_parse_table(&g_t, GOOD, sizeof GOOD - 1), 3);
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "box", &r), 1);
    CHECK_EQ_INT(r.container, 1);
    CHECK_EQ_INT(r.graspable, 0);
    CHECK_EQ_INT(r.stack_on, 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "pad", &r), 1);
    CHECK_EQ_INT(r.container, 0);
    CHECK_EQ_INT(r.graspable, 1);
    CHECK_EQ_INT(r.stack_on, 0);
    /* Leading zeros and trailing zeros are still plain decimals. */
    static const char FORMS[] = "class,density_kg_m3,fill_factor,fragile\n"
                                "unknown,1000.0,0.50,1\n" "gear,007800,1,0\n" "vial,2500,00.24,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, FORMS, sizeof FORMS - 1), 3);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "gear", &r), 1);
    CHECK_NEAR(r.density_kg_m3, 7800.0, 0.0);
}

static void test_several_bad_lines(void) {
    static const char BAD[] =
        "# a comment\n"                    /* 1 */
        "\n"                               /* 2 */
        "class,density_kg_m3,fill_factor,fragile\n"   /* 3 */
        "good,1000,0.5,0\n"                /* 4 */
        "# another\n"                      /* 5 */
        "short,1000\n"                     /* 6: first fault */
        "words,heavy,0.5,0\n"              /* 7 */
        "good,2000,0.5,0\n"                /* 8 */
        "unknown,1000,0.5,1\n"             /* 9 */
        ",1000,0.5,0\n"                    /* 10 */
        "ok2,800,1.0,0\n";                 /* 11 */
    CHECK_EQ_INT(mass_parse_table(&g_t, BAD, sizeof BAD - 1), -1);
    CHECK_EQ_INT(g_t.n_bad, 4);
    CHECK_EQ_INT(g_t.first_bad_line, 6);               /* comments and blank lines count */
    CHECK_EQ_INT(g_t.n_rows, 0);
}

static void test_a_table_without_rows_or_unknown_is_refused(void) {
    static const char HEADER_ONLY[] = "class,density_kg_m3,fill_factor,fragile\r\n";   /* L13 M7 */
    CHECK_EQ_INT(mass_parse_table(&g_t, HEADER_ONLY, sizeof HEADER_ONLY - 1), -1);
    CHECK_EQ_INT(g_t.n_rows, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 0);               /* not a line's fault */
    CHECK_EQ_INT(g_t.n_bad, 0);

    /* CR line ends only: one long line; the header is not recognised or there are no rows. */
    static const char CR_ONLY[] = "class,density_kg_m3,fill_factor,fragile\r"
                                  "vial,2500,0.24,1\runknown,1000,0.5,1\r";           /* L13 M8 */
    CHECK_EQ_INT(mass_parse_table(&g_t, CR_ONLY, sizeof CR_ONLY - 1), -1);
    CHECK_EQ_INT(g_t.n_rows, 0);

    static const char NO_UNKNOWN[] = "class,density_kg_m3,fill_factor,fragile\ngear,7800,0.7,0\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_UNKNOWN, sizeof NO_UNKNOWN - 1), -1);
    CHECK_EQ_INT(g_t.n_rows, 0);
    CHECK_EQ_INT(g_t.n_bad, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 0);

    static const char ONLY_UNKNOWN[] = "class,density_kg_m3,fill_factor,fragile\nunknown,1,1,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, ONLY_UNKNOWN, sizeof ONLY_UNKNOWN - 1), 1);

    static const char NO_COL[] = "class,density_kg_m3\ngear,7800\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_COL, sizeof NO_COL - 1), -1);
    CHECK_EQ_INT(g_t.first_bad_line, 1);               /* the header is line 1 */
    static const char NO_COL_LATE[] = "# x\n\nclass,fill_factor\ngear,0.5\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_COL_LATE, sizeof NO_COL_LATE - 1), -1);
    CHECK_EQ_INT(g_t.first_bad_line, 3);
    CHECK_EQ_INT(mass_parse_table(&g_t, "", 0), -1);                 /* no header */
    CHECK_EQ_INT(g_t.first_bad_line, 0);
    static const char COMMENT_ONLY[] = "\n\n# only a comment\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, COMMENT_ONLY, sizeof COMMENT_ONLY - 1), -1);

    double neg[3] = { -0.1, 0.1, 0.1 };
    CHECK_NEAR(mass_volume_m3(SHAPE_BOX, neg), 0.0, 0.0);
    CHECK_NEAR(mass_volume_m3(99, neg), 0.0, 0.0);
}

/* SEC-67: fragile is required. A header typo ("fragil") or a missing column used to leave every
 * class fragile = 0, without a word, so a vial would be gripped like a gear. */
static void expect_header_refused(const char *text, const char *why) {
    int rc = mass_parse_table(&g_t, text, strlen(text));
    if (rc != -1 || g_t.n_rows != 0 || g_t.first_bad_line != 1) {
        fprintf(stderr, "case: %s\n", why);
    }
    CHECK_EQ_INT(rc, -1);
    CHECK_EQ_INT(g_t.n_rows, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 1);               /* the header is the fault */
    CHECK_EQ_INT(g_t.n_bad, 0);
}

static void test_fragile_is_required(void) {
    expect_header_refused("class,density_kg_m3,fill_factor,fragil\nvial,2500,0.24,1\n"
                          "unknown,1000,0.5,1\n", "L13 M1: header typo fragil");
    expect_header_refused("class,density_kg_m3,fill_factor\nvial,2500,0.24\n"
                          "unknown,1000,0.5\n", "L13 M5c: no fragile column");
    expect_header_refused("class,density_kg_m3,fill_factor,container,graspable,stack_on\n"
                          "vial,2500,0.24,0,1,0\nunknown,1000,0.5,0,1,0\n", "flags but no fragile");
    expect_header_refused("class,density_kg_m3,fill_factor,Fragile\nvial,2500,0.24,1\n",
                          "the names are exact");
    expect_header_refused("Class,density_kg_m3,fill_factor,fragile\nvial,2500,0.24,1\n"
                          "unknown,1000,0.5,1\n", "a capital in class");

    /* The lookup after a refusal is the built-in row, which is fragile: the safe side. */
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "vial", &r), 0);
    CHECK_EQ_INT(r.fragile, 1);

    /* A row that stops before the fragile cell is bad, not fragile = 0. */
    static const char SHORT[] = "class,density_kg_m3,fill_factor,fragile\n"
                                "vial,2500,0.24\nunknown,1000,0.5,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, SHORT, sizeof SHORT - 1), -1);
    CHECK_EQ_INT(g_t.n_bad, 1);
    CHECK_EQ_INT(g_t.first_bad_line, 2);

    /* At most WFS_MASS_HEADER_MAX_FIELDS columns, and a header of exactly that many is fine. The
     * texts below are written out for 16 and 17: a new limit means new texts. */
    _Static_assert(WFS_MASS_HEADER_MAX_FIELDS == 16, "WIDE_16 and WIDE_17 are written for 16");
    static const char WIDE_17[] =
        "class,density_kg_m3,fill_factor,a,b,c,d,e,f,g,h,i,j,k,l,m,fragile\n"   /* L13 M6 */
        "vial,2500,0.24,,,,,,,,,,,,,,1\nunknown,1000,0.5,,,,,,,,,,,,,,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, WIDE_17, sizeof WIDE_17 - 1), -1);
    CHECK_EQ_INT(g_t.first_bad_line, 1);
    CHECK_EQ_INT(g_t.n_rows, 0);
    static const char WIDE_17_EARLY[] =           /* fragile read fine; the 17th column is not */
        "class,density_kg_m3,fill_factor,fragile,a,b,c,d,e,f,g,h,i,j,k,l,m\n"
        "vial,2500,0.24,1,,,,,,,,,,,,,\nunknown,1000,0.5,1,,,,,,,,,,,,,\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, WIDE_17_EARLY, sizeof WIDE_17_EARLY - 1), -1);
    CHECK_EQ_INT(g_t.first_bad_line, 1);
    static const char WIDE_16[] =
        "class,density_kg_m3,fill_factor,a,b,c,d,e,f,g,h,i,j,k,l,fragile\n"
        "vial,2500,0.24,,,,,,,,,,,,,1\nunknown,1000,0.5,,,,,,,,,,,,,1\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, WIDE_16, sizeof WIDE_16 - 1), 2);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "vial", &r), 1);
    CHECK_EQ_INT(r.fragile, 1);
    /* A data row may have more cells than the header (a note with commas), as before. */
    static const char NOTE[] = "class,density_kg_m3,fill_factor,fragile,notes\n"
                               "vial,2500,0.24,1,thin, glass, careful\nunknown,1000,0.5,1,x\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NOTE, sizeof NOTE - 1), 2);
}

/* A column named twice is refused: the last one used to win, and the other reader (hosted.py)
 * could take the first, so a row would read two ways. Whichever is repeated, and wherever. */
static void test_a_duplicate_header_name_is_refused(void) {
    static const char BODY[] = "vial,2500,0.24,1,0,1,0,1\nunknown,1000,0.5,1,0,1,0,1\n";
    static const char *const dup[] = {
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,class\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,density_kg_m3\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,fill_factor\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,fragile\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,container\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,graspable\n",
        "class,density_kg_m3,fill_factor,fragile,container,graspable,stack_on,stack_on\n",
        "class,fragile,density_kg_m3,fill_factor,fragile\n",          /* back to back */
        "class,density_kg_m3,fill_factor,fragile, fragile \n",       /* trimmed, still a repeat */
    };
    static char text[512];
    for (size_t i = 0; i < sizeof dup / sizeof dup[0]; i++) {
        snprintf(text, sizeof text, "%s%s", dup[i], BODY);
        expect_header_refused(text, dup[i]);
    }
    /* The same names once each, in another order, are fine. */
    static const char ONCE[] =
        "stack_on,graspable,container,fragile,fill_factor,density_kg_m3,class\n"
        "0,1,0,1,0.24,2500,vial\n0,1,0,1,0.5,1000,unknown\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, ONCE, sizeof ONCE - 1), 2);
    /* A repeated column that is not one of ours (a note) is nobody's business. */
    static const char NOTES[] = "class,notes,density_kg_m3,fill_factor,fragile,notes\n"
                                "vial,a,2500,0.24,1,b\nunknown,c,1000,0.5,1,d\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NOTES, sizeof NOTES - 1), 2);
}

static void test_table_full(void) {
    static char big[WFS_CLASS_TABLE_MAX * 32 + 400];
    size_t n = (size_t)snprintf(big, sizeof big, "class,density_kg_m3,fill_factor,fragile\n"
                                                 "unknown,1000,0.5,1\n");
    /* Exactly full: the unknown row and WFS_CLASS_TABLE_MAX - 1 others. */
    for (int i = 0; i < WFS_CLASS_TABLE_MAX - 1; i++) {
        n += (size_t)snprintf(big + n, sizeof big - n, "c%d,1000,0.5,0\n", i);
    }
    CHECK_EQ_INT(mass_parse_table(&g_t, big, n), WFS_CLASS_TABLE_MAX);
    CHECK_EQ_INT(g_t.n_bad, 0);
    /* Five more do not fit: the table is refused, not cut. */
    for (int i = 0; i < 5; i++) {
        n += (size_t)snprintf(big + n, sizeof big - n, "x%d,1000,0.5,0\n", i);
    }
    CHECK_EQ_INT(mass_parse_table(&g_t, big, n), -1);
    CHECK_EQ_INT(g_t.n_bad, 5);
    CHECK_EQ_INT(g_t.first_bad_line, 2 + WFS_CLASS_TABLE_MAX);   /* header + unknown + 127 + 1 */
    CHECK_EQ_INT(g_t.n_rows, 0);
}

/* SEC-69: a density or fill outside the range is a typo or an attack. 1e-320 gave a prior mass
 * of 0 kg, so the payload check could never fail; 1e308 gave one no arm could lift. */
static int row_loads(const char *row, const char *name, double *density, double *fill) {
    static char text[512];
    int n = snprintf(text, sizeof text, "%sunknown,1000,0.5,1\n%s\n", HEAD, row);
    int rc = mass_parse_table(&g_t, text, (size_t)n);
    wfs_class_row_t r;
    if (rc >= 1 && mass_lookup_class(&g_t, name, &r) == 1 && density != NULL) {
        *density = r.density_kg_m3;
        *fill = r.fill_factor;
        return 1;
    }
    return 0;
}

static void test_density_and_fill_range(void) {
    double d = 0.0, f = 0.0;
    /* The four bounds are in range: the edge is part of the range. */
    CHECK(row_loads("edge,1,0.5,0", "edge", &d, &f));
    CHECK_NEAR(d, WFS_MASS_DENSITY_MIN_KG_M3, 0.0);
    CHECK(row_loads("edge,30000,0.5,0", "edge", &d, &f));
    CHECK_NEAR(d, WFS_MASS_DENSITY_MAX_KG_M3, 0.0);
    CHECK(row_loads("edge,1000,0.01,0", "edge", &d, &f));
    CHECK_NEAR(f, WFS_MASS_FILL_MIN, 0.0);
    CHECK(row_loads("edge,1000,1,0", "edge", &d, &f));
    CHECK_NEAR(f, WFS_MASS_FILL_MAX, 0.0);
    /* Just outside each bound is refused. */
    CHECK(!row_loads("edge,0.99,0.5,0", "edge", NULL, NULL));
    CHECK(!row_loads("edge,30000.5,0.5,0", "edge", NULL, NULL));
    CHECK(!row_loads("edge,1000,0.0099,0", "edge", NULL, NULL));
    CHECK(!row_loads("edge,1000,1.0001,0", "edge", NULL, NULL));
    CHECK_EQ_INT(g_t.n_rows, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 3);
    /* L13 M4a and M4b: tiny and huge. */
    CHECK(!row_loads("tiny,1e-320,0.5,0", "tiny", NULL, NULL));
    CHECK(!row_loads("tiny,0.000000000000000001,0.5,0", "tiny", NULL, NULL));
    CHECK(!row_loads("huge,1e308,0.5,0", "huge", NULL, NULL));
    CHECK(!row_loads("huge,99999999999999999999,0.5,0", "huge", NULL, NULL));
    CHECK(!row_loads("thin,1000,1e-320,0", "thin", NULL, NULL));
    CHECK(!row_loads("fat,1000,1e308,0", "fat", NULL, NULL));
    /* The unknown row is held to the same range, so the fallback is never a nonsense row. */
    static char text[256];
    int n = snprintf(text, sizeof text, "%sunknown,0.5,0.5,1\n", HEAD);
    CHECK_EQ_INT(mass_parse_table(&g_t, text, (size_t)n), -1);
    CHECK_EQ_INT(g_t.first_bad_line, 2);
}

/* A class name is at most WFS_LABEL_MAX (32) characters, the longest sanitize_label gives, though
 * name[] has room for WFS_CLASS_LEN (36): 33 to 35 characters must not get in. */
static void test_class_name_length(void) {
    static const char N32[] = "abcdefghijklmnopqrstuvwxyz012345";
    static const char N33[] = "abcdefghijklmnopqrstuvwxyz0123456";
    static char row[64];
    double d = 0.0, f = 0.0;
    CHECK_EQ_INT(strlen(N32), WFS_LABEL_MAX);
    CHECK_EQ_INT(strlen(N33), WFS_LABEL_MAX + 1);
    snprintf(row, sizeof row, "%s,1000,0.5,0", N32);
    CHECK(row_loads(row, N32, &d, &f));
    CHECK_EQ_INT(g_t.n_bad, 0);
    snprintf(row, sizeof row, "%s,1000,0.5,0", N33);
    CHECK(!row_loads(row, N33, NULL, NULL));
    CHECK_EQ_INT(g_t.n_bad, 1);
    CHECK_EQ_INT(g_t.first_bad_line, 3);
    CHECK_EQ_INT(g_t.n_rows, 0);
    static const char N35[] = "abcdefghijklmnopqrstuvwxyz012345678";
    snprintf(row, sizeof row, "%s,1000,0.5,0", N35);
    CHECK(!row_loads(row, N35, NULL, NULL));
}

/* data/class_properties.csv is what the scene process loads. It must load cleanly: the tests run
 * from the repository root. */
static void test_the_warehouse_table_loads(void) {
    static char text[16384];
    FILE *f = fopen("data/class_properties.csv", "rb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    size_t n = fread(text, 1, sizeof text, f);
    fclose(f);
    CHECK(n > 0 && n < sizeof text);
    int rc = mass_parse_table(&g_t, text, n);
    CHECK(rc >= 1);
    CHECK_EQ_INT(g_t.n_bad, 0);
    CHECK_EQ_INT(g_t.first_bad_line, 0);
    wfs_class_row_t r;
    static const char *const warehouse[] = {
        "gear", "vial", "solvent", "tote", "oil-bottle", "unknown",
    };
    for (size_t i = 0; i < sizeof warehouse / sizeof warehouse[0]; i++) {
        CHECK_EQ_INT(mass_lookup_class(&g_t, warehouse[i], &r), 1);
    }
}

int main(void) {
    test_parse_sample();
    test_prior_values();
    test_unknown_class();
    test_text_variants();
    test_a_bad_line_refuses_the_table();
    test_plain_decimals_and_flags_only();
    test_optional_flags_are_strict();
    test_several_bad_lines();
    test_a_table_without_rows_or_unknown_is_refused();
    test_fragile_is_required();
    test_a_duplicate_header_name_is_refused();
    test_table_full();
    test_density_and_fill_range();
    test_class_name_length();
    test_the_warehouse_table_loads();
    return UT_DONE();
}
