// SOURCES: qnx/tree/queue_logic.c
/* tests/unit/test_tree_queue.c -- queue capacity, order and bookkeeping (FS-114, FS-115).
 * The exactly-once reply rule has its own contract test, c_reply_once. */
#include <errno.h>

#include "../../qnx/tree/queue_logic.h"
#include "ut.h"

static void test_capacity(void) {
    wfs_queue_t q;
    uint32_t id[WFS_QUEUE_MAX + 1];
    queue_reply_t r;

    queue_init(&q);
    for (int i = 0; i < WFS_QUEUE_MAX; i++) {
        CHECK_EQ_INT(queue_submit(&q, 100 + i, 0, 0, &id[i]), 0);
    }
    CHECK_EQ_INT(queue_live(&q), WFS_QUEUE_MAX);
    CHECK_EQ_INT(queue_waiting(&q), WFS_QUEUE_MAX);
    CHECK_EQ_INT(queue_submit(&q, 999, 0, 0, &id[WFS_QUEUE_MAX]), QUEUE_E_FULL);   /* queue full */
    /* One job ends: one place opens, and only one. */
    CHECK_EQ_INT(queue_finish(&q, id[5], JOB_REFUSED, EBUSY, &r), QUEUE_REPLY);
    CHECK_EQ_INT(queue_submit(&q, 999, 0, 0, &id[WFS_QUEUE_MAX]), 0);
    CHECK_EQ_INT(queue_submit(&q, 998, 0, 0, &id[5]), QUEUE_E_FULL);
    CHECK(id[WFS_QUEUE_MAX] > id[WFS_QUEUE_MAX - 1]);                                 /* ids grow */
}

static void test_order(void) {
    wfs_queue_t q;
    uint32_t a, b, c, d;
    queue_reply_t r;

    queue_init(&q);
    CHECK_EQ_INT(queue_next(&q), 0);
    queue_submit(&q, 1, 5, 10, &a);
    queue_submit(&q, 2, 9, 11, &b);               /* higher priority, later */
    queue_submit(&q, 3, 9, 12, &c);               /* same priority, later still */
    queue_submit(&q, 4, 1, 13, &d);
    CHECK_EQ_INT(queue_next(&q), b);              /* priority first, then arrival (FS-115) */
    CHECK_EQ_INT(queue_advance(&q, b, JOB_PLANNING), 0);
    CHECK_EQ_INT(queue_next(&q), 0);              /* one move at a time (FS-114) */
    CHECK_EQ_INT(queue_waiting(&q), 3);
    CHECK_EQ_INT(queue_advance(&q, b, JOB_MOVING), 0);
    CHECK_EQ_INT(queue_next(&q), 0);
    CHECK_EQ_INT(queue_advance(&q, b, JOB_VERIFYING), 0);
    CHECK_EQ_INT(queue_next(&q), 0);
    CHECK_EQ_INT(queue_finish(&q, b, JOB_DONE, 0, &r), QUEUE_REPLY);
    CHECK_EQ_INT(queue_next(&q), c);
    CHECK_EQ_INT(queue_finish(&q, c, JOB_REFUSED, ERANGE, &r), QUEUE_REPLY); /* refused */
    CHECK_EQ_INT(queue_next(&q), a);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_CANCELLED, ECANCELED, &r), QUEUE_REPLY);
    CHECK_EQ_INT(queue_next(&q), d);
    CHECK_EQ_INT(queue_finish(&q, d, JOB_FAILED, EIO, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.errnum, EIO);
    CHECK_EQ_INT(queue_next(&q), 0);
    CHECK_EQ_INT(queue_live(&q), 0);
}

static void test_bookkeeping(void) {
    wfs_queue_t q;
    uint32_t a, b;
    queue_reply_t r;

    queue_init(&q);
    queue_submit(&q, 1, 0, 42, &a);
    queue_submit(&q, 2, 0, 43, &b);
    CHECK_EQ_INT(queue_find_object(&q, 42), a);   /* "already being moved (job N)" */
    CHECK_EQ_INT(queue_find_object(&q, 43), b);
    CHECK_EQ_INT(queue_find_object(&q, 44), 0);
    CHECK_EQ_INT(queue_find_object(&q, 0), 0);
    CHECK_EQ_INT(queue_state(&q, a), JOB_PARKED);
    CHECK_EQ_INT(queue_state(&q, 0), JOB_NONE);
    CHECK_EQ_INT(queue_state(&q, 12345), JOB_NONE);
    queue_finish(&q, a, JOB_CANCELLED, ECANCELED, &r);
    CHECK_EQ_INT(queue_find_object(&q, 42), 0);
    CHECK_EQ_INT(queue_state(&q, a), JOB_NONE);
    CHECK_EQ_INT(queue_advance(&q, 0, JOB_PLANNING), QUEUE_E_NOJOB);
    /* A terminal state is never an advance target, and a bad state is refused. */
    CHECK_EQ_INT(queue_advance(&q, b, JOB_CANCELLED), QUEUE_E_STATE);
    CHECK_EQ_INT(queue_advance(&q, b, JOB_NONE), QUEUE_E_STATE);
    CHECK_EQ_INT(queue_finish(&q, b, JOB_MOVING, 1, &r), QUEUE_E_ARG);
    CHECK_EQ_INT(queue_finish(&q, b, JOB_NONE, 1, &r), QUEUE_E_ARG);
    CHECK_EQ_INT(queue_state(&q, b), JOB_PARKED);
}

