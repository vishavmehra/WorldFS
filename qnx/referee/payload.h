/* qnx/referee/payload.h -- check 7, the payload the arm can carry (pure; technical-doc 5.9, 5.10).
 *
 * Two tests, in this order:
 *   1. Flat: the mass as treated (measured x WFS_MASS_MARGIN_MEASURED, else x
 *      WFS_MASS_MARGIN_ESTIMATED) must not exceed WFS_ARM_PAYLOAD_KG. This needs no kinematics
 *      and is the sentence of the walkthrough ("... The arm's limit is 3.0 kg.").
 *   2. Torque: at the pose that holds the object at a point with the tool pointing down, the
 *      payload's gravity torque on each joint must fit in what the joint has left after holding
 *      the arm itself:   m * |s_i|  <=  TAU_MAX_i - |tau_arm_i|.
 *      tau_arm_i and s_i come from kin_compute_gravity(): tau_arm_i is the arm alone, s_i the
 *      change in joint i's torque for 1 kg at the tool point (equal to g * J_z,i, g the model's
 *      gravity and J_z,i the vertical row of the tool-point Jacobian).
 * The effective limit is min(WFS_ARM_PAYLOAD_KG, min_i (TAU_MAX_i - |tau_arm_i|) / |s_i|),
 * so one sentence covers both. Two points are tried (the object where it is, and the surface it
 * goes to); a point with no inverse-kinematics solution is skipped, because reach is check 14,
 * the planner's. No allocation, no QNX call.
 */
#ifndef WFS_PAYLOAD_H
#define WFS_PAYLOAD_H

#include "shm.h"

typedef struct {
    double limit_kg;     /* effective limit, the lowest over the points tried                */
    int    joint;        /* 0-based joint that sets it; -1 when the flat limit does          */
    int    points;       /* how many of the two points had an inverse-kinematics solution   */
} payload_result_t;

/* Static torque, N*m, each joint holds against gravity on the seven links and the hand at joint
 * angles q (a signed value: the derivative of the arm's potential energy). It is
 * kin_compute_gravity(q, 0, NULL, tau). */
void payload_arm_torque(const double q[WFS_ARM_NJOINTS], double tau[WFS_ARM_NJOINTS]);

/* What the joints alone allow at the tool point at joint angles q, kg, with no cap:
 * min_i (TAU_MAX_i - |tau_arm_i|) / |s_i|. *joint (may be NULL) is the joint that sets it;
 * HUGE_VAL and -1 if no joint feels a payload. 0 if a joint is already overloaded by the arm
 * alone, and 0 too when q is not finite (a NaN torque is never "room"). */
double payload_torque_limit_at_q(const double q[WFS_ARM_NJOINTS], int *joint);

/* Largest payload at the tool point at joint angles q, kg, capped at WFS_ARM_PAYLOAD_KG. *joint
 * (may be NULL) is the binding joint, or -1 if the cap binds. 0 if a joint is already overloaded
 * by the arm's own weight. */
double payload_limit_at_q(const double q[WFS_ARM_NJOINTS], int *joint);

/* The same at a tool point p (bench frame) with the tool z axis pointing down, joints started
 * from mid-range. Returns 0, or -1 when the inverse kinematics finds no solution there. */
int payload_limit_at_point(const double p[3], double *limit_kg, int *joint);

/* Judges a treated mass m_eff_kg carried from obj_p to dst_p (bench frame, metres). Returns 1 to
 * refuse and 0 to allow; *out is filled in both cases (limit to quote in the sentence).
 * Fails closed: a mass that is NaN, infinite or negative, or a point with a NaN or an infinity
 * (or NULL), is refused (1) with out->limit_kg the flat limit and out->points 0. */
int payload_judge(double m_eff_kg, const double obj_p[3], const double dst_p[3],
                  payload_result_t *out);

#endif /* WFS_PAYLOAD_H */
