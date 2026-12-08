// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c
/* Chain test 1c: the demo scene as the demo has it, with its shelf, totes, inbox and bin.
 * The same per-object checks as test_chain_static.c, but the objects stand where the demo puts
 * them: on the two shelf levels (place "on"), and in tote 1042 (place "in"). Each must come out
 * with its id, name, class, shape, place, position (WFS_VERIFY_TOL_M) and size (WFS_CLEARANCE_M)
 * and resolve at /world/<place>/<name>, and the scene must hold 15 objects and no more.
 *
 * This is the scene `mv /world/shelf/upper/gear /world/orders/1042/` needs. Expected to fail: of
 * the 15 only the two on the bare bench come out right. plane_find_supports accepts a support
 * only about 35 cm wide (WFS_OBJ_MAX_M plus two cells of WFS_PLANE_CELL_M, filled to
 * WFS_PLANE_FILL), so the 12 cm shelf tops and 20 x 30 cm tote floors are not supports, the
 * objects on them are not clustered as objects, and their walls and sides become clusters. */
#include "chain_common.h"

#define FRAMES 10

static ch_t C;
static ch_run_t RUN;

int main(void) {
    ch_init(&C, CH_DEMO);
    for (int f = 0; f < FRAMES; f++) {
        ch_step(&C, 0.0, 0.0);
        ch_note(&C, &RUN);
    }
    CHECK_EQ_INT((int)C.scene.n_objects, C.nobj);
    for (int i = 0; i < C.nobj; i++) {
        const ch_rec_t *r = &RUN.r[i];
        ch_check_rec(&C, &RUN, i);
        CHECK(r->first > 0 && ch_path_ok(&C, C.obj[i].place, r->name, r->id));
    }
    ch_print_errors(&C, &RUN, "demo world, 10 frames");
    return UT_DONE();
}
