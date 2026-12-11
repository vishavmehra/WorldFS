// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/eyes/color.c
/* Chain test 4: the static scene of test_chain_static.c under sensor noise and dropout. Over 30
 * frames every object keeps its id, name, class and place, is found in every frame after it is
 * confirmed, stays RESTING with t_moved_ns unchanged, and stays within the config.h gates:
 * position WFS_VERIFY_TOL_M, variance WFS_POSVAR_MAX_M2. Shape and size are NOT judged here; they
 * are judged, at the same levels and gates, by test_chain_noise_shape.c, which fails today.
 *
 * The levels, chosen before the first run. Depth noise is uniform with a standard deviation of
 * 1 mm: the largest sigma any existing geometry test uses (test_geom_plane.c, the table with
 * noise); test_geom_scenes.c renders without noise. Dropout is 2% of the pixels reading 0 (no
 * depth), independently per pixel: no existing test has dropout, so this level is this test's
 * own (sparse holes, as a structured-light sensor leaves on matt surfaces). */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_warehouse.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: 30 frames; 1 mm uniform depth noise and 2% dropout (levels explained above). */
#include "chain_common.h"

#define FRAMES 30
#define SIGMA_M 0.001
#define DROPOUT 0.02
#define SHAPE_BITS ((unsigned)(CH_B_SHAPE | CH_B_SIZE))

static ch_t C;
static ch_run_t RUN;

int main(void) {
    ch_init(&C, CH_FLAT);
    for (int f = 0; f < FRAMES; f++) {
        ch_step(&C, SIGMA_M, DROPOUT);
        ch_note(&C, &RUN);
    }
    for (int i = 0; i < C.nobj; i++) {
        const ch_rec_t *r = &RUN.r[i];
        if (r->first == 0 || (r->bad & ~SHAPE_BITS) != 0) {
            fprintf(stderr, "chain: %s: first %d, violation bits 0x%x\n", C.obj[i].name, r->first,
                    r->bad);
        }
        CHECK(r->first > 0);
        CHECK_EQ_INT((int)(r->bad & ~SHAPE_BITS), 0);
        CHECK_EQ_INT(r->n, FRAMES - r->first + 1);             /* no frame without it */
        CHECK(ch_path_ok(&C, C.obj[i].place, r->name, r->id));
        for (int j = 0; j < i; j++) {
            CHECK(RUN.r[j].id != r->id);
            CHECK(strcmp(RUN.r[j].name, r->name) != 0);
        }
    }
    ch_print_errors(&C, &RUN, "noise 1 mm, dropout 2%, 30 frames (shape and size not judged)");
    return UT_DONE();
}
