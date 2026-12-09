// SOURCES: qnx/ask/runlist.c
/* tests/unit/test_ask_runlist.c -- SEC-91: a CMDS list stops at the first failure and says how far
 * it got. The runner is a scripted one that fails on a chosen command and records what it was given. */
#include <string.h>

#include "../../qnx/ask/runlist.h"
#include "ut.h"

typedef struct {
    int fail_at;                    /* index of the command that fails, -1 for none */
    int calls;
    int order[WFS_ASK_MAX_CMDS + 4];
} script_t;

static int script_run(const ask_cmd_t *c, void *ctx) {
    script_t *f = ctx;
    int idx = c->a[0] - '0';        /* the test names its commands "0", "1", ... */
    if (f->calls < (int)(sizeof f->order / sizeof f->order[0])) f->order[f->calls] = idx;
    f->calls++;
    return idx == f->fail_at ? 1 : 0;
}

static void make_cmds(ask_cmd_t *c, int n) {
    memset(c, 0, (size_t)n * sizeof *c);
    for (int i = 0; i < n; i++) {
        c[i].kind = ASK_MV;
        c[i].a[0] = (char)('0' + i);
    }
}

static void test_all_succeed(void) {
    ask_cmd_t c[3];
    script_t f = { -1, 0, {0} };
    int done = -1;
    make_cmds(c, 3);
    CHECK_EQ_INT(ask_run_list(c, 3, script_run, &f, &done), 0);
    CHECK_EQ_INT(done, 3);
    CHECK_EQ_INT(f.calls, 3);
}

static void test_stops_at_first_failure(void) {
    ask_cmd_t c[5];
    make_cmds(c, 5);
    for (int at = 0; at < 5; at++) {
        script_t f = { at, 0, {0} };
        int done = -1;
        CHECK_EQ_INT(ask_run_list(c, 5, script_run, &f, &done), -1);
        CHECK_EQ_INT(done, at);                 /* the failed one is not counted */
        CHECK_EQ_INT(f.calls, at + 1);          /* nothing after it is run */
        for (int i = 0; i <= at; i++) CHECK_EQ_INT(f.order[i], i);
    }
}

static void test_edges(void) {
    ask_cmd_t c[1];
    script_t f = { -1, 0, {0} };
    int done = 7;
    make_cmds(c, 1);
    CHECK_EQ_INT(ask_run_list(c, 0, script_run, &f, &done), 0);       /* nothing to run */
    CHECK_EQ_INT(done, 0);
    CHECK_EQ_INT(ask_run_list(NULL, 1, script_run, &f, &done), -1);
    CHECK_EQ_INT(done, 0);
    CHECK_EQ_INT(ask_run_list(c, 1, NULL, &f, &done), -1);
    CHECK_EQ_INT(ask_run_list(c, -1, script_run, &f, &done), -1);
    CHECK_EQ_INT(ask_run_list(c, 1, script_run, &f, NULL), -1);
    CHECK_EQ_INT(f.calls, 0);
}

static void test_progress_text(void) {
    char buf[32];
    CHECK_EQ_INT(ask_progress_text(buf, sizeof buf, 2, 3), 11);
    CHECK_STR_EQ(buf, "2 of 3 done");
    CHECK_EQ_INT(ask_progress_text(buf, sizeof buf, 0, 20), 12);
    CHECK_STR_EQ(buf, "0 of 20 done");
    CHECK_EQ_INT(ask_progress_text(buf, sizeof buf, 3, 3), 11);
    CHECK_STR_EQ(buf, "3 of 3 done");
    CHECK_EQ_INT(ask_progress_text(buf, 5, 2, 3), -1);             /* too small: no half text */
    CHECK_STR_EQ(buf, "");
    CHECK_EQ_INT(ask_progress_text(buf, sizeof buf, 4, 3), -1);    /* more done than total */
    CHECK_EQ_INT(ask_progress_text(buf, sizeof buf, -1, 3), -1);
    CHECK_EQ_INT(ask_progress_text(NULL, 8, 1, 3), -1);
    CHECK_EQ_INT(ask_progress_text(buf, 0, 1, 3), -1);
}

int main(void) {
    test_all_succeed();
    test_stops_at_first_failure();
    test_edges();
    test_progress_text();
    return UT_DONE();
}
