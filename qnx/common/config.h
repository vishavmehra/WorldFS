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
/* Torque commands move by at most this fraction of the step the driver accepts per tick
 * (WFS_ARM_CMD_RATE_FRAC of TAU_MAX), so a command at the edge is not rejected by rounding. */
#define WFS_CTRL_SLEW_MARGIN        0.95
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
#define WFS_GID_OPERATOR            100      /* group id of "operator", which may re-arm the stop
                                              * (qnx/safety/estop.h). PLACEHOLDER: the real id
                                              * comes from the image's /etc/group */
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
/* Largest gap, in ticks, between two commands that still counts as one stream for the rate and
 * speed checks. Past it the next command is compared with the measured state. */
#define WFS_ARMDRV_TICK_GAP_MAX     10
#include "arm_limits.gen.h"   /* Q_MIN, Q_MAX, QD_MAX, QDD_MAX, TAU_MAX */

/* ---- 4. Perception: geometry ----------------------------------------- */
#define WFS_CAM_W                   640
#define WFS_CAM_H                   480
#define WFS_CAM_FPS                 15
#define WFS_DEPTH_MIN_M             0.3
#define WFS_DEPTH_MAX_M             2.0
#define WFS_FRAMEREC_Q_NORM_TOL     1e-3     /* a camera quaternion whose norm differs from 1 by
                                              * more than this is refused (SEC-62): a mis-scaled
                                              * one would skew every ray (qnx/eyes/framerec.h) */
#define WFS_PLANE_ITERS             200
#define WFS_PLANE_TOL_M             0.004
#define WFS_PLANE_MAX               4
#define WFS_PLANE_NORMAL_DEG        10.0
#define WFS_PLANE_MIN_PTS           3000
#define WFS_PLANE_MIN_RAY_ANGLE_RAD 0.05     /* a ray closer than this to the desk plane counts
                                              * as parallel: the meeting point moves 1 / sin(angle)
                                              * times as fast as the pixel, 20 times at 0.05 rad
                                              * (qnx/eyes/plane_ray.h) */
#define WFS_VOXEL_M                 0.005
#define WFS_CLUSTER_MIN_PTS         80
#define WFS_CLUSTER_MAX_PTS         60000
#define WFS_FIT_BOX_BIAS            1.15
#define WFS_OBJ_MIN_M               0.02
#define WFS_OBJ_MAX_M               0.25
#define WFS_ARMMASK_PAD_M           0.02
/* Plane and box fitting internals (qnx/eyes/geom.h). */
#define WFS_PLANE_REFINE_PASSES     3        /* refits of a plane on its inliers after RANSAC */
#define WFS_PLANE_CELL_M            0.05     /* cell of the 64 x 64 grid over a plane (3.2 m) */
#define WFS_PLANE_FILL              0.8      /* share of a window wider than an object that must
                                              * be covered for a plane to count as a support */
#define WFS_PLANE_SCORE_PTS         4096     /* RANSAC candidates are scored on about this many
                                              * points, so cost does not grow with the image.
                                              * 16384 gave the same accuracy in L3's sweep */
#define WFS_FIT_RIM_BINS            72       /* angular bins of an object's outline (5 degrees) */
#define WFS_FIT_YAW_STEP_DEG        1.0      /* coarse yaw step of the box search, degrees;
                                              * refined ten times finer around the best */
#define WFS_FIT_TOP_BAND_FRAC       0.25     /* top band of an object, as a fraction of
                                              * WFS_PLANE_TOL_M, that sets its height */
#define WFS_FRAME_VOX_CAP           (1u << 17) /* voxel table entries per frame */
/* Focal lengths a 640 x 480 depth camera can have, pixels (qnx/eyes/frame.h, SEC-57): a 5 degree
 * field of view is about 7300 px across the width and a 170 degree one about 28. This range
 * leaves room either side and keeps (u - cx) / fx * z finite: a focal length of 4e-7 sent every
 * point to 1e9 m. The principal point must also lie inside the image. */
#define WFS_FRAME_FOCAL_MIN_PX      10.0
#define WFS_FRAME_FOCAL_MAX_PX      20000.0
/* Plane search and clustering (qnx/eyes/geom.h). */
#define WFS_PLANE_CONFIDENCE        0.999    /* chance that a search has drawn an all-inlier trio
                                              * of the best plane before it stops short of
                                              * WFS_PLANE_ITERS. PLACEHOLDER, not measured */
