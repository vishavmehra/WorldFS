// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c
/* Chain test 4b: shape and size under noise. The same scene, levels and gates as
 * test_chain_noise.c (1 mm depth noise, 2% dropout; shape equal to the truth's, size within
 * WFS_CLEARANCE_M), judged only on CH_B_SHAPE and CH_B_SIZE.
 *
 * Expected to fail. The scene is stable (test_chain_noise.c passes) but wrong: with 1 mm noise
 * the larger cylinders (gear, oil-bottle, solvent) come out of fit_cluster_shape as boxes whose
 * width and depth are the cylinder's diameter (59 mm where the truth, in the shm.h convention
 * r, r, h, says 30 mm). Without noise (test_chain_static.c) and with 2% dropout alone all 15 are
 * right. The 1.25 cm vial stays a cylinder. */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_demo.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: 10 frames; the same noise levels and gates as test_chain_noise.c. */
#include "chain_common.h"

#define FRAMES 10

static ch_t C;
static ch_run_t RUN;

int main(void) {
    ch_init(&C, CH_FLAT);
    for (int f = 0; f < FRAMES; f++) {
        ch_step(&C, 0.001, 0.02);
        ch_note(&C, &RUN);
    }
    for (int i = 0; i < C.nobj; i++) {
        const ch_rec_t *r = &RUN.r[i];
        if ((r->bad & (CH_B_SHAPE | CH_B_SIZE)) != 0) {
            double d;
            const wfs_object_t *o = ch_scene_nearest(&C, i, &d);
            fprintf(stderr, "chain: %s: truth shape %u size %.3f %.3f %.3f, scene shape %u size "
                    "%.3f %.3f %.3f\n", C.obj[i].name, C.obj[i].prim.shape, C.obj[i].prim.size[0],
                    C.obj[i].prim.size[1], C.obj[i].prim.size[2], o->shape, o->size[0],
                    o->size[1], o->size[2]);
        }
        CHECK(r->first > 0);
        CHECK_EQ_INT((int)(r->bad & (CH_B_SHAPE | CH_B_SIZE)), 0);
    }
    return UT_DONE();
}
