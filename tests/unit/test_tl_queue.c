// SOURCES: qnx/tree/tl_queue.c qnx/tree/queue_logic.c
/* The move queue of the tree glue (tl_queue.c): highest priority first, one job at a time, a job
 * walks parked, planning, moving, verifying and ends once, and a client that was released early
 * (FS-119) leaves a job that goes on. */
#include <errno.h>

#include "ut.h"
#include "../../qnx/tree/tree_api.h"

static tl_queue_t q;

static void test_order(void) {
    tl_queue_init(&q);
    uint32_t t1 = tl_queue_enter(&q, 5, 10, 101), t2 = tl_queue_enter(&q, 9, 11, 102);
    CHECK(t1 != 0 && t2 != 0 && t1 != t2);
    CHECK_EQ_INT(tl_queue_is_next(&q, t2), 1);                  /* FS-115: priority first */
    CHECK_EQ_INT(tl_queue_is_next(&q, t1), 0);
    CHECK_EQ_INT(tl_queue_length(&q), 2);
    CHECK_EQ_INT(tl_queue_step(&q, t2, JOB_PLANNING), 0);
    CHECK_EQ_INT(tl_queue_is_next(&q, t1), 0);                  /* FS-114: one at a time */
    CHECK_EQ_INT(tl_queue_length(&q), 1);
    CHECK_EQ_INT(tl_queue_step(&q, t2, JOB_MOVING), 0);
    CHECK_EQ_INT(tl_queue_step(&q, t2, JOB_VERIFYING), 0);
    CHECK_EQ_INT(tl_queue_is_next(&q, t1), 0);                  /* still verifying */
    CHECK_EQ_INT(tl_queue_end(&q, t2, JOB_DONE, 0), QUEUE_REPLY);
    CHECK_EQ_INT(tl_queue_is_next(&q, t1), 1);
    CHECK_EQ_INT(tl_queue_end(&q, t2, JOB_DONE, 0), QUEUE_E_NOJOB);   /* I-10: only once */
    CHECK_EQ_INT(tl_queue_end(&q, t1, JOB_REFUSED, EACCES), QUEUE_REPLY);
    CHECK_EQ_INT(tl_queue_length(&q), 0);
}

static void test_ends(void) {
    tl_queue_init(&q);
    uint32_t t = tl_queue_enter(&q, 1, 7, 55);
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_DONE, 0), QUEUE_E_STATE);    /* done only from verifying */
    CHECK_EQ_INT(tl_queue_step(&q, t, JOB_VERIFYING), QUEUE_E_STATE); /* no skipping */
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_FAILED, EIO), QUEUE_REPLY);
    /* An errno decides the end: a success cannot carry one, a failure cannot be 0. */
    t = tl_queue_enter(&q, 1, 7, 55);
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_DONE, EIO), QUEUE_REPLY);    /* becomes failed */
    t = tl_queue_enter(&q, 1, 7, 55);
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_CANCELLED, 0), QUEUE_E_STATE);
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_CANCELLED, ECANCELED), QUEUE_REPLY);
}

static void test_orphan(void) {
    tl_queue_init(&q);
    uint32_t t = tl_queue_enter(&q, 1, 7, 77);
    CHECK_EQ_INT(tl_queue_is_orphan(&q, t), 0);
    CHECK_EQ_INT(tl_queue_orphan_client(&q, 0), 0);             /* no client is never matched */
    CHECK_EQ_INT(tl_queue_orphan_client(&q, 1234), 0);          /* nobody of that id */
    CHECK_EQ_INT(tl_queue_orphan_client(&q, 77), 1);
    CHECK_EQ_INT(tl_queue_is_orphan(&q, t), 1);
    CHECK_EQ_INT(tl_queue_step(&q, t, JOB_PLANNING), 0);        /* the job goes on */
    CHECK_EQ_INT(tl_queue_step(&q, t, JOB_MOVING), 0);
    CHECK_EQ_INT(tl_queue_step(&q, t, JOB_VERIFYING), 0);
    CHECK_EQ_INT(tl_queue_end(&q, t, JOB_DONE, 0), QUEUE_NO_REPLY);   /* nobody to answer */
    CHECK_EQ_INT(tl_queue_is_orphan(&q, t), 0);                 /* the job is gone */
}

static void test_full(void) {
    tl_queue_init(&q);
    CHECK_EQ_INT(tl_queue_is_next(&q, 0), 0);
    for (int i = 0; i < WFS_QUEUE_MAX; i++) CHECK(tl_queue_enter(&q, 1, 1, 9) != 0);
    CHECK_EQ_INT(tl_queue_enter(&q, 1, 1, 9), 0);               /* full: no ticket, never queued */
}

int main(void) {
    test_order();
    test_ends();
    test_orphan();
    test_full();
    return UT_DONE();
}
