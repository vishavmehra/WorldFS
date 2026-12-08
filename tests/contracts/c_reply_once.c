// SOURCES: qnx/tree/queue_logic.c
/* tests/contracts/c_reply_once.c -- PROTECTED contract test (I-10, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * Every blocked client is answered exactly once, on every path. Here the queue state machine
 * is driven by random event sequences (fixed seeds) against an independent model:
 *   - a job that reaches a terminal state yields exactly one reply token,
 *     unless its client is gone (orphaned), then none;
 *   - nothing yields a token before a terminal state, and no job yields two;
 *   - a second attempt on a finished job is an error and writes no token;
 *   - a move is "done" only after verifying; one move at a time; priority then arrival.
 * This is the logic half of I-10. The QNX half (client death, signals, 50 concurrent renames)
 * is tests/contracts on the target. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/tree/queue_logic.h"
#include "ut.h"

#define MAXJOBS 4096          /* distinct jobs one run may create */
#define STEPS   100000

typedef struct {
    uint32_t id;
    int64_t  client;
    int      prio;
    uint32_t seq;
    int      state;           /* the model's own view: job_state_e */
    int      orphaned;
    int      tokens;          /* reply tokens received for this job */
    int      terminal_ok;     /* a terminal transition succeeded */
    int      errnum;
    int      terminal_state;
} model_t;

static uint64_t rng_state;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static model_t m[MAXJOBS];
static int nm;

static model_t *model_of(uint32_t id) {
    for (int i = nm - 1; i >= 0; i--) {
        if (m[i].id == id) {
            return &m[i];
        }
    }
    return NULL;
}

static int is_live(const model_t *j) {
    return j->state >= JOB_PARKED && j->state <= JOB_VERIFYING;
}

static int live_count(void) {
    int n = 0;
    for (int i = 0; i < nm; i++) {
        n += is_live(&m[i]);
    }
    return n;
}

static int any_active(void) {
    for (int i = 0; i < nm; i++) {
        if (m[i].state >= JOB_PLANNING && m[i].state <= JOB_VERIFYING) {
            return 1;
        }
    }
    return 0;
}

/* The model's choice of the next job: highest prio, then earliest arrival; none if busy. */
static uint32_t model_next(void) {
    const model_t *best = NULL;
    if (any_active()) {
        return 0;
    }
    for (int i = 0; i < nm; i++) {
        if (m[i].state != JOB_PARKED) {
            continue;
        }
        if (best == NULL || m[i].prio > best->prio
            || (m[i].prio == best->prio && m[i].seq < best->seq)) {
            best = &m[i];
        }
    }
    return best != NULL ? best->id : 0;
}

static model_t *random_model(int want_live) {
    int start = (int)(rng() % (uint32_t)(nm > 0 ? nm : 1));
    for (int k = 0; k < nm; k++) {
        model_t *j = &m[(start + k) % nm];
        if (is_live(j) == want_live) {
            return j;
        }
    }
    return NULL;
}

static const queue_reply_t SENTINEL = { .client = -77, .errnum = -77, .job_id = 0xDEADBEEFu };

static int reply_untouched(const queue_reply_t *r) {
    return r->client == SENTINEL.client && r->errnum == SENTINEL.errnum
           && r->job_id == SENTINEL.job_id;
}

static void step_submit(wfs_queue_t *q) {
    uint32_t id = 0;
    int64_t client = (int64_t)(rng() % 100000) + 1;
    int prio = (int)(rng() % 6);
    uint32_t seq = (uint32_t)nm;
    int full = live_count() >= WFS_QUEUE_MAX;
    int rc = queue_submit(q, client, prio, rng() % 50, &id);

    if (full) {
        CHECK_EQ_INT(rc, QUEUE_E_FULL);
        return;
    }
    CHECK_EQ_INT(rc, 0);
    CHECK(id != 0 && model_of(id) == NULL);                      /* ids are never reused */
    if (nm < MAXJOBS) {
        m[nm++] = (model_t){ .id = id, .client = client, .prio = prio, .seq = seq,
                             .state = JOB_PARKED };
    } else {
        /* Out of model slots: finish it at once so the live count stays honest. */
        queue_reply_t r;
        CHECK_EQ_INT(queue_orphan(q, id), 0);
        CHECK_EQ_INT(queue_finish(q, id, JOB_CANCELLED, 125, &r), QUEUE_NO_REPLY);
    }
}

static void step_advance(wfs_queue_t *q) {
    model_t *j = random_model(1);
    if (j == NULL) {
        return;
    }
    int to = (int)(JOB_PLANNING + rng() % 3);
    int rc = queue_advance(q, j->id, (job_state_e)to);
    if (to == j->state + 1) {
        CHECK_EQ_INT(rc, 0);
        j->state = to;
    } else {
        CHECK_EQ_INT(rc, QUEUE_E_STATE);                         /* only the next step */
    }
    CHECK_EQ_INT(queue_state(q, j->id), j->state);
}

