/* qnx/common/config.h — every tunable number in WorldFS.
 * PROTECTED. Change on request only. Keep docs/config-thresholds.md in sync.
 * Units are SI unless the name carries a suffix.
 */
#ifndef WFS_CONFIG_H
#define WFS_CONFIG_H

/* ---- 1. Control loop ------------------------------------------------- */
#define WFS_CTRL_PERIOD_US          1000
#define WFS_CTRL_OVERRUN_US         1000
#define WFS_CTRL_TRACK_ERR_RAD      0.035
#define WFS_CTRL_SETTLE_MS          150
#define WFS_CTRL_HEARTBEAT_TICKS    1
#define WFS_CTRL_TIMING_RING        65536
static const double WFS_CTRL_KP[7] = { 600, 600, 600, 600, 250, 150, 50 };
static const double WFS_CTRL_KD[7] = {  50,  50,  50,  50,  30,  25, 15 };

/* ---- 2. Safety monitor ----------------------------------------------- */
#define WFS_SAFE_MISSED_HEARTBEATS  2
#define WFS_SAFE_JOINT_MARGIN_RAD   0.05
#define WFS_SAFE_VEL_LIMIT_FRAC     0.8
#define WFS_SAFE_SLOW_DIST_M        0.30
#define WFS_SAFE_SLOW_FRAC          0.25
#define WFS_SAFE_PAUSE_DIST_M       0.10
#define WFS_SAFE_INTRUDER_MIN_PTS   1500
#define WFS_SAFE_DRV_SILENCE_MS     20
static const double WFS_SAFE_WORKSPACE_MIN[3] = { -0.2, -0.7, 0.0 };
static const double WFS_SAFE_WORKSPACE_MAX[3] = {  0.9,  0.7, 0.9 };

/* ---- 3. Arm driver limits (arrays generated from the arm model) ------ */
#define WFS_ARM_NJOINTS             7
#define WFS_ARM_GRIP_MAX_M          0.08
#define WFS_ARM_GRIP_MIN_M          0.005
#define WFS_ARM_GRIP_FORCE_N        20.0
#define WFS_ARM_GRIP_FORCE_FRAGILE_N 8.0
#define WFS_ARM_PAYLOAD_KG          3.0
#define WFS_ARM_LINK_TIMEOUT_MS     10
#include "arm_limits.gen.h"   /* Q_MIN, Q_MAX, QD_MAX, QDD_MAX, TAU_MAX */

/* ---- 4. Perception: geometry ----------------------------------------- */
#define WFS_CAM_W                   640
#define WFS_CAM_H                   480
#define WFS_CAM_FPS                 15
#define WFS_DEPTH_MIN_M             0.3
#define WFS_DEPTH_MAX_M             2.0
#define WFS_PLANE_ITERS             200
#define WFS_PLANE_TOL_M             0.004
#define WFS_PLANE_MAX               4
#define WFS_PLANE_NORMAL_DEG        10.0
#define WFS_PLANE_MIN_PTS           3000
#define WFS_VOXEL_M                 0.005
#define WFS_CLUSTER_MIN_PTS         80
#define WFS_CLUSTER_MAX_PTS         60000
#define WFS_FIT_BOX_BIAS            1.15
#define WFS_OBJ_MIN_M               0.02
#define WFS_OBJ_MAX_M               0.25
#define WFS_ARMMASK_PAD_M           0.02

/* ---- 5. Tracking and relations --------------------------------------- */
#define WFS_TRACK_GATE_M            0.08
#define WFS_TRACK_W_DIST            1.0
#define WFS_TRACK_W_SIZE            0.5
#define WFS_TRACK_W_COLOR           0.3
#define WFS_TRACK_CONFIRM_HITS      5
#define WFS_TRACK_LOST_S            5.0
#define WFS_TRACK_OCCL_MAX_S        120.0
#define WFS_TRACK_Q_POS             1e-6
#define WFS_TRACK_R_POS             4e-6
#define WFS_MOVE_THRESH_M           0.01
#define WFS_STILL_S                 0.5
#define WFS_ON_TOL_M                0.008
#define WFS_ON_OVERLAP_FRAC         0.5
#define WFS_NAME_RETRY_S            10

/* ---- 6. Referee ------------------------------------------------------ */
#define WFS_STALE_LIMIT_NS          2000000000ULL
#define WFS_POSVAR_MAX_M2           1e-4
#define WFS_LABEL_CONF_MIN          0.5
#define WFS_MASS_MARGIN_MEASURED    1.2
#define WFS_MASS_MARGIN_ESTIMATED   1.5
#define WFS_CLEARANCE_M             0.010
#define WFS_GRID_M                  0.005
#define WFS_PLACE_ORIENTS           4
#define WFS_STAB_MIN_M              0.005
#define WFS_STAB_HEIGHT_K           0.15
#define WFS_STACK_AREA_FRAC         1.0
#define WFS_CONTAINER_RIM_M         0.005
#define WFS_LOADED_SPEED_FRAC       0.5
#define WFS_LOADED_TILT_MAX_RAD     0.087
#define WFS_FRAGILE_SPEED_FRAC      0.25
#define WFS_REFEREE_BUDGET_MS       50
#define WFS_VERIFY_TOL_M            0.02
#define WFS_VERIFY_FRAMES           1
#define WFS_VERIFY_TIMEOUT_MS       1500

/* ---- 7. Planner ------------------------------------------------------ */
#define WFS_IK_LAMBDA               0.05
#define WFS_IK_MAX_ITERS            200
#define WFS_IK_POS_TOL_M            0.0005
#define WFS_IK_ROT_TOL_RAD          0.0087
#define WFS_IK_NULL_GAIN            0.1
#define WFS_APPROACH_M              0.08
#define WFS_TRANSIT_CLEAR_M         0.06
#define WFS_RETREAT_M               0.08
#define WFS_COLLISION_MARGIN_M      0.015
#define WFS_PATH_CHECK_RAD          0.035
#define WFS_RRT_BUDGET_MS           300
#define WFS_RRT_STEP_RAD            0.15
#define WFS_RRT_SMOOTH_ITERS        50
#define WFS_TRAJ_SPEED_FRAC         0.6
#define WFS_TRAJ_ACC_FRAC           0.5
#define WFS_PLAN_BUDGET_MS          2000
#define WFS_GRASP_CANDIDATES        8
#define WFS_GRASP_RETRIES           1
#define WFS_GRASP_DEPTH_FRAC        0.5

/* ---- 8. Tree and queue ----------------------------------------------- */
#define WFS_TREE_THREADS_MIN        4
#define WFS_TREE_THREADS_MAX        8
#define WFS_QUEUE_MAX               32
#define WFS_PARKED_MAX              128
#define WFS_REFEREE_TIMEOUT_MS      100
#define WFS_PLAN_TIMEOUT_MS         2500
#define WFS_HISTORY_LINES           100
#define WFS_NAMETABLE_SAVE_S        10
#define WFS_EVENT_RING              1024

/* ---- 9. Coprocessor and agent ---------------------------------------- */
#define WFS_COPROC_TIMEOUT_MS       5000
#define WFS_COPROC_MAX_PER_MIN      20
#define WFS_COPROC_BATCH            8
#define WFS_COPROC_CROP_PAD_PX      12
#define WFS_LABEL_MAX               32
#define WFS_ASK_MAX_CMDS            20
#define WFS_ASK_TIMEOUT_MS          20000

#endif /* WFS_CONFIG_H */
