/* qnx/tree/tl_props.c -- the property files that need the tree's own state (pure: no QNX header).
 *
 * .history (one ring of lines per object), .image.jpg (the picture wfs-eyes leaves in shared
 * memory), and the three files of a place: .picklist, .status and .min (props_place.h). The
 * text of every other property comes from tl_render_node. What each file looks like is the pure
 * modules props_obj.c and props_place.c; this file finds the right state, takes the tree lock
 * and turns the answers into the events of FS-79 and filesystem-spec 6.2.
 *
 * Writes to a place's .picklist and .min replace the whole file (props_place.h). The glue keeps the
 * bytes of one open together and hands the whole text over after each write, so a refused text
 * leaves the old one standing and the error reaches the writer's own write().
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tree_ctx.h"
#include "props.h"
#include "../eyes/thumb_shm.h"

#define PATH_DEPTH_MAX 8                     /* places below places: the scene never nests deeper */

int tree_prop_is_ours(const tl_node_t *n) {
    if (n == NULL || n->kind != TK_PROPERTY) return 0;
    switch ((prop_id_e)n->sel) {
    case PROP_HISTORY: case PROP_IMAGE: case PROP_PICKLIST: case PROP_STATUS: case PROP_MIN:
        return 1;
    default:
        return 0;
    }
}

/* ---- per-place state ---------------------------------------------------------------------- */

/* Caller holds the lock. The slot of a place, made on the first write when create is set. */
static tree_place_state_t *pstate_find(tree_ctx_t *c, uint32_t place_id, int create) {
    tree_place_state_t *free_slot = NULL;
    for (int i = 0; i < WFS_MAX_PLACES; i++) {
        if (c->pstate[i].place_id == place_id) return &c->pstate[i];
        if (c->pstate[i].place_id == 0 && free_slot == NULL) free_slot = &c->pstate[i];
    }
    if (!create || free_slot == NULL) return NULL;
    memset(free_slot, 0, sizeof *free_slot);
    free_slot->place_id = place_id;
    props_init_order(&free_slot->order);
    props_init_stock(&free_slot->stock);
    return free_slot;
}

/* The path of a place below /world, "orders/1043"; "" if the chain is broken. */
static void place_path(const wfs_scene_t *s, uint32_t id, char *out, size_t cap) {
    const wfs_place_t *chain[PATH_DEPTH_MAX];
    int depth = 0;
    out[0] = '\0';
    while (id != 0 && depth < PATH_DEPTH_MAX) {
        const wfs_place_t *p = NULL;
        for (uint32_t i = 0; i < s->n_places && i < WFS_MAX_PLACES; i++) {
            if (s->places[i].id == id) p = &s->places[i];
        }
        if (p == NULL) return;
        chain[depth++] = p;
        id = p->parent_id;
    }
    if (id != 0) return;                                     /* deeper than the table allows */
    size_t used = 0;
    for (int k = depth - 1; k >= 0; k--) {
        int w = snprintf(out + used, cap - used, "%s%s", used > 0 ? "/" : "", chain[k]->name);
        if (w < 0 || (size_t)w >= cap - used) { out[0] = '\0'; return; }
        used += (size_t)w;
    }
}

/* ---- the files ---------------------------------------------------------------------------- */

static int render_history(tree_ctx_t *c, uint32_t obj_id, char *buf, size_t cap, size_t *len) {
    int n = 0;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (c->hist_obj[i] == obj_id) {
            n = props_format_history(&c->hist[i], buf, cap);
            break;
        }
    }
    pthread_mutex_unlock(&c->lock);
    if (n < 0) return EFBIG;
    *len = (size_t)n;                                        /* an object with no moves: empty */
    return 0;
}

static int render_image(tree_ctx_t *c, uint32_t obj_id, uint8_t *buf, size_t cap, size_t *len) {
    if (c->thumb == NULL) return ENOENT;                     /* wfs-eyes has not made the block */
    size_t n = 0;
    switch (thumb_shm_get(c->thumb, obj_id, buf, cap, &n, NULL)) {
    case THUMB_SHM_OK:   break;
    case THUMB_SHM_NONE: return ENOENT;
    case THUMB_SHM_TORN: return EAGAIN;                      /* the writer is busy: ask again */
    default:             return EIO;                         /* another layout, or too long */
    }
    if (props_check_image(buf, n) != 0) return EIO;          /* bytes from another process */
    *len = n;
    return 0;
}

int tree_prop_render(tree_ctx_t *c, const wfs_scene_t *snap, const tl_node_t *n, char *buf,
                     size_t cap, size_t *len) {
    int k;
    *len = 0;
    switch ((prop_id_e)n->sel) {
    case PROP_HISTORY:
        return render_history(c, n->id, buf, cap, len);
    case PROP_IMAGE:
        return render_image(c, n->id, (uint8_t *)buf, cap, len);
    case PROP_PICKLIST: case PROP_STATUS: case PROP_MIN: {
        wfs_order_t order;
        wfs_stock_t stock;
        wfs_order_status_e st = ORDER_OPEN;
        pthread_mutex_lock(&c->lock);
        tree_place_state_t *p = pstate_find(c, n->id, 0);
        if (p != NULL) { order = p->order; stock = p->stock; }
        else { props_init_order(&order); props_init_stock(&stock); }
        pthread_mutex_unlock(&c->lock);
        if (n->sel == PROP_PICKLIST) {
            k = props_format_picklist(&order, buf, cap);
        } else if (n->sel == PROP_MIN) {
            k = props_format_min(&stock, buf, cap);
        } else {
            (void)props_update_order(&order, snap, n->id, &st);   /* a copy: the latch stays */
            k = props_format_status(st, buf, cap);
        }
        if (k < 0) return EFBIG;
        *len = (size_t)k;
        return 0;
    }
    default:
        return ENOSYS;
    }
}

