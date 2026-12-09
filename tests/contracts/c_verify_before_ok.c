// SOURCES: qnx/scene/verify.c qnx/tree/queue_logic.c
/* tests/contracts/c_verify_before_ok.c -- PROTECTED contract test (I-1, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * A mv returns success only after the camera confirms the object at the destination (FS-49).
 * The testing.md recipe forces the plant to drop the object after the arm reports done but before
 * verification, and expects EIO, not 0. Two real pieces of code stand between the arm and a
 * zero reply, and both are exercised here:
 *   - qnx/scene/verify.c decides whether the camera has seen the object at the destination.
 *     Every way the object can be missing or wrong after the release (dropped on the bench, gone
 *     from the scene, not seen since the release, the tracker's old sighting, off the expected
 *     pose, rolling, tracker state "lost") must end in FAILED, and never in VERIFIED, on every
 *     frame of the window and after it. A fuzz of random scenes checks that VERIFIED is only
 *     ever returned when the object really is seen, settled, in the destination and in
 *     tolerance after the release (a necessary condition written from verify.h, not from the code).
 *   - qnx/tree/queue_logic.c is the gate to the reply. A job reaches DONE (reply 0) only from
 *     VERIFYING, and only with errnum 0; every failure terminal needs a non-zero errnum. An
 *     adversarial sequence of random submit, advance, finish and orphan calls never produces a
 *     zero reply for a job that did not pass through VERIFYING.
 * The test does the small piece of wiring the tree glue will do: VERIFIED finishes the job DONE
 * with 0, FAILED finishes it FAILED with EIO (spec 8.1, FS-104). The glue itself is on the draft
 * branch. The target half (the plant drops the part after "done"; `mv` returns EIO) is
 * tests/contracts/target/c_verify_before_ok.sh. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/verify.h"
#include "../../qnx/tree/queue_logic.h"
#include "config.h"
#include "ut.h"

#define MS        1000000ULL
#define FRAME_NS  (1000ULL * MS / WFS_CAM_FPS)
#define WINDOW_NS ((uint64_t)WFS_VERIFY_TIMEOUT_MS * MS)
#define T0        (5000ULL * MS)             /* the arm let go of the object */
#define OBJ       10u
#define TOTE      2u
#define BENCH     1u
#define CLIENT    77

static const wfs_pose_t EXPECTED = { {0.80, 0.20, 0.025}, {1.0, 0.0, 0.0, 0.0} };

typedef enum {
    S_GOOD,             /* seen resting in the tote at the expected pose (the control)        */
    S_ON_BENCH,         /* seen resting, but on the bench: it slipped                          */
    S_GONE,             /* not in the scene at all                                             */
    S_OCCLUDED,         /* in the scene, last seen before the release, camera not matched since */
    S_TRACK_LOST,       /* the tracker gave up on it                                           */
    S_OLD_SIGHTING,     /* resting in the tote at the expected pose, but seen only before the release */
    S_NEAR_MISS,        /* in the tote, resting, but twice the tolerance off                   */
    S_ROLLING,          /* in the tote, but still moving on every frame                        */
    S_COUNT
} scn_e;

static void fill_frame(wfs_scene_t *s, scn_e scn, uint64_t frame_ns) {
    memset(s, 0, sizeof *s);
    s->version = WFS_SCENE_VERSION;
    s->t_frame_ns = frame_ns;
    if (scn == S_GONE) {
        return;
    }
    wfs_object_t *o = &s->objects[s->n_objects++];
    o->id = OBJ;
    o->parent_id = TOTE;
    o->state = ST_RESTING;
    o->t_seen_ns = frame_ns;
    o->pose = EXPECTED;
    switch (scn) {
    case S_ON_BENCH:     o->parent_id = BENCH; o->pose.p[0] = 0.30; break;
    case S_OCCLUDED:     o->state = ST_OCCLUDED; o->t_seen_ns = T0 - 1; break;
    case S_TRACK_LOST:   o->state = ST_LOST; o->t_seen_ns = T0 - 1; break;
    case S_OLD_SIGHTING: o->t_seen_ns = T0; break;               /* not strictly after the release */
    case S_NEAR_MISS:    o->pose.p[0] += 2.0 * WFS_VERIFY_TOL_M; break;
    case S_ROLLING:      o->state = ST_MOVING; break;
    default:             break;
    }
}

/* One move through the real queue and the real verification. Returns the reply, and the time
 * (from the release) at which it was made. The job is submitted, planned, moved, verified. */
