// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/payload.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c
// SOURCES: qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/color.c
// SOURCES: qnx/tree/queue_logic.c qnx/ctrl/exec.c qnx/ctrl/law.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
/* tests/contracts/c_refuse_no_motion.c -- PROTECTED contract test (I-2, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * A refused request causes zero joint motion (FS-50). The testing.md recipe runs the 80
 * should-refuse moves of tests/moves.yaml and compares joint positions before and after: the
 * largest change must stay under 0.01 degrees on every joint.
 *
 * Host half. Every should-refuse entry the tree and the referee judge is run exactly as
 * test_moveset_referee.c runs it: the real resolver, the real permission check, the real
 * referee (that file is included below, so the scenes, the users and the entries are the very
 * same ones; its own main is renamed away). Each refusal is then carried to where motion would
 * start:
 *   - the real move queue: the refused job is finished REFUSED from PARKED, replies once with the
 *     entry's errno, and nothing is left for the arm to pick up (queue_next is 0);
 *   - the real trajectory sequencer wfs-ctrl runs (qnx/ctrl/exec.c): no trajectory was begun,
 *     so for three seconds of 1 kHz ticks it commands the hold sample, and the largest change
 *     of any commanded joint is 0, far under the 0.01 degrees of the contract.
 * A control makes the measurement honest: the same sequencer, given a trajectory for one of the
 * moves the referee APPROVED, moves a joint by well over 0.01 degrees, so the meter can see
 * motion. The wiring "a refusal never begins a trajectory" is the tree glue's, which is on the
 * draft branch; here the test does that wiring in four lines and says so.
 *
 * Not judged here: the 10 should-refuse entries of the groups reach and path. The referee
 * approves them and wfs-plan refuses (ERANGE, EHOSTUNREACH); wfs-plan's main.c is not on this
 * branch, so they run in the target half, tests/contracts/target/c_refuse_no_motion.sh, together
 * with the real joint positions from the plant. */
#define main moveset_main_unused_here
#include "../unit/test_moveset_referee.c"
#undef main

#include "../../qnx/ctrl/exec.h"
#include "../../qnx/tree/queue_logic.h"

#define RAD2DEG        (180.0 / 3.14159265358979323846)
#define LIMIT_DEG      0.01                  /* testing.md section 3: under 0.01 degrees */
#define HOLD_TICKS     3000                  /* three seconds at 1 kHz */

static wfs_traj_slot_t g_slot;
static const double HOME[WFS_ARM_NJOINTS] = { 0, -0.785398, 0, -2.356194, 0, 1.570796, 0.785398 };

static wfs_arm_state_t arm_at(const double q[WFS_ARM_NJOINTS]) {
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    memcpy(s.q, q, WFS_ARM_NJOINTS * sizeof q[0]);
    return s;
}

/* Runs the sequencer for HOLD_TICKS and returns the largest change, in degrees, of any commanded
 * joint from where the arm stood at the start. begin_move: a trajectory is started first. */
static double max_commanded_change_deg(int begin_move, uint32_t object_id) {
    exec_t e;
    exec_event_t ev;
    wfs_arm_state_t s = arm_at(HOME);
    double worst = 0.0;

    exec_init(&e);
    exec_step(&e, &s, &ev);                              /* capture the hold at the start pose */
    if (begin_move) {
        memset(&g_slot, 0, sizeof g_slot);
        g_slot.n_samples = 400;
        for (uint32_t k = 0; k < g_slot.n_samples; k++) {
            for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
                g_slot.s[k].q[j] = HOME[j] + (j == 0 ? 0.0005 * k : 0.0);   /* joint 0: 0.2 rad */
            }
            g_slot.s[k].grip_m = 0.04;
        }
        CHECK_EQ_INT(exec_begin(&e, &g_slot, object_id), 0);
    }
    for (int t = 0; t < HOLD_TICKS; t++) {
        const wfs_traj_sample_t *cmd;
        s = arm_at(HOME);                                /* the plant did not move on its own */
        cmd = exec_step(&e, &s, &ev);
        for (int j = 0; j < WFS_ARM_NJOINTS; j++) {
            double d = fabs(cmd->q[j] - HOME[j]) * RAD2DEG;
            worst = d > worst ? d : worst;
        }
    }
    return worst;
}

