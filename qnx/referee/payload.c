/* qnx/referee/payload.c -- see payload.h. Pure: no allocation, no QNX call.
 * The arm's own gravity load is computed here from arm_model.gen.h with kin_compute_frames();
 * the controller has a copy of it that will be consolidated into kin.c later. */
#include "payload.h"

#include <math.h>

#include "arm_limits.gen.h"
#include "config.h"
#include "math3d.h"
#include "../plan/arm_model.gen.h"
#include "../plan/ik.h"
#include "../plan/kin.h"

#define EPS      1e-9
#define N_MASSES (WFS_ARM_NJOINTS + 1)       /* seven links and the hand */

void payload_arm_torque(const double q[WFS_ARM_NJOINTS], double tau[WFS_ARM_NJOINTS]) {
    wfs_pose_t f[WFS_KIN_NFRAMES];
    double com[N_MASSES][3];
    double m[N_MASSES];
    kin_compute_frames(q, f);
    for (int k = 0; k < WFS_ARM_NJOINTS; k++) {          /* link k+1, centre of mass in its frame */
        math3d_apply_pose(&f[k + 1], WFS_ARM_LINK_COM[k], com[k]);
        m[k] = WFS_ARM_LINK_MASS_KG[k];
    }
    math3d_apply_pose(&f[WFS_ARM_NJOINTS], WFS_ARM_HAND_COM, com[WFS_ARM_NJOINTS]);
    m[WFS_ARM_NJOINTS] = WFS_ARM_HAND_MASS_KG;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        /* Joint i+1 turns about a through the origin of frame i+1 and carries links i+1 to 7
         * and the hand. A turn dq lifts a mass at c by (a x (c - o)).z dq. */
        double a[3], t = 0.0;
        math3d_rotate_v3(f[i + 1].q, WFS_ARM_JOINT_AXIS[i], a);
        for (int k = i; k < N_MASSES; k++) {
            double r[3], d[3];
            math3d_sub_v3(com[k], f[i + 1].p, r);
            math3d_cross_v3(a, r, d);
            t += m[k] * d[2];
        }
        tau[i] = WFS_GRAVITY_MPS2 * t;
    }
}

double payload_torque_limit_at_q(const double q[WFS_ARM_NJOINTS], int *joint) {
    double J[6][WFS_ARM_NJOINTS], tau[WFS_ARM_NJOINTS];
    double lim = HUGE_VAL;
    int bind = -1;
    kin_compute_jacobian(q, J);
    payload_arm_torque(q, tau);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double room = WFS_ARM_TAU_MAX[i] - fabs(tau[i]);
        double jz = fabs(J[2][i]);
        double l;
        if (room < 0.0) {
            l = 0.0;                                      /* the arm alone overloads it */
        } else if (jz < EPS) {
            continue;                                     /* this joint feels no payload */
        } else {
            l = room / (WFS_GRAVITY_MPS2 * jz);
        }
        if (l < lim) {
            lim = l;
            bind = i;
        }
    }
    if (joint != NULL) {
        *joint = bind;
    }
    return lim;
}

double payload_limit_at_q(const double q[WFS_ARM_NJOINTS], int *joint) {
    int j;
    double l = payload_torque_limit_at_q(q, &j);
    if (l >= WFS_ARM_PAYLOAD_KG) {
        l = WFS_ARM_PAYLOAD_KG;
        j = -1;
    }
    if (joint != NULL) {
        *joint = j;
    }
    return l;
}

int payload_limit_at_point(const double p[3], double *limit_kg, int *joint) {
    wfs_pose_t target;
    double seed[WFS_ARM_NJOINTS], q[WFS_ARM_NJOINTS];
    math3d_copy_v3(p, target.p);
    target.q[0] = 0.0;                                    /* (w,x,y,z) = (0,1,0,0): a half turn */
    target.q[1] = 1.0;                                    /* about X sends the tool z down      */
    target.q[2] = 0.0;
    target.q[3] = 0.0;
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        seed[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
    if (ik_solve_pose(&target, seed, q, NULL) != 0) {
        return -1;
    }
    *limit_kg = payload_limit_at_q(q, joint);
    return 0;
}

int payload_judge(double m_eff_kg, const double obj_p[3], const double dst_p[3],
                  payload_result_t *out) {
    const double *pts[2] = {obj_p, dst_p};
    out->limit_kg = WFS_ARM_PAYLOAD_KG;
    out->joint = -1;
    out->points = 0;
    if (m_eff_kg > WFS_ARM_PAYLOAD_KG + EPS) {            /* flat test first: no kinematics */
        return 1;
    }
    for (int i = 0; i < 2; i++) {
        double l;
        int j;
        if (payload_limit_at_point(pts[i], &l, &j) != 0) {
            continue;                                     /* reach is check 14's */
        }
        out->points++;
        if (l < out->limit_kg) {
            out->limit_kg = l;
            out->joint = j;
        }
    }
    return m_eff_kg > out->limit_kg + EPS;
}
