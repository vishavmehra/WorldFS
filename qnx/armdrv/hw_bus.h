/* qnx/armdrv/hw_bus.h -- the policy of the servo bus: start-up, one cycle, fail-safe (pure).
 *
 * P1-13 hardware back end, between the frames (hw_proto.h) and the QNX glue (hw_backend.c). It
 * does its I/O only through the four function pointers of hw_io_t, so the same code runs against
 * the real serial port on the target and against the emulated board on the host. No QNX header,
 * no OS call, no allocation, no printf. NEW FILE beside the PROTECTED qnx/armdrv/ files.
 *
 * What it guarantees (each one has a test):
 *  - Motion is never sent on garbage. A command that is not a finite position command inside the
 *    calibrated range is refused before one byte reaches the line (hw_bus_set_goal).
 *  - Start-up does not jump the arm. Before torque goes on, the goal of every servo is set to
 *    where that servo already is and read back to prove it; a servo that does not answer,
 *    answers with an error, sits outside its calibrated range or did not take the goal stops the
 *    start-up with torque still off.
 *  - A damaged or missing reply is never turned into state. A cycle with any bad channel
 *    publishes nothing, so the state ages and the driver's link watchdog (WFS_ARM_LINK_TIMEOUT_MS)
 *    raises the fault; no goals are sent in the cycle after a bad one.
 *  - A servo that reports an error byte latches the bus in HW_BUS_FAULT: no more goals, and the
 *    state carries WFS_ARM_F_FAULT.
 *  - WFS_HW_FAIL_MAX bad cycles in a row make the bus HW_BUS_DEAD: it does nothing until
 *    hw_bus_start succeeds again. The servos keep holding their last goal with torque on, which
 *    is the safe stop for an arm that gravity would otherwise drop. A physical stop is still
 *    required on real hardware (decision D-17).
 *
 * Nothing here has run on real servos: "emulated device, host".
 */
#ifndef WFS_ARMDRV_HW_BUS_H
#define WFS_ARMDRV_HW_BUS_H

#include <stddef.h>
#include <stdint.h>

#include "hw_cal.h"
#include "hw_proto.h"

/* Tunables. Each is a CONFIG-REQUEST: this module may not edit config.h. */
/* One reply must start within this long of the request leaving the wire. */
#define WFS_HW_REPLY_TIMEOUT_US     2000   /* CONFIG-REQUEST: move to config.h */
/* Bad cycles in a row, for any one servo, before the bus is declared dead. */
#define WFS_HW_FAIL_MAX             5      /* CONFIG-REQUEST: move to config.h */
/* Start-up accepts a servo this many counts outside [raw_min, raw_max]. */
#define WFS_HW_START_MARGIN_RAW     60     /* CONFIG-REQUEST: move to config.h */
/* Start-up: a goal register may differ from the position by this many counts, no more. */
#define WFS_HW_GOAL_VERIFY_RAW      3      /* CONFIG-REQUEST: move to config.h */
/* PLACEHOLDER: the servo acceleration setting; tune it on hardware. */
#define WFS_HW_ACCEL_RAW            50     /* CONFIG-REQUEST: move to config.h */
/* The gripper's rated closing speed, m/s: the plant's GRIP_V_MAX. */
#define WFS_HW_GRIP_V_MAX_M_S       0.10   /* CONFIG-REQUEST: move to config.h */
/* PLACEHOLDER: a stalled gripper reads at least this fraction of the torque limit it was last
 * given as load. A fraction, not a count, so a gentle grip (low limit) is seen as well as a firm
 * one. Measure it on hardware. */
#define WFS_HW_GRIP_CONTACT_LOAD_FRAC 0.25 /* CONFIG-REQUEST: move to config.h */
/* PLACEHOLDER: speed below which a closing gripper counts as stalled; measure it. */
#define WFS_HW_GRIP_STALL_SPEED_RAW 15     /* CONFIG-REQUEST: move to config.h */
/* The gripper counts as closing when its target is this much below its opening, m. */
#define WFS_HW_GRIP_CLOSE_TOL_M     0.002  /* CONFIG-REQUEST: move to config.h */

