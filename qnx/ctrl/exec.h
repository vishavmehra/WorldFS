/* qnx/ctrl/exec.h -- sequencer of one trajectory execution (pure).
 *
 * Decides, tick by tick, which trajectory sample the loop commands: the hold sample while idle,
 * the samples of the active slot while running, the last sample while settling. It also decides
 * when the move is over and why. All the QNX work (pulses, shared memory, the device) stays in
 * loop.c; this file only reads the state it is given.
 */
#ifndef WFS_CTRL_EXEC_H
#define WFS_CTRL_EXEC_H

#include <stdint.h>

#include "ipc.h"
#include "shm.h"

typedef enum { EXEC_IDLE = 0, EXEC_RUNNING, EXEC_SETTLING } exec_phase_e;

typedef struct {
    exec_phase_e phase;
    const wfs_traj_slot_t *slot;       /* valid while not idle */
    uint32_t k;                        /* next sample index */
    uint32_t settle_left;              /* ticks of holding the last sample still to go */
    uint32_t object_id;
    int held;                          /* gripper contact seen while running; while set the loop
                                        * gives law_compute the held object's mass */
    wfs_traj_sample_t hold;            /* what to command while idle */
    int have_hold;                     /* 0 until a state with finite numbers has been seen */
    int hold_unfit;                    /* the hold was taken from a braked or faulted state: take
                                        * it again from the first state that is neither */
    wfs_traj_sample_t out;             /* the sample returned while running: want, slewed */
    double prev_q[WFS_ARM_NJOINTS];    /* what the last tick commanded: the slew starts here */
    int have_prev;
} exec_t;

/* What happened on this tick. finished: send WFS_PULSE_EXEC_DONE with result. hold_pulse: if
 * non-zero, send WFS_PULSE_HOLD with this value (held bit | object id, or the id alone for
 * released). */
typedef struct {
    int finished;
    uint32_t result;                   /* WFS_EXEC_* */
    uint32_t object_id;
    int hold_changed;
    uint32_t hold_value;
} exec_event_t;

void exec_init(exec_t *e);

/* Start running slot. 0, EBUSY when a move is already running, or EINVAL for an empty slot. */
int exec_begin(exec_t *e, const wfs_traj_slot_t *slot, uint32_t object_id);

/* One tick. s is the state just read. Returns the sample to command, never NULL. ev is filled
 * on every call. A state with a NaN or an infinity ends a running move with WFS_EXEC_FAULT; the
 * hold is then taken from the first later state that is sound (law_compute holds the previous
 * command meanwhile). No clock is read: the tick count is the time. */
const wfs_traj_sample_t *exec_step(exec_t *e, const wfs_arm_state_t *s, exec_event_t *ev);

#endif /* WFS_CTRL_EXEC_H */
