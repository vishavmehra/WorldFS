// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/eyes/color.c
/* Chain test 1: a static scene, 30 frames, noise free. The 15 objects of the warehouse scene stand on
 * the open bench (the flat world; chain_common.h says why). For each of them, in every frame from
 * the one that confirms it:
 *   - the scene holds exactly one object near it, with a stable id and a stable name;
 *   - class and shape are the truth's, the parent is the place it stands on;
 *   - position within WFS_VERIFY_TOL_M, size within WFS_CLEARANCE_M, variance under
 *     WFS_POSVAR_MAX_M2, state RESTING, t_moved_ns unchanged (WFS_MOVE_THRESH_M, FS-31);
 *   - /world/<place>/<name> resolves to that id.
 * Also: the parked arm hides none of them (blocked() is false at each centre and 5 cm round it).
 * Not tested here: that nothing else is in the scene (test_chain_ghosts.c). */
/* Test-side choices (not from a spec): the flat world (shelf and totes left out:
 * test_chain_warehouse.c shows why), the bracket and motor as their bounding boxes (the renderer
 * draws primitives, not meshes), the stub labeller (the truth object within WFS_VERIFY_TOL_M of a
 * blob names it; no model runs), the arm parked at CH_PARK (not the plant's HOME_Q:
 * chain_common.h says why), the position gate WFS_VERIFY_TOL_M and the size gate
 * WFS_CLEARANCE_M (the margin the referee keeps).
 * This test: 30 frames; confirmation expected at the 5th frame, WFS_TRACK_CONFIRM_HITS. */
#include "chain_common.h"

#define FRAMES 30

static ch_t C;
static ch_run_t RUN;

int main(void) {
    ch_init(&C, CH_FLAT);
    for (int i = 0; i < C.nobj; i++) {         /* the parked arm hides no object: not its centre, */
        for (int k = 0; k < 9; k++) {          /* nor a point 5 cm round it (the mask's own test) */
            const double a = 0.785398163 * k, r = k > 0 ? 0.05 : 0.0;
            const double p[3] = { C.obj[i].prim.c[0] + r * cos(a), C.obj[i].prim.c[1] + r * sin(a),
                                  C.obj[i].prim.c[2] + 0.02 };
            CHECK(!ch_blocked(&C, p));
        }
    }
    for (int f = 0; f < FRAMES; f++) {
        ch_step(&C, 0.0, 0.0);
        ch_note(&C, &RUN);
        if (f + 1 < WFS_TRACK_CONFIRM_HITS) {      /* a tentative track is not in the scene */
            CHECK_EQ_INT((int)C.scene.n_objects, 0);
        }
    }
    CHECK(C.scene.n_objects >= (uint32_t)C.nobj);
    for (int i = 0; i < C.nobj; i++) {
        const ch_rec_t *r = &RUN.r[i];
        ch_check_rec(&C, &RUN, i);
        CHECK_EQ_INT(r->first, WFS_TRACK_CONFIRM_HITS);           /* seen from the 5th hit on */
        CHECK_EQ_INT(r->n, FRAMES - WFS_TRACK_CONFIRM_HITS + 1);  /* and in every frame after */
        CHECK(ch_path_ok(&C, C.obj[i].place, r->name, r->id));
        for (int j = 0; j < i; j++) {              /* nobody else has this id or name */
            CHECK(RUN.r[j].id != r->id);
            CHECK(strcmp(RUN.r[j].name, r->name) != 0);
        }
    }
    ch_print_errors(&C, &RUN, "static, flat world, 30 frames");
    return UT_DONE();
}
