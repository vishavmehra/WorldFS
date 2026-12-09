/* qnx/eyes/label_cache.h -- remembers what the coprocessor said about each cluster (pure).
 *
 * wfs-eyes has no object identities (wfs-scene owns them), so a cluster is recognised again by
 * its shape, size and place: same shape, size within WFS_EYES_CACHE_SIZE_M per axis, centre within
 * WFS_EYES_CACHE_POS_M. An object that moves farther than that is asked about again; that is a
 * documented limit, kept small by the rate limit (WFS_COPROC_MAX_PER_MIN).
 *
 * No locks here: wfs-eyes guards one cache with one mutex.
 */
#ifndef WFS_EYES_LABEL_CACHE_H
#define WFS_EYES_LABEL_CACHE_H

#include <stdint.h>

#include "config.h"
#include "shm.h"

#define WFS_EYES_CACHE_SLOTS     64        /* CONFIG-REQUEST: move to config.h */
#define WFS_EYES_CACHE_POS_M     0.05      /* CONFIG-REQUEST: move to config.h */
#define WFS_EYES_CACHE_SIZE_M    0.015     /* CONFIG-REQUEST: move to config.h */
#define WFS_EYES_RETRY_S         30        /* CONFIG-REQUEST: a failed question is asked again */
#define WFS_EYES_RATE_WINDOW_S   60

typedef enum { CACHE_FREE = 0, CACHE_PENDING, CACHE_ANSWERED, CACHE_FAILED } eyes_cache_state_e;

typedef struct {
    uint8_t  state;                        /* eyes_cache_state_e */
    uint32_t shape;
    double   size[3];
    double   pos[3];
    uint64_t t_ns;                         /* when the state was entered */
    char     label[WFS_LABEL_MAX + 1];     /* sanitised by the caller before it is stored here */
    char     cls[WFS_CLASS_LEN];
    float    confidence;
} eyes_cache_entry_t;

typedef struct {
    eyes_cache_entry_t e[WFS_EYES_CACHE_SLOTS];
    uint64_t sent_ns[WFS_COPROC_MAX_PER_MIN];   /* ring of the last question times */
    uint32_t sent_head;
} eyes_cache_t;

void eyes_cache_init(eyes_cache_t *c);

/* The entry that describes this cluster, or NULL. */
eyes_cache_entry_t *eyes_cache_match(eyes_cache_t *c, uint32_t shape, const double size[3],
                                     const double pos[3]);

/* A new PENDING entry for a cluster that has none. Reuses a free slot, else the oldest one. */
eyes_cache_entry_t *eyes_cache_claim(eyes_cache_t *c, uint32_t shape, const double size[3],
                                     const double pos[3], uint64_t now_ns);

/* True when the entry is FAILED and old enough to be asked again. */
int eyes_cache_retry_due(const eyes_cache_entry_t *e, uint64_t now_ns);

void eyes_cache_set_answer(eyes_cache_entry_t *e, const char *label, const char *cls,
                           float confidence, uint64_t now_ns);
void eyes_cache_set_failed(eyes_cache_entry_t *e, uint64_t now_ns);

/* Rate limit: true (and the question is recorded) if fewer than WFS_COPROC_MAX_PER_MIN questions
 * were asked in the last WFS_EYES_RATE_WINDOW_S seconds. */
int eyes_cache_rate_ok(eyes_cache_t *c, uint64_t now_ns);

#endif /* WFS_EYES_LABEL_CACHE_H */
