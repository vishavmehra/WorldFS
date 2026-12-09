// SOURCES: qnx/plan/kin.c qnx/common/math3d.c
/* tests/unit/test_arm_park_pose.c -- WFS_ARM_PARK_Q is a pose the arm can stand in and it is the
 * pose it was made for: every joint clear of its limit by the safety monitor's margin, the tool
 * at (0, -0.30, 0.30) in the bench frame, pointing down. The values are rounded to 1 mrad, so
 * the tool is allowed a millimetre. */
#include "../../qnx/plan/kin.h"
#include "ut.h"

int main(void) {
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        CHECK(WFS_ARM_PARK_Q[i] >= WFS_ARM_Q_MIN[i] + WFS_SAFE_JOINT_MARGIN_RAD);
        CHECK(WFS_ARM_PARK_Q[i] <= WFS_ARM_Q_MAX[i] - WFS_SAFE_JOINT_MARGIN_RAD);
    }

    wfs_pose_t tool;
    kin_compute_tool(WFS_ARM_PARK_Q, &tool);
    CHECK_NEAR(tool.p[0], 0.00, 0.001);
    CHECK_NEAR(tool.p[1], -0.30, 0.001);
    CHECK_NEAR(tool.p[2], 0.30, 0.001);

    /* The z axis of the tool frame is the third column of its rotation: 1 - 2(x^2 + y^2) for
     * the z component, with the quaternion stored w, x, y, z. Down is -1. */
    const double *q = tool.q;
    CHECK_NEAR(1.0 - 2.0 * (q[1] * q[1] + q[2] * q[2]), -1.0, 0.0005);

    return UT_DONE();
}
