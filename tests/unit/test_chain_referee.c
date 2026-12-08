// SOURCES: qnx/eyes/backproject.c qnx/eyes/armmask.c qnx/eyes/plane.c qnx/eyes/cluster.c qnx/eyes/fit.c qnx/eyes/sanitize.c qnx/scene/tracker.c qnx/scene/scene_model.c qnx/scene/relations.c qnx/scene/mass.c qnx/scene/names.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/plan/kin.c qnx/plan/ik.c qnx/common/matn.c qnx/common/math3d.c tests/synth/synth.c qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c qnx/referee/rules.c qnx/referee/why.c qnx/referee/payload.c
/* Chain test 6: the referee judges what the chain perceived (chain_referee.h builds the scene from
 * the objects the chain produced, not the truth objects). Is the perception good enough?
 *   - the demo's gear and the motor stand where the demo has them (shelf/upper, shelf/lower) and
 *     the five gears of tote 1042 are in that tote: the parents come from the perceived poses;
 *   - gear -> orders/1042 is approved and lands inside the tote; with it in, the demo's gear.2 is
 *     refused ENOSPC at the capacity check (tests/scenes/demo.yaml: one more gear fits, a second
 *     does not);
 *   - the motor, to the top shelf and to tote 1043, is refused EFBIG at the payload check with
 *     the sentence of docs/content.md 4.3. The numbers in that sentence follow the class table
 *     and the perceived size, so only its shape and the arm's limit (3.0 kg) are pinned here;
 *     the numbers content.md prints are in test_chain_referee_demo.c.
 * Not tested: that nothing else is in the scene (test_chain_ghosts.c: 6 extra objects today).
 *
 * Test-side choices (not from a spec): the flat world lifted back to the demo layout (see
 * chain_referee.h), the bracket and motor as their bounding boxes, the stub labeller, the arm
 * parked at CH_PARK, vishav (group stock) in mode act, 10 frames, and the tolerance of the sentence
 * check: the treated mass is 1.5 times the estimate, within 0.15 kg of rounding. content.md calls
 * the top shelf "shelf/top"; the demo layout names its two levels lower and upper. */
#include "chain_referee.h"

#define FRAMES 10
#define GEAR   0               /* indices into CH_SPEC: the demo's gear, gear.2, and tote gears */
#define GEAR2  1
#define TOTE_FIRST 10
#define TOTE_LAST  14

int main(void) {
    cr_setup(FRAMES);
    CHECK(cr_parent_is(perceived(GEAR), "shelf/upper"));
    CHECK(cr_parent_is(perceived(GEAR2), "shelf/upper"));
    CHECK(cr_parent_is(perceived(CR_MOTOR), "shelf/lower"));
    for (int i = TOTE_FIRST; i <= TOTE_LAST; i++) {
        CHECK(cr_parent_is(perceived(i), "orders/1042"));
    }

    int tote = CH_T1042;
    CHECK_EQ_INT(cr_judge(perceived(GEAR), tote), 0);          /* the demo move */
    const wfs_place_t *pl = &D.places[tote - 1];
    CHECK(fabs(V.placement.p[0] - pl->pose.p[0]) < 0.5 * pl->extent[0]);
    CHECK(fabs(V.placement.p[1] - pl->pose.p[1]) < 0.5 * pl->extent[1]);
    wfs_object_t *g = cr_obj(perceived(GEAR));                 /* it goes where the referee said */
    g->parent_id = (uint32_t)tote;
    memcpy(g->pose.p, V.placement.p, sizeof g->pose.p);
    CHECK_EQ_INT(cr_judge(perceived(GEAR2), tote), ENOSPC);    /* and the tote is then full */
    CHECK_STR_EQ(V.check, "capacity");

    int dsts[] = { CH_UPPER, CH_T1043 };
    for (int k = 0; k < 2; k++) {
        double about = 0.0, treated = 0.0, limit = 0.0;
        CHECK_EQ_INT(cr_judge(perceived(CR_MOTOR), dsts[k]), EFBIG);
        CHECK_STR_EQ(V.check, "payload");
        CHECK_EQ_INT(sscanf(V.why, "%*s is about %lf kg (estimated, treated as %lf kg). "
                                   "The arm's limit is %lf kg.", &about, &treated, &limit), 3);
        CHECK_NEAR(limit, 3.0, 1e-9);
        CHECK_NEAR(treated, 1.5 * about, 0.15);
        CHECK(about > 0.0 && treated > limit);
    }
    return UT_DONE();
}
