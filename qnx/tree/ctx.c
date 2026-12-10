/* qnx/tree/ctx.c -- the parts of wfs-tree's state that need no QNX call (pure): the scene
 * snapshot, the audit line, the event ring and the why and plan texts of each caller.
 *
 * The clock, the time zone and the user table are main.c's (tree_ctx.h, tl_log.h); everything
 * else is here so it runs in a host test. Callers do not hold c->lock when they call these:
 * tree_event and the text functions take it themselves.
 */
#include <stdio.h>
#include <string.h>

#include "tl_log.h"
#include "tree_ctx.h"

void tree_ctx_init(tree_ctx_t *c) {
    memset(c, 0, sizeof *c);
    wfs_seqlock_init_gate(&c->scene_gate);
    tl_queue_init(&c->queue);
    tl_events_init(&c->events);
    ctl_texts_init(&c->texts);
    links_init(&c->links);
    locks_init(&c->locks);
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        logring_init(&c->hist[i], c->hist_store[i], WFS_HISTORY_LINES, WFS_HISTORY_LINE_MAX);
    }
    for (int i = 0; i < WFS_TREE_WAITERS; i++) {
        c->waiters[i].rcvid = 0;
    }
    c->mode = TREE_MODE_OBSERVE;                     /* FS-3: it starts in observe */
    c->spec_version = 1;
    c->referee_coid = c->plan_coid = c->ctrl_coid = c->scene_coid = c->safety_coid = -1;
}

int tree_snapshot(tree_ctx_t *c, wfs_scene_t *out) {
    int log_now = 0;
    int r = wfs_seqlock_read_checked(&c->scene_gate, c->scene, out, tree_mono_ns(), &log_now);
    if (log_now) {                                  /* once per mismatch episode */
        fprintf(stderr, "wfs-tree: scene block has version %u, this build reads %u\n",
                (unsigned)c->scene_gate.seen_version, (unsigned)WFS_SCENE_VERSION);
    }
    return r;
}

int tree_scene_stale(const wfs_scene_t *s) {
    uint64_t now = tree_mono_ns();
    return s->t_frame_ns == 0 || now > s->t_frame_ns + WFS_STALE_LIMIT_NS;
}

void tree_audit(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *src,
                const char *dst, int verdict, const char *rule, uint32_t dur_ms) {
    char line[512];
    size_t n = tl_audit_format(line, sizeof line, tree_now_ns(), cr, op, src, dst, verdict, rule,
                               dur_ms);
    pthread_mutex_lock(&c->audit_lock);
    /* The file is opened for append; one fwrite and a flush per line, under the lock, so lines of
     * two threads never mix. A line that could not be made or written is a degraded log (FS-123). */
    if (n == 0 || c->audit_fp == NULL || fwrite(line, 1, n, c->audit_fp) != n ||
        fflush(c->audit_fp) != 0) {
        c->audit_degraded = 1;
    }
    pthread_mutex_unlock(&c->audit_lock);
}

void tree_event(tree_ctx_t *c, const char *type, const char *path, const char *detail) {
    pthread_mutex_lock(&c->lock);
    tl_events_push(&c->events, tree_now_ns(), type, path, detail);
    pthread_mutex_unlock(&c->lock);
}

void tree_why_set(tree_ctx_t *c, uint32_t uid, const char *text) {
    pthread_mutex_lock(&c->lock);
    ctl_text_set(&c->texts, CTX_WHY, uid, text);
    pthread_mutex_unlock(&c->lock);
}

void tree_why_get(tree_ctx_t *c, uint32_t uid, char *out, size_t cap) {
    pthread_mutex_lock(&c->lock);
    (void)ctl_text_get(&c->texts, CTX_WHY, uid, out, cap);
    pthread_mutex_unlock(&c->lock);
}

void tree_why_clear(tree_ctx_t *c, uint32_t uid) {
    pthread_mutex_lock(&c->lock);
    ctl_text_clear(&c->texts, CTX_WHY, uid);              /* content.md 4.4: empty after a success */
    pthread_mutex_unlock(&c->lock);
}

void tree_plan_set(tree_ctx_t *c, uint32_t uid, const char *text) {
    pthread_mutex_lock(&c->lock);
    ctl_text_set(&c->texts, CTX_PLAN, uid, text);
    pthread_mutex_unlock(&c->lock);
}

void tree_plan_get(tree_ctx_t *c, uint32_t uid, char *out, size_t cap) {
    pthread_mutex_lock(&c->lock);
    (void)ctl_text_get(&c->texts, CTX_PLAN, uid, out, cap);
    pthread_mutex_unlock(&c->lock);
}

void tree_event_refused(tree_ctx_t *c, int err, const char *path) {
    char num[16];
    const char *name = audit_errno_name(err);
    if (name == NULL) {                                  /* not in filesystem-spec 8.1: the number */
        snprintf(num, sizeof num, "E%d", err);
        name = num;
    }
    tree_event(c, "refused", path, name);
}

void tree_last_set(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *src,
                   const char *dst, int verdict, uint32_t dur_ms) {
    wfs_civil_t civ;
    uint32_t ms;
    char user[32], line[sizeof c->last_line];
    (void)tree_civil_of(tree_now_ns(), &civ, &ms);
    if (tree_user_name(cr->uid, user, sizeof user) != 0) {
        snprintf(user, sizeof user, "uid%u", (unsigned)cr->uid);
    }
    /* "10:41:07 ok   mv shelf/gear -> orders/1042   8.2 s   by vishav" (content.md 6.1) */
    snprintf(line, sizeof line, "%02d:%02d:%02d %-4s %s %s -> %s   %.1f s   by %s", civ.hour,
             civ.min, civ.sec, tl_result_word(verdict), op, src, dst, (double)dur_ms / 1000.0, user);
    for (char *p = line; *p != '\0'; p++) {              /* a typed path must not break the line */
        if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7f) *p = '?';
    }
    pthread_mutex_lock(&c->lock);
    snprintf(c->last_line, sizeof c->last_line, "%s", line);
    pthread_mutex_unlock(&c->lock);
}

void tree_event_to(tree_ctx_t *c, const char *type, const char *from, const char *to) {
    char detail[TL_MAX_PATH + 4];
    snprintf(detail, sizeof detail, "-> %s", to);        /* "moved shelf/gear -> orders/1042" */
    tree_event(c, type, from, detail);
}
