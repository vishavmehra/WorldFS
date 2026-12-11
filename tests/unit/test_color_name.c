// SOURCES: qnx/eyes/color.c
/* tests/unit/test_color_name.c -- the 11 colour words (D-72). Canonical swatches, the warehouse
 * scene's materials, boundaries on the grey axis, and every one of the 2^24 RGB values. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/color.h"
#include "ut.h"

static const char *const WORDS[11] = {
    "black", "white", "grey", "red", "orange", "yellow", "green", "blue", "purple", "pink",
    "brown"
};

static const char *name3(int r, int g, int b) {
    const uint8_t rgb[3] = { (uint8_t)r, (uint8_t)g, (uint8_t)b };
    return color_name_rgb(rgb);
}

static int word_index(const char *s) {
    for (int i = 0; i < 11; i++) {
        if (strcmp(s, WORDS[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static void test_swatches(void) {
    CHECK_STR_EQ(name3(0, 0, 0), "black");
    CHECK_STR_EQ(name3(255, 255, 255), "white");
    CHECK_STR_EQ(name3(128, 128, 128), "grey");
    CHECK_STR_EQ(name3(255, 0, 0), "red");
    CHECK_STR_EQ(name3(0, 255, 0), "green");
    CHECK_STR_EQ(name3(0, 0, 255), "blue");
    CHECK_STR_EQ(name3(255, 255, 0), "yellow");
    CHECK_STR_EQ(name3(255, 165, 0), "orange");
    CHECK_STR_EQ(name3(139, 69, 19), "brown");
    CHECK_STR_EQ(name3(255, 192, 203), "pink");
    CHECK_STR_EQ(name3(128, 0, 128), "purple");
    /* hue sectors at full saturation */
    CHECK_STR_EQ(name3(255, 128, 0), "orange");      /* 30 deg  */
    CHECK_STR_EQ(name3(0, 255, 255), "blue");        /* 180: cyan counts as blue */
    CHECK_STR_EQ(name3(128, 0, 255), "purple");      /* 270     */
    CHECK_STR_EQ(name3(255, 0, 255), "purple");      /* 300     */
    CHECK_STR_EQ(name3(255, 0, 128), "pink");        /* 330     */
    CHECK_STR_EQ(name3(255, 20, 147), "pink");       /* deep pink */
    CHECK_STR_EQ(name3(220, 20, 60), "red");         /* crimson, 348 deg: wraps to red */
    CHECK_STR_EQ(name3(255, 105, 180), "pink");      /* hot pink */
    CHECK_STR_EQ(name3(240, 128, 128), "pink");      /* light coral: pale red */
    CHECK_STR_EQ(name3(221, 160, 221), "pink");      /* plum: pale purple */
    CHECK_STR_EQ(name3(173, 216, 230), "blue");      /* pale blue stays blue */
    CHECK_STR_EQ(name3(0, 100, 0), "green");
    CHECK_STR_EQ(name3(0, 0, 139), "blue");          /* dark blue stays blue */
    CHECK_STR_EQ(name3(0, 0, 40), "black");          /* nearly black, any hue */
    CHECK_STR_EQ(name3(139, 0, 0), "brown");         /* documented: dark red reads as brown */
    CHECK_STR_EQ(name3(255, 100, 100), "red");       /* saturated light red is still red */
    CHECK_STR_EQ(name3(255, 215, 0), "yellow");      /* gold */
}

/* The grey axis: black, grey, white by value alone. With WFS_COLOR_BLACK_V 0.18 and
 * WFS_COLOR_WHITE_V 0.85 the cuts fall between 45 and 46 and between 216 and 217. */
static void test_grey_axis(void) {
    for (int v = 0; v < 256; v++) {
        const char *want = v <= 45 ? "black" : (v <= 216 ? "grey" : "white");
        CHECK_STR_EQ(name3(v, v, v), want);
    }
    /* low saturation is achromatic whatever the hue */
    CHECK_STR_EQ(name3(130, 128, 128), "grey");
    CHECK_STR_EQ(name3(128, 128, 133), "grey");
    CHECK_STR_EQ(name3(250, 248, 250), "white");
}

/* The base colours (rgba) of the warehouse plant objects and places, lane L7's host/plant/scene.py
 * at lane/L7. These are the materials, not rendered pixels: lighting shifts what the camera
 * sees, so a coprocessor stub keyed on these words is only a guide. */
static void test_warehouse_materials(void) {
    static const struct { const char *what; double rgb[3]; const char *want; } T[] = {
        { "gear",             { 0.55, 0.57, 0.60 }, "grey"   },
        { "bracket",          { 0.75, 0.77, 0.80 }, "grey"   },
        { "sensor-box",       { 0.15, 0.55, 0.35 }, "green"  },
        { "oil-bottle",       { 0.90, 0.80, 0.30 }, "yellow" },
        { "vial",             { 0.30, 0.55, 0.95 }, "blue"   },
        { "solvent",          { 0.90, 0.60, 0.10 }, "orange" },
        { "solvent label",    { 0.95, 0.95, 0.95 }, "white"  },
        { "motor body",       { 0.10, 0.10, 0.10 }, "black"  },
        { "motor cylinder",   { 0.25, 0.25, 0.28 }, "grey"   },
        { "ball-bearing",     { 0.30, 0.31, 0.33 }, "grey"   },
        { "apple",            { 0.80, 0.10, 0.10 }, "red"    },
        { "surface place",    { 0.62, 0.62, 0.60 }, "grey"   },
        { "container place",  { 0.20, 0.35, 0.75 }, "blue"   },
        { "bench",            { 0.80, 0.78, 0.72 }, "grey"   },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        const uint8_t rgb[3] = { (uint8_t)(T[i].rgb[0] * 255.0 + 0.5),
                                 (uint8_t)(T[i].rgb[1] * 255.0 + 0.5),
                                 (uint8_t)(T[i].rgb[2] * 255.0 + 0.5) };
        if (strcmp(color_name_rgb(rgb), T[i].want) != 0) {
            fprintf(stderr, "warehouse material %s: got %s, want %s\n", T[i].what,
                    color_name_rgb(rgb), T[i].want);
        }
        CHECK_STR_EQ(color_name_rgb(rgb), T[i].want);
    }
}

/* All 2^24 inputs: the result is always one of the 11 words, and every word occurs. One CHECK
 * on the count of bad results keeps the output small. */
static void test_exhaustive(void) {
    uint8_t rgb[3];
    const char *last = NULL;
    long bad = 0;
    long seen[11] = { 0 };
    int last_idx = -1;
    for (int r = 0; r < 256; r++) {
        for (int g = 0; g < 256; g++) {
            for (int b = 0; b < 256; b++) {
                rgb[0] = (uint8_t)r; rgb[1] = (uint8_t)g; rgb[2] = (uint8_t)b;
                const char *s = color_name_rgb(rgb);
                if (s != last) {                    /* a new pointer: look the word up */
                    last = s;
                    last_idx = s ? word_index(s) : -1;
                }
                if (last_idx < 0) {
                    bad++;
                } else {
                    seen[last_idx]++;
                }
            }
        }
    }
    CHECK_EQ_INT(bad, 0);
    int missing = 0;
    for (int i = 0; i < 11; i++) {
        if (seen[i] == 0) {
            fprintf(stderr, "word never produced: %s\n", WORDS[i]);
            missing++;
        }
    }
    CHECK_EQ_INT(missing, 0);
}

int main(void) {
    test_swatches();
    test_grey_axis();
    test_warehouse_materials();
    test_exhaustive();
    return UT_DONE();
}
