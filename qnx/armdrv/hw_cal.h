/* qnx/armdrv/hw_cal.h -- servo profile, per-joint calibration and unit conversion (pure).
 *
 * P1-13 hardware back end, layer (a), second half. No QNX header, no OS call, no allocation.
 * NEW FILE beside the PROTECTED qnx/armdrv/ files.
 *
 * Every servo channel (a joint, then the gripper) has a record that says how a position in SI
 * units becomes a raw servo count and back:
 *
 *   raw = zero_raw + dir * x * raw_per_unit        x in rad (joint) or m of opening (gripper)
 *
 * zero_raw is the calibration offset (the count at x = 0), raw_per_unit the scale (counts per
 * radian for a joint, per metre for the gripper), dir is +1 or -1 for a servo mounted the other
 * way round, and [raw_min, raw_max] is the range the mechanics allow. A command whose count is
 * outside that range is REFUSED, never clamped: a clamped command would move the arm somewhere
 * the planner did not ask for. The same math serves a PWM servo board if "raw" is a pulse width
 * in microseconds; only hw_proto.h and hw_bus.c would change.
 *
 * The record is loaded from a text file in the "key value" form of conf.h, so the numbers that
 * calibration produces are written down in one place and need no rebuild:
 *
 *   hw.j0.id 1            servo id on the bus (1..253), unique
 *   hw.j0.dir 1           +1 or -1
 *   hw.j0.zero 2048       raw count at 0 rad
 *   hw.j0.scale 651.9     counts per rad (gear ratio included)
 *   hw.j0.min 60          lowest allowed raw count
 *   hw.j0.max 4000        highest allowed raw count
 *   ... j1 to j6, then hw.grip.* (scale in counts per metre)
 *
 * Every channel needs all six keys. There is no default for them, so a file that forgot one
 * fails to load instead of driving an arm with nominal numbers. The servo profile (register
 * addresses and byte order, keys hw.reg.* and hw.big_endian ...) has defaults for the proposed
 * servo class; see hw_cal.c. See host/hwemu/hw_cal.example for a complete file.
 */
#ifndef WFS_ARMDRV_HW_CAL_H
#define WFS_ARMDRV_HW_CAL_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "hw_proto.h"
#include "ipc.h"

#define HW_NCH      (WFS_ARM_NJOINTS + 1)     /* joints 0..N-1, then the gripper */
#define HW_CH_GRIP  (WFS_ARM_NJOINTS)

/* Servo counts and force scale. VERIFY ON HARDWARE: all three describe the servo model. */
/* Highest position count (a 12-bit servo). */
#define WFS_HW_RAW_FULL         4095      /* CONFIG-REQUEST: move to config.h */
/* The torque-limit value that means "full". */
#define WFS_HW_TORQUE_FULL_RAW  1000      /* CONFIG-REQUEST: move to config.h */
/* PLACEHOLDER: the gripper force at the full torque limit, N; measure it with a scale on
 * hardware day (checklist). */
#define WFS_HW_GRIP_FORCE_FULL_N 25.0     /* CONFIG-REQUEST: move to config.h */

/* Errors shared by hw_cal.c and hw_bus.c. 0 is success. */
typedef enum {
    HW_OK            = 0,
    HW_E_ARG         = -1,    /* NULL, wrong message header, bad size                  */
    HW_E_MODE        = -2,    /* only position mode exists on a position-servo arm     */
    HW_E_NONFINITE   = -3,    /* NaN or infinity in a command                          */
    HW_E_RANGE       = -4,    /* a count outside the calibrated range                  */
    HW_E_IO          = -5,    /* the write or read call failed                         */
    HW_E_NOSERVO     = -6,    /* a servo did not answer its ping                       */
    HW_E_REPLY       = -7,    /* a reply with a bad checksum, length, id or content    */
    HW_E_CAL         = -8,    /* the calibration file is incomplete or inconsistent    */
    HW_E_STATE       = -9,    /* the bus is not started, or is dead                    */
    HW_E_FAULT       = -10,   /* a servo reports an error                              */
    HW_E_LINK        = -11,   /* a servo did not answer this cycle                     */
    HW_E_TIMEOUT     = -12
} hw_err_e;

const char *hw_err_name(int err);

