/* qnx/ctrl/loop.c -- the 1 kHz control loop. PROTECTED. UNVERIFIED DRAFT.
 *
 * Rules (technical-doc 5.16, constraints I-6): no allocation, no formatted output, no lock,
 * no file or console work, no blocking message to a process slower than this one, no loop whose
 * length depends on the scene. Every tick does a fixed amount of work. The contract test
 * c_rt_forbidden_calls greps this whole file, comments included.
 */
#include <errno.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <unistd.h>

#include "law.h"
#include "loop.h"

/* Pulse priority: take the sender's. */
// VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsendpulse.html)
// Docs for MsgSendPulse(): "The priority to use for the pulse, or -1 to use the priority of the
// calling thread." That page does not name SIGEV_PULSE_PRIO_INHERIT, and no fetched page gives
// its value, so the documented -1 is used here (SIGEV_PULSE_INIT is where the constant is named).
/* pure constant: the pulse takes the sending thread's priority (no value to tune) */
#define WFS_CTRL_LOOP_PULSE_PRIO  (-1)

static void touch_stack(void) {
    volatile unsigned char pad[WFS_CTRL_STACK_TOUCH_BYTES];
    for (uint32_t i = 0; i < sizeof pad; i += 512) pad[i] = 0;
}

static void notify(int coid, int code, int value, _Atomic uint32_t *errors) {
    if (coid < 0) return;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsendpulse.html)
    // Docs: "send a short, nonblocking message"; blocking states: "None".
    if (MsgSendPulse(coid, WFS_CTRL_LOOP_PULSE_PRIO, code, value) == -1) {
        atomic_fetch_add_explicit(errors, 1, memory_order_relaxed);
    }
}

/* Take a pending request from the mailbox, if any. */
static void take_request(loop_ctx_t *c, uint32_t *seen_seq) {
    uint32_t rs = atomic_load_explicit(&c->req_seq, memory_order_acquire);
    if (rs == *seen_seq) return;
    *seen_seq = rs;
    uint32_t slot = atomic_load_explicit(&c->req_slot, memory_order_relaxed) % WFS_TRAJ_SLOTS;
    uint32_t obj = atomic_load_explicit(&c->req_object, memory_order_relaxed);
    /* Once per move (grip.h): the request thread filled these before its release store of
     * req_seq, which the acquire load above pairs with. */
    c->move_grip_n = c->req_grip_n;
    c->move_mass_kg = c->req_mass_kg;
    if (exec_begin(&c->exec, &c->traj->slot[slot], obj) == 0) {
        atomic_store_explicit(&c->busy, 1, memory_order_release);
    } else {
        notify(atomic_load(&c->tree_coid), WFS_PULSE_EXEC_DONE, WFS_EXEC_FAULT,
               &c->pulse_errors);
    }
    atomic_store_explicit(&c->ack_seq, rs, memory_order_release);
}

static void send_events(loop_ctx_t *c, const exec_event_t *ev) {
    if (ev->hold_changed) {
        notify(atomic_load(&c->scene_coid), WFS_PULSE_HOLD, (int)ev->hold_value,
               &c->pulse_errors);
    }
    if (ev->finished) {
        atomic_store_explicit(&c->busy, 0, memory_order_release);
        notify(atomic_load(&c->tree_coid), WFS_PULSE_EXEC_DONE, (int)ev->result,
               &c->pulse_errors);
    }
}

void *loop_thread(void *arg) {
    loop_ctx_t *c = arg;
    struct _pulse pulse;
    wfs_arm_state_t st;
    wfs_arm_cmd_t cmd, prev;
    exec_event_t ev;
    int have_prev = 0;
    uint32_t tick = 0, seen_seq = 0;
    const uint64_t period_ns = (uint64_t)WFS_CTRL_PERIOD_US * 1000ULL;

    exec_init(&c->exec);
    /* Before the first move: the normal closing force, never 0 (a force of 0 lets go). */
    c->move_grip_n = WFS_ARM_GRIP_FORCE_N;
    c->move_mass_kg = 0.0;
    touch_stack();
    for (;;) {
        // VERIFY IN QNX 8.0: MsgReceivePulse() on a channel that only gets timer pulses
        if (MsgReceivePulse(c->pulse_chid, &pulse, sizeof pulse, NULL) == -1) continue;
        if (pulse.code != WFS_PULSE_TICK) continue;

        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clockcycles.html): ClockCycles() is monotonic across cores, and cycles-per-second
        // from the system page is exact under QEMU (U-05)
        uint64_t t0 = ClockCycles();
        double since = (double)(t0 - atomic_load(&c->t_start_cycles)) * c->ns_per_cycle;
        uint64_t now_ns = since > 0.0 ? (uint64_t)since : 0;
        uint64_t due_ns = ((uint64_t)tick + 1) * period_ns;     /* from the start: no drift */
        uint64_t late_ns = now_ns > due_ns ? now_ns - due_ns : 0;

        take_request(c, &seen_seq);

        // VERIFY IN QNX 8.0: read() on the arm device is one bounded message to wfs-armdrv,
        // which runs at a higher priority than this thread
        if (read(c->arm_fd, &st, sizeof st) == (ssize_t)sizeof st) {
            const wfs_traj_sample_t *want = exec_step(&c->exec, &st, &ev);
            /* The payload is passed only while the gripper has contact (exec.held). */
            const law_payload_t held = { c->move_mass_kg, { 0.0, 0.0, 0.0 } };
            int rc = law_compute(&st, want, c->mode, tick, have_prev ? &prev : NULL,
                                 c->exec.held ? &held : NULL, c->move_grip_n, &cmd);
            if (rc == 2) {
                /* No safe command exists (law.h): send NOTHING this tick, never store cmd as
                 * prev, and tell wfs-safety, which owns the stop. */
                notify(c->safety_coid, WFS_PULSE_CTRL_FAULT, (int)tick, &c->pulse_errors);
            // VERIFY IN QNX 8.0: write() on the arm device, same bound as the read
            } else if (write(c->arm_fd, &cmd, sizeof cmd) == (ssize_t)sizeof cmd) {
                prev = cmd;                      /* rc 0, or rc 1 (hold: cmd repeats prev) */
                have_prev = 1;
            } else {
                atomic_fetch_add_explicit(&c->arm_write_errors, 1, memory_order_relaxed);
            }
            send_events(c, &ev);
        } else {
            atomic_fetch_add_explicit(&c->arm_read_errors, 1, memory_order_relaxed);
        }

        if (tick % WFS_CTRL_HEARTBEAT_TICKS == 0) {
            notify(c->safety_coid, WFS_PULSE_HEARTBEAT, (int)tick, &c->pulse_errors);
        }

        double work = (double)(ClockCycles() - t0) * c->ns_per_cycle;
        timing_record(c->timing, late_ns, (uint64_t)work);
        tick++;
    }
    return NULL;
}
