// SOURCES: qnx/scene/mass.c
/* tests/unit/test_mass_prior.c -- class table parsing and the mass prior. Expected masses are
 * worked out by hand from the table values, not by calling the code under test. */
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

    /* A table without an "unknown" row, and no table at all, fall back to the built-in row. */
    static const char NO_UNKNOWN[] = "class,density_kg_m3,fill_factor\ngear,7800,0.45\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_UNKNOWN, sizeof NO_UNKNOWN - 1), 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "widget", &r), 0);
    CHECK_NEAR(r.density_kg_m3, WFS_MASS_UNKNOWN_DENSITY, 0.0);
    CHECK_NEAR(r.fill_factor, WFS_MASS_UNKNOWN_FILL, 0.0);
    CHECK_EQ_INT(r.fragile, 1);
    CHECK_EQ_INT(mass_lookup_class(NULL, "gear", &r), 0);
    CHECK_STR_EQ(r.name, "unknown");
    /* The optional columns default when absent. */
    mass_lookup_class(&g_t, "gear", &r);
    CHECK_EQ_INT(r.graspable, 1);
    CHECK_EQ_INT(r.fragile, 0);
}

static void test_text_variants(void) {
    static const char CRLF[] = "class,density_kg_m3,fill_factor\r\n# a comment\r\n\r\n"
                               "gear,7800,0.45\r\nvial , 2500 , 0.2\r\nlast,1000,1";   /* no \n */
    CHECK_EQ_INT(mass_parse_table(&g_t, CRLF, sizeof CRLF - 1), 3);
    wfs_class_row_t r;
    CHECK_EQ_INT(mass_lookup_class(&g_t, "vial", &r), 1);
    CHECK_NEAR(r.density_kg_m3, 2500.0, 0.0);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "last", &r), 1);

    static const char BOM[] = "\xEF\xBB\xBF" "class,density_kg_m3,fill_factor\ngear,7800,0.45\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, BOM, sizeof BOM - 1), 1);

    /* Columns are found by name, so their order does not matter. */
    static const char SHUFFLED[] = "fill_factor,notes,class,fragile,density_kg_m3\n"
                                   "0.45,steel,gear,1,7800\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, SHUFFLED, sizeof SHUFFLED - 1), 1);
    CHECK_EQ_INT(mass_lookup_class(&g_t, "gear", &r), 1);
    CHECK_NEAR(r.density_kg_m3, 7800.0, 0.0);
    CHECK_NEAR(r.fill_factor, 0.45, 0.0);
    CHECK_EQ_INT(r.fragile, 1);
}

static void test_bad_input(void) {
    static const char BAD[] =
        "class,density_kg_m3,fill_factor\n"
        "good,1000,0.5\n"
        "short,1000\n"                 /* too few fields */
        "words,heavy,0.5\n"            /* not a number */
        "negative,-5,0.5\n"
        "nofill,1000,0\n"
        "overfull,1000,1.5\n"
        "good,2000,0.5\n"              /* duplicate: first wins */
        ",1000,0.5\n"                  /* no name */
        "ok2,800,1.0\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, BAD, sizeof BAD - 1), 2);
    CHECK_EQ_INT(g_t.n_bad, 7);
    wfs_class_row_t r;
    mass_lookup_class(&g_t, "good", &r);
    CHECK_NEAR(r.density_kg_m3, 1000.0, 0.0);

    static const char NO_COL[] = "class,density_kg_m3\ngear,7800\n";
    CHECK_EQ_INT(mass_parse_table(&g_t, NO_COL, sizeof NO_COL - 1), -1);
    CHECK_EQ_INT(mass_parse_table(&g_t, "", 0), -1);                 /* no header */

    double neg[3] = { -0.1, 0.1, 0.1 };
    CHECK_NEAR(mass_volume_m3(SHAPE_BOX, neg), 0.0, 0.0);
    CHECK_NEAR(mass_volume_m3(99, neg), 0.0, 0.0);
}

static void test_table_full(void) {
    static char big[WFS_CLASS_TABLE_MAX * 24 + 400];
    size_t n = (size_t)snprintf(big, sizeof big, "class,density_kg_m3,fill_factor\n");
    for (int i = 0; i < WFS_CLASS_TABLE_MAX + 5; i++) {
        n += (size_t)snprintf(big + n, sizeof big - n, "c%d,1000,0.5\n", i);
    }
    CHECK_EQ_INT(mass_parse_table(&g_t, big, n), WFS_CLASS_TABLE_MAX);
    CHECK_EQ_INT(g_t.n_bad, 5);
}

int main(void) {
    test_parse_sample();
    test_prior_values();
    test_unknown_class();
    test_text_variants();
    test_bad_input();
    test_table_full();
    return UT_DONE();
}
