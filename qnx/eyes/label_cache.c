/* qnx/eyes/label_cache.c -- see label_cache.h. Pure. */
#include "label_cache.h"

#include <math.h>
#include <string.h>

void eyes_cache_init(eyes_cache_t *c) {
    memset(c, 0, sizeof *c);
}

static int same_cluster(const eyes_cache_entry_t *e, uint32_t shape, const double size[3],
                        const double pos[3]) {
    if (e->state == CACHE_FREE || e->shape != shape) return 0;
    for (int k = 0; k < 3; k++) {
        if (fabs(e->size[k] - size[k]) > WFS_EYES_CACHE_SIZE_M) return 0;
        if (fabs(e->pos[k] - pos[k]) > WFS_EYES_CACHE_POS_M) return 0;
    }
    return 1;
}

eyes_cache_entry_t *eyes_cache_match(eyes_cache_t *c, uint32_t shape, const double size[3],
                                     const double pos[3]) {
    for (int i = 0; i < WFS_EYES_CACHE_SLOTS; i++) {
        if (same_cluster(&c->e[i], shape, size, pos)) return &c->e[i];
    }
    return NULL;
}

eyes_cache_entry_t *eyes_cache_claim(eyes_cache_t *c, uint32_t shape, const double size[3],
                                     const double pos[3], uint64_t now_ns) {
    eyes_cache_entry_t *victim = &c->e[0];
    for (int i = 0; i < WFS_EYES_CACHE_SLOTS; i++) {
        if (c->e[i].state == CACHE_FREE) { victim = &c->e[i]; break; }
        if (c->e[i].t_ns < victim->t_ns) victim = &c->e[i];     /* the oldest */
    }
    memset(victim, 0, sizeof *victim);
    victim->state = CACHE_PENDING;
    victim->shape = shape;
    memcpy(victim->size, size, sizeof victim->size);
    memcpy(victim->pos, pos, sizeof victim->pos);
    victim->t_ns = now_ns;
    return victim;
}

int eyes_cache_retry_due(const eyes_cache_entry_t *e, uint64_t now_ns) {
    return e->state == CACHE_FAILED &&
           now_ns >= e->t_ns + (uint64_t)WFS_EYES_RETRY_S * 1000000000ULL;
}

void eyes_cache_set_answer(eyes_cache_entry_t *e, const char *label, const char *cls,
                           float confidence, uint64_t now_ns) {
    strncpy(e->label, label, sizeof e->label - 1);
    e->label[sizeof e->label - 1] = '\0';
    strncpy(e->cls, cls, sizeof e->cls - 1);
    e->cls[sizeof e->cls - 1] = '\0';
    e->confidence = confidence;
    e->state = CACHE_ANSWERED;
    e->t_ns = now_ns;
}

void eyes_cache_set_failed(eyes_cache_entry_t *e, uint64_t now_ns) {
    e->state = CACHE_FAILED;
    e->t_ns = now_ns;
}

int eyes_cache_rate_ok(eyes_cache_t *c, uint64_t now_ns) {
    uint64_t window = (uint64_t)WFS_EYES_RATE_WINDOW_S * 1000000000ULL;
    uint64_t oldest = c->sent_ns[c->sent_head];          /* 0 until the ring has filled once */
    if (oldest != 0 && now_ns < oldest + window) return 0;
    c->sent_ns[c->sent_head] = now_ns == 0 ? 1 : now_ns;
    c->sent_head = (c->sent_head + 1u) % WFS_COPROC_MAX_PER_MIN;
    return 1;
}