#define WFS_CLUSTER_ZGAP_M          0.01     /* two touching columns join when their height ranges
                                              * come within this: two voxels, the gap a sampled
                                              * vertical face can leave */
/* Shape decision under depth noise (qnx/eyes/fit.c; numbers from L3's rendered frames, host
 * simulation only). */
#define WFS_FIT_NOISE_K             0.5      /* a top face is round when its outline is closer to
                                              * a circle than to a rectangle by more than this many
                                              * top-face height spreads (the depth noise the fit
                                              * measures). The 25 mm vial's two outlines differ by
                                              * 1.1 mm at 1 mm noise, where the spread is 1.3 to
                                              * 1.4 mm */
#define WFS_FIT_BOX_CLEAR           1.5      /* a box whose residual is this many times under the
                                              * round shapes' is a box whatever the outline says:
                                              * 25 mm cubes sit at 0.2 to 0.5 of it at 0 to 1 mm
                                              * noise, a misread gear or vial at 0.75 to 0.9 */
#define WFS_FIT_NOISY_M             0.0005   /* a top face whose heights spread more than this is
                                              * read through depth noise (under 0.1 mm without
                                              * noise, about 1.3 mm at 1 mm) */
/* Outline bins that make an outline complete. PLACEHOLDER, not measured. */
#define WFS_FIT_RIM_FULL            (WFS_FIT_RIM_BINS * 9 / 10)
#define WFS_FIT_RIM_MIN             16       /* outline points needed to compare a circle with a
                                              * rectangle. PLACEHOLDER, not measured */
/* Supports from the site's place table (plane_find_supports_known). */
#define WFS_KNOWN_Z_WIN_M           0.008    /* a place's surface is looked for this far above and
                                              * below the height the table gives: twice
                                              * WFS_PLANE_TOL_M, so it never reaches the surface
                                              * 1 cm away (a tote floor over the bench) and still
                                              * takes a few millimetres of registration error */
#define WFS_KNOWN_EDGE_M            0.01     /* margin round a place's footprint: its side faces
                                              * and walls are removed to this far out, and the fit
                                              * uses only the footprint this far in, away from edge
                                              * pixels that mix two surfaces. PLACEHOLDER */
#define WFS_KNOWN_MIN_AREA_M2       0.0010   /* least visible area (10 square centimetres, about
                                              * 3 cm x 3 cm) of a place's surface for it to count
                                              * as a support: a 12 cm shelf top or a tote floor
                                              * with a few parts in it is far above, a place the
                                              * arm hides is not. PLACEHOLDER */
#define WFS_KNOWN_RMS_M             0.0025   /* largest RMS residual of a place's surface points
                                              * about the fitted plane: 1 mm of depth noise gives
                                              * 1.1 mm, a window of object tops does not */
#define WFS_KNOWN_SAMPLE_PTS        65536    /* a place's plane is fitted to about this many points
                                              * of the frame (every n-th, evenly), so the cost does
                                              * not grow with the image. PLACEHOLDER, not
                                              * measured */
#define WFS_KNOWN_CELL_M            0.01     /* cell of the area count. PLACEHOLDER */
/* Colour naming (qnx/eyes/color.h): HSV cuts for the 11 words of D-72. Hue in degrees,
 * saturation and value in 0..1. Eleven words have known limits: light low-saturation orange
 * (tan, peach) reads as orange and dark red (maroon) reads as brown. */