/* SEC-29: the id counter wraps after 2^32 submissions. 0 is a free slot, so it must never be
 * handed out (the reply would be lost), and an id a live job still holds must be skipped. */
static void test_id_wrap(void) {
    wfs_queue_t q;
    uint32_t a, b, c, d, e;
    queue_reply_t r;

    queue_init(&q);
    q.next_id = UINT32_MAX;
    CHECK_EQ_INT(queue_submit(&q, 1, 0, 0, &a), 0);
    CHECK_EQ_INT(queue_submit(&q, 2, 0, 0, &b), 0);
    CHECK_EQ_INT(queue_submit(&q, 3, 0, 0, &c), 0);
    CHECK_EQ_INT(a, UINT32_MAX);
    CHECK(b != 0 && c != 0);
    CHECK(a != b && b != c && a != c);
    CHECK_EQ_INT(queue_live(&q), 3);
    /* Each job is a live job whose reply arrives exactly once, with the right client. */
    CHECK_EQ_INT(queue_finish(&q, b, JOB_REFUSED, EBUSY, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.client, 2);
    CHECK_EQ_INT(r.job_id, b);
    CHECK_EQ_INT(queue_finish(&q, c, JOB_REFUSED, EBUSY, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.client, 3);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_REFUSED, EBUSY, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.client, 1);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_REFUSED, EBUSY, &r), QUEUE_E_NOJOB);   /* still once */
    CHECK_EQ_INT(queue_live(&q), 0);

    /* An id still held by a live job is skipped when the counter comes round to it. */
    queue_init(&q);
    CHECK_EQ_INT(queue_submit(&q, 10, 0, 0, &a), 0);       /* id 1 */
    CHECK_EQ_INT(queue_submit(&q, 11, 0, 0, &b), 0);       /* id 2 */
    CHECK_EQ_INT(a, 1);
    CHECK_EQ_INT(b, 2);
    q.next_id = UINT32_MAX;
    CHECK_EQ_INT(queue_submit(&q, 12, 0, 0, &c), 0);       /* UINT32_MAX */
    CHECK_EQ_INT(queue_submit(&q, 13, 0, 0, &d), 0);       /* 0, 1, 2 skipped: 3 */
    CHECK_EQ_INT(c, UINT32_MAX);
    CHECK_EQ_INT(d, 3);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_REFUSED, EBUSY, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.client, 10);
    CHECK_EQ_INT(queue_submit(&q, 14, 0, 0, &e), 0);       /* 1 is free again, but 4 is next */
    CHECK_EQ_INT(e, 4);
    CHECK_EQ_INT(queue_state(&q, b), JOB_PARKED);
    CHECK_EQ_INT(queue_state(&q, 0), JOB_NONE);            /* 0 is never a job */

    /* A full queue does not use up an id. */
    queue_init(&q);
    for (int i = 0; i < WFS_QUEUE_MAX; i++) {
        CHECK_EQ_INT(queue_submit(&q, 100 + i, 0, 0, &a), 0);
    }
    q.next_id = UINT32_MAX;
    CHECK_EQ_INT(queue_submit(&q, 999, 0, 0, &b), QUEUE_E_FULL);
    CHECK_EQ_INT(q.next_id, UINT32_MAX);
}

/* SEC-29: the arrival counter is 64-bit, so first-come-first-served survives 2^32 submissions. */
static void test_seq_wide(void) {
    wfs_queue_t q;
    uint32_t a, b;

    queue_init(&q);
    q.next_seq = (uint64_t)UINT32_MAX;
    CHECK_EQ_INT(queue_submit(&q, 1, 0, 0, &a), 0);        /* seq 2^32 - 1 */
    CHECK_EQ_INT(queue_submit(&q, 2, 0, 0, &b), 0);        /* seq 2^32: a 32-bit seq would be 0 */
    CHECK_EQ_INT(queue_next(&q), a);
    CHECK(sizeof q.job[0].seq == 8);
}

int main(void) {
    test_capacity();
    test_order();
    test_bookkeeping();
    test_id_wrap();
    test_seq_wide();
    return UT_DONE();
}