static void step_finish(wfs_queue_t *q) {
    model_t *j = random_model(1);
    if (j == NULL) {
        return;
    }
    static const int terms[] = { JOB_DONE, JOB_REFUSED, JOB_FAILED, JOB_CANCELLED };
    int term = terms[rng() % 4];
    int err = term == JOB_DONE ? 0 : (int)(1 + rng() % 120);
    if (rng() % 8 == 0) {
        err = term == JOB_DONE ? 5 : 0;                          /* an errnum that does not fit */
    }
    int fits = (term == JOB_DONE) == (err == 0);
    queue_reply_t r = SENTINEL;
    int rc = queue_finish(q, j->id, (job_state_e)term, err, &r);

    if (!fits) {
        CHECK_EQ_INT(rc, QUEUE_E_ARG);
        CHECK(reply_untouched(&r));
    } else if (term == JOB_DONE && j->state != JOB_VERIFYING) {
        CHECK_EQ_INT(rc, QUEUE_E_STATE);                         /* never ok before verifying */
        CHECK(reply_untouched(&r));
    } else {
        CHECK_EQ_INT(rc, j->orphaned ? QUEUE_NO_REPLY : QUEUE_REPLY);
        if (j->orphaned) {
            CHECK(reply_untouched(&r));
        } else {
            CHECK_EQ_INT(r.client, j->client);
            CHECK_EQ_INT(r.errnum, err);
            CHECK_EQ_INT(r.job_id, j->id);
            j->tokens++;
        }
        j->terminal_ok++;
        j->state = term;
        j->errnum = err;
        j->terminal_state = term;
        CHECK_EQ_INT(queue_state(q, j->id), JOB_NONE);
    }
}

/* Replying again to a finished job, or to an id that never existed, writes nothing. */
static void step_again(wfs_queue_t *q) {
    model_t *j = random_model(0);
    queue_reply_t r = SENTINEL;
    uint32_t id = j != NULL && rng() % 4 != 0 ? j->id : 0x7F000000u + rng() % 1000;

    CHECK_EQ_INT(queue_finish(q, id, JOB_FAILED, 5, &r), QUEUE_E_NOJOB);
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_finish(q, id, JOB_DONE, 0, &r), QUEUE_E_NOJOB);
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_advance(q, id, JOB_PLANNING), QUEUE_E_NOJOB);
    CHECK_EQ_INT(queue_orphan(q, id), QUEUE_E_NOJOB);
    CHECK_EQ_INT(queue_state(q, id), JOB_NONE);
}

static void step_orphan(wfs_queue_t *q) {
    model_t *j = random_model(1);
    if (j != NULL) {
        CHECK_EQ_INT(queue_orphan(q, j->id), 0);
        j->orphaned = 1;
    }
}

static void check_next(const wfs_queue_t *q) {
    CHECK_EQ_INT(queue_next(q), model_next());
    CHECK_EQ_INT(queue_live(q), live_count());
}

static void run(uint64_t seed) {
    static wfs_queue_t q;
    uint32_t readers = 0;

    rng_state = seed;
    nm = 0;
    queue_init(&q);
    for (int s = 0; s < STEPS; s++) {
        uint32_t op = rng() % 100;
        if (op < 22) {
            step_submit(&q);
        } else if (op < 52) {
            step_advance(&q);
        } else if (op < 78) {
            step_finish(&q);
        } else if (op < 86) {
            step_again(&q);
        } else if (op < 92) {
            step_orphan(&q);
        } else if (op < 96) {                                     /* readers share no reply slot */
            if (rng() % 2) {
                int rc = queue_reader_park(&q);
                CHECK_EQ_INT(rc, readers >= WFS_PARKED_MAX ? QUEUE_E_FULL : 0);
                readers += rc == 0;
            } else {
                int rc = queue_reader_unpark(&q);
                CHECK_EQ_INT(rc, readers == 0 ? QUEUE_E_STATE : 0);
                readers -= rc == 0;
            }
        } else {
            check_next(&q);
        }
        if (s % 16 == 0) {
            check_next(&q);
        }
    }
    /* Drain: end every live job. Then every job has had exactly one terminal transition. */
    for (model_t *j; (j = random_model(1)) != NULL;) {
        while (j->state < JOB_VERIFYING) {
            CHECK_EQ_INT(queue_advance(&q, j->id, (job_state_e)(j->state + 1)), 0);
            j->state++;
        }
        queue_reply_t r = SENTINEL;
        int rc = queue_finish(&q, j->id, JOB_DONE, 0, &r);
        CHECK_EQ_INT(rc, j->orphaned ? QUEUE_NO_REPLY : QUEUE_REPLY);
        j->tokens += rc == QUEUE_REPLY;
        j->terminal_ok++;
        j->state = JOB_DONE;
    }
    CHECK_EQ_INT(queue_live(&q), 0);
    int replied = 0, orphans = 0;
    for (int i = 0; i < nm; i++) {
        CHECK_EQ_INT(m[i].terminal_ok, 1);                       /* one terminal transition */
        CHECK_EQ_INT(m[i].tokens, m[i].orphaned ? 0 : 1);        /* exactly one reply, or none */
        replied += m[i].tokens;
        orphans += m[i].orphaned;
    }
    CHECK(nm > 1000);                                            /* the run was not trivial */
    CHECK(replied > 500);
    CHECK(orphans > 50);
}

