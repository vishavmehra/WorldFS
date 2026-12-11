// SOURCES: qnx/tree/props.c qnx/tree/perm_logic.c qnx/eyes/color.c
/* tests/unit/test_tree_props.c -- property text against the literal examples in docs/content.md
 * section 5 (and filesystem-spec 5.2 for .pose). */
#include <math.h>
#include <string.h>

#include "../../qnx/tree/props.h"
#include "ut.h"

#define PI 3.14159265358979323846

/* The gear of the walkthrough: a grey cylinder, 60 mm across and 20 mm tall. */
static wfs_object_t gear(void) {
    wfs_object_t o;
    memset(&o, 0, sizeof o);
    snprintf(o.cls, sizeof o.cls, "gear");
    o.shape = SHAPE_CYLINDER;
    o.size[0] = 0.030;
    o.size[1] = 0.030;
    o.size[2] = 0.020;
    o.pose.p[0] = 0.412;
    o.pose.p[1] = -0.180;
    o.pose.p[2] = 0.335;
    o.pose.q[0] = 1.0;
    o.mass_kg = 0.310;
    o.mass_src = MASS_PRIOR;
    o.confidence = 0.91f;
    o.color_rgb[0] = 128;
    o.color_rgb[1] = 128;
    o.color_rgb[2] = 128;
    o.state = ST_RESTING;
    o.t_seen_ns = 10000000000ull;
    return o;
}

static void expect(prop_id_e id, const wfs_object_t *o, uint64_t now, const char *want) {
    char buf[64];
    int n = props_format(id, o, now, buf, sizeof buf);
    CHECK_EQ_INT(n, (int)strlen(want));
    CHECK_STR_EQ(buf, want);
}

static void test_content_md_examples(void) {
    wfs_object_t o = gear();

    expect(PROP_POS, &o, 0, "0.412 -0.180 0.335\n");
    expect(PROP_SIZE, &o, 0, "0.060 0.060 0.020\n");
    expect(PROP_MASS, &o, 0, "0.310 kg (estimated)\n");
    expect(PROP_CLASS, &o, 0, "gear\n");                      /* the class, not the shape */
    expect(PROP_SHAPE, &o, 0, "cylinder\n");
    expect(PROP_COLOR, &o, 0, "grey\n");
    expect(PROP_CONF, &o, 0, "0.91\n");
    expect(PROP_FRAGILE, &o, 0, "no\n");
    expect(PROP_STATE, &o, 0, "visible\n");
    expect(PROP_SEEN, &o, 10100000000ull, "0.1 s\n");
}

static void test_variants(void) {
    wfs_object_t o = gear();

    o.mass_src = MASS_MEASURED;
    expect(PROP_MASS, &o, 0, "0.310 kg (measured)\n");
    o.mass_src = MASS_VLM;
    expect(PROP_MASS, &o, 0, "0.310 kg (estimated)\n");
    o.fragile = 1;
    expect(PROP_FRAGILE, &o, 0, "yes\n");
    o.state = ST_HELD;
    expect(PROP_STATE, &o, 0, "held\n");
    o.state = ST_OCCLUDED;
    expect(PROP_STATE, &o, 0, "occluded\n");
    o.state = ST_MOVING;
    expect(PROP_STATE, &o, 0, "moving\n");
    o.state = ST_LOST;
    expect(PROP_STATE, &o, 0, "lost\n");
    o.shape = SHAPE_BOX;
    o.size[0] = 0.06;
    o.size[1] = 0.04;
    o.size[2] = 0.02;
    expect(PROP_SHAPE, &o, 0, "box\n");
    expect(PROP_SIZE, &o, 0, "0.060 0.040 0.020\n");          /* a box keeps its w, d, h */
    o.shape = SHAPE_SPHERE;
    o.size[0] = o.size[1] = o.size[2] = 0.025;
    expect(PROP_SHAPE, &o, 0, "sphere\n");
    expect(PROP_SIZE, &o, 0, "0.050 0.050 0.050\n");          /* a sphere stores its radius */
    o.shape = 77;
    expect(PROP_SHAPE, &o, 0, "other\n");
    expect(PROP_CLASS, &o, 0, "gear\n");                      /* whatever the shape */
}