typedef struct {
    void *ctx;
    /* Bytes written (n), or < 0 on error. May block briefly; never for the reply. */
    int (*write)(void *ctx, const uint8_t *buf, size_t n);
    /* Wait up to timeout_us for input, then return what is there: > 0 bytes, 0 for a timeout,
     * < 0 on error. May return fewer bytes than a frame: the decoder takes any split. */
    int (*read)(void *ctx, uint8_t *buf, size_t cap, uint32_t timeout_us);
    uint64_t (*now_ns)(void *ctx);
    /* Throw away input that has arrived and was not asked for. May be NULL. */
    void (*drain)(void *ctx);
} hw_io_t;

typedef enum {
    HW_BUS_NEW = 0,   /* not started: no goals, no state                                */
    HW_BUS_READY,     /* torque on, goals flow                                          */
    HW_BUS_FAULT,     /* a servo reported an error: reading continues, goals stopped    */
    HW_BUS_DEAD       /* too many bad cycles in a row: idle until hw_bus_start succeeds */
} hw_bus_state_e;

typedef struct {
    uint32_t cycles, timeouts, bad_replies, io_errors, refused, servo_faults;
} hw_bus_stats_t;

typedef struct {
    hw_io_t        io;
    hw_cal_set_t   cal;
    hw_parser_t    parser;
    hw_bus_state_e state;
    int            bad_ch;                 /* channel behind the last start-up failure, else -1 */
    int32_t        pos_raw[HW_NCH], speed_raw[HW_NCH], load_raw[HW_NCH];
    uint8_t        servo_err[HW_NCH];
    int32_t        goal_raw[HW_NCH];
    double         grip_cmd_m;
    uint16_t       torque_goal, torque_sent;
    uint32_t       tick;                   /* tick of the last accepted command */
    uint32_t       fail_run[HW_NCH];       /* bad reads in a row, per channel */
    int            have_goal, last_ok;
    hw_bus_stats_t st;
} hw_bus_t;

void hw_bus_init(hw_bus_t *b, const hw_io_t *io, const hw_cal_set_t *cal);

/* Handshake and torque-on, in the safe order described above. HW_OK leaves the bus HW_BUS_READY
 * with no goal pending. A failure returns HW_E_NOSERVO, HW_E_RANGE, HW_E_FAULT, HW_E_REPLY or
 * HW_E_IO, names the channel in b->bad_ch, and leaves the state HW_BUS_NEW. Takes time (one
 * exchange per servo, several times over): call it before the cycle thread runs. */
int hw_bus_start(hw_bus_t *b);

/* Take a position command as the next goal. Pure: it does no I/O, and on any error the goal in
 * force is unchanged and nothing is sent. Returns HW_OK, or HW_E_ARG, HW_E_MODE,
 * HW_E_NONFINITE, HW_E_RANGE (see hw_cal_cmd_to_raw), or HW_E_STATE / HW_E_FAULT when the bus
 * cannot take motion. */
int hw_bus_set_goal(hw_bus_t *b, const wfs_arm_cmd_t *cmd);

/* One bus cycle: send the goal (only when the last cycle was clean), read every servo. HW_OK
 * means *out is a fresh state. HW_E_LINK means a servo did not give a good reply: *out is not
 * touched. HW_E_STATE means the bus is not running. */
int hw_bus_cycle(hw_bus_t *b, wfs_arm_state_t *out);

/* Bytes one cycle puts on the wire at most (requests plus replies), for the timing budget:
 * wire time = bytes * 10 bits / baud. Pure arithmetic on the profile. */
size_t hw_bus_cycle_bytes(void);

#endif /* WFS_ARMDRV_HW_BUS_H */
