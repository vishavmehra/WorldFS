/* qnx/ctrl/loop.h -- the 1 kHz loop's context. PROTECTED. UNVERIFIED DRAFT.
 *
 * Two threads share a loop_ctx_t: the real-time loop (loop.c) and the request thread (main.c).
 * They talk only through the atomic fields below, so the loop never waits for a message and
 * never takes a mutex (technical-doc 4.3, invariant I-6).
 */
#ifndef WFS_CTRL_LOOP_H
#define WFS_CTRL_LOOP_H

#include <stdatomic.h>
#include <stdint.h>

#include "ctrl_pulse.h"
#include "exec.h"
#include "ipc.h"
#include "shm.h"
#include "timing.h"

/* Stack the loop thread touches before its first tick, so no page fault happens later. */
#define WFS_CTRL_STACK_TOUCH_BYTES  65536    /* CONFIG-REQUEST: move to config.h */

typedef struct {
    /* Written by main.c before the loop thread starts; read-only afterwards. */
    int      pulse_chid;           /* channel that receives WFS_PULSE_TICK                  */
    int      arm_fd;               /* the arm device                                         */
    int      safety_coid;          /* heartbeat target                                       */
    uint32_t mode;                 /* WFS_ARM_MODE_POSITION or _TORQUE                       */
    const wfs_traj_buf_t *traj;    /* read-only mapping                                      */
    wfs_timing_t *timing;          /* shared lateness ring                                   */
    double   ns_per_cycle;         /* from the system page cycles-per-second value           */
    _Atomic uint64_t t_start_cycles; /* ClockCycles() taken just before the timer starts     */

    /* Mailbox from the request thread to the loop. */
    _Atomic uint32_t req_seq;      /* request thread: increments after filling slot, object  */
    _Atomic uint32_t req_slot;
    _Atomic uint32_t req_object;
    /* Taken by the request thread from ONE consistent scene snapshot before it bumps req_seq,
     * so the release store of req_seq orders them; the loop copies them once, when it takes the
     * request, and never asks the scene again during the move (grip.h). Plain doubles: no
     * atomic double is needed, and no scene read ever happens in the loop. */
    double   req_grip_n;           /* closing force for the held object, newtons             */
    double   req_mass_kg;          /* the held object's mass (torque-mode gravity term)      */
    _Atomic uint32_t ack_seq;      /* loop: copies req_seq when it has taken the request     */
    _Atomic uint32_t busy;         /* loop: 1 while a move runs                              */
    _Atomic int      tree_coid;    /* -1 until the request thread has connected              */
    _Atomic int      scene_coid;

    /* Counters the loop keeps; anyone may read them. */
    _Atomic uint32_t arm_read_errors;
    _Atomic uint32_t arm_write_errors;
    _Atomic uint32_t pulse_errors;

    exec_t exec;                   /* loop-private */
    double move_grip_n;            /* loop-private: req_grip_n of the move that is running   */
    double move_mass_kg;           /* loop-private: req_mass_kg of that move                 */
} loop_ctx_t;

/* Thread body of the loop. Never returns. */
void *loop_thread(void *arg);

#endif /* WFS_CTRL_LOOP_H */
