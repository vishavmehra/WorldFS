/* qnx/plan/grasp_score.h -- the grasp-quality model (P1-21), pure.
 *
 * grasp.h lists the top-down pinches that fit the gripper and orders them by width margin. That
 * order knows nothing about how a pinch holds. This module scores each pinch with a logistic
 * regression trained on MuJoCo rollouts (host/coproc/grasp_sim.py and grasp_fit.py, weights in
 * grasp_model.gen.h): the probability that the object is still in the hand after a lift and a
 * carry. The score reads what the target knows: the fitted primitive and its mass, the class's
 * fill factor (the solid part of the fitted volume; an odd shape has less than 1), the grip
 * force the plan will use, the position error of the object, and the pinch's own width, margin,
 * depth and skew from wfs_grasp_t. Nothing here moves the arm or refuses anything: the planner
 * decides what to do with the order (see graspq_rank).
 *
 * The model is a statistical one. It was fitted to boxes, cylinders, spheres and four odd shapes
 * under one gripper model; it says nothing about a gripper with other pads, other friction or a
 * shape family it never saw. Every input is cut to the range of the labels (grasp_model.gen.h)
 * so that the answer never extrapolates. Measured numbers: data/grasp_eval.json.
 */
#ifndef WFS_GRASP_SCORE_H
#define WFS_GRASP_SCORE_H

#include "grasp.h"
#include "grasp_model.gen.h"

/* A pinch scoring at least this is "likely to hold" for graspq_rank's count. Not in config.h.
 * PLACEHOLDER: 0.5 is the model's own decision point; a planner that wants fewer failed grips
 * than missed ones sets it higher. */
#define WFS_GRASPQ_MIN_PROB  0.5   /* CONFIG-REQUEST: move to config.h */

typedef struct {
    uint32_t shape;       /* wfs_shape_e                                                        */
    double   size[3];     /* wfs_object_t.size                                                  */
    double   mass_kg;
    double   fill;        /* class fill_factor: solid fraction of the fitted volume, (0, 1]    */
    double   force_n;     /* the grip force the plan will use                                   */
    double   pos_sd_m;    /* standard deviation of the object's position, sqrt(pos_var)        */
    double   width_m;     /* wfs_grasp_t.width_m                                                */
    double   margin_m;    /* wfs_grasp_t.margin_m                                               */
    double   depth_m;     /* wfs_grasp_t.depth_m                                                */
    double   skew;        /* |sin(2 (grasp yaw - box yaw))|: 0 along a box's own axis, 1 on the
                           * diagonal; 0 for a cylinder and a sphere                            */
} wfs_graspq_in_t;

/* The WFS_GRASPQ_NFEAT features of one pinch, in the order of grasp_model.gen.h. Returns 0, or -1
 * for a null pointer, an unknown shape, a size, width, depth or force that is not a positive
 * number, or a mass, fill, margin or position error that is not a finite number. */
int graspq_features(const wfs_graspq_in_t *in, double f[WFS_GRASPQ_NFEAT]);

/* Probability in (0, 1) that the pinch holds, or NAN where graspq_features gives -1. */
double graspq_prob_in(const wfs_graspq_in_t *in);

/* The same for object o and pinch g. fill is the class's fill_factor (pass 1.0 when the class
 * is not known); force_n the grip force. NAN for a null pointer, a bad input, or an object of
 * unknown height (grasp_height_unknown: there is no depth to judge). */
double graspq_prob(const wfs_object_t *o, double fill, double force_n, const wfs_grasp_t *g);

/* Reorders g[0..n-1], best first, by graspq_prob. The sort is stable, so equal scores keep the
 * order grasp.h gave them, and an object the model cannot judge keeps the whole order. prob_out,
 * when not NULL, receives the probabilities in the new order (room for n); NAN where unjudged.
 * Returns how many pinches score at least WFS_GRASPQ_MIN_PROB (all n when the model cannot
 * judge), or -1 for a null pointer or n < 0. No pinch is removed: the caller keeps the whole list
 * and tries the likely ones first. */
int graspq_rank(const wfs_object_t *o, double fill, double force_n, wfs_grasp_t *g, int n,
                double *prob_out);

#endif /* WFS_GRASP_SCORE_H */
