/* qnx/whatif/commit.c -- the difference between two scenes as ordered, judged mv steps (see
 * commit.h). Pure logic. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "commit.h"
#include "whatif.h"

static const wfs_object_t *find_obj(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->objects[i].id == id && sc->objects[i].state != ST_LOST) {
            return &sc->objects[i];
        }
    }
    return NULL;
}

static void copy_name(char *dst, const char *src) {
    memset(dst, 0, WFS_NAME_LEN);
    size_t n = strnlen(src, WFS_NAME_LEN - 1);
    memcpy(dst, src, n);
}

/* ---- The difference ------------------------------------------------------------------------- */

static void find_wanted(const wfs_scene_t *live, const wfs_scene_t *target, wfs_commit_plan_t *out) {
    uint32_t n = target->n_objects < WFS_MAX_OBJECTS ? target->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *t = &target->objects[i];
        const wfs_object_t *l = find_obj(live, t->id);
        if (t->state == ST_LOST) {
            continue;
        }
        if (l == NULL) {
            out->n_missing++;
            continue;
        }
        int moves = t->parent_id != l->parent_id;
        int renames = strncmp(t->name, l->name, WFS_NAME_LEN) != 0;
        if (moves && !whatif_can_hold(live, t->parent_id)) {
            out->n_no_place++;
            continue;
        }
        if (!moves && !renames) {
            continue;
        }
        wfs_commit_want_t *w = &out->want[out->n_wanted++];
        memset(w, 0, sizeof *w);
        w->kind = moves ? COMMIT_MOVE : COMMIT_RENAME;
        w->object_id = t->id;
        w->dst_id = moves ? t->parent_id : l->parent_id;
        if (renames) {
            copy_name(w->name, t->name);
        }
    }
}

/* ---- One step on the scratch scene ---------------------------------------------------------- */

typedef struct {
    int32_t     err;
    wfs_check_e check;
    char        why[WFS_WHY_LEN];
} refusal_t;

static void path_join(char *out, size_t n, const char *parent, const char *name) {
    if (parent[0] == '\0') {
        snprintf(out, n, "lost+found/%.47s", name);
    } else {
        snprintf(out, n, "%.140s/%.47s", parent, name);
    }
}

/* Fills step (paths, ids) from the scratch scene as it is before the step. */
static void describe(const wfs_scene_t *work, const wfs_commit_want_t *w, wfs_commit_step_t *s) {
    const wfs_object_t *o = find_obj(work, w->object_id);
    memset(s, 0, sizeof *s);
    s->kind = w->kind;
    s->object_id = w->object_id;
    s->dst_id = w->dst_id;
    memcpy(s->name, w->name, sizeof s->name);
    referee_path_of(work, w->object_id, s->src, sizeof s->src);
    referee_path_of(work, w->dst_id, s->dst, sizeof s->dst);
    if (o != NULL) {
        s->placement = o->pose;
    }
    if (w->name[0] != '\0') {
        char parent[WFS_COMMIT_PATH_MAX];
        memcpy(parent, s->dst, sizeof parent);
        path_join(s->dst, sizeof s->dst, parent, w->name);
    }
}

static void judge_request(const wfs_commit_ctx_t *ctx, const wfs_commit_want_t *w,
                          uint32_t req_id, referee_request_t *r) {
    *r = ctx->rq;
    wfs_hdr_init(&r->msg.hdr, (uint16_t)WFS_MSG_JUDGE_REQ, req_id);
    r->msg.object_id = w->object_id;
    r->msg.dst_id = w->dst_id;
    r->msg.flags |= WFS_REQ_F_DRY_RUN;      /* nothing is queued; the verdict is the same */
}

/* PLACEHOLDER sentences: the name rules (FS-6, FS-10, FS-53) are the tree's, not a numbered check
 * of content.md 4.2, so why.c has no row for them. */
static void name_sentence(refusal_t *why, int rc, const char *name, const char *dst) {
    if (rc == EEXIST) {
        snprintf(why->why, sizeof why->why, "%.120s already has something called %.47s.\n", dst,
                 name);
    } else if (rc == EINVAL) {
        snprintf(why->why, sizeof why->why, "%.47s is not a name an object may have.\n", name);
    }
}