/* A refusal, carried through the real queue: replied once, nothing left for the arm. */
static void refuse_through_queue(const mv_entry_t *e, const mv_result_t *r) {
    static wfs_queue_t q;
    queue_reply_t rep;
    uint32_t id = 0;

    queue_init(&q);
    CHECK_EQ_INT(queue_submit(&q, 4242, 0, 101, &id), 0);
    CHECK_EQ_INT(queue_finish(&q, id, JOB_REFUSED, r->err, &rep), QUEUE_REPLY);
    CHECK_EQ_INT(rep.errnum, r->err);
    CHECK_EQ_INT(queue_next(&q), 0);                     /* nothing for the arm to start */
    CHECK_EQ_INT(queue_live(&q), 0);
    CHECK_EQ_INT(queue_finish(&q, id, JOB_REFUSED, r->err, &rep), QUEUE_E_NOJOB);   /* once */
    (void)e;
}

int main(void) {
    int refusals = 0, judged = 0, planners = 0, approved = 0, controls = 0;
    double worst_refused_deg = 0.0, worst_control_deg = 1e9;

    /* testing.md section 7: 200 moves, 80 refusals (10 of them reach and path, wfs-plan's).
     * D-117 (height unknown, M-201..M-205) and D-119/D-122 (fragile mass, M-206..M-209) add 9:
     * 4 approvals and 5 refusals the referee judges. Exact counts, so a lost case still fails. */
    CHECK_EQ_INT(N_ENTRIES, 200 + 9);
    for (int i = 0; i < N_ENTRIES; i++) {
        const mv_entry_t *e = &MV_ENTRIES[i];
        const mv_scene_t *sc = NULL;
        mv_result_t r;
        int should_succeed = strcmp(e->expect, "ok") == 0;

        for (size_t k = 0; k < sizeof MV_SCENES / sizeof MV_SCENES[0]; k++) {
            if (strcmp(MV_SCENES[k].name, e->scene) == 0) {
                sc = &MV_SCENES[k];
            }
        }
        CHECK(sc != NULL);
        if (sc == NULL) {
            continue;
        }
        if (!should_succeed) {
            refusals++;
            if (e->deferred) {                           /* reach, path: wfs-plan refuses */
                planners++;
                continue;
            }
        }
        build_scene(sc);
        apply_setup(e);
        run_entry(e, &r);
        if (should_succeed) {
            if (r.asked_referee && r.err == 0) {
                approved++;
                if (controls < 5) {                      /* the meter must see a real move */
                    double d = max_commanded_change_deg(1, 101);
                    worst_control_deg = d < worst_control_deg ? d : worst_control_deg;
                    CHECK(d > 100.0 * LIMIT_DEG);
                    controls++;
                }
            }
            continue;
        }
        judged++;
        CHECK(r.err != 0);                               /* refused before any motion */
        if (r.err == 0) {
            fprintf(stderr, "%s: should be refused, was approved: %s\n", e->id, e->cmd);
            continue;
        }
        refuse_through_queue(e, &r);
        double d = max_commanded_change_deg(0, 0);       /* no trajectory is ever begun */
        worst_refused_deg = d > worst_refused_deg ? d : worst_refused_deg;
        CHECK(d < LIMIT_DEG);
    }
    CHECK_EQ_INT(refusals, 80 + 5);                      /* testing.md section 7, + D-117/D-119 */
    CHECK_EQ_INT(planners, 10);                          /* reach 5 + path 5 */
    CHECK_EQ_INT(judged, 70 + 5);
    CHECK(approved >= 100);
    CHECK_EQ_INT(controls, 5);
    CHECK(worst_refused_deg < LIMIT_DEG);
    printf("c_refuse_no_motion: %d of %d should-refuse moves judged and refused on the host, "
           "largest commanded joint change %.6f deg (limit %.2f); control moves moved at least "
           "%.1f deg; %d reach and path refusals belong to wfs-plan; target half (QNX and "
           "plant): NOT RUN (needs QNX)\n",
           judged, refusals, worst_refused_deg, LIMIT_DEG, worst_control_deg, planners);
    return UT_DONE();
}
