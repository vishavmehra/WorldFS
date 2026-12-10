/* qnx/eyes/labeler.c -- the only thread that talks to the coprocessor for LABEL.
 *
 * Takes one job at a time from the mailbox (up to WFS_COPROC_BATCH objects, each with its PNG
 * crop), asks about each object in turn, and writes the answers into the label cache. Every
 * item ends as ANSWERED or FAILED: a PENDING entry that was never settled would never be asked
 * again. The line format and the reply parser are lane L4's coproc_proto.c (pure); this file
 * only moves bytes between them and the socket.
 *
 * Labels are text from a model and are untrusted (I-11). The reply goes through
 * coproc_parse_label_reply, then eyes_label_accept (coproc_label_usable, sanitize_label,
 * sanitize_make_name; D-87), before a label reaches the cache, the cluster block, or any path
 * wfs-scene builds. A reply that fails is refused: the entry is FAILED and nothing is named.
 */
#include <stdio.h>
#include <string.h>

#include "eyes_priv.h"
#include "label_accept.h"
#include "sockio.h"

/* One request: the header line (at most WFS_COPROC_REQ_MAX bytes) then the PNG. */
static uint8_t request[WFS_COPROC_REQ_MAX + WFS_EYES_CROP_MAX_BYTES];
static char reply_line[WFS_COPROC_REPLY_MAX + 2u];

/* The answer, or nothing, goes into the cache entry the item stands for. */
static void settle_item(eyes_ctx_t *c, const eyes_job_item_t *it, const wfs_coproc_label_t *l,
                        uint64_t now) {
    pthread_mutex_lock(&c->lock);
    eyes_cache_entry_t *e = eyes_cache_match(&c->cache, it->key.shape, it->key.size, it->key.pos);
    if (e != NULL) {                                /* NULL: evicted meanwhile, nothing to settle */
        char word[WFS_LABEL_MAX + 1];
        char name[WFS_NAME_LEN];
        /* The one door (label_accept.h): a reply that is not usable, or whose label is nothing
         * after sanitising, is refused. The sanitised word is the class the referee's rules look
         * up; the name is what the scene starts from, and wfs-scene makes it unique against the
         * names it already holds. */
        if (l == NULL || eyes_label_accept(l, it->cls, word, name) != 0) {
            eyes_cache_set_failed(e, now);
        } else {
            eyes_cache_set_answer(e, name, word, (float)l->conf, now);
        }
    }
    pthread_mutex_unlock(&c->lock);
}

/* Ask about one object. Returns the connection to keep (-1 if it broke or never opened). */
static int ask_one(eyes_ctx_t *c, int fd, const eyes_job_item_t *it) {
    wfs_coproc_label_t l;
    memset(&l, 0, sizeof l);
    int ok = 0;
    int hdr = coproc_format_label((char *)request, WFS_COPROC_REQ_MAX, it->id, it->cls,
                                  it->full_m, it->color, it->png_len);
    if (hdr > 0 && fd < 0) fd = eyes_coproc_connect(c->host, c->coproc_port);
    if (hdr > 0 && fd >= 0) {
        memcpy(&request[hdr], it->png, it->png_len);
        int n = eyes_coproc_roundtrip(fd, (const char *)request, (size_t)hdr + it->png_len,
                                      reply_line, sizeof reply_line - 1u);
        if (n < 0) {                                /* timeout, closed, or an over-long line */
            eyes_tcp_close(fd);
            fd = -1;
        } else {
            ok = coproc_parse_label_reply(reply_line, (size_t)n, it->id, &l) !=
                 WFS_COPROC_KIND_BAD;
        }
    }
    settle_item(c, it, ok ? &l : NULL, eyes_now_ns());
    return fd;
}

void eyes_labeler_job(eyes_ctx_t *c, int *fd, int n) {
    /* The items are ours until job_ready is cleared: the pipeline writes them only while it is 0,
     * and the mutex the caller took to see job_ready orders its writes before our reads. */
    for (int i = 0; i < n; i++) *fd = ask_one(c, *fd, &c->job_item[i]);
    pthread_mutex_lock(&c->lock);
    c->job_ready = 0;                               /* the pipeline may post the next job */
    pthread_mutex_unlock(&c->lock);
}

void *eyes_labeler_thread(void *arg) {
    eyes_ctx_t *c = arg;
    int fd = -1;
    for (;;) {
        pthread_mutex_lock(&c->lock);
        while (!c->job_ready) pthread_cond_wait(&c->cv, &c->lock);
        int n = c->job_n;
        pthread_mutex_unlock(&c->lock);
        eyes_labeler_job(c, &fd, n);
    }
    return NULL;
}