typedef struct { int rc; queue_reply_t reply; int saw_verified; uint64_t at_ns; } outcome_t;

static outcome_t run_move(scn_e scn) {
    static wfs_queue_t q;
    static wfs_scene_t s;
    outcome_t out;
    wfs_verify_t v;
    wfs_verify_result_t res;
    uint32_t id = 0;

    memset(&out, 0, sizeof out);
    queue_init(&q);
    CHECK_EQ_INT(queue_submit(&q, CLIENT, 0, OBJ, &id), 0);
    CHECK_EQ_INT(queue_advance(&q, id, JOB_PLANNING), 0);
    CHECK_EQ_INT(queue_advance(&q, id, JOB_MOVING), 0);
    CHECK_EQ_INT(queue_advance(&q, id, JOB_VERIFYING), 0);        /* the arm says "done" */
    scene_verify_start(&v, OBJ, TOTE, &EXPECTED, T0);
    out.rc = -100;
    for (uint64_t k = 1; k < 4 * WINDOW_NS / FRAME_NS; k++) {
        uint64_t now = T0 + k * FRAME_NS;
        fill_frame(&s, scn, now);
        int st = scene_verify_move(&v, &s, now, &res);
        if (st == WFS_VERIFY_VERIFIED) {
            out.saw_verified = 1;
            out.rc = queue_finish(&q, id, JOB_DONE, 0, &out.reply);
            out.at_ns = now - T0;
            break;
        }
        if (st == WFS_VERIFY_FAILED) {
            out.rc = queue_finish(&q, id, JOB_FAILED, EIO, &out.reply);
            out.at_ns = now - T0;
            break;
        }
        CHECK_EQ_INT(st, WFS_VERIFY_NOT_YET);
        CHECK_EQ_INT(queue_state(&q, id), JOB_VERIFYING);         /* still no reply, still blocked */
    }
    return out;
}

static void test_after_the_drop_the_reply_is_eio(void) {
    outcome_t g = run_move(S_GOOD);
    CHECK_EQ_INT(g.rc, QUEUE_REPLY);                              /* the control: a good move says 0 */
    CHECK_EQ_INT(g.reply.errnum, 0);
    CHECK_EQ_INT(g.saw_verified, 1);
    CHECK(g.at_ns > 0);                                           /* after at least one frame */
    for (int scn = S_ON_BENCH; scn < S_COUNT; scn++) {
        outcome_t o = run_move((scn_e)scn);
        if (o.saw_verified || o.reply.errnum != EIO) {
            fprintf(stderr, "scenario %d: verified=%d errnum=%d\n", scn, o.saw_verified,
                    o.reply.errnum);
        }
        CHECK_EQ_INT(o.saw_verified, 0);
        CHECK_EQ_INT(o.rc, QUEUE_REPLY);
        CHECK_EQ_INT(o.reply.errnum, EIO);                        /* not 0 */
        CHECK_EQ_INT(o.reply.client, CLIENT);
        CHECK(o.at_ns <= WINDOW_NS + FRAME_NS);                    /* decided inside the window */
    }
}

/* Fuzz the predicate: VERIFIED only when the object is seen after the release, resting, standing
 * in the destination (or on something that is), and inside the tolerance. */
static uint64_t rng_state = 0xD1B54A32D192ED03ULL;
static uint32_t rng(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}

static void test_verified_only_when_really_there(void) {
    static wfs_scene_t s;
    int verified = 0;
    for (int n = 0; n < 200000; n++) {
        wfs_verify_t v;
        wfs_verify_result_t res;
        uint64_t now = T0 + (rng() % 3000) * MS;
        memset(&s, 0, sizeof s);
        s.version = WFS_SCENE_VERSION;
        s.t_frame_ns = T0 + (rng() % 4000) * MS - 1000 * MS;      /* sometimes before the release */
        if (rng() % 8 != 0) {                                      /* sometimes the object is gone */
            wfs_object_t *o = &s.objects[s.n_objects++];
            o->id = OBJ;
            o->parent_id = (rng() % 3 == 0) ? BENCH : (rng() % 5 == 0 ? 0u : TOTE);
            o->state = (uint32_t)(rng() % 5);
            o->t_seen_ns = T0 + (rng() % 4000) * MS - 1500 * MS;
            o->pose = EXPECTED;
            o->pose.p[0] += ((double)(rng() % 400) - 200.0) * 1e-3;
            if (rng() % 7 == 0) {                                  /* an object holding it up */
                wfs_object_t *u = &s.objects[s.n_objects++];
                u->id = 50;
                u->parent_id = TOTE;
                u->state = ST_RESTING;
                o->parent_id = u->id;
            }
        }
        scene_verify_start(&v, OBJ, TOTE, &EXPECTED, T0);
        int st = 0;
        for (int rep = 0; rep < 1 + (int)WFS_VERIFY_FRAMES; rep++) {
            st = scene_verify_move(&v, &s, now, &res);
            s.t_frame_ns += 1;                                     /* the next frame, same picture */
        }
        if (st == WFS_VERIFY_VERIFIED) {
            verified++;
            const wfs_object_t *o = &s.objects[0];
            CHECK(s.n_objects >= 1 && o->id == OBJ);
            CHECK_EQ_INT(o->state, ST_RESTING);
            CHECK(o->t_seen_ns > T0);                              /* seen after the release */
            CHECK(res.dist_m <= WFS_VERIFY_TOL_M + 1e-12);
            CHECK(o->parent_id == TOTE || o->parent_id == 50);
        }
    }
    CHECK(verified > 100);                                         /* the fuzz does reach VERIFIED */
}