/* BUG-029: .class is the class word of the object, .shape is its shape. */
static void test_class_is_not_the_shape(void) {
    wfs_object_t o = gear();

    snprintf(o.cls, sizeof o.cls, "motor");
    o.shape = SHAPE_BOX;
    expect(PROP_CLASS, &o, 0, "motor\n");
    expect(PROP_SHAPE, &o, 0, "box\n");
    snprintf(o.cls, sizeof o.cls, "sensor-box");
    expect(PROP_CLASS, &o, 0, "sensor-box\n");
    memset(o.cls, 0, sizeof o.cls);                            /* no class: as the name table */
    expect(PROP_CLASS, &o, 0, "unknown\n");
    memcpy(o.cls, "a b\x01\xc3\xa9z\x7f", 9);                  /* SEC-07: unprintable bytes */
    expect(PROP_CLASS, &o, 0, "a?b???z?\n");
    o.shape = 77;                                              /* a non-zero byte after cls */
    memset(o.cls, 'q', sizeof o.cls);                          /* full width, no NUL at all */
    {
        char want[WFS_CLASS_LEN + 2];
        memset(want, 'q', WFS_CLASS_LEN);
        want[WFS_CLASS_LEN] = '\n';
        want[WFS_CLASS_LEN + 1] = '\0';
        char buf[WFS_CLASS_LEN + 2];
        CHECK_EQ_INT(props_format(PROP_CLASS, &o, 0, buf, sizeof buf), WFS_CLASS_LEN + 1);
        CHECK_STR_EQ(buf, want);
        CHECK_EQ_INT(props_format(PROP_CLASS, &o, 0, buf, WFS_CLASS_LEN + 1), -1);
    }
}

static void test_numbers_never_print_negative_zero(void) {
    wfs_object_t o = gear();

    o.pose.p[0] = -0.0004;
    o.pose.p[1] = -0.0;
    o.pose.p[2] = 0.0004;
    expect(PROP_POS, &o, 0, "0.000 0.000 0.000\n");
    o.pose.p[0] = -0.0006;
    expect(PROP_POS, &o, 0, "-0.001 0.000 0.000\n");
    o.confidence = 1.7f;
    expect(PROP_CONF, &o, 0, "1.00\n");
    o.confidence = -0.2f;
    expect(PROP_CONF, &o, 0, "0.00\n");
    o.confidence = 0.006f;
    expect(PROP_CONF, &o, 0, "0.01\n");
}

static void test_seen(void) {
    wfs_object_t o = gear();

    expect(PROP_SEEN, &o, 10000000000ull, "0.0 s\n");
    expect(PROP_SEEN, &o, 5000000000ull, "0.0 s\n");          /* clock behind the stamp */
    expect(PROP_SEEN, &o, 13000000000ull, "3.0 s\n");
    expect(PROP_SEEN, &o, 10040000000ull, "0.0 s\n");
    expect(PROP_SEEN, &o, 10060000000ull, "0.1 s\n");
}

static void test_pose_spec_format(void) {
    wfs_object_t o = gear();
    double yaw = 37.0 * PI / 180.0;

    o.pose.p[0] = 0.412;
    o.pose.p[1] = -0.087;
    o.pose.p[2] = 0.031;
    o.pose.q[0] = cos(yaw / 2);
    o.pose.q[3] = sin(yaw / 2);
    expect(PROP_POSE, &o, 0, "x=0.412 y=-0.087 z=0.031 roll=0 pitch=0 yaw=37\n");
    o.pose.q[0] = cos(PI / 4);                              /* roll 90 degrees */
    o.pose.q[1] = sin(PI / 4);
    o.pose.q[3] = 0;
    expect(PROP_POSE, &o, 0, "x=0.412 y=-0.087 z=0.031 roll=90 pitch=0 yaw=0\n");
}

/* FS-124, D-117: a camera without depth gave where the object stands and how wide it is, not how
 * tall. The scene block then holds the largest height the system knows in size[2] and the bottom
 * plus half of it in pose.p[2]; .size, .pos and .pose print the word instead of those numbers. */
static void test_height_unknown(void) {
    wfs_object_t o = gear();
    char buf[64];
    double yaw = 37.0 * PI / 180.0;

    o.height_unknown = 1;
    o.size[2] = 0.80;                                         /* the stand-in bound */
    o.pose.p[2] = 0.40;                                       /* bottom plus half of it */
    expect(PROP_SIZE, &o, 0, "0.060 0.060 unknown\n");         /* a cylinder: diameters */
    expect(PROP_POS, &o, 0, "0.412 -0.180 unknown\n");
    expect(PROP_POSE, &o, 0, "x=0.412 y=-0.180 z=unknown roll=0 pitch=0 yaw=0\n");
    o.pose.q[0] = cos(yaw / 2);                               /* the orientation is unchanged */
    o.pose.q[3] = sin(yaw / 2);
    expect(PROP_POSE, &o, 0, "x=0.412 y=-0.180 z=unknown roll=0 pitch=0 yaw=37\n");
    o.shape = SHAPE_BOX;                                      /* a box keeps its w and d */
    o.size[0] = 0.06;
    o.size[1] = 0.04;
    expect(PROP_SIZE, &o, 0, "0.060 0.040 unknown\n");
    o.height_unknown = 7;                                     /* a damaged flag is not a 0 */
    expect(PROP_SIZE, &o, 0, "0.060 0.040 unknown\n");
    /* nothing else changes, and no file shows the stand-in */
    o.height_unknown = 1;
    expect(PROP_MASS, &o, 0, "0.310 kg (estimated)\n");
    expect(PROP_CLASS, &o, 0, "gear\n");
    expect(PROP_SHAPE, &o, 0, "box\n");
    expect(PROP_CONF, &o, 0, "0.91\n");
    static const prop_id_e shows_z[] = { PROP_POS, PROP_POSE, PROP_SIZE };
    for (size_t i = 0; i < sizeof shows_z / sizeof shows_z[0]; i++) {
        CHECK(props_format(shows_z[i], &o, 0, buf, sizeof buf) > 0);
        CHECK(strstr(buf, "0.800") == NULL && strstr(buf, "0.400") == NULL);
    }
    /* the flag off: the numbers are back, the height included */
    o.height_unknown = 0;
    expect(PROP_SIZE, &o, 0, "0.060 0.040 0.800\n");
    expect(PROP_POS, &o, 0, "0.412 -0.180 0.400\n");
    /* the shorter line needs its own room: 21 bytes and a NUL */
    o.height_unknown = 1;
    CHECK_EQ_INT(props_format(PROP_POS, &o, 0, buf, 21), -1);
    CHECK_EQ_INT(props_format(PROP_POS, &o, 0, buf, 22), 21);
}

