// SOURCES: qnx/eyes/labeler.c qnx/eyes/label_accept.c qnx/eyes/label_cache.c qnx/eyes/sanitize.c qnx/eyes/coproc_client.c qnx/eyes/coproc_label.c qnx/eyes/coproc_common.c qnx/eyes/sockline.c
/* tests/unit/test_eyes_labeler.c -- one labeler job: ask about each object, settle every item,
 * hand the mailbox back (labeler.c), over the scripted socket of eyes_sock_script.h.
 *
 * What matters: every item ends ANSWERED or FAILED (a PENDING entry that is never settled would
 * never be asked again); a refused or missing reply names nothing; the mailbox is released only
 * after the whole job; a broken connection is closed and the next item opens a new one. */
#include <stdint.h>
#include <string.h>

#include "eyes_sock_script.h"
#include "../../qnx/eyes/eyes_priv.h"
#include "ut.h"

static eyes_ctx_t g_ctx;                       /* 1.4 MB: static */

static void item_set(int i, uint32_t id, double x) {
    eyes_job_item_t *it = &g_ctx.job_item[i];
    memset(it, 0, sizeof *it);
    it->key.shape = SHAPE_BOX;
    it->key.size[0] = it->key.size[1] = it->key.size[2] = 0.05;
    it->key.pos[0] = x;
    it->id = id;
    snprintf(it->cls, sizeof it->cls, "box");
    snprintf(it->color, sizeof it->color, "red");
    it->full_m[0] = it->full_m[1] = it->full_m[2] = 0.05;
    it->png_len = 4;
    memcpy(it->png, "\x89PNG", 4);
    eyes_cache_claim(&g_ctx.cache, it->key.shape, it->key.size, it->key.pos, 1);
}

static eyes_cache_entry_t *entry(int i) {
    eyes_job_item_t *it = &g_ctx.job_item[i];
    return eyes_cache_match(&g_ctx.cache, it->key.shape, it->key.size, it->key.pos);
}

static void job_reset(int n) {
    memset(&g_ctx, 0, sizeof g_ctx);
    pthread_mutex_init(&g_ctx.lock, NULL);
    pthread_cond_init(&g_ctx.cv, NULL);
    eyes_cache_init(&g_ctx.cache);
    g_ctx.host = "10.0.2.2";
    g_ctx.coproc_port = 47004;
    script_net_reset();
    g_net.step_ns = 1000;
    for (int i = 0; i < n; i++) item_set(i, 11u + (uint32_t)i, 0.1 * i);
    g_ctx.job_n = n;
    g_ctx.job_ready = 1;
}

static void script_str(const char *s) {
    script_net_script(s, strlen(s));
}

static void test_answers_and_refusals(void) {
    int fd = -1;
    job_reset(3);
    script_str("OK 11 gear 0.9 0 -\n"
               "OK 12 ../../etc/passwd 0.9 0 -\n"    /* hostile: sanitised to a plain word */
               "NONE 13\n");
    eyes_labeler_job(&g_ctx, &fd, 3);
    CHECK_EQ_INT(g_ctx.job_ready, 0);                           /* the mailbox is back */
    CHECK_EQ_INT(g_net.connects, 1);                            /* one connection for the job */
    CHECK_EQ_INT(fd, 7);                                        /* and it is kept */
    CHECK_EQ_INT(g_net.closes, 0);
    CHECK_EQ_INT(entry(0)->state, CACHE_ANSWERED);
    CHECK_STR_EQ(entry(0)->cls, "gear");
    CHECK(entry(0)->confidence > 0.89f);
    CHECK_EQ_INT(entry(1)->state, CACHE_ANSWERED);              /* the label survives, cleaned */
    CHECK(strchr(entry(1)->cls, '/') == NULL && strchr(entry(1)->cls, '.') == NULL);
    CHECK(strchr(entry(1)->label, '/') == NULL && strchr(entry(1)->label, '.') == NULL);
    CHECK_EQ_INT(entry(2)->state, CACHE_FAILED);                /* "NONE": not named, asked later */
    /* three requests went out, each a LABEL line with its own id, then the PNG */
    CHECK(memcmp(g_net.out, "LABEL 11 box ", 13) == 0);
    CHECK(strstr((const char *)g_net.out, "LABEL 12 box ") != NULL);
    CHECK(strstr((const char *)g_net.out, "LABEL 13 box ") != NULL);
}

static void test_nothing_left_after_sanitising(void) {
    int fd = -1;
    job_reset(1);
    script_str("OK 11 ../.. 0.9 0 -\n");
    eyes_labeler_job(&g_ctx, &fd, 1);
    CHECK_EQ_INT(entry(0)->state, CACHE_FAILED);                /* "" is not a name: refused */
    CHECK_EQ_INT(entry(0)->cls[0], 0);
    job_reset(1);
    script_str("OK 99 gear 0.9 0 -\n");                         /* answers another request */
    eyes_labeler_job(&g_ctx, &fd, 1);
    CHECK_EQ_INT(entry(0)->state, CACHE_FAILED);
    CHECK_EQ_INT(g_ctx.job_ready, 0);
}

static void test_broken_connection_is_dropped(void) {
    int fd = -1;
    job_reset(2);
    script_str("OK 11 gear 0.9 0 -\n");                         /* the second reply never comes */
    eyes_labeler_job(&g_ctx, &fd, 2);
    CHECK_EQ_INT(entry(0)->state, CACHE_ANSWERED);
    CHECK_EQ_INT(entry(1)->state, CACHE_FAILED);                /* settled, not left PENDING */
    CHECK_EQ_INT(g_net.closes, 1);
    CHECK_EQ_INT(fd, -1);                                       /* the next job opens a new one */
    CHECK_EQ_INT(g_ctx.job_ready, 0);
}

static void test_no_coprocessor(void) {
    int fd = -1;
    job_reset(2);
    g_net.connect_fd = -1;
    eyes_labeler_job(&g_ctx, &fd, 2);
    CHECK_EQ_INT(entry(0)->state, CACHE_FAILED);
    CHECK_EQ_INT(entry(1)->state, CACHE_FAILED);
    CHECK_EQ_INT(fd, -1);
    CHECK_EQ_INT((long long)g_net.out_len, 0);                  /* nothing sent to nobody */
    CHECK_EQ_INT(g_ctx.job_ready, 0);
}

static void test_unaskable_item(void) {
    int fd = -1;
    job_reset(1);
    snprintf(g_ctx.job_item[0].cls, sizeof g_ctx.job_item[0].cls, "cube");   /* not a shape word */
    script_str("OK 11 gear 0.9 0 -\n");
    eyes_labeler_job(&g_ctx, &fd, 1);
    CHECK_EQ_INT(entry(0)->state, CACHE_FAILED);                /* the line could not be built */
    CHECK_EQ_INT((long long)g_net.out_len, 0);
    CHECK_EQ_INT(g_net.connects, 0);
}

int main(void) {
    test_answers_and_refusals();
    test_nothing_left_after_sanitising();
    test_broken_connection_is_dropped();
    test_no_coprocessor();
    test_unaskable_item();
    return UT_DONE();
}
