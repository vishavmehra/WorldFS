/* qnx/plan/kin.c -- forward kinematics and Jacobian of the 7-joint arm (pure).
 *
 * Link transforms, joint axes and the tool offset come from arm_model.gen.h, which
 * tests/gen_kin.py reads out of the arm model. No allocation, no OS calls, no globals.
 */
#include "kin.h"

#include <stddef.h>

#include "math3d.h"
#include "arm_model.gen.h"

void kin_compute_frames(const double q[WFS_ARM_NJOINTS], wfs_pose_t frames[WFS_KIN_NFRAMES]) {
    math3d_identity_pose(&frames[0]);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        /* Link i+1 is its fixed placement in the parent frame, then a turn about its own axis.
         * The joint sits at the link's origin, so the turn only changes the orientation. */
        wfs_pose_t fixed;
        math3d_copy_v3(WFS_ARM_LINK_POS[i], fixed.p);
        math3d_copy_quat(WFS_ARM_LINK_QUAT[i], fixed.q);
        wfs_pose_t placed;
        math3d_compose_pose(&frames[i], &fixed, &placed);

        double turn[4];
        math3d_make_quat(WFS_ARM_JOINT_AXIS[i], q[i], turn);
        math3d_copy_v3(placed.p, frames[i + 1].p);
        math3d_mul_quat(placed.q, turn, frames[i + 1].q);
    }

    wfs_pose_t tool;
    math3d_copy_v3(WFS_ARM_TOOL_POS, tool.p);
    math3d_copy_quat(WFS_ARM_TOOL_QUAT, tool.q);
    math3d_compose_pose(&frames[WFS_ARM_NJOINTS], &tool, &frames[WFS_ARM_NJOINTS + 1]);
}

void kin_compute_tool(const double q[WFS_ARM_NJOINTS], wfs_pose_t *tool) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);
    *tool = frames[WFS_ARM_NJOINTS + 1];
}

void kin_compute_jacobian(const double q[WFS_ARM_NJOINTS], double J[6][WFS_ARM_NJOINTS]) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);
    const double *tool_p = frames[WFS_ARM_NJOINTS + 1].p;

    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        /* Joint i+1 turns about its axis through the origin of frame i+1, both in the bench
         * frame. A turn by dq moves the tool by (z x r) dq and rotates it by z dq. */
        double z[3], r[3], lin[3];
        math3d_rotate_v3(frames[i + 1].q, WFS_ARM_JOINT_AXIS[i], z);
        math3d_sub_v3(tool_p, frames[i + 1].p, r);
        math3d_cross_v3(z, r, lin);
        for (int k = 0; k < 3; k++) {
            J[k][i] = lin[k];
            J[3 + k][i] = z[k];
        }
    }
}

void kin_compute_gravity(const double q[WFS_ARM_NJOINTS], double payload_kg,
                         const double payload_com_tool[3], double tau[WFS_ARM_NJOINTS]) {
    wfs_pose_t frames[WFS_KIN_NFRAMES];
    kin_compute_frames(q, frames);

    /* Everything that rides on joint i is link i+1 .. link 7, the hand and the payload. Walk
     * the chain from the hand back to the base and keep two running sums over those masses:
     * M = sum(m) and S = sum(m * c), c = centre of mass in the bench frame. */
    double M = WFS_ARM_HAND_MASS_KG + payload_kg;
    double hand_c[3], pay_c[3], S[3];
    math3d_apply_pose(&frames[WFS_ARM_NJOINTS], WFS_ARM_HAND_COM, hand_c);
    if (payload_com_tool != NULL) {
        math3d_apply_pose(&frames[WFS_ARM_NJOINTS + 1], payload_com_tool, pay_c);
    } else {
        math3d_copy_v3(frames[WFS_ARM_NJOINTS + 1].p, pay_c);
    }
    for (int k = 0; k < 3; k++) {
        S[k] = WFS_ARM_HAND_MASS_KG * hand_c[k] + payload_kg * pay_c[k];
    }

    for (int i = WFS_ARM_NJOINTS - 1; i >= 0; i--) {
        double link_c[3];
        math3d_apply_pose(&frames[i + 1], WFS_ARM_LINK_COM[i], link_c);
        M += WFS_ARM_LINK_MASS_KG[i];
        math3d_axpy_v3(S, WFS_ARM_LINK_MASS_KG[i], link_c, S);

        /* Joint i+1 turns about axis a through o. A turn by dq moves a mass at c by
         * (a x (c - o)) dq, so dU/dq = -g . (a x (S - M o)), summed over the masses it moves. */
        double a[3], arm[3], moment[3];
        math3d_rotate_v3(frames[i + 1].q, WFS_ARM_JOINT_AXIS[i], a);
        math3d_axpy_v3(S, -M, frames[i + 1].p, arm);        /* S - M o */
        math3d_cross_v3(a, arm, moment);
        tau[i] = -math3d_dot_v3(WFS_ARM_GRAVITY, moment);
    }
}
