// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c
/* Chain test 1b: the scene holds the objects that are there and nothing else.
 *
 * The demo needs a stable scene: an extra file under /world/bench is an object that is not there,
 * and `mv` of it would send the arm to grasp air. So after the chain has settled
 *   - one truth object alone on the bench gives exactly one scene object;
 *   - the 15 demo objects give exactly 15, and every scene object is owned by its nearest truth
 *     object (no gate to choose), each truth object owning exactly one, within WFS_VERIFY_TOL_M.
 * The expected counts are the truth's, not a measured number. A scene object farther than that
 * from every truth object is printed so the failure can be read without a debugger. */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_demo.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: 8 frames (the confirmation hits plus 3 of margin); ownership by the nearest
 * truth object, no distance gate; the single-object cases are sensor-box, solvent,
 * bracket and motor. */
#include "chain_common.h"

#define FRAMES 8        /* WFS_TRACK_CONFIRM_HITS plus three frames of margin */

static ch_t C;

/* Truth objects index 2 (bracket) and 7 (motor) are boxes 5 cm and 8 cm tall; index 3 (sensor-box)
 * is a box 4 cm tall and 6 (solvent) a tall cylinder: the two controls. */
static void alone(int idx) {
    ch_init(&C, CH_FLAT);
    for (int i = 0; i < C.nobj; i++) {
        C.obj[i].present = i == idx;
    }
    for (int f = 0; f < FRAMES; f++) {
        ch_step(&C, 0.0, 0.0);
    }
    if (C.scene.n_objects != 1) {
        fprintf(stderr, "chain: %s alone: %d clusters, %u scene objects\n", C.obj[idx].name,
                C.nclusters, C.scene.n_objects);
    }
    CHECK_EQ_INT((int)C.scene.n_objects, 1);
}

int main(void) {
    alone(3);
    alone(6);
    alone(2);
    alone(7);

    ch_init(&C, CH_FLAT);
    for (int f = 0; f < 30; f++) {
        ch_step(&C, 0.0, 0.0);
    }
    CHECK_EQ_INT((int)C.scene.n_objects, C.nobj);
    int owned[CH_MAX_OBJ] = { 0 };           /* scene objects whose nearest truth object is i */
    for (uint32_t k = 0; k < C.scene.n_objects; k++) {
        const wfs_object_t *o = &C.scene.objects[k];
        int best = 0;
        for (int i = 1; i < C.nobj; i++) {
            best += math3d_dist_v3(o->pose.p, C.obj[i].prim.c) <
                    math3d_dist_v3(o->pose.p, C.obj[best].prim.c) ? i - best : 0;
        }
        owned[best]++;
        CHECK(math3d_dist_v3(o->pose.p, C.obj[best].prim.c) <= WFS_VERIFY_TOL_M);
        if (math3d_dist_v3(o->pose.p, C.obj[best].prim.c) > WFS_VERIFY_TOL_M) {
            fprintf(stderr, "chain: stray %s (id %u) at %.3f %.3f %.3f, size %.3f %.3f %.3f\n",
                    o->name, o->id, o->pose.p[0], o->pose.p[1], o->pose.p[2], o->size[0],
                    o->size[1], o->size[2]);
        }
    }
    for (int i = 0; i < C.nobj; i++) {
        if (owned[i] != 1) {
            fprintf(stderr, "chain: %s has %d scene objects\n", C.obj[i].name, owned[i]);
        }
        CHECK_EQ_INT(owned[i], 1);
    }
    return UT_DONE();
}