#define WFS_COLOR_BLACK_V           0.18     /* value below this is black */
#define WFS_COLOR_GREY_S            0.18     /* saturation below this is achromatic */
#define WFS_COLOR_WHITE_V           0.85     /* achromatic and at least this is white */
#define WFS_COLOR_PINK_V            0.70     /* pink needs at least this value */
#define WFS_COLOR_PINK_S            0.60     /* pale red or purple has less saturation than this */
#define WFS_COLOR_BROWN_V           0.62     /* dark red or orange below this is brown */
#define WFS_COLOR_HUE_ORANGE_DEG    15.0     /* red ends, orange begins */
#define WFS_COLOR_HUE_YELLOW_DEG    45.0     /* orange ends, yellow begins */
#define WFS_COLOR_HUE_GREEN_DEG     70.0     /* yellow ends, green begins */
#define WFS_COLOR_HUE_BLUE_DEG      165.0    /* green ends, blue begins (cyan counts as blue) */
#define WFS_COLOR_HUE_PURPLE_DEG    255.0    /* blue ends, purple begins */
#define WFS_COLOR_HUE_ROSE_DEG      315.0    /* bright rose and magenta-red read as pink */
#define WFS_COLOR_HUE_RED_DEG       345.0    /* red begins (wraps through 0) */
#define WFS_COLOR_EDGE_DEPTH_M      0.015    /* neighbour depth jump that counts as a depth edge */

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
#define WFS_TRACK_PIN_GATE_M        0.05     /* after tracker_detach(), a detection within this
                                              * distance of the pinned pose has its matching cost
                                              * multiplied by WFS_TRACK_PIN_PRIORITY, so the
                                              * released object wins a close contest with another
                                              * track of its class. At most WFS_TRACK_GATE_M: the
                                              * normal gate still applies. A little over twice
                                              * WFS_VERIFY_TOL_M, room to settle after release */
#define WFS_TRACK_PIN_PRIORITY      0.5      /* cost multiplier inside the pin gate: the released
                                              * object beats a rival up to twice as far from the
                                              * detection, never one already sitting on it (a
                                              * settled neighbour has cost near zero) */
#define WFS_MOVE_THRESH_M           0.01
#define WFS_STILL_S                 0.5
#define WFS_ON_TOL_M                0.008
#define WFS_ON_OVERLAP_FRAC         0.5
#define WFS_NAME_RETRY_S            10
#define WFS_NAMES_SETTLE_MS         3000     /* boot naming window: tracks confirmed inside it are
                                              * named as one batch, in layout order. A few camera
                                              * frames plus confirmation. TARGET, not measured; a
                                              * live hosted model may need 5000 (names.h) */
#define WFS_NAMES_ROW_M             0.02     /* y band of one row in the boot-name order, so
                                              * sub-centimetre jitter does not reorder two
                                              * neighbours (qnx/scene/names.h) */

/* ---- 6. Referee ------------------------------------------------------ */
#define WFS_STALE_LIMIT_NS          2000000000ULL
#define WFS_POSVAR_MAX_M2           1e-4
#define WFS_LABEL_CONF_MIN          0.5
#define WFS_MASS_MARGIN_MEASURED    1.2
#define WFS_MASS_MARGIN_ESTIMATED   1.5
#define WFS_RULE_TEXT_LEN           256      /* bytes of one site rule's text, spaces collapsed,
                                              * kept for the sentence that quotes it
                                              * (qnx/referee/rules.h) */
/* Class table (qnx/scene/mass.h). About 60 rows are planned (datasets.md 7.1). */
#define WFS_CLASS_TABLE_MAX         128      /* rows the table can hold */
/* The conservative row for an unknown class, used when the table has no row named "unknown". */
#define WFS_MASS_UNKNOWN_DENSITY    1000.0   /* kg/m^3 */
#define WFS_MASS_UNKNOWN_FILL       0.50     /* fraction of the bounding box that is solid */
#define WFS_MASS_UNKNOWN_FRAGILE    1        /* 1: an unknown thing is treated as fragile */
/* The range a class-table row may have (SEC-69). Outside it the row is a typo or an attack, not
 * a material: a density of 1e-320 gave a prior mass of 0 kg, so the payload check could never
 * fail, and 1e308 gave one no arm could lift. 30000 kg/m^3 is above osmium (22600), so no real
 * part is refused; 1 kg/m^3 is below the lightest foam; a fill of 0.01 is a very thin shell.
 * qnx/scene/mass.c and host/coproc/hosted.py both hold the table to these. */
