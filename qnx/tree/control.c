/* qnx/tree/control.c -- the files of /world/.wfs (pure: no QNX header).
 *
 * What they say and accept is filesystem-spec 6 and docs/content.md 6. A write is judged by
 * control_logic.c (ctl_parse_write: who may write it, whether the text is well formed, whether
 * the state allows it, in the order of FS-110) and this file carries out the action it returns.
 * A write that changes something (mode, estop, rules, plan) is audit-logged (FS-120) and, when
 * refused, explained through the caller's own why (FS-83).
 *
 * The messages to the other processes go through tree_send and tree_send_rules (main.c), the
 * move of a dry run through tree_move (queue.c); a host test supplies its own.
 */
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tree_ctx.h"

#ifndef WFS_BUILD_COMMIT
#define WFS_BUILD_COMMIT "unknown"      /* the image build passes -DWFS_BUILD_COMMIT=... */
#endif
#define WFS_VERSION_TEXT "0.1.0"

static const char *mode_word(uint32_t m) {
    return m == TREE_MODE_ACT ? "act" : (m == TREE_MODE_SIMULATE ? "simulate" : "observe");
}

/* ---- reading ---------------------------------------------------------------------------- */

static void timing_stats(const tree_ctx_t *c, wfs_timing_stats_t *st) {
    uint32_t *scratch = malloc(sizeof(uint32_t) * WFS_CTRL_TIMING_RING);
    memset(st, 0, sizeof *st);
    if (scratch != NULL && c->timing != NULL) timing_summarise(c->timing, scratch, st);
    free(scratch);
}

static size_t render_timing(tree_ctx_t *c, char *buf, size_t cap) {
    wfs_timing_stats_t st;
    timing_stats(c, &st);
    int n = snprintf(buf, cap,
                     "period_us %u\nsamples %llu\nmedian_us %u\np99_us %u\np999_us %u\n"
                     "max_us %u\noverruns %u\n",
                     (unsigned)c->timing->period_us, (unsigned long long)st.samples,
                     (unsigned)st.late_med_us, (unsigned)st.late_p99_us,
                     (unsigned)st.late_p999_us, (unsigned)st.late_max_us, (unsigned)st.overruns);
    return n < 0 || (size_t)n >= cap ? 0 : (size_t)n;
}

static size_t render_status(tree_ctx_t *c, char *buf, size_t cap) {
    wfs_scene_t *snap = malloc(sizeof *snap);
    unsigned objects = 0;
    double age = -1.0;
    if (snap != NULL && tree_snapshot(c, snap) == 0) {
        objects = snap->n_objects;
        age = (double)(tree_mono_ns() - snap->t_frame_ns) / 1e9;
    }
    free(snap);
    wfs_timing_stats_t st;
    timing_stats(c, &st);

    pthread_mutex_lock(&c->lock);
    uint32_t mode = c->mode, waiting = tl_queue_length(&c->queue);
    char last[sizeof c->last_line];
    snprintf(last, sizeof last, "%s", c->last_line[0] ? c->last_line : "none");
    pthread_mutex_unlock(&c->lock);

    /* The scene line says so while the block's layout version is not ours (technical-doc 3.4). */
    char scene[96];
    if (!c->scene_gate.healthy) {
        snprintf(scene, sizeof scene, "UNHEALTHY, block version not readable");
    } else {
        snprintf(scene, sizeof scene, "%u objects, %.2f s old", objects, age);
    }
    uint32_t period = c->timing != NULL && c->timing->period_us != 0 ? c->timing->period_us : 1u;
    int n = snprintf(buf, cap,
        "WorldFS %s   mode: %s   stop: %s\n"
        "arm     loop %u Hz  worst late %u us  overruns %u\n"
        "scene   %s\n"
        "queue   %u waiting\n"
        "last    %s\n",
        WFS_VERSION_TEXT, mode_word(mode), atomic_load(&c->safety->latched) ? "set" : "clear",
        1000000u / period, (unsigned)st.late_max_us, (unsigned)st.overruns, scene,
        (unsigned)waiting, last);
    return n < 0 || (size_t)n >= cap ? 0 : (size_t)n;
}

/* The newest cap bytes of the audit file, from the start of a line. */
static size_t render_log(tree_ctx_t *c, char *buf, size_t cap) {
    pthread_mutex_lock(&c->audit_lock);
    FILE *f = fopen(c->audit_path, "rb");
    size_t n = 0;
    if (f != NULL) {
        if (fseek(f, 0, SEEK_END) == 0) {
            long end = ftell(f);
            long from = end > (long)cap ? end - (long)cap : 0;
            if (end >= 0 && fseek(f, from, SEEK_SET) == 0) n = fread(buf, 1, cap, f);
        }
        fclose(f);
    }
    pthread_mutex_unlock(&c->audit_lock);
    return n;
}

