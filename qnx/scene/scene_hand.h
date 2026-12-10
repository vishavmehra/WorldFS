/* qnx/scene/scene_hand.h -- the hand-present flag of the scene block (pure, header-only).
 *
 * wfs-eyes writes the verdict of every depth frame into the block of hand_block.h. This turns that
 * stream into one steady flag and puts it, with a timestamp, into the scene block, where wfs-tree
 * reads it into WFS_REQ_F_HAND_PRESENT for the referee (rule "zone ... closed when hand_present").
 *
 *   on   after WFS_HAND_ON_FRAMES frames in a row that show a hand (a glint is not a hand);
 *   off  WFS_HAND_OFF_MS after the last frame that showed one (a hand that dips out of view for
 *        a frame is still there);
 *   a block that says nothing new (wfs-eyes gone, frames dropped) does not hold the flag up: it
 *   clears WFS_HAND_OFF_MS after the last hit, and a reader ignores a flag whose timestamp is
 *   older than WFS_HAND_FRESH_MS (scene_hand_fresh).
 *
 * t_hand_ns is the time of the newest frame the eyes judged, in the scene's own clock. It says how
 * current the flag is, not when the hand arrived.
 *
 * The scene block gained hand_present and t_hand_ns in WFS_SCENE_VERSION 4. Below that version the
 * block has no such fields: scene_hand_apply() does nothing and scene_hand_fresh() says 0, so this
 * file builds with either layout.
 */
#ifndef WFS_SCENE_HAND_H
#define WFS_SCENE_HAND_H

#include <stdint.h>

#include "shm.h"
#include "../eyes/hand_block.h"

#ifndef WFS_HAND_ON_FRAMES
#define WFS_HAND_ON_FRAMES   2     /* CONFIG-REQUEST: move to config.h. Frames in a row to turn on */
#endif
#ifndef WFS_HAND_OFF_MS
#define WFS_HAND_OFF_MS      600   /* CONFIG-REQUEST: move to config.h. Hold after the last hit */
#endif
#ifndef WFS_HAND_FRESH_MS
#define WFS_HAND_FRESH_MS    1000  /* CONFIG-REQUEST: move to config.h. Oldest flag a reader uses */
#endif

typedef struct {
    int      on;                   /* the flag that is published */
    uint32_t hits;                 /* frames in a row that showed a hand */
    uint64_t last_frame_ns;        /* the newest frame seen in the block */
    uint64_t t_hit_ns;             /* wfs-scene's clock when the last hit arrived */
} scene_hand_t;

/* One look. b is a consistent copy of the block, or NULL when it cannot be read (not there yet,
 * another version); now_ns is wfs-scene's monotonic clock. Returns the flag. */
static inline int scene_hand_step(scene_hand_t *h, const wfs_hand_block_t *b, uint64_t now_ns) {
    if (b != NULL && b->t_frame_ns != 0 && b->t_frame_ns != h->last_frame_ns) {
        h->last_frame_ns = b->t_frame_ns;
        if (b->present) {
            h->hits++;
            h->t_hit_ns = now_ns;
        } else {
            h->hits = 0;
        }
    }
    if (h->hits >= WFS_HAND_ON_FRAMES) h->on = 1;
    if (h->on && now_ns - h->t_hit_ns > (uint64_t)WFS_HAND_OFF_MS * 1000000ull) {
        h->on = 0;
        h->hits = 0;
    }
    return h->on;
}

/* Writes the flag into the image about to be published. */
static inline void scene_hand_apply(wfs_scene_t *s, const scene_hand_t *h) {
#if WFS_SCENE_VERSION >= 4
    s->hand_present = h->on ? 1u : 0u;
    s->t_hand_ns = h->last_frame_ns;
#else
    (void)s;
    (void)h;
#endif
}

/* The reader's question: is a hand in the work area, by a flag that is current? */
static inline int scene_hand_fresh(const wfs_scene_t *s, uint64_t now_ns) {
#if WFS_SCENE_VERSION >= 4
    return s->hand_present != 0 && s->t_hand_ns != 0 && now_ns >= s->t_hand_ns &&
           now_ns - s->t_hand_ns <= (uint64_t)WFS_HAND_FRESH_MS * 1000000ull;
#else
    (void)s;
    (void)now_ns;
    return 0;
#endif
}

#endif /* WFS_SCENE_HAND_H */