int tree_prop_write(tree_ctx_t *c, const tl_node_t *n, const char *data, size_t len) {
    int err;
    if (n->kind != TK_PROPERTY) return EACCES;
    pthread_mutex_lock(&c->lock);
    tree_place_state_t *p = pstate_find(c, n->id, 1);
    if (p == NULL) {
        err = ENOSPC;                                        /* more stock places than the scene holds */
    } else if (n->sel == PROP_PICKLIST) {
        err = props_write_picklist(&p->order, data, len);
    } else if (n->sel == PROP_MIN) {
        err = props_write_min(&p->stock, data, len);
    } else {
        err = EACCES;                                        /* .status and the rest are read-only (FS-76) */
    }
    pthread_mutex_unlock(&c->lock);
    return err;
}

/* ---- .history ----------------------------------------------------------------------------- */

void tree_history_push(tree_ctx_t *c, uint32_t obj_id, const char *src, const char *dst,
                       uint32_t uid) {
    char sp[TL_MAX_PATH], dp[TL_MAX_PATH], leaf[TL_MAX_PATH];
    if (obj_id == 0 || src == NULL || dst == NULL) return;
    /* A line names the places the object left and entered (filesystem-spec 5.2 example), not its
     * own name; a path with no place in front of it is kept whole. */
    if (tl_path_split(src, sp, sizeof sp, leaf, sizeof leaf) != 0 || sp[0] == '\0') {
        snprintf(sp, sizeof sp, "%s", src);
    }
    if (tl_path_split(dst, dp, sizeof dp, leaf, sizeof leaf) != 0 || dp[0] == '\0') {
        snprintf(dp, sizeof dp, "%s", dst);
    }
    pthread_mutex_lock(&c->lock);
    int slot = -1;
    for (int i = 0; i < WFS_MAX_OBJECTS && slot < 0; i++) {
        if (c->hist_obj[i] == obj_id) slot = i;
    }
    for (int i = 0; i < WFS_MAX_OBJECTS && slot < 0; i++) {
        if (c->hist_obj[i] == 0) slot = i;
    }
    if (slot >= 0) {
        if (c->hist_obj[slot] == 0) {                        /* a fresh slot starts empty */
            logring_init(&c->hist[slot], c->hist_store[slot], WFS_HISTORY_LINES,
                         WFS_HISTORY_LINE_MAX);
            c->hist_obj[slot] = obj_id;
        }
        (void)props_push_history(&c->hist[slot], (int64_t)(tree_now_ns() / 1000000000ULL), sp, dp,
                                 uid);
    }
    pthread_mutex_unlock(&c->lock);
}

/* ---- one look at the scene ---------------------------------------------------------------- */

#define TICK_EVENTS_MAX 16                   /* events one look can raise; the rest wait for the next */

/* Called from the timer of main.c on every pass: a pick list that was complete and lost an item
 * raises "short", a stock place that fell below its minimum raises "low" (props_place.h: call it
 * on every scene change, not only when a file is read). Also drops the history of an object the
 * scene no longer holds. */
void tree_props_tick(tree_ctx_t *c) {
    int busy = 0;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_MAX_PLACES && !busy; i++) busy = c->pstate[i].place_id != 0;
    for (int i = 0; i < WFS_MAX_OBJECTS && !busy; i++) busy = c->hist_obj[i] != 0;
    pthread_mutex_unlock(&c->lock);
    if (!busy) return;

    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return;
    if (tree_snapshot(c, snap) != 0) { free(snap); return; }

    struct { const char *kind; char path[TL_MAX_PATH]; } ev[TICK_EVENTS_MAX];
    int nev = 0;
    pthread_mutex_lock(&c->lock);
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (c->hist_obj[i] == 0) continue;
        int there = 0;
        for (uint32_t k = 0; k < snap->n_objects && k < WFS_MAX_OBJECTS; k++) {
            if (snap->objects[k].id == c->hist_obj[i]) there = 1;
        }
        if (!there) c->hist_obj[i] = 0;
    }
    for (int i = 0; i < WFS_MAX_PLACES && nev + 2 <= TICK_EVENTS_MAX; i++) {
        tree_place_state_t *p = &c->pstate[i];
        if (p->place_id == 0) continue;
        props_event_e e1 = props_update_order(&p->order, snap, p->place_id, NULL);
        props_event_e e2 = props_update_stock(&p->stock, snap, p->place_id);
        if (e1 == PROPS_EV_NONE && e2 == PROPS_EV_NONE) continue;
        char path[TL_MAX_PATH];
        place_path(snap, p->place_id, path, sizeof path);
        if (path[0] == '\0') continue;                       /* the place has gone: nothing to name */
        if (e1 == PROPS_EV_SHORT) { ev[nev].kind = "short"; snprintf(ev[nev++].path, TL_MAX_PATH, "%s", path); }
        if (e2 == PROPS_EV_LOW)   { ev[nev].kind = "low";   snprintf(ev[nev++].path, TL_MAX_PATH, "%s", path); }
    }
    pthread_mutex_unlock(&c->lock);
    free(snap);
    for (int i = 0; i < nev; i++) tree_event(c, ev[i].kind, ev[i].path, "");   /* takes the lock itself */
}
