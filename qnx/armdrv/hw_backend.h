/* qnx/armdrv/hw_backend.h -- serial servo back end of wfs-armdrv (P1-13). UNVERIFIED DRAFT.
 *
 * QNX glue, layer (b): thin. The frames are hw_proto.h, the calibration hw_cal.h and the whole
 * policy hw_bus.h, all pure and tested on the host; this file only opens the serial port, wraps
 * poll/read/write in the four function pointers of hw_io_t, and runs the bus cycle on its own
 * thread so the resource-manager thread never waits on the line. The thread is paced by a QNX
 * timer pulse on its own channel (no sleep call: this directory is under the real-time-file
 * contract, tests/contracts/c_rt_forbidden_calls.sh).
 *
 * It offers the SAME interface as sim_backend.h (the UDP link to the plant), function for
 * function, so swapping simulation for hardware changes one back end (architecture P7, 8.4):
 *
 *   sim_backend_now_ns    -> hw_backend_now_ns
 *   sim_backend_open      -> hw_backend_open     (a serial port and a calibration file instead
 *                                                 of a plant address and two ports)
 *   sim_backend_send_cmd  -> hw_backend_send_cmd (-1 = refused; the caller answers EIO)
 *   sim_backend_latest    -> hw_backend_latest
 *   sim_backend_close     -> hw_backend_close
 *
 * Differences the caller must know:
 *  - Only WFS_ARM_MODE_POSITION exists: servos take position goals. A torque command is refused.
 *    The controller must run in position mode on the real arm (decision D-31).
 *  - There is no loopback; the emulated board of host/hwemu/ plays that part on the host.
 *  - hw_backend_restart() lets the driver's ENABLE handler clear a servo fault or revive a dead
 *    bus; the bus restarts by itself only after a dead link, never after a servo fault.
 *
 * Nothing here has run on a real serial port or on QNX: every call marked VERIFY IN QNX 8.0
 * still has to be confirmed on a real build. The serial line speed and raw mode are set by the
 * hardware-day runbook (stty or the serial driver's options), not in this code, because
 * <termios.h> is not on the include allowlist of tools/check_includes.sh. The start-up ping
 * catches a port that is wrongly set.
 */
#ifndef WFS_HW_BACKEND_H
#define WFS_HW_BACKEND_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>

#include "hw_bus.h"
#include "ipc.h"

/* Defaults a runbook may override. Each is a CONFIG-REQUEST. */
#define WFS_HW_TTY_DEFAULT      "/dev/ser1"           /* CONFIG-REQUEST: move to config.h */
#define WFS_HW_CAL_DEFAULT      "/etc/worldfs-hw.cal" /* CONFIG-REQUEST: move to config.h */
/* The line speed the runbook sets. About 1 Mbit/s is needed to keep the state fresher than
 * WFS_ARM_LINK_TIMEOUT_MS: see hw_bus_cycle_bytes. */
#define WFS_HW_BAUD             1000000               /* CONFIG-REQUEST: move to config.h */
/* Start of one bus cycle to the start of the next, microseconds. */
#define WFS_HW_BUS_PERIOD_US    5000                  /* CONFIG-REQUEST: move to config.h */
/* Wait between start-up attempts after a dead link, milliseconds. */
#define WFS_HW_RESTART_MS       500                   /* CONFIG-REQUEST: move to config.h */
/* The calibration file must fit this many bytes. */
#define WFS_HW_CAL_MAX_BYTES    4096                  /* CONFIG-REQUEST: move to config.h */

typedef struct {
    int fd;
    pthread_t th;
    atomic_int run;
    atomic_int want_restart;          /* set by hw_backend_restart                           */
    atomic_int bus_state;             /* hw_bus_state_e, published by the thread             */
    atomic_uint seq_state;            /* odd while the thread writes state                   */
    atomic_uint seq_cmd;              /* odd while send_cmd writes cmd                       */
    atomic_ullong t_rx_ns;            /* time of the last good cycle; 0 = none yet           */
    int chid;                         /* the bus thread's own channel for its timer pulses   */
    int coid;                         /* connection the timer's pulse event names            */
    timer_t timer;                    /* one-shot, re-armed for each cycle start             */
    wfs_arm_state_t state;
    wfs_arm_cmd_t cmd;
    hw_cal_set_t cal;                 /* read-only after open: send_cmd checks against it    */
    hw_bus_t bus;                     /* touched by the thread only, once it runs            */
} hw_backend_t;

uint64_t hw_backend_now_ns(void);

/* Read the calibration at cal_path, open the serial port at tty_path (already set to the bus
 * speed, raw mode), run the safe start-up of hw_bus_start, read the first state, make the bus
 * timer and start the thread.
 *
 * Returns 0, or a negative hw_err_e (hw_cal.h) after cleaning up everything it made. It prints
 * nothing: a sentence that says what failed is put in why (why_sz bytes, empty on success, may be
 * NULL), for the caller to print at start-up with its own prefix, for example
 * "wfs-armdrv: <why>". The reasons are "cannot read the calibration file <path>",
 * "calibration <path>: <reason>", "cannot open the serial port <path>",
 * "servo bus: <error> (channel <n>)", "servo bus: no state after start-up", "cannot make the bus
 * timer and its channel" and "cannot start the bus thread". */
int hw_backend_open(hw_backend_t *b, const char *tty_path, const char *cal_path, char *why,
                    size_t why_sz);

/* Check a command against the calibration and hand it to the bus thread. Never waits. 0, or -1
 * when it is refused: not a finite position command in range, or the bus is not READY. */
int hw_backend_send_cmd(hw_backend_t *b, const wfs_arm_cmd_t *cmd);

/* Copy of the latest state. -1 before the first one; else 0 and *age_ms is how old it is. */
int hw_backend_latest(hw_backend_t *b, wfs_arm_state_t *out, uint32_t *age_ms);

/* Ask the thread to run the start-up again (clears a servo fault if the servos agree). */
void hw_backend_restart(hw_backend_t *b);

/* Stop the thread and close the port. Torque stays on and the servos hold their last goal. */
void hw_backend_close(hw_backend_t *b);

#endif /* WFS_HW_BACKEND_H */
