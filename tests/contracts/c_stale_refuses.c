// SOURCES: qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/views_logic.c
// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/why.c qnx/referee/payload.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c qnx/eyes/color.c
// SOURCES: qnx/eyes/sanitize.c
// SOURCES: qnx/referee/rules_form.c qnx/referee/upright.c qnx/referee/inputs.c
/* tests/contracts/c_stale_refuses.c -- PROTECTED contract test (I-14, docs/testing.md section 3).
 * Add cases only; never skip, loosen or delete one.
 *
 * Stale data refuses writes; reads still work. The testing.md recipe stops the frame stream
 * and expects ESTALE "within the limit plus 0.5 s". On the host the clock is an argument, so the
 * frame stream is stopped at an instant T0 (nothing in the scene is newer than T0) and the same
 * move is judged by the real referee every millisecond afterwards.
 *   - until the scene is WFS_STALE_LIMIT_NS old the move is approved;
 *   - the first refusal comes no later than limit + 0.5 s, is ESTALE, and is made by the
 *     freshness check;
 *   - from then on it never turns back into an approval, however long the stream stays dead;
 *   - a resumed stream (a new frame, the object seen again) makes the move approvable at once;
 *   - an object the camera has not seen for longer than the limit refuses a move of it even when
 *     the frames keep coming (the scene is fresh, the object is not);
 *   - reads succeed on a scene that is an hour old: path resolution, a property read, a view.
 *     Staleness is shown to a reader as the age in the status and the .seen property, never as
 *     an error (the only read that gives ESTALE is the explicit re-observation, FS-41).
 * Real code: qnx/referee/checks.c, qnx/tree/resolve.c, props.c, views_logic.c. The target half
 * (freeze the frames on QNX, wait, write, read) is tests/contracts/target/c_stale_refuses.sh. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/tree/props.h"
#include "../../qnx/tree/resolve.h"
#include "../../qnx/tree/views_logic.h"
#include "config.h"
#include "ut.h"
#include "ref_world.h"

#define MS_NS      1000000ULL
#define LIMIT_NS   ((uint64_t)WFS_STALE_LIMIT_NS)
#define MARGIN_NS  (500ULL * MS_NS)                 /* the 0.5 s of testing.md */
#define T0         RW_NOW_NS                         /* the last frame the camera delivered */

/* The frame stream stops at T0: the scene and the gear were both last stamped at T0. */
static void freeze_at_t0(void) {
    rw_world();
    rw_sc.t_frame_ns = T0;
    rw_sc.objects[0].t_seen_ns = T0;
}

static int judge_after(uint64_t age_ns) {
    return rw_judge_move(2001, 100, 0, NULL, 0, T0 + age_ns);
}

static void test_frames_stop(void) {
    uint64_t first_refusal = 0;

    freeze_at_t0();
    CHECK_EQ_INT(judge_after(0), 0);                         /* a live stream: approved */
    for (uint64_t age = 0; age <= LIMIT_NS + MARGIN_NS; age += MS_NS) {
        int rc = judge_after(age);
        if (age <= LIMIT_NS) {
            CHECK_EQ_INT(rc, 0);                             /* inside the limit: no refusal */
        }
        if (rc != 0 && first_refusal == 0) {
            first_refusal = age;
            CHECK_EQ_INT(rc, ESTALE);
            CHECK_EQ_INT(rw_v.check_id, WFS_CHECK_FRESHNESS);
            CHECK_STR_EQ(rw_v.check, "freshness");
            CHECK(rw_v.why[0] != '\0');
        }
    }
    CHECK(first_refusal > 0);                                /* it did refuse ... */
    CHECK(first_refusal > LIMIT_NS);                         /* ... only past the limit ... */
    CHECK(first_refusal <= LIMIT_NS + MARGIN_NS);            /* ... and within limit + 0.5 s */
    printf("c_stale_refuses: stream stopped, first ESTALE at %.3f s (limit %.3f s)\n",
           first_refusal / 1e9, LIMIT_NS / 1e9);
    /* It stays refused for as long as the stream is dead: every 100 ms for an hour. */
    for (uint64_t age = LIMIT_NS + MARGIN_NS; age <= 3600ULL * RW_SEC; age += 100 * MS_NS) {
        CHECK_EQ_INT(judge_after(age), ESTALE);
    }
}

/* A new frame (and the gear seen in it) makes a move approvable again at once. */
static void test_stream_resumes(void) {
    freeze_at_t0();
    uint64_t late = LIMIT_NS + 10 * MS_NS;
    CHECK_EQ_INT(judge_after(late), ESTALE);
    rw_sc.t_frame_ns = T0 + late - MS_NS;                    /* the camera is back */
    rw_sc.objects[0].t_seen_ns = T0 + late - MS_NS;
    CHECK_EQ_INT(judge_after(late), 0);
}

/* The scene is fresh but the object is not: the camera has not seen the gear for longer than
 * the limit, so a move of it is refused as stale, from the same check. */
static void test_object_not_seen(void) {
    freeze_at_t0();
    for (uint64_t age = LIMIT_NS + MS_NS; age < LIMIT_NS + MARGIN_NS; age += 50 * MS_NS) {
        rw_sc.t_frame_ns = T0 + age - MS_NS;                 /* frames keep coming ... */
        CHECK_EQ_INT(judge_after(age), ESTALE);              /* ... the gear was last seen at T0 */
        CHECK_EQ_INT(rw_v.check_id, WFS_CHECK_FRESHNESS);
    }
    rw_sc.t_frame_ns = T0 + LIMIT_NS - MS_NS;
    CHECK_EQ_INT(judge_after(LIMIT_NS), 0);                  /* exactly at the limit: not older */
}

/* Reads work on a stale scene. */
static void test_reads_succeed(void) {
    char buf[128];
    wfs_resolved_t r;
    const wfs_cred_t any = { 2001, 100, 0, { 0 } };
    const char *groups[8];
    int idx[8];

    freeze_at_t0();
    uint64_t hour_later = T0 + 3600ULL * RW_SEC;
    CHECK_EQ_INT(resolve_path(&rw_sc, "/world/shelf/gear", &any, &r), 0);
    CHECK_EQ_INT(r.kind, RES_OBJECT);
    CHECK(props_format(PROP_POS, &rw_sc.objects[0], hour_later, buf, sizeof buf) > 0);
    CHECK(props_format(PROP_SEEN, &rw_sc.objects[0], hour_later, buf, sizeof buf) > 0);
    CHECK(props_format(PROP_CLASS, &rw_sc.objects[0], hour_later, buf, sizeof buf) > 0);
    CHECK_EQ_INT(views_groups(&rw_sc, RES_VIEW_CLASS, groups, 8), 1);
    CHECK_STR_EQ(groups[0], "gear");
    CHECK_EQ_INT(views_entries(&rw_sc, RES_VIEW_CLASS, "gear", idx, 8), 1);
    CHECK_EQ_INT(resolve_path(&rw_sc, "/world/.wfs/status", &any, &r), 0);
    CHECK_EQ_INT(r.kind, RES_CONTROL_FILE);
    CHECK_EQ_INT(judge_after(3600ULL * RW_SEC), ESTALE);     /* and the write is still refused */
}

int main(void) {
    test_frames_stop();
    test_stream_resumes();
    test_object_not_seen();
    test_reads_succeed();
    printf("c_stale_refuses: target half (QNX): NOT RUN (needs QNX)\n");
    return UT_DONE();
}