/* Tries one step on work. 0: approved and applied to work, step filled in. Else the refusal. */
static int try_step(const wfs_commit_ctx_t *ctx, wfs_scene_t *work, const wfs_commit_want_t *w,
                    uint64_t now_ns, uint32_t req_id, wfs_commit_step_t *step, refusal_t *why) {
    wfs_object_t *o = (wfs_object_t *)find_obj(work, w->object_id);
    describe(work, w, step);
    memset(why, 0, sizeof *why);
    if (o == NULL) {
        why->err = ENOENT;
        return ENOENT;
    }
    /* FS-6, FS-10 and FS-53 come before the referee; a plain move keeps the name, which must
     * still be free in the destination */
    int rc = whatif_name_check(work, w->object_id, w->dst_id,
                               w->name[0] != '\0' ? w->name : o->name);
    if (rc != 0) {
        why->err = rc;
        char where[WFS_COMMIT_PATH_MAX];
        referee_path_of(work, w->dst_id, where, sizeof where);
        name_sentence(why, rc, w->name[0] != '\0' ? w->name : o->name, where);
        return rc;
    }
    if (w->kind == COMMIT_MOVE) {
        referee_request_t r;
        referee_verdict_t v;
        judge_request(ctx, w, req_id, &r);
        memset(&v, 0, sizeof v);
        rc = referee_judge(work, &r, now_ns, ctx->rules, ctx->grid, &v);
        if (rc != 0) {
            why->err = rc;
            why->check = v.check_id;
            memcpy(why->why, v.why, sizeof why->why);
            return rc;
        }
        step->placement = v.placement;
        step->speed_frac = v.speed_frac;
        rc = commit_plan_step(ctx, work, o, w->dst_id, &v.placement, v.speed_frac, req_id,
                              &step->n_samples, &why->check, why->why, sizeof why->why);
        if (rc != 0) {
            why->err = rc;
            return rc;
        }
        o->parent_id = w->dst_id;
        o->pose = v.placement;
    }
    if (w->name[0] != '\0') {
        copy_name(o->name, w->name);
    }
    return 0;
}

/* ---- The plan ------------------------------------------------------------------------------- */

static void stop_at(wfs_commit_plan_t *out, const wfs_commit_step_t *step, const refusal_t *why) {
    out->step[out->n_steps] = *step;
    out->err = why->err;
    out->err_step = (int32_t)out->n_steps;
    snprintf(out->check, sizeof out->check, "%s", wfs_check_name(why->check));
    memcpy(out->why, why->why, sizeof out->why);
    out->n_steps++;
}

int commit_plan(const wfs_scene_t *live, const wfs_scene_t *target, uint64_t now_ns,
                const wfs_commit_ctx_t *ctx, wfs_commit_plan_t *out) {
    if (out == NULL) {
        return EINVAL;
    }
    memset(out, 0, sizeof *out);
    out->err_step = -1;
    if (live == NULL || target == NULL || ctx == NULL || ctx->grid == NULL || ctx->work == NULL ||
        (ctx->seg != NULL && (ctx->samples == NULL || ctx->sample_cap <= 0 ||
                              ctx->now_ms == NULL))) {
        out->err = EINVAL;
        return EINVAL;
    }
    find_wanted(live, target, out);
    memcpy(ctx->work, live, sizeof *ctx->work);
    ctx->work->seq = 0;

    uint32_t left = out->n_wanted;
    int progressed = 1;
    while (left > 0 && progressed) {
        progressed = 0;
        for (uint32_t i = 0; i < out->n_wanted && left > 0; i++) {
            wfs_commit_step_t step;
            refusal_t why;
            if (out->done[i] ||
                try_step(ctx, ctx->work, &out->want[i], now_ns, out->n_steps + 1, &step, &why)) {
                continue;
            }
            out->done[i] = 1;
            if (step.n_samples > 1) {
                out->duration_s += (step.n_samples - 1) * (WFS_CTRL_PERIOD_US * 1e-6);
            }
            out->step[out->n_steps++] = step;
            left--;
            progressed = 1;
        }
    }
    for (uint32_t i = 0; i < out->n_wanted; i++) {       /* the first one still refused */
        if (!out->done[i]) {
            wfs_commit_step_t step;
            refusal_t why;
            if (try_step(ctx, ctx->work, &out->want[i], now_ns, out->n_steps + 1, &step, &why)) {
                stop_at(out, &step, &why);
                return out->err;
            }
        }
    }
    return 0;
}