size_t tree_control_render(tree_ctx_t *c, const tl_node_t *n, uint32_t uid, uint32_t *cursor,
                           char *buf, size_t cap) {
    int k;
    switch (n->sel) {
    case TC_STATUS:  return render_status(c, buf, cap);
    case TC_TIMING:  return render_timing(c, buf, cap);
    case TC_LOG:     return render_log(c, buf, cap);
    case TC_WHY:
        tree_why_get(c, uid, buf, cap);
        k = (int)strlen(buf);
        if (k > 0 && buf[k - 1] != '\n' && (size_t)k + 1 < cap) buf[k++] = '\n';
        return (size_t)k;
    case TC_PLAN:    tree_plan_get(c, uid, buf, cap); return strlen(buf);
    case TC_MODE:
        pthread_mutex_lock(&c->lock);
        k = ctl_format_mode((ctl_mode_e)c->mode, buf, cap);
        pthread_mutex_unlock(&c->lock);
        return k < 0 ? 0 : (size_t)k;
    case TC_ESTOP:
        k = ctl_format_estop(atomic_load(&c->safety->latched) != 0, buf, cap);
        return k < 0 ? 0 : (size_t)k;
    case TC_VERSION:
        k = snprintf(buf, cap, "WorldFS %s (ipc %d, shm %d) built %s commit %s for QNX SDP 8.0\n",
                     WFS_VERSION_TEXT, WFS_IPC_VERSION, WFS_SCENE_VERSION, __DATE__,
                     WFS_BUILD_COMMIT);
        return k < 0 || (size_t)k >= cap ? 0 : (size_t)k;
    case TC_RULES:
        pthread_mutex_lock(&c->lock);
        k = (int)(c->rules_len < cap ? c->rules_len : cap);
        if (c->rules_text != NULL) memcpy(buf, c->rules_text, (size_t)k);
        pthread_mutex_unlock(&c->lock);
        return (size_t)k;
    case TC_EVENTS:
        pthread_mutex_lock(&c->lock);
        k = (int)tl_events_read(&c->events, cursor, buf, cap);
        pthread_mutex_unlock(&c->lock);
        return (size_t)k;
    default:         return 0;
    }
}

/* ---- writing ---------------------------------------------------------------------------- */

static int write_estop(tree_ctx_t *c, const tl_cred_t *cr, int set) {
    wfs_msg_estop_req_t rq;
    wfs_msg_estop_reply_t rp;
    memset(&rq, 0, sizeof rq);
    memset(&rp, 0, sizeof rp);
    wfs_hdr_init(&rq.hdr, WFS_MSG_ESTOP, 0);
    rq.set = set ? 1 : 0;
    rq.uid = cr->uid;                         /* REAL ids; wfs-safety trusts them (I-13) */
    rq.gid = cr->gid;
    rq.ngroups = cr->ngroups;
    memcpy(rq.groups, cr->groups, sizeof rq.groups);
    int err = tree_send(c->safety_coid, &rq, sizeof rq, &rp, sizeof rp);
    if (err == 0) err = rp.err;
    char who[32];
    snprintf(who, sizeof who, "uid=%u", (unsigned)cr->uid);
    if (err == EPERM) tree_why_set(c, cr->uid, "Only members of operator may clear the stop.\n");
    if (err == EBUSY) {
        tree_why_set(c, cr->uid, "The stop cannot be cleared yet: a limit is still exceeded or "
                                 "the controller is silent.\n");
    }
    if (err == 0) tree_event(c, set ? "stop" : "clear", who, "");
    tree_audit(c, cr, set ? "stop" : "arm", "", "", err, NULL, 0);
    return err;
}

static int write_rules(tree_ctx_t *c, const tl_cred_t *cr, const char *data, size_t len) {
    wfs_msg_rules_reload_req_t hdr;
    wfs_msg_rules_reload_reply_t rp;
    memset(&hdr, 0, sizeof hdr);
    memset(&rp, 0, sizeof rp);
    wfs_hdr_init(&hdr.hdr, WFS_MSG_RULES_RELOAD, 0);
    hdr.text_len = (uint32_t)len;
    int err = tree_send_rules(c->referee_coid, &hdr, data, len, &rp);
    if (err == 0) err = rp.err;
    if (err == 0) {
        char *copy = malloc(len + 1);
        if (copy != NULL) {
            memcpy(copy, data, len);
            pthread_mutex_lock(&c->lock);
            free(c->rules_text);
            c->rules_text = copy;
            c->rules_len = len;
            pthread_mutex_unlock(&c->lock);
        }
    } else {                                                             /* FS-84 */
        char why[WFS_WHY_LEN];
        if (ctl_rules_fail_why(rp.error_line, why, sizeof why) > 0) tree_why_set(c, cr->uid, why);
    }
    tree_audit(c, cr, "rules", "", "", err, NULL, 0);
    return err;
}