/* The corner cases by hand: they are the contract in its plainest form. */
static void test_plain(void) {
    wfs_queue_t q;
    uint32_t a, b;
    queue_reply_t r = SENTINEL;

    queue_init(&q);
    CHECK_EQ_INT(queue_submit(&q, 11, 1, 5, &a), 0);
    CHECK_EQ_INT(queue_state(&q, a), JOB_PARKED);
    CHECK_EQ_INT(queue_find_object(&q, 5), a);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_DONE, 0, &r), QUEUE_E_STATE);       /* nothing yet */
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_advance(&q, a, JOB_MOVING), QUEUE_E_STATE);           /* no skipping */
    CHECK_EQ_INT(queue_advance(&q, a, JOB_PLANNING), 0);
    CHECK_EQ_INT(queue_advance(&q, a, JOB_MOVING), 0);
    CHECK_EQ_INT(queue_advance(&q, a, JOB_VERIFYING), 0);
    CHECK_EQ_INT(queue_advance(&q, a, JOB_VERIFYING), QUEUE_E_STATE);
    CHECK_EQ_INT(queue_advance(&q, a, JOB_DONE), QUEUE_E_STATE);             /* done is a finish */
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_finish(&q, a, JOB_DONE, 0, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.client, 11);
    CHECK_EQ_INT(r.errnum, 0);
    r = SENTINEL;
    CHECK_EQ_INT(queue_finish(&q, a, JOB_DONE, 0, &r), QUEUE_E_NOJOB);       /* second attempt */
    CHECK_EQ_INT(queue_finish(&q, a, JOB_FAILED, 5, &r), QUEUE_E_NOJOB);
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_find_object(&q, 5), 0);

    /* A slot is reused; the old id stays dead and cannot reach the new job. */
    CHECK_EQ_INT(queue_submit(&q, 22, 1, 6, &b), 0);
    CHECK(b != a);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_FAILED, 5, &r), QUEUE_E_NOJOB);
    CHECK_EQ_INT(queue_state(&q, b), JOB_PARKED);
    CHECK_EQ_INT(queue_finish(&q, b, JOB_REFUSED, 13, &r), QUEUE_REPLY);     /* refused at once */
    CHECK_EQ_INT(r.errnum, 13);
    CHECK_EQ_INT(queue_finish(&q, b, JOB_CANCELLED, 125, NULL), QUEUE_E_NOJOB);

    /* A missing reply pointer is refused and the job survives. */
    CHECK_EQ_INT(queue_submit(&q, 33, 1, 7, &a), 0);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_CANCELLED, 125, NULL), QUEUE_E_ARG);
    CHECK_EQ_INT(queue_state(&q, a), JOB_PARKED);
    CHECK_EQ_INT(queue_finish(&q, a, JOB_CANCELLED, 125, &r), QUEUE_REPLY);
    CHECK_EQ_INT(r.errnum, 125);
    CHECK_EQ_INT(queue_submit(&q, 1, 1, 1, NULL), QUEUE_E_ARG);

    /* A dead client: the job ends, no token. */
    CHECK_EQ_INT(queue_submit(&q, 44, 1, 8, &a), 0);
    CHECK_EQ_INT(queue_orphan(&q, a), 0);
    r = SENTINEL;
    CHECK_EQ_INT(queue_finish(&q, a, JOB_CANCELLED, 4, &r), QUEUE_NO_REPLY);
    CHECK(reply_untouched(&r));
    CHECK_EQ_INT(queue_finish(&q, a, JOB_CANCELLED, 4, &r), QUEUE_E_NOJOB);

    /* Stream readers: a counted limit, and no reply slot is involved. */
    for (int i = 0; i < WFS_PARKED_MAX; i++) {
        CHECK_EQ_INT(queue_reader_park(&q), 0);
    }
    CHECK_EQ_INT(queue_reader_park(&q), QUEUE_E_FULL);
    CHECK_EQ_INT(queue_reader_unpark(&q), 0);
    CHECK_EQ_INT(queue_reader_park(&q), 0);
    for (int i = 0; i < WFS_PARKED_MAX; i++) {
        CHECK_EQ_INT(queue_reader_unpark(&q), 0);
    }
    CHECK_EQ_INT(queue_reader_unpark(&q), QUEUE_E_STATE);
    CHECK_EQ_INT(queue_live(&q), 0);
}

int main(void) {
    test_plain();
    run(0x9E3779B97F4A7C15ull);
    run(0xD1B54A32D192ED03ull);
    run(0x2545F4914F6CDD1Dull);
    run(1);
    return UT_DONE();
}
