// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/eyes/color.c
/* Chain test 5: names. Three gears on the bench are named gear, gear.2 and gear.3 (FS-7: the first
 * is plain, a clash takes ".2", ".3" with a dot) in the order of their ids, they keep those names
 * in every frame, and one of them leaving the scene does not rename or renumber the others.
 *
 * The middle one (gear.2) is taken away. While the tracker still expects it (OCCLUDED, up to
 * WFS_TRACK_LOST_S, view not blocked) and after it is LOST, gear and gear.3 stay as they are;
 * the name gear.2 is gone from the tree; nothing is shifted down to fill the gap. Not pinned: what
 * a gear that comes back is called (the name table is scene-process glue that does not exist yet;
 * chain_common.h keeps the names of lost objects taken). */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_warehouse.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: 30 frames; the middle gear (gear.2) is the one taken away; what a returning gear
 * is called is not pinned. */
#include <errno.h>

#include "chain_common.h"

#define LOST_FRAMES ((int)(WFS_TRACK_LOST_S * WFS_CAM_FPS))   /* 75 */

static ch_t C;
static const int GEARS[3] = { 0, 1, 10 };     /* truth indices: gear, gear.2, gear.3 of the warehouse */

static void expect_names(const char *a, const char *b, const char *c, int n) {
    const char *want[3] = { a, b, c };
    uint32_t last = 0;
    CHECK_EQ_INT((int)C.scene.n_objects, n);
    for (int k = 0; k < n && k < (int)C.scene.n_objects; k++) {
        const wfs_object_t *o = &C.scene.objects[k];
        CHECK(o->id > last);                               /* the scene lists objects by id */
        CHECK_STR_EQ(o->name, want[k]);
        CHECK(sanitize_name_ok(o->name, WFS_NAME_LEN - 1));
        last = o->id;
    }
}

int main(void) {
    ch_init(&C, CH_FLAT);
    for (int i = 0; i < C.nobj; i++) {
        C.obj[i].present = i == GEARS[0] || i == GEARS[1] || i == GEARS[2];
    }
    uint32_t id[3] = { 0, 0, 0 };
    for (int f = 1; f <= 30; f++) {
        ch_step(&C, 0.0, 0.0);
        if (f < WFS_TRACK_CONFIRM_HITS) {
            CHECK_EQ_INT((int)C.scene.n_objects, 0);
        } else {
            expect_names("gear", "gear.2", "gear.3", 3);   /* the same three names every frame */
            for (int k = 0; k < 3; k++) {
                id[k] = id[k] == 0 ? C.scene.objects[k].id : id[k];
                CHECK_EQ_INT((int)C.scene.objects[k].id, (int)id[k]);
            }
        }
    }
    for (int k = 0; k < 3; k++) {
        CHECK(ch_path_ok(&C, CH_BENCH, k == 0 ? "gear" : (k == 1 ? "gear.2" : "gear.3"), id[k]));
    }

    int leaver = -1;                         /* the truth gear whose scene object is gear.2 */
    for (int k = 0; k < 3; k++) {
        double d;
        leaver = ch_scene_nearest(&C, GEARS[k], &d)->id == id[1] ? GEARS[k] : leaver;
    }
    CHECK(leaver >= 0);
    CHECK(!ch_blocked(&C, C.obj[leaver].prim.c));
    C.obj[leaver].present = 0;
    for (int f = 1; f <= LOST_FRAMES + 5; f++) {
        ch_step(&C, 0.0, 0.0);
        if (f == 1 || f == LOST_FRAMES - 5) {                 /* still expected to be there */
            expect_names("gear", "gear.2", "gear.3", 3);
            CHECK(C.scene.objects[1].state == ST_OCCLUDED);
        }
    }
    expect_names("gear", "gear.3", "", 2);                    /* gear.2 is gone, the rest stand */
    CHECK_EQ_INT((int)C.scene.objects[0].id, (int)id[0]);
    CHECK_EQ_INT((int)C.scene.objects[1].id, (int)id[2]);
    wfs_resolved_t r;
    CHECK(resolve_path(&C.scene, "/world/bench/gear.2", NULL, &r) == ENOENT);
    CHECK(ch_path_ok(&C, CH_BENCH, "gear", id[0]));
    CHECK(ch_path_ok(&C, CH_BENCH, "gear.3", id[2]));
    return UT_DONE();
}