#define WFS_MASS_DENSITY_MIN_KG_M3  1.0
#define WFS_MASS_DENSITY_MAX_KG_M3  30000.0
#define WFS_MASS_FILL_MIN           0.01
#define WFS_MASS_FILL_MAX           1.0
#define WFS_MASS_HEADER_MAX_FIELDS  16       /* columns of the table's header that are read; a
                                              * wider header would have columns the reader never
                                              * sees, so it is refused */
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
#define WFS_FRAGILE_MASS_MAX_KG     0.5      /* heaviest fragile object the referee lets move. The
                                              * gentle grip is WFS_ARM_GRIP_FORCE_FRAGILE_N per
                                              * finger and stays low on purpose, so the mass is
                                              * capped instead: at 8 N the host plant holds 1.10 kg
                                              * at the acceleration of a fragile move
                                              * (tests/py/grip_margin.py), and 0.5 kg leaves 2.2x.
                                              * D-119. Measured in simulation only */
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
/* Solver internals (qnx/plan/ik.h). */
#define WFS_IK_RESTARTS             64       /* most attempts per call: seed, mid-range, then
                                              * fixed pseudo-random starts inside the limits */
#define WFS_IK_STEP_MAX_RAD         0.3      /* largest change of one joint per iteration; the
                                              * whole step is scaled down, its direction kept */
#define WFS_IK_DAMP_MIN             0.001    /* floor of the task damping and the damping of
                                              * the null-space projector; far smaller than
                                              * WFS_IK_LAMBDA so the projector does not leak
                                              * pull into the tool motion */
/* Step acceptance (BUG-001): a trial step that does not shrink the error is thrown away and
 * the extra damping mu is multiplied by WFS_IK_MU_UP; a kept step multiplies it by
 * WFS_IK_MU_DOWN (mu never goes below 1). Above WFS_IK_MU_MAX the attempt gives up. */
#define WFS_IK_MU_UP                4.0
#define WFS_IK_MU_DOWN              0.5
#define WFS_IK_MU_MAX               1.0e4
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
#define WFS_GRASP_TILT_MAX_RAD      0.2      /* objects tilted more than this are not grasped
                                              * top-down */
/* Path and segment limits (qnx/plan/rrt.h, segments.h, traj.h). */
#define WFS_RRT_MAX_NODES           4000     /* nodes per tree: 4000 x 64 bytes = 250 KB */
#define WFS_RRT_MAX_PATH            512      /* waypoints the caller's path array should hold;
                                              * a raw RRT-Connect path is far shorter */
#define WFS_SEG_MAX_OBSTACLES       128      /* obstacle boxes per request: 64 objects + 32
                                              * places, room for a five-box tote */
#define WFS_SEG_GRIP_SQUEEZE_M      0.010    /* how much narrower than the object the gripper
                                              * is told to close. Large enough that a force-
                                              * limited gripper saturates at its limit while it
                                              * holds, and a missed grasp shows as an opening
                                              * below width minus tolerance (L2, d87d883; was
                                              * 0.002). PLACEHOLDER, not measured */
#define WFS_SEG_LOCAL_MAX_RAD       0.6      /* largest change of one joint in a straight stage;
                                              * more means the IK jumped to another arm
                                              * configuration */
#define WFS_TRAJ_GRIP_DWELL_MS      400      /* the arm stands still while the gripper opens or
                                              * closes; PLACEHOLDER, not measured */
/* The arm's rest pose between moves, rad (PARK_A of lane L7's search, an Opus decision):
 * inverse kinematics for the tool at (0, -0.30, 0.30) in the bench frame, pointing down. From
 * there the arm is out of the camera's view of the bench: 0 of 15 demo objects are hidden by it,
 * against 12 of 15 at the plant's start pose (HOME_Q). Its closest pair of links (link2 and
 * link5) is 22.55 mm apart on the host, against the 20 mm that WFS_COLLISION_MARGIN_M plus 5 mm
 * of slack asks for, so a move can be planned back to it. The pose it replaces had link1 and
 * link5 1.6 mm apart, inside the margin. Inside every joint limit by 0.1 rad or more
 * (test_arm_park_pose.c, tests/py/test_park_clearance.py). */
static const double WFS_ARM_PARK_Q[WFS_ARM_NJOINTS] = {
    -1.636, -0.804, 0.063, -2.823, 0.050, 2.021, -0.067
};

