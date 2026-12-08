/* qnx/tree/queue_logic.c -- move queue state machine (pure; see queue_logic.h). */
#include "queue_logic.h"

#include <stddef.h>

static int find_idx(const wfs_queue_t *q, uint32_t id) {
    for (int i = 0; id != 0 && i < WFS_QUEUE_MAX; i++) {
        if (q->job[i].id == id) {
            return i;
        }
    }
    return -1;
}

void queue_init(wfs_queue_t *q) {
    for (size_t i = 0; i < WFS_QUEUE_MAX; i++) {
        q->job[i] = (queue_job_t){ 0 };
    }
    q->next_id = 1;
    q->next_seq = 0;
    q->readers = 0;
}

/* The next job id. 0 means a free slot, so it is never handed out: after 2^32 submissions the
 * counter wraps (SEC-29) and a job given id 0 would lose its reply. An id a live job still holds
 * is skipped too. At most WFS_QUEUE_MAX ids are live, so the loop ends within that many steps. */
static uint32_t fresh_id(wfs_queue_t *q) {
    for (;;) {
        uint32_t id = q->next_id++;
        if (id != 0 && find_idx(q, id) < 0) {
            return id;
        }
    }
}

int queue_submit(wfs_queue_t *q, int64_t client, int prio, uint32_t object_id, uint32_t *job_id) {
    if (job_id == NULL) {
        return QUEUE_E_ARG;
    }
    for (size_t i = 0; i < WFS_QUEUE_MAX; i++) {
        if (q->job[i].id == 0) {
            q->job[i] = (queue_job_t){ .id = fresh_id(q), .state = JOB_PARKED, .prio = prio,
                                       .seq = q->next_seq++, .object_id = object_id,
                                       .client = client };
            *job_id = q->job[i].id;
            return 0;
        }
    }
    return QUEUE_E_FULL;
}

uint32_t queue_next(const wfs_queue_t *q) {
    const queue_job_t *best = NULL;

    for (size_t i = 0; i < WFS_QUEUE_MAX; i++) {
        const queue_job_t *j = &q->job[i];
        if (j->id == 0) {
            continue;
        }
        if (j->state != JOB_PARKED) {
            return 0;                     /* one move at a time (FS-114) */
        }
        if (best == NULL || j->prio > best->prio || (j->prio == best->prio && j->seq < best->seq)) {
            best = j;
        }
    }
    return best != NULL ? best->id : 0;
}

int queue_advance(wfs_queue_t *q, uint32_t job_id, job_state_e to) {
    int ix = find_idx(q, job_id);
    queue_job_t *j = ix < 0 ? NULL : &q->job[ix];

    if (j == NULL) {
        return QUEUE_E_NOJOB;
    }
    if (to != JOB_PLANNING && to != JOB_MOVING && to != JOB_VERIFYING) {
        return QUEUE_E_STATE;
    }
    if ((int)to != (int)j->state + 1) {   /* exactly the next step */
        return QUEUE_E_STATE;
    }
    j->state = (uint8_t)to;
    return 0;
}

int queue_finish(wfs_queue_t *q, uint32_t job_id, job_state_e terminal, int errnum,
                 queue_reply_t *reply) {
    int ix = find_idx(q, job_id);
    queue_job_t *j = ix < 0 ? NULL : &q->job[ix];

    if (j == NULL) {
        return QUEUE_E_NOJOB;             /* never existed, or it was already replied to */
    }
    if (terminal != JOB_DONE && terminal != JOB_REFUSED && terminal != JOB_FAILED
        && terminal != JOB_CANCELLED) {
        return QUEUE_E_ARG;
    }
    if ((terminal == JOB_DONE) != (errnum == 0)) {
        return QUEUE_E_ARG;               /* done means 0; every other end carries an errno */
    }
    if (terminal == JOB_DONE && j->state != JOB_VERIFYING) {
        return QUEUE_E_STATE;             /* I-1: never ok before verification */
    }
    if (j->orphaned == 0) {
        if (reply == NULL) {
            return QUEUE_E_ARG;           /* checked before the slot is consumed */
        }
        *reply = (queue_reply_t){ .client = j->client, .errnum = errnum, .job_id = j->id };
    }
    int rc = j->orphaned ? QUEUE_NO_REPLY : QUEUE_REPLY;
    *j = (queue_job_t){ 0 };              /* the reply slot is consumed; the id is gone for good */
    return rc;
}

int queue_orphan(wfs_queue_t *q, uint32_t job_id) {
    int ix = find_idx(q, job_id);
    queue_job_t *j = ix < 0 ? NULL : &q->job[ix];

    if (j == NULL) {
        return QUEUE_E_NOJOB;
    }
    j->orphaned = 1;
    return 0;
}

job_state_e queue_state(const wfs_queue_t *q, uint32_t job_id) {
    int ix = find_idx(q, job_id);
    const queue_job_t *j = ix < 0 ? NULL : &q->job[ix];
    return j == NULL ? JOB_NONE : (job_state_e)j->state;
}

uint32_t queue_find_object(const wfs_queue_t *q, uint32_t object_id) {
    for (size_t i = 0; object_id != 0 && i < WFS_QUEUE_MAX; i++) {
        if (q->job[i].id != 0 && q->job[i].object_id == object_id) {
            return q->job[i].id;
        }
    }
    return 0;
}

int queue_live(const wfs_queue_t *q) {
    int n = 0;
    for (size_t i = 0; i < WFS_QUEUE_MAX; i++) {
        n += q->job[i].id != 0;
    }
    return n;
}

int queue_waiting(const wfs_queue_t *q) {
    int n = 0;
    for (size_t i = 0; i < WFS_QUEUE_MAX; i++) {
        n += q->job[i].id != 0 && q->job[i].state == JOB_PARKED;
    }
    return n;
}

int queue_reader_park(wfs_queue_t *q) {
    if (q->readers >= WFS_PARKED_MAX) {
        return QUEUE_E_FULL;
    }
    q->readers++;
    return 0;
}

int queue_reader_unpark(wfs_queue_t *q) {
    if (q->readers == 0) {
        return QUEUE_E_STATE;
    }
    q->readers--;
    return 0;
}
