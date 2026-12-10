/* qnx/plan/weigh.h -- weigh an object by lifting it (P1-10, pure).
 *
 * docs/features.md P1-10 says only "Joint torques give a measured mass". The smallest design that
 * fits the P0 contract:
 *
 *   While the arm holds the object still in the air, each joint supplies the torque that holds
 *   up the arm AND the object. kin_compute_gravity() gives the first part at the measured joint
 *   angles q. What is left is the object:   r = tau_measured - tau_arm(q).
 *   For a point mass m held at a point p in the tool frame, r = m * s(q), where s_i is the
 *   torque a joint takes per kilogram at p (kin_compute_gravity with 1 kg, minus the arm alone).
 *   Over all joints and samples the least-squares mass is
 *            m = sum(s . r) / sum(s . s),
 *   and the scatter of the residual r - m s gives its standard error. The same gravity
 *   implementation the controller's feed-forward and the referee's payload check use is the only
 *   model, so a weighed mass and a payload limit cannot disagree about the arm.
 *
 * What it does NOT do: it cannot tell friction or a wrong arm model from payload. Both show up
 * as scatter in the residual (sigma_kg grows and weigh_accept() then refuses to call the result
 * measured), but a constant bias that is the same at every sample would not. The joint that
 * senses the payload most is joint 2; joint 1 (a vertical axis) senses nothing, and joints 5 to
 * 7 carry little. A pose that holds the object above the base gives a weak signal: the estimate
 * is then refused (WEIGH_WEAK), not guessed.
 *
 * Pure: no allocation, no OS call, no clock. The caller supplies the samples (joint angles,
 * joint speeds and torques from wfs_arm_state_t) and decides when the arm is holding the object
 * still; samples that are not still are skipped here as well.
 */
#ifndef WFS_WEIGH_H
#define WFS_WEIGH_H

#include <stddef.h>

#include "shm.h"

/* CONFIG-REQUEST: move to config.h. Largest joint speed at which a sample counts as "holding
 * still", rad/s. Gravity torque is what is measured, so inertial torque must be small; at the
 * 1 kHz loop the plant reports speeds of order 1e-4 rad/s at rest. PLACEHOLDER, not measured on
 * QNX. */
#define WFS_WEIGH_QD_MAX_RAD_S   0.02
/* CONFIG-REQUEST: move to config.h. Still samples needed before an estimate is made. */
#define WFS_WEIGH_MIN_SAMPLES    5
/* CONFIG-REQUEST: move to config.h. The length of the per-kilogram joint torque vector s
 * (root of s.s over the joints), averaged over the samples as an rms, must be at least this,
 * N*m per kg. Below it the pose barely feels a payload. Arm straight up gives 1.2; a normal
 * reach 6 to 9 (measured on the arm model in tests/unit/test_plan_weigh.c). */
#define WFS_WEIGH_SENS_MIN_NM_KG 2.0
/* CONFIG-REQUEST: move to config.h. weigh_accept() calls the mass measured only if its standard
 * error is at most this, kg. PLACEHOLDER, not measured on QNX. */
#define WFS_WEIGH_SIGMA_MAX_KG   0.10

typedef struct {
    double q[WFS_ARM_NJOINTS];     /* rad                           */
    double qd[WFS_ARM_NJOINTS];    /* rad/s                         */
    double tau[WFS_ARM_NJOINTS];   /* N*m, the torque the joints supply (wfs_arm_state_t.tau) */
} weigh_sample_t;

typedef enum {
    WEIGH_OK = 0,
    WEIGH_ARGS = 1,        /* a NULL argument or a NaN com_tool                               */
    WEIGH_FEW = 2,         /* fewer than WFS_WEIGH_MIN_SAMPLES usable still samples            */
    WEIGH_WEAK = 3         /* the pose feels the payload too little (see WFS_WEIGH_SENS_MIN_NM_KG) */
} weigh_status_e;

typedef struct {
    int    status;         /* weigh_status_e; the rest is valid only for WEIGH_OK             */
    double mass_kg;        /* the estimate, never below 0                                     */
    double raw_kg;         /* the least-squares value before it is clamped at 0               */
    double sigma_kg;       /* its standard error from the residual scatter                    */
    double rms_nm;         /* rms of the residual after the fit, N*m                          */
    int    n_used;         /* samples that counted                                            */
    int    n_skipped;      /* samples left out: not finite, or moving faster than the limit   */
} weigh_result_t;

/* Estimates the mass held at com_tool (metres in the tool frame; NULL is the tool point) from n
 * samples. A sample whose numbers are not finite or whose joint speed is over the limit is
 * skipped and counted. Always fills *out; returns out->status. */
int weigh_estimate(const weigh_sample_t *s, size_t n, const double com_tool[3],
                   weigh_result_t *out);

/* Writes a good result into the object: mass_kg and mass_src = MASS_MEASURED. Done only when
 * the status is WEIGH_OK and the standard error is at most WFS_WEIGH_SIGMA_MAX_KG, and never for
 * an estimate of zero (an empty hand is not a measurement of the object). Returns 1 when it
 * wrote, else 0 and the object is untouched. */
int weigh_accept(const weigh_result_t *r, wfs_object_t *obj);

#endif /* WFS_WEIGH_H */