/* A bounded string builder. Files in this directory may not call the printf family (the
 * real-time-file contract), so reason texts are put together with these. Every append stops at
 * the capacity without a word and keeps the text NUL-terminated; a NULL buffer or a capacity of
 * 0 makes every call do nothing. */
typedef struct {
    char  *p;
    size_t cap;
    size_t n;
} hw_sb_t;

void hw_sb_init(hw_sb_t *s, char *p, size_t cap);
void hw_sb_add(hw_sb_t *s, const char *t);
void hw_sb_add_n(hw_sb_t *s, const char *t, size_t k);
void hw_sb_add_int(hw_sb_t *s, long v);          /* decimal, with a minus sign when negative */

typedef struct {
    uint8_t  big_endian;        /* byte order of two-byte registers                         */
    uint8_t  ack_writes;        /* servos answer a WRITE with a status frame (1 = yes)      */
    uint8_t  echo_tx;           /* the line echoes the host's own bytes back (1 = yes)      */
    uint8_t  reg_torque_enable; /* 1 byte                                                   */
    uint8_t  reg_accel;         /* 1 byte; 0 = the servo has none                           */
    uint8_t  reg_goal_pos;      /* 2 bytes                                                  */
    uint8_t  reg_goal_speed;    /* 2 bytes; 0 = none                                        */
    uint8_t  reg_torque_limit;  /* 2 bytes; 0 = none (the gripper force is then not limited) */
    uint8_t  reg_present;       /* 6 bytes: position, speed, load                           */
    uint8_t  speed_sign_bit;    /* sign bit of the speed field, 0 = unsigned                */
    uint8_t  load_sign_bit;     /* sign bit of the load field, 0 = unsigned                 */
    uint16_t raw_full;          /* highest position count                                   */
    uint16_t torque_full;       /* torque limit that means "full"                           */
} hw_profile_t;

typedef struct {
    uint8_t  id;                /* servo id, 1..HW_ID_MAX; 0 = not set                      */
    int8_t   dir;               /* +1 or -1                                                 */
    int32_t  zero_raw;          /* calibration offset: raw count at x = 0                   */
    double   raw_per_unit;      /* counts per rad (joint) or per m (gripper)                */
    int32_t  raw_min, raw_max;  /* the range the mechanics allow                            */
} hw_chan_cal_t;

typedef struct {
    hw_profile_t  prof;
    hw_chan_cal_t ch[HW_NCH];
    double        grip_force_full_n;   /* gripper force at the full torque limit            */
} hw_cal_set_t;

/* The profile of the proposed servo class, no channel set. */
void hw_cal_defaults(hw_cal_set_t *c);

/* Parse text (the conf.h format) over the defaults. Returns HW_OK, or HW_E_CAL with a short
 * sentence in why (empty when why is NULL). On failure *c is left half written: do not use it. */
int hw_cal_load(hw_cal_set_t *c, const char *text, size_t len, char *why, size_t why_sz);

/* Check a set that was built in code or loaded. Same return convention as hw_cal_load. */
int hw_cal_validate(const hw_cal_set_t *c, char *why, size_t why_sz);

/* SI to raw. HW_E_NONFINITE, or HW_E_RANGE when the count is outside [raw_min, raw_max]; *raw is
 * written only on HW_OK. */
int hw_cal_to_raw(const hw_chan_cal_t *ch, double x, int32_t *raw);
double hw_cal_from_raw(const hw_chan_cal_t *ch, int32_t raw);
/* A raw speed (counts per second, signed) as rad/s or m/s. */
double hw_cal_speed_from_raw(const hw_chan_cal_t *ch, int32_t raw_speed);

/* A whole position command to raw counts for every channel and the gripper torque limit.
 * Nothing is written to the outputs unless every part passes. HW_E_ARG for a wrong header,
 * HW_E_MODE for anything but position mode, HW_E_NONFINITE, HW_E_RANGE. A gripper force above
 * the gripper's full force is capped, a negative or non-finite one is refused. */
int hw_cal_cmd_to_raw(const hw_cal_set_t *c, const wfs_arm_cmd_t *cmd, int32_t raw[HW_NCH],
                      uint16_t *torque_limit_raw);

#endif /* WFS_ARMDRV_HW_CAL_H */
