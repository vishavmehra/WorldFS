/* qnx/supervisor/restart_policy.h -- how often the supervisor may restart one process (pure).
 *
 * Tier B of technical-doc 7.2 ("a supervisor process restarts vision"): a process that dies is
 * started again, a little later each time, and given up after WFS_SUP_RESTARTS_MAX deaths inside
 * WFS_SUP_WINDOW_S seconds. Giving up is tier C and is announced, never silent: the tree goes
 * stale (or answers EIO) and the operator sees it in `wfs status`.
 */
#ifndef WFS_HA_RESTART_POLICY_H
#define WFS_HA_RESTART_POLICY_H

#include <stdint.h>

#define WFS_SUP_RESTARTS_MAX   5           /* CONFIG-REQUEST: move to config.h */
#define WFS_SUP_WINDOW_S       60          /* CONFIG-REQUEST: move to config.h */
#define WFS_SUP_DELAY_STEP_MS  500         /* CONFIG-REQUEST: move to config.h */
#define WFS_SUP_DELAY_MAX_MS   4000        /* CONFIG-REQUEST: move to config.h */

typedef struct {
    uint64_t t_ns[WFS_SUP_RESTARTS_MAX];   /* the last restarts; 0 = unused slot */
    uint32_t head;
} sup_history_t;

/* The process died at now_ns. Returns the delay in milliseconds before it may be started again
 * (and records the restart), or -1 when it has died WFS_SUP_RESTARTS_MAX times inside the window
 * and must stay down. */
int sup_next_restart(sup_history_t *h, uint64_t now_ns);

#endif /* WFS_HA_RESTART_POLICY_H */