/* ---- 8. Tree and queue ----------------------------------------------- */
#define WFS_TREE_THREADS_MIN        4
#define WFS_TREE_THREADS_MAX        8
#define WFS_QUEUE_MAX               32
#define WFS_PARKED_MAX              128
#define WFS_REFEREE_TIMEOUT_MS      100
#define WFS_PLAN_TIMEOUT_MS         2500
#define WFS_HISTORY_LINES           100
#define WFS_HISTORY_LINE_MAX        192      /* bytes of one .history line, NUL included: the
                                              * 21-byte time, two paths of WFS_HISTORY_PATH_MAX,
                                              * " -> ", " uid=" and ten digits (qnx/tree/props_obj.h
                                              * asserts that they fit); a ring is WFS_HISTORY_LINES
                                              * of these per object */
#define WFS_HISTORY_PATH_MAX        72       /* characters of one path in a .history line; a longer
                                              * path keeps its end after "...", the leaf being what
                                              * a reader needs */
#define WFS_PICKLIST_LINES_MAX      16       /* lines (one class each) of a place's .picklist
                                              * (qnx/tree/props_place.h) */
#define WFS_THUMB_MAX_BYTES         8192     /* bytes of one .image.jpg; the largest 128 x 128
                                              * file tried (random black and white, the lowest
                                              * quality) is 5366 bytes, host-measured by
                                              * test_thumb_fit.c -v */
#define WFS_THUMB_MAX_PX            128      /* width and height of a thumbnail, the longer side;
                                              * a crop is shrunk to it, never enlarged */
#define WFS_THUMB_Q_START           75       /* first JPEG quality tried for a thumbnail (1..100) */
#define WFS_THUMB_Q_STEP            15       /* quality lost by each try that did not fit in
                                              * WFS_THUMB_MAX_BYTES */
#define WFS_THUMB_Q_MIN             10       /* lowest quality ever tried; a thumbnail that does not
                                              * fit there is not written */
#define WFS_THUMB_TRIES             6        /* most encodes of one thumbnail; with 75, 15 and 10
                                              * the qualities tried are 75, 60, 45, 30, 15, 10 */
#define WFS_NAMETABLE_SAVE_S        10
#define WFS_EVENT_RING              1024
#define WFS_CTL_CALLERS_MAX         16       /* callers with a stored why or plan text at once
                                              * (qnx/tree/control_logic.h) */
#define WFS_CTL_PATH_MAX            256      /* bytes of one plan path, NUL included */
#define WFS_CTL_PLAN_TEXT_MAX       768      /* bytes of one stored plan result, NUL included */

/* ---- 9. Coprocessor and agent ---------------------------------------- */
#define WFS_COPROC_TIMEOUT_MS       5000
#define WFS_COPROC_MAX_PER_MIN      20
#define WFS_COPROC_BATCH            8
#define WFS_COPROC_CROP_PAD_PX      12
/* Largest mass_kg a coprocessor reply may state. The arm lifts WFS_ARM_PAYLOAD_KG and a model
 * may truthfully say a thing is heavier (the referee then refuses the move); 50 kg is about 16
 * times the payload, which keeps every honest estimate of a bench-top object and rejects
 * garbage such as 1e9. */
#define WFS_COPROC_MASS_MAX_KG      50.0
#define WFS_LABEL_MAX               32
#define WFS_ASK_MAX_CMDS            20
#define WFS_ASK_PATH_MAX            256      /* bytes of one path in a wfs-ask command, NUL
                                              * included (qnx/ask/grammar.h) */
#define WFS_ASK_LINE_MAX            600      /* longest reply line wfs-ask parses; a wfs plan of
                                              * two maximal paths is 520 bytes, so it fits */
#define WFS_ASK_REASON_MAX          100      /* characters of a CANNOT reason; the same cut the
                                              * coprocessor makes (host/coproc/hosted.py
                                              * MAX_REASON_CHARS) */
#define WFS_ASK_TIMEOUT_MS          20000

/* ---- 10. Shared memory ------------------------------------------------ */
/* Readers of a seqlock block (qnx/common/seqlock.h). */
#define WFS_SEQLOCK_MAX_RETRIES     100000   /* reads of one block before giving up: the writer
                                              * died mid-write or was preempted inside it */
#define WFS_SCENE_RETRY_MS          1000     /* after a wrong scene version a reader looks
                                              * again only this often (technical-doc 3.4) */

#endif /* WFS_CONFIG_H */
