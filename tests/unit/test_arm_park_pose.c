// SOURCES: qnx/plan/kin.c qnx/plan/collide.c qnx/common/math3d.c
/* tests/unit/test_arm_park_pose.c -- WFS_ARM_PARK_Q is a pose the arm can stand in and it is the
 * pose it was made for: every joint clear of its limit by the safety monitor's margin, the
 * fingertip at (0, -0.30, 0.30) in the bench frame, pointing down. The tool point is the pad
 * centre, WFS_ARM_FINGERTIP_BELOW_TOOL_M above the fingertip (arm_model.gen.h), so the tool z is
 * 0.30 plus that. The values are rounded to 1 mrad, so the tool is allowed a millimetre. The arm
 * also clears itself by the planner's margin plus 5 mm, so a move can be planned back to PARK: the
 * pose it replaced was 1.6 mm inside the 15 mm margin and collide_check_self refused it. */
#include "../../qnx/plan/arm_model.gen.h"
#include "../../qnx/plan/collide.h"
#include "../../qnx/plan/kin.h"
#include "ut.h"

/* Slack over WFS_COLLISION_MARGIN_M that the park pose must have, m. A test number, not a tunable;
 * tests/py/test_park_clearance.py asks the same of the plant's own checker (PARK_SLACK_M). */
#define PARK_SLACK_M 0.005

int main(void) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        CHECK(WFS_ARM_PARK_Q[i] >= WFS_ARM_Q_MIN[i] + WFS_SAFE_JOINT_MARGIN_RAD);
        CHECK(WFS_ARM_PARK_Q[i] <= WFS_ARM_Q_MAX[i] - WFS_SAFE_JOINT_MARGIN_RAD);
    }

    wfs_pose_t tool;
    kin_compute_tool(WFS_ARM_PARK_Q, &tool);
    CHECK_NEAR(tool.p[0], 0.00, 0.001);
    CHECK_NEAR(tool.p[1], -0.30, 0.001);
    /* PARK_A was found with the tool point at the fingertip, 0.30 m up; the pad-centre tool point
     * sits WFS_ARM_FINGERTIP_BELOW_TOOL_M higher. */
    CHECK_NEAR(tool.p[2], 0.30 + WFS_ARM_FINGERTIP_BELOW_TOOL_M, 0.001);

    /* The z axis of the tool frame is the third column of its rotation: 1 - 2(x^2 + y^2) for
     * the z component, with the quaternion stored w, x, y, z. Down is -1. */
    const double *q = tool.q;
    CHECK_NEAR(1.0 - 2.0 * (q[1] * q[1] + q[2] * q[2]), -1.0, 0.0005);

    wfs_pose_t frames[WFS_KIN_NFRAMES];
    double clear_m = 0.0;
    kin_compute_frames(WFS_ARM_PARK_Q, frames);
    CHECK_EQ_INT(collide_check_self(frames, &clear_m), 0);
    CHECK(clear_m >= WFS_COLLISION_MARGIN_M + PARK_SLACK_M);

    return UT_DONE();
}
