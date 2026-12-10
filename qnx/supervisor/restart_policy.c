/* qnx/supervisor/restart_policy.c -- see restart_policy.h. Pure. */
#include "restart_policy.h"

int sup_next_restart(sup_history_t *h, uint64_t now_ns) {
    uint64_t window = (uint64_t)WFS_SUP_WINDOW_S * 1000000000ULL;
    int recent = 0;
    for (int i = 0; i < WFS_SUP_RESTARTS_MAX; i++) {
        if (h->t_ns[i] != 0 && now_ns < h->t_ns[i] + window) recent++;
    }
    if (recent >= WFS_SUP_RESTARTS_MAX) return -1;       /* tier C: stays down */
    h->t_ns[h->head] = now_ns == 0 ? 1 : now_ns;
    h->head = (h->head + 1u) % WFS_SUP_RESTARTS_MAX;
    int delay = WFS_SUP_DELAY_STEP_MS * (1 + recent);
    return delay > WFS_SUP_DELAY_MAX_MS ? WFS_SUP_DELAY_MAX_MS : delay;
}