/* A dry run of "mv <src> <dst>" or "rm <path>": the answer is read from .wfs/plan afterwards. */
static int write_plan(tree_ctx_t *c, const tl_cred_t *cr, const ctl_write_t *w) {
    const char *dst_path = w->action == CTLA_PLAN_RM ? "bin" : w->dst;   /* FS-59: rm is a move */
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    if (tree_snapshot(c, snap) != 0) { free(snap); return EAGAIN; }
    tl_node_t obj, place;
    int err = tl_resolve(snap, cr, w->src, &obj);
    if (err == 0) err = tl_resolve(snap, cr, dst_path, &place);
    free(snap);
    if (err) return err;
    if (obj.kind != TK_OBJECT) return EINVAL;

    char src[TL_MAX_PATH], dst[TL_MAX_PATH];
    if (tl_path_clean(w->src, src, sizeof src) != 0) snprintf(src, sizeof src, "%s", w->src);
    if (tl_path_clean(dst_path, dst, sizeof dst) != 0) snprintf(dst, sizeof dst, "%s", dst_path);
    err = tree_move(c, cr, obj.id, place.id, NULL, src, dst, 1);
    char body[WFS_CTL_PLAN_TEXT_MAX], head[2 * TL_MAX_PATH + 8], why[WFS_WHY_LEN];
    snprintf(head, sizeof head, "%s -> %s\n", src, dst);
    if (err == 0) {
        tree_plan_get(c, cr->uid, body, sizeof body);
    } else {
        tree_why_get(c, cr->uid, why, sizeof why);
        snprintf(body, sizeof body, "would be refused: %s\n%s", strerror(err), why);
    }
    char all[sizeof head + sizeof body];
    snprintf(all, sizeof all, "%s%s", head, body);
    tree_plan_set(c, cr->uid, all);
    return 0;                                      /* the write itself worked; read the answer */
}

int tree_control_write(tree_ctx_t *c, const tl_node_t *n, const tl_cred_t *cr, const char *data,
                       size_t len) {
    ctl_write_t w;
    wfs_cred_t cred;
    ctl_state_t st;
    if (n->sel < TC_STATUS || n->sel > TC_VERSION) return EINVAL;
    tl_to_cred(cr, &cred);
    st.latch_stopped = atomic_load(&c->safety->latched) != 0;
    int err = ctl_parse_write((res_ctl_e)(n->sel - TC_STATUS), &cred, WFS_GID_OPERATOR, &st, data,
                              len, &w);
    if (err) {
        if (w.why[0] != '\0') tree_why_set(c, cr->uid, w.why);
        if (n->sel == TC_MODE) tree_audit(c, cr, "mode", "", "", err, NULL, 0);
        return err;
    }
    switch (w.action) {
    case CTLA_SET_MODE:
        pthread_mutex_lock(&c->lock);
        c->mode = (uint32_t)w.mode;
        pthread_mutex_unlock(&c->lock);
        tree_event(c, "mode", mode_word((uint32_t)w.mode), "");
        tree_audit(c, cr, "mode", mode_word((uint32_t)w.mode), "", 0, NULL, 0);
        return 0;
    case CTLA_ESTOP_SET:    return write_estop(c, cr, 1);
    case CTLA_ESTOP_CLEAR:  return write_estop(c, cr, 0);
    case CTLA_RULES_RELOAD: return write_rules(c, cr, w.rules, w.rules_len);
    case CTLA_PLAN_MV:
    case CTLA_PLAN_RM:      return write_plan(c, cr, &w);
    default:                return EINVAL;
    }
}

void tree_control_init(tree_ctx_t *c, const char *rules_path) {
    FILE *f = fopen(rules_path, "rb");
    if (f == NULL) return;
    char *buf = malloc(WFS_RULES_MAX_BYTES);
    size_t n = buf != NULL ? fread(buf, 1, WFS_RULES_MAX_BYTES, f) : 0;
    fclose(f);
    if (n > 0) {
        tl_cred_t root;
        memset(&root, 0, sizeof root);
        if (write_rules(c, &root, buf, n) != 0) {
            fprintf(stderr, "wfs-tree: the referee refused the rules file %s\n", rules_path);
        }
    }
    free(buf);
}
