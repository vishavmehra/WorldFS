// SOURCES: qnx/tree/props_set.c qnx/tree/props.c qnx/tree/perm_logic.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/unit/test_tree_props_set.c -- what a write to .class, .mass and .fragile says (C7,
 * filesystem-spec 5.2): the text, the sanitising, the measured-mass rule. */
#include <errno.h>
#include <string.h>

#include "../../qnx/tree/props_set.h"
#include "ut.h"

static int parse(prop_id_e id, const char *t, int op, props_set_t *s) {
    return props_set_parse(id, t, strlen(t), op, s);
}

static void test_class(void) {
    props_set_t s;
    CHECK_EQ_INT(parse(PROP_CLASS, "mug\n", 0, &s), 0);
    CHECK_EQ_INT(s.which, WFS_PROPSET_CLASS);
    CHECK_STR_EQ(s.cls, "mug");
    CHECK_EQ_INT(parse(PROP_CLASS, "  Coffee Mug \n", 1, &s), 0);
    CHECK_STR_EQ(s.cls, "coffee-mug");
    /* hostile text is made safe, never kept */
    CHECK_EQ_INT(parse(PROP_CLASS, "../../etc/passwd\n", 1, &s), 0);
    CHECK_STR_EQ(s.cls, "etc-passwd");
    CHECK_EQ_INT(parse(PROP_CLASS, "a\nb\n", 1, &s), 0);
    CHECK_STR_EQ(s.cls, "a-b");
    /* nothing usable, or empty */
    CHECK_EQ_INT(parse(PROP_CLASS, "\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_CLASS, "...\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_CLASS, "", 1, &s), EINVAL);
    /* a NUL inside */
    CHECK_EQ_INT(props_set_parse(PROP_CLASS, "mu\0g", 4, 1, &s), EINVAL);
    /* longer than a label is cut, not refused */
    CHECK_EQ_INT(parse(PROP_CLASS, "abcdefghijklmnopqrstuvwxyz0123456789abcdefghij\n", 1, &s), 0);
    CHECK(strlen(s.cls) <= WFS_LABEL_MAX && strlen(s.cls) > 0);
}

