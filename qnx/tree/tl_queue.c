/* qnx/tree/tl_queue.c -- the move queue of the tree glue: tickets over queue_logic.c (pure).
 *
 * A ticket is a job id. The glue walks its job through parked, planning, moving and verifying
 * (FS-114: only one job leaves parked while another is past it) and ends it once. Whoever holds
 * the tree context lock calls these; nothing here locks, allocates or reads a clock.
 */
#include <string.h>

#include "tree_api.h"

void tl_queue_init(tl_queue_t *q) {
    queue_init(&q->q);
}

uint32_t tl_queue_enter(tl_queue_t *q, int prio, uint32_t object_id, int64_t client) {
    uint32_t job = 0;
    return queue_submit(&q->q, client, prio, object_id, &job) == 0 ? job : 0u;
}

int tl_queue_is_next(const tl_queue_t *q, uint32_t ticket) {
    return ticket != 0 && queue_next(&q->q) == ticket;
}

int tl_queue_step(tl_queue_t *q, uint32_t ticket, job_state_e to) {
    return queue_advance(&q->q, ticket, to);
}

int tl_queue_end(tl_queue_t *q, uint32_t ticket, job_state_e terminal, int err) {
    queue_reply_t reply;
    /* done has errnum 0 and every other end has an errno (queue_logic.h): the errno decides. */
    job_state_e end = err == 0 ? JOB_DONE : (terminal == JOB_DONE ? JOB_FAILED : terminal);
    return queue_finish(&q->q, ticket, end, err, &reply);
}

int tl_queue_orphan_client(tl_queue_t *q, int64_t client) {
    if (client == 0) {
        return 0;
    }
    for (int i = 0; i < WFS_QUEUE_MAX; i++) {
        if (q->q.job[i].id != 0 && q->q.job[i].client == client) {
            return queue_orphan(&q->q, q->q.job[i].id) == 0;
        }
    }
    return 0;
}

int tl_queue_is_orphan(const tl_queue_t *q, uint32_t ticket) {
    for (int i = 0; ticket != 0 && i < WFS_QUEUE_MAX; i++) {
        if (q->q.job[i].id == ticket) {
            return q->q.job[i].orphaned != 0;
        }
    }
    return 0;
}

uint32_t tl_queue_length(const tl_queue_t *q) {
    int n = queue_waiting(&q->q);
    return n > 0 ? (uint32_t)n : 0u;
}