/* .color is color_name_rgb of the stored colour (one source, D-72); the rule itself is tested in
 * test_color_name.c. These swatches pin that props reaches it and ends the line. */
static void test_colour_names(void) {
    static const struct { uint8_t rgb[3]; const char *name; } c[] = {
        { { 0, 0, 0 }, "black\n" },       { { 255, 255, 255 }, "white\n" },
        { { 128, 128, 128 }, "grey\n" },  { { 255, 0, 0 }, "red\n" },
        { { 0, 255, 0 }, "green\n" },     { { 0, 0, 255 }, "blue\n" },
        { { 255, 255, 0 }, "yellow\n" },  { { 255, 165, 0 }, "orange\n" },
        { { 128, 0, 128 }, "purple\n" },  { { 255, 192, 203 }, "pink\n" },
        { { 139, 69, 19 }, "brown\n" },
    };
    wfs_object_t o = gear();

    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        memcpy(o.color_rgb, c[i].rgb, 3);
        expect(PROP_COLOR, &o, 0, c[i].name);
    }
}

static void test_table(void) {
    CHECK(props_find(".pos", 4) != NULL);
    CHECK_EQ_INT(props_find(".pos", 4)->id, PROP_POS);
    CHECK_EQ_INT(props_find(".image.jpg", 10)->id, PROP_IMAGE);
    CHECK_EQ_INT(props_find(".pose", 5)->id, PROP_POSE);
    CHECK_EQ_INT(props_find(".min", 4)->scope, PROP_ON_PLACE);
    CHECK_EQ_INT(props_find(".mass", 5)->writable, 1);
    CHECK_EQ_INT(props_find(".pos", 4)->writable, 0);
    CHECK(props_find(".po", 3) == NULL);
    CHECK(props_find(".poss", 5) == NULL);
    CHECK(props_find("pos", 3) == NULL);                      /* the dot is part of the name */
    CHECK(props_find(".wfs", 4) == NULL);
    CHECK(props_find(".pos/x", 4) != NULL);                   /* length decides, not the NUL */
    CHECK(props_find(NULL, 4) == NULL);
    for (int id = PROP_POS; id < PROP_COUNT; id++) {
        CHECK(props_info((prop_id_e)id) != NULL);
        CHECK_EQ_INT(props_find(props_info((prop_id_e)id)->name,
                                strlen(props_info((prop_id_e)id)->name))->id, id);
    }
    CHECK(props_info(PROP_NONE) == NULL);
}

static void test_unformatted_and_small_buffers(void) {
    wfs_object_t o = gear();
    char buf[8];
    char tight[6];                                                      /* "gear\n" and a NUL */

    CHECK_EQ_INT(props_format(PROP_HISTORY, &o, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_format(PROP_IMAGE, &o, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_format(PROP_NONE, &o, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_format(PROP_POS, &o, 0, buf, sizeof buf), -1);   /* 19 bytes into 8 */
    CHECK_EQ_INT(props_format(PROP_CLASS, &o, 0, tight, 5), -1);        /* no room for the NUL */
    CHECK_EQ_INT(props_format(PROP_CLASS, &o, 0, tight, sizeof tight), 5);
    CHECK_EQ_INT(props_format(PROP_POS, NULL, 0, buf, sizeof buf), -1);
    CHECK_EQ_INT(props_format(PROP_POS, &o, 0, NULL, 4), -1);
    CHECK_EQ_INT(props_format(PROP_POS, &o, 0, buf, 0), -1);
}

int main(void) {
    test_content_md_examples();
    test_variants();
    test_class_is_not_the_shape();
    test_numbers_never_print_negative_zero();
    test_seen();
    test_pose_spec_format();
    test_height_unknown();
    test_colour_names();
    test_table();
    test_unformatted_and_small_buffers();
    return UT_DONE();
}
