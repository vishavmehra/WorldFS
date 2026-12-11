/* qnx/armdrv/arm_link.h -- the arm link of wfs-armdrv: the plant over UDP, or the serial servos.
 * PROTECTED (armdrv). UNVERIFIED.
 *
 * main.c opens one of the two back ends at start-up and sets hw; io.c then talks to the arm only
 * through the calls below, so no handler knows which one it has. Both back ends have the same
 * contract (see hw_backend.h): send_cmd never waits and returns -1 when it refuses, latest copies
 * the newest state and says how old it is.
 *
 * ENABLE has one extra step on the servos. A servo that reported an error stays latched until the
 * start-up is run again, and so does a bus that went dead; arm_link_enable does that, but only
 * when the arm shows it needs it: a healthy bus is left alone, because the start-up takes the
 * state's age past WFS_ARM_LINK_TIMEOUT_MS and wfs-safety would see that as a fault.
 */
#ifndef WFS_ARM_LINK_H
#define WFS_ARM_LINK_H

#include <stdint.h>

#include "config.h"
#include "hw_backend.h"
#include "ipc.h"
#include "sim_backend.h"

typedef struct {
    int           hw;       /* 1: the serial servos (hwb), 0: the plant, or loopback (sim)   */
    sim_backend_t sim;
    hw_backend_t  hwb;
} arm_link_t;

static inline int arm_link_send_cmd(arm_link_t *l, const wfs_arm_cmd_t *cmd) {
    return l->hw ? hw_backend_send_cmd(&l->hwb, cmd) : sim_backend_send_cmd(&l->sim, cmd);
}

static inline int arm_link_latest(arm_link_t *l, wfs_arm_state_t *out, uint32_t *age_ms) {
    return l->hw ? hw_backend_latest(&l->hwb, out, age_ms)
                 : sim_backend_latest(&l->sim, out, age_ms);
}

/* How old the state may be before it counts as a fault: the servos' limit on the serial back end,
 * the plant's (a UDP hop, WFS_ARM_SIM_LINK_TIMEOUT_MS) on the other. */
static inline uint32_t arm_link_timeout_ms(const arm_link_t *l) {
    return l->hw ? WFS_ARM_LINK_TIMEOUT_MS : WFS_ARM_SIM_LINK_TIMEOUT_MS;
}

/* The ENABLE handler calls this. Nothing to do for the plant. */
static inline void arm_link_enable(arm_link_t *l) {
    wfs_arm_state_t st;
    uint32_t age_ms = 0;
    if (!l->hw) return;
    if (hw_backend_latest(&l->hwb, &st, &age_ms) != 0 || age_ms > WFS_ARM_LINK_TIMEOUT_MS ||
        (st.flags & WFS_ARM_F_FAULT) != 0) {
        hw_backend_restart(&l->hwb);
    }
}

#endif /* WFS_ARM_LINK_H */
