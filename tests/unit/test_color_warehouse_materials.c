// SOURCES: qnx/eyes/color.c
/* tests/unit/test_color_warehouse_materials.c -- which colour word color_name_rgb gives each warehouse
 * material of host/plant/scene.py, and so which stub key data/cache/labels.json must carry.
 *
 * The WAREHOUSE_KEY_* lines are the "<shape> <color>" keys of the label stubs. tests/py/test_coproc_
 * replay.py reads them, checks that each is a key of labels.json that answers with the class
 * name, and checks that every rgba below still appears in scene.py. So a change to a material,
 * to a colour threshold or to a stub key fails one of the two tests.
 *
 * These are nominal rgba values, not rendered pixels: light and shading move a colour, and only
 * an integration run shows the word the camera side gives the rendered object. The keys stay
 * PLACEHOLDERS until then. Words below were computed by running color_name_rgb, then checked
 * by eye against the 11-word table (D-72). */
#include <math.h>
#include <stdint.h>

#include "../../qnx/eyes/color.h"
#include "ut.h"

#define WAREHOUSE_KEY_GEAR      "cylinder grey"
#define WAREHOUSE_KEY_BRACKET   "box grey"
#define WAREHOUSE_KEY_SENSOR    "box green"
#define WAREHOUSE_KEY_OIL       "cylinder yellow"
#define WAREHOUSE_KEY_VIAL      "cylinder blue"
#define WAREHOUSE_KEY_SOLVENT   "cylinder orange"
#define WAREHOUSE_KEY_MOTOR     "box black"
#define WAREHOUSE_KEY_BEARING   "sphere grey"
#define WAREHOUSE_KEY_APPLE     "sphere red"
#define WAREHOUSE_KEY_TOTE      "box blue"

typedef struct {
    const char *what;
    double rgba[3];                 /* as written in scene.py: 0..1 per channel */
    const char *word;
} mat_t;

static const mat_t M[] = {
    {"gear",                    {0.55, 0.57, 0.60}, "grey"},
    {"bracket",                 {0.75, 0.77, 0.80}, "grey"},     /* light grey, not white */
    {"sensor-box",              {0.15, 0.55, 0.35}, "green"},
    {"oil-bottle",              {0.90, 0.80, 0.30}, "yellow"},
    {"vial",                    {0.30, 0.55, 0.95}, "blue"},
    {"solvent body",            {0.90, 0.60, 0.10}, "orange"},
    {"solvent band (small)",    {0.95, 0.95, 0.95}, "white"},    /* not the body: a thin ring */
    {"motor body",              {0.10, 0.10, 0.10}, "black"},
    {"motor drum",              {0.25, 0.25, 0.28}, "grey"},
    {"ball-bearing",            {0.30, 0.31, 0.33}, "grey"},     /* dark grey, not black */
    {"apple",                   {0.80, 0.10, 0.10}, "red"},
    {"tote (container place)",  {0.20, 0.35, 0.75}, "blue"},
    {"surface place",           {0.62, 0.62, 0.60}, "grey"},
    {"bench",                   {0.80, 0.78, 0.72}, "grey"},
    /* tests/scenes/warehouse.yaml, places with their own rgba. If a place were ever sent for labelling,
     * the bin would answer with the bracket's key and the inbox would find no key at all. */
    {"inbox (container place)", {0.90, 0.50, 0.20}, "orange"},
    {"bin (container place)",   {0.22, 0.22, 0.25}, "grey"},
};
#define N_M ((int)(sizeof M / sizeof M[0]))

static void to_rgb(const double v[3], uint8_t rgb[3]) {
    for (int i = 0; i < 3; i++) {
        rgb[i] = (uint8_t)lround(v[i] * 255.0);
    }
}

static void test_each_material_has_its_word(void) {
    for (int i = 0; i < N_M; i++) {
        uint8_t rgb[3];
        to_rgb(M[i].rgba, rgb);
        CHECK_STR_EQ(color_name_rgb(rgb), M[i].word);
    }
}

/* The motor is one tracked object painted two ways. From above the body covers about 60% of its
 * pixels and the drum about 40%; the mean must stay black or the motor's key becomes "box grey",
 * which is the bracket's. It flips to grey once the drum is more than about 44% of the pixels,
 * so this is a thin margin that an integration run has to confirm. */
static void test_motor_mean_is_black_at_the_expected_mix(void) {
    const double body[3] = {0.10, 0.10, 0.10}, drum[3] = {0.25, 0.25, 0.28};
    const double drum_share = 0.40;
    uint8_t rgb[3];
    double mix[3];
    for (int i = 0; i < 3; i++) {
        mix[i] = (1.0 - drum_share) * body[i] + drum_share * drum[i];
    }
    to_rgb(mix, rgb);
    CHECK_STR_EQ(color_name_rgb(rgb), "black");
}

int main(void) {
    test_each_material_has_its_word();
    test_motor_mean_is_black_at_the_expected_mix();
    return UT_DONE();
}
