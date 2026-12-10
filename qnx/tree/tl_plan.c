/* qnx/tree/tl_plan.c -- the plan text of /whatif/.wfs/commit and /past/<time>/.wfs/restore (pure).
 *
 * commit_plan() (qnx/whatif/commit.h) compares a target scene with the live one and judges every
 * step it would take, with the real referee and the planner; commit_format() writes the result as
 * the text `wfs commit` reads. This file feeds them the caller's identity, the rules the referee
 * runs and the clock, and keeps their large work areas static (about 8 MB, touched only while a
 * plan is made). One plan is made at a time; a second reader waits.
 */
#include <errno.h>
#include <pthread.h>
#include <string.h>

#include "tl_log.h"
#include "tl_view.h"
#include "../whatif/commit.h"

static pthread_mutex_t plan_lock = PTHREAD_MUTEX_INITIALIZER;
static wfs_scene_t p_live, p_work;
static placement_grid_t p_grid;
static wfs_rules_t p_rules;
static wfs_commit_plan_t p_plan;
static wfs_seg_scratch_t p_seg;
static wfs_traj_sample_t p_samples[WFS_TRAJ_MAX_SAMPLES];

/* The planner's search stops at a time budget; this is its clock, in milliseconds. */
static double clock_ms(void *arg) {
    (void)arg;
    return (double)tree_mono_ns() / 1e6;
}

const wfs_rules_t *tv_rules(tree_ctx_t *c, wfs_rules_t *out) {
    const wfs_rules_t *r = NULL;
    pthread_mutex_lock(&c->lock);
    if (c->rules_text != NULL) {
        /* A text that does not parse gives a failed table, which refuses every move: the same
         * fail-closed reading the referee has of a rules file it cannot read. */
        (void)rules_parse(c->rules_text, c->rules_len, out, NULL);
        r = out;
    }
    pthread_mutex_unlock(&c->lock);
    return r;
}

int tv_plan(tree_ctx_t *c, const tl_cred_t *cr, const wfs_scene_t *target, const char *title,
            char *buf, size_t cap, size_t *len) {
    int err = 0;
    pthread_mutex_lock(&plan_lock);
    if (tree_snapshot(c, &p_live) != 0) {
        err = EAGAIN;
    } else {
        wfs_commit_ctx_t cx;
        memset(&cx, 0, sizeof cx);
        cx.rq.msg.uid = cr->uid;
        cx.rq.msg.gid = cr->gid;
        cx.rq.msg.caller_pid = cr->pid;
        cx.rq.msg.ngroups = cr->ngroups < WFS_IPC_MAX_GROUPS ? cr->ngroups : WFS_IPC_MAX_GROUPS;
        memcpy(cx.rq.msg.groups, cr->groups, cx.rq.msg.ngroups * sizeof cx.rq.msg.groups[0]);
        cx.rq.world.act = 1;                       /* a plan moves nothing: it is never held back */
        cx.rules = tv_rules(c, &p_rules);
        cx.grid = &p_grid;
        cx.work = &p_work;
        cx.seg = &p_seg;
        cx.samples = p_samples;
        cx.sample_cap = WFS_TRAJ_MAX_SAMPLES;
        cx.now_ms = clock_ms;
        (void)commit_plan(&p_live, target, tree_mono_ns(), &cx, &p_plan);
        int n = commit_format(&p_plan, title, buf, cap);
        if (n < 0) err = EFBIG; else *len = (size_t)n;
    }
    pthread_mutex_unlock(&plan_lock);
    return err;
}