static void test_fragile(void) {
    props_set_t s;
    const char *yes[] = { "yes\n", "YES", "true\n", "1\n", " Yes " };
    const char *no[] = { "no\n", "No", "false\n", "0\n" };
    for (size_t i = 0; i < sizeof yes / sizeof yes[0]; i++) {
        CHECK_EQ_INT(parse(PROP_FRAGILE, yes[i], 1, &s), 0);
        CHECK_EQ_INT(s.fragile, 1);
        CHECK_EQ_INT(s.which, WFS_PROPSET_FRAGILE);
    }
    for (size_t i = 0; i < sizeof no / sizeof no[0]; i++) {
        CHECK_EQ_INT(parse(PROP_FRAGILE, no[i], 1, &s), 0);
        CHECK_EQ_INT(s.fragile, 0);
    }
    CHECK_EQ_INT(parse(PROP_FRAGILE, "maybe\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_FRAGILE, "\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_FRAGILE, "yes please\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_FRAGILE, "2\n", 1, &s), EINVAL);
}

static void test_mass(void) {
    props_set_t s;
    /* the operator's plain number is a measurement; anyone else's is an estimate */
    CHECK_EQ_INT(parse(PROP_MASS, "0.31\n", 1, &s), 0);
    CHECK_NEAR(s.mass_kg, 0.31, 1e-12);
    CHECK(s.flags & WFS_PROPSET_F_MEASURED);
    CHECK_EQ_INT(parse(PROP_MASS, "0.31\n", 0, &s), 0);
    CHECK_NEAR(s.mass_kg, 0.31, 1e-12);
    CHECK(!(s.flags & WFS_PROPSET_F_MEASURED));
    /* the file's own format reads back */
    CHECK_EQ_INT(parse(PROP_MASS, "0.310 kg (estimated)\n", 0, &s), 0);
    CHECK(!(s.flags & WFS_PROPSET_F_MEASURED));
    CHECK_EQ_INT(parse(PROP_MASS, "0.310 kg (estimated)\n", 1, &s), 0);
    CHECK(!(s.flags & WFS_PROPSET_F_MEASURED));           /* the operator said estimated */
    CHECK_EQ_INT(parse(PROP_MASS, "0.310 kg (measured)\n", 1, &s), 0);
    CHECK(s.flags & WFS_PROPSET_F_MEASURED);
    CHECK_EQ_INT(parse(PROP_MASS, "0.310 KG (Measured)", 1, &s), 0);
    CHECK(s.flags & WFS_PROPSET_F_MEASURED);
    /* spec 5.2: measured only for the operator */
    CHECK_EQ_INT(parse(PROP_MASS, "0.310 kg (measured)\n", 0, &s), EACCES);
    CHECK_EQ_INT(parse(PROP_MASS, "0.3(measured)\n", 0, &s), EACCES);
    /* forms */
    CHECK_EQ_INT(parse(PROP_MASS, "2\n", 1, &s), 0);
    CHECK_NEAR(s.mass_kg, 2.0, 1e-12);
    CHECK_EQ_INT(parse(PROP_MASS, ".5kg\n", 1, &s), 0);
    CHECK_NEAR(s.mass_kg, 0.5, 1e-12);
    CHECK_EQ_INT(parse(PROP_MASS, "  12.25   kg  \n", 1, &s), 0);
    CHECK_NEAR(s.mass_kg, 12.25, 1e-12);
    /* bounds */
    CHECK_EQ_INT(parse(PROP_MASS, "0\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_MASS, "0.000\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_MASS, "1000\n", 1, &s), 0);
    CHECK_EQ_INT(parse(PROP_MASS, "1000.001\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_MASS, "99999999999\n", 1, &s), EINVAL);
    /* not a plain number */
    const char *bad[] = { "", "\n", "kg\n", "-1\n", "+1\n", "1e3\n", "nan\n", "inf\n", "0x10\n",
                          "1.2.3\n", "1,5\n", "abc\n", "1 gram\n", "1 kg measured\n",
                          "1 kg (guess)\n", "1 kg (measured\n", "1 kg )measured(\n",
                          "1 kg (measured) x\n", "1 kg kg\n", "." };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ_INT(parse(PROP_MASS, bad[i], 1, &s), EINVAL);
    }
    CHECK_EQ_INT(parse(PROP_MASS, "123456789012345678901234567890\n", 1, &s), EINVAL);
}

static void test_other_and_describe(void) {
    props_set_t s;
    CHECK_EQ_INT(parse(PROP_POS, "1\n", 1, &s), EINVAL);
    CHECK_EQ_INT(parse(PROP_PICKLIST, "gear\n", 1, &s), EINVAL);
    CHECK_EQ_INT(props_set_parse(PROP_CLASS, NULL, 0, 1, &s), EINVAL);
    char b[64];
    CHECK_EQ_INT(parse(PROP_MASS, "0.31\n", 1, &s), 0);
    props_set_describe(&s, b, sizeof b);
    CHECK_STR_EQ(b, "0.310 kg (measured)");
    CHECK_EQ_INT(parse(PROP_MASS, "0.31\n", 0, &s), 0);
    props_set_describe(&s, b, sizeof b);
    CHECK_STR_EQ(b, "0.310 kg (estimated)");
    CHECK_EQ_INT(parse(PROP_FRAGILE, "yes\n", 0, &s), 0);
    props_set_describe(&s, b, sizeof b);
    CHECK_STR_EQ(b, "yes");
    CHECK_EQ_INT(parse(PROP_CLASS, "Mug\n", 1, &s), 0);
    props_set_describe(&s, b, sizeof b);
    CHECK_STR_EQ(b, "mug");
    CHECK(strstr(PROPS_WHY_MEASURED_OPERATOR_ONLY, "operator") != NULL);
    CHECK(PROPS_WHY_MEASURED_OPERATOR_ONLY[strlen(PROPS_WHY_MEASURED_OPERATOR_ONLY) - 1] == '\n');
}

int main(void) {
    test_class();
    test_fragile();
    test_mass();
    test_other_and_describe();
    return UT_DONE();
}