/* The gate in the queue, against a glue that tries everything. */
static void test_queue_never_replies_zero_early(void) {
    static wfs_queue_t q;
    static uint8_t passed_verifying[70000];
    uint32_t ids[16];
    int n_ids = 0, zero_replies = 0;

    queue_init(&q);
    memset(passed_verifying, 0, sizeof passed_verifying);
    for (int step = 0; step < 60000; step++) {
        uint32_t r = rng();
        uint32_t id = n_ids ? ids[r % (uint32_t)n_ids] : 0;
        switch (r % 6) {
        case 0: {
            uint32_t nid = 0;
            if (queue_submit(&q, step, 0, 100 + (uint32_t)step, &nid) == 0 && n_ids < 16) {
                ids[n_ids++] = nid;
            }
            break;
        }
        case 1:
        case 2: {
            job_state_e to = (job_state_e)(JOB_PLANNING + (rng() % 4));       /* may skip ahead */
            if (rng() % 2) {
                to = (job_state_e)(queue_state(&q, id) + 1);       /* or take the right step */
            }
            if (queue_advance(&q, id, to) == 0 && to == JOB_VERIFYING) {
                CHECK_EQ_INT(queue_state(&q, id), JOB_VERIFYING);
                passed_verifying[id % sizeof passed_verifying] = 1;
            }
            break;
        }
        case 3:
        case 4: {
            static const job_state_e T[4] = { JOB_DONE, JOB_REFUSED, JOB_FAILED, JOB_CANCELLED };
            job_state_e t = T[rng() % 4];
            int err = (rng() % 3 == 0) ? 0 : (int)(1 + rng() % 120);
            job_state_e before = queue_state(&q, id);
            queue_reply_t rep;
            memset(&rep, 0x5A, sizeof rep);
            int rc = queue_finish(&q, id, t, err, &rep);
            if (rc == QUEUE_REPLY && rep.errnum == 0) {
                zero_replies++;
                CHECK_EQ_INT(t, JOB_DONE);                         /* only DONE says 0 ... */
                CHECK_EQ_INT(before, JOB_VERIFYING);               /* ... and only from VERIFYING */
                CHECK(passed_verifying[id % sizeof passed_verifying]);
            }
            if (rc < 0) {
                CHECK_EQ_INT(rep.errnum, 0x5A5A5A5A);              /* a refusal writes no reply */
            }
            if (t == JOB_DONE && before != JOB_VERIFYING) {
                CHECK(rc < 0);
            }
            break;
        }
        default:
            (void)queue_orphan(&q, id);
            break;
        }
        for (int i = 0; i < n_ids;) {                              /* forget the replied-to ones */
            if (queue_state(&q, ids[i]) == JOB_NONE) {
                ids[i] = ids[--n_ids];
            } else {
                i++;
            }
        }
    }
    printf("c_verify_before_ok: %d zero replies in 60000 adversarial steps, each after VERIFYING\n",
           zero_replies);
    CHECK(zero_replies > 10);              /* the adversary does get through the front door */
}

int main(void) {
    CHECK(WFS_VERIFY_TIMEOUT_MS > 0);
    test_after_the_drop_the_reply_is_eio();
    test_verified_only_when_really_there();
    test_queue_never_replies_zero_early();
    printf("c_verify_before_ok: target half (plant drops the part, mv gives EIO): NOT RUN "
           "(needs QNX and the plant)\n");
    return UT_DONE();
}
