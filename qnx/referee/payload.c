/* qnx/referee/payload.c -- see payload.h. Pure: no allocation, no QNX call.
 * The arm's own gravity load and the payload's torque both come from kin_compute_gravity(), the
 * one gravity implementation the controller's feed-forward uses as well. */
#include "payload.h"

#include <math.h>
#include <stddef.h>

#include "arm_limits.gen.h"
#include "config.h"
#include "math3d.h"
#include "../plan/arm_model.gen.h"
#include "../plan/ik.h"
#include "../plan/kin.h"

#define EPS      1e-9

void payload_arm_torque(const double q[WFS_ARM_NJOINTS], double tau[WFS_ARM_NJOINTS]) {
    kin_compute_gravity(q, 0.0, NULL, tau);
}

double payload_torque_limit_at_q(const double q[WFS_ARM_NJOINTS], int *joint) {
    double tau[WFS_ARM_NJOINTS], with_kg[WFS_ARM_NJOINTS];
    double lim = HUGE_VAL;
    int bind = -1;
    kin_compute_gravity(q, 0.0, NULL, tau);
    kin_compute_gravity(q, 1.0, NULL, with_kg);           /* a 1 kg point mass at the tool point */
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        double room = WFS_ARM_TAU_MAX[i] - fabs(tau[i]);
        double per_kg = fabs(with_kg[i] - tau[i]);        /* N*m this joint takes per kg held */
        double l;
        if (!isfinite(room) || !isfinite(per_kg)) {
            l = 0.0;                  /* a NaN torque (bad q) is no room: every compare below is
                                       * false for it and the joint would be skipped, so allow
                                       * nothing */
        } else if (room < 0.0) {
            l = 0.0;                                      /* the arm alone overloads it */
        } else if (per_kg < EPS * fabs(WFS_ARM_GRAVITY[2])) {
            continue;                                     /* this joint feels no payload */
        } else {
            l = room / per_kg;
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

static int point_finite(const double p[3]) {
    return p != NULL && isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]);
}

int payload_judge(double m_eff_kg, const double obj_p[3], const double dst_p[3],
                  payload_result_t *out) {
    const double *pts[2] = {obj_p, dst_p};
    out->limit_kg = WFS_ARM_PAYLOAD_KG;
    out->joint = -1;
    out->points = 0;
    /* Every test below is "mass above limit", which is false for a NaN, so a NaN would be let
     * through. A mass that is not a finite, non-negative number, or a point that is not finite
     * (the IK would find no solution and the point would be skipped as out of reach), refuses. */
    if (!isfinite(m_eff_kg) || m_eff_kg < 0.0 || !point_finite(obj_p) || !point_finite(dst_p)) {
        return 1;
    }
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
