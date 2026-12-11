/* qnx/tree/tl_past.c -- /past: the snapshots of the scene and the names that find them (pure).
 *
 * The ring of snapshots (qnx/whatif/past.h, about 2.8 MB) is static here. A snapshot is stored by
 * tv_tick() once per WFS_PAST_TICK_S, when the arrangement of the scene differs from the newest
 * snapshot and no move is running (a carried object would otherwise fill the ring with its path).
 * An open of /past/<time> finds the snapshot by its time word once and keeps the time of the one it
 * found, so every read of that open shows the same scene, or ESTALE if the ring has overwritten it.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tl_log.h"
#include "tl_view.h"
#include "../whatif/past.h"

#define NS_PER_S 1000000000ULL

static pthread_mutex_t past_lock = PTHREAD_MUTEX_INITIALIZER;
static wfs_past_t past;                 /* zero is an empty ring: past_init() clears, no more */
static uint64_t last_look_ns;

/* The zone offset east of UTC in seconds, and now in wall-clock seconds. */
static void wall_now(int64_t *now_s, int32_t *tz_s) {
    wfs_civil_t civ;
    uint32_t ms;
    uint64_t t = tree_now_ns();
    *now_s = (int64_t)(t / NS_PER_S);
    *tz_s = tree_civil_of(t, &civ, &ms) == 0 ? civ.utc_off_min * 60 : 0;
}

int tp_find(const char *word, wfs_scene_t *out, int64_t *t_s) {
    int64_t now_s, want;
    int32_t tz;
    wall_now(&now_s, &tz);
    if (past_parse_time(word, now_s, tz, &want) != 0) return ENOENT;   /* not a snapshot's name */
    int err = ENOENT;
    pthread_mutex_lock(&past_lock);
    const wfs_past_snap_t *s = past_find(&past, want);
    if (s != NULL) {
        memcpy(out, &s->scene, sizeof *out);
        *t_s = s->t_s;
        err = 0;
    }
    pthread_mutex_unlock(&past_lock);
    return err;
}

int tp_scene(int64_t t_s, wfs_scene_t *out) {
    int err = ESTALE;
    pthread_mutex_lock(&past_lock);
    const wfs_past_snap_t *s = past_find(&past, t_s);
    if (s != NULL && s->t_s == t_s) {
        memcpy(out, &s->scene, sizeof *out);
        err = 0;
    }
    pthread_mutex_unlock(&past_lock);
    return err;
}

void tp_root_node(tl_node_t *n) {
    memset(n, 0, sizeof *n);
    n->kind = TK_ROOT;
    n->is_dir = 1;
    n->mode = 0555;
    n->atime_ns = n->mtime_ns = n->ctime_ns = tree_now_ns();
}

int tp_root_entry(uint32_t index, char *name, size_t name_cap, tl_node_t *entry) {
    int32_t tz;
    int64_t now_s;
    int found = 0;
    wall_now(&now_s, &tz);
    pthread_mutex_lock(&past_lock);
    const wfs_past_snap_t *s = past_at(&past, index);
    if (s != NULL && past_format_name(s->t_s, tz, name, name_cap) > 0) {
        tp_root_node(entry);
        entry->id = index + 1;                       /* the number stat shows; ids start at 1 */
        entry->atime_ns = entry->mtime_ns = entry->ctime_ns = (uint64_t)s->t_s * NS_PER_S;
        found = 1;
    }
    pthread_mutex_unlock(&past_lock);
    return found;
}

void tv_tick(tree_ctx_t *c) {
    uint64_t now = tree_mono_ns();
    pthread_mutex_lock(&past_lock);
    int due = now >= last_look_ns + (uint64_t)WFS_PAST_TICK_S * NS_PER_S;
    if (due) last_look_ns = now;
    pthread_mutex_unlock(&past_lock);
    if (!due) return;

    pthread_mutex_lock(&c->lock);
    uint32_t running = c->exec_job;
    pthread_mutex_unlock(&c->lock);
    if (running != 0) return;                        /* the arm is carrying something */

    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return;
    if (tree_snapshot(c, snap) == 0 && snap->t_frame_ns != 0) {
        pthread_mutex_lock(&past_lock);
        (void)past_record(&past, snap, (int64_t)(tree_now_ns() / NS_PER_S));
        pthread_mutex_unlock(&past_lock);
    }
    free(snap);
}
