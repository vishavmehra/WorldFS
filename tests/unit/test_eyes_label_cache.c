// SOURCES: qnx/eyes/label_cache.c
/* tests/unit/test_eyes_label_cache.c -- what wfs-eyes remembers about each cluster.
 *
 * Guards: a cluster is recognised again within the tolerance and not outside it; the oldest entry
 * is the one evicted; a failed question is asked again only after the retry time; and the rate
 * limit stops the (WFS_COPROC_MAX_PER_MIN + 1)th question inside one minute.
 */
#include <stdio.h>
#include <string.h>

#include "../../qnx/eyes/label_cache.h"
#include "ut.h"

#define SEC 1000000000ULL

static eyes_cache_t cache;                       /* 64 entries: static, not on the stack */

static void test_match_tolerance(void) {
    eyes_cache_init(&cache);
    double size[3] = {0.05, 0.05, 0.03}, pos[3] = {0.40, 0.10, 0.02};
    eyes_cache_entry_t *e = eyes_cache_claim(&cache, SHAPE_BOX, size, pos, 1 * SEC);
    CHECK(e != NULL && e->state == CACHE_PENDING);
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, pos) == e);

    double near_pos[3] = {0.40 + WFS_EYES_CACHE_POS_M * 0.9, 0.10, 0.02};
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, near_pos) == e);
    double far_pos[3] = {0.40 + WFS_EYES_CACHE_POS_M * 1.1, 0.10, 0.02};
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, far_pos) == NULL);
    double other_size[3] = {0.05, 0.05, 0.03 + WFS_EYES_CACHE_SIZE_M * 1.1};
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, other_size, pos) == NULL);
    CHECK(eyes_cache_match(&cache, SHAPE_CYLINDER, size, pos) == NULL);   /* another shape */
}

static void test_answer_and_failure(void) {
    eyes_cache_init(&cache);
    double size[3] = {0.04, 0.04, 0.04}, pos[3] = {0.3, 0.0, 0.02};
    eyes_cache_entry_t *e = eyes_cache_claim(&cache, SHAPE_BOX, size, pos, 5 * SEC);
    eyes_cache_set_answer(e, "gear", "gear", 0.9f, 6 * SEC);
    CHECK(e->state == CACHE_ANSWERED);
    CHECK(strcmp(e->label, "gear") == 0 && strcmp(e->cls, "gear") == 0);
    CHECK(!eyes_cache_retry_due(e, 100 * SEC));                  /* an answer is kept */

    eyes_cache_entry_t *f = eyes_cache_claim(&cache, SHAPE_BOX, size, pos, 7 * SEC);
    eyes_cache_set_failed(f, 10 * SEC);
    CHECK(!eyes_cache_retry_due(f, 10 * SEC + (uint64_t)WFS_EYES_RETRY_S * SEC - 1));
    CHECK(eyes_cache_retry_due(f, 10 * SEC + (uint64_t)WFS_EYES_RETRY_S * SEC));
}

static void test_long_label_is_cut(void) {
    eyes_cache_init(&cache);
    double size[3] = {0.04, 0.04, 0.04}, pos[3] = {0, 0, 0};
    eyes_cache_entry_t *e = eyes_cache_claim(&cache, SHAPE_BOX, size, pos, SEC);
    char big[200];
    memset(big, 'a', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    eyes_cache_set_answer(e, big, big, 1.0f, SEC);
    CHECK(strlen(e->label) == WFS_LABEL_MAX);                    /* cut, never overrun */
    CHECK(strlen(e->cls) == WFS_CLASS_LEN - 1);
}

static void test_eviction_takes_the_oldest(void) {
    eyes_cache_init(&cache);
    double size[3] = {0.04, 0.04, 0.04};
    for (int i = 0; i < WFS_EYES_CACHE_SLOTS; i++) {
        double pos[3] = {0.1 * i, 0.0, 0.0};                     /* far apart: all distinct */
        eyes_cache_claim(&cache, SHAPE_BOX, size, pos, (uint64_t)(i + 10) * SEC);
    }
    double first[3] = {0.0, 0.0, 0.0}, second[3] = {0.1, 0.0, 0.0};
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, first) != NULL);
    double fresh[3] = {50.0, 0.0, 0.0};
    eyes_cache_claim(&cache, SHAPE_BOX, size, fresh, 1000 * SEC);          /* table is full */
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, first) == NULL);       /* oldest evicted */
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, second) != NULL);
    CHECK(eyes_cache_match(&cache, SHAPE_BOX, size, fresh) != NULL);
}

static void test_rate_limit(void) {
    eyes_cache_init(&cache);
    for (int i = 0; i < WFS_COPROC_MAX_PER_MIN; i++) {
        CHECK(eyes_cache_rate_ok(&cache, 100 * SEC + (uint64_t)i * (SEC / 100)));
    }
    CHECK(!eyes_cache_rate_ok(&cache, 101 * SEC));               /* the 21st inside a minute */
    CHECK(!eyes_cache_rate_ok(&cache, 100 * SEC + (uint64_t)WFS_EYES_RATE_WINDOW_S * SEC - 1));
    CHECK(eyes_cache_rate_ok(&cache, 100 * SEC + (uint64_t)WFS_EYES_RATE_WINDOW_S * SEC));
}

int main(void) {
    test_match_tolerance();
    test_answer_and_failure();
    test_long_label_is_cut();
    test_eviction_takes_the_oldest();
    test_rate_limit();
    return UT_DONE();
}
