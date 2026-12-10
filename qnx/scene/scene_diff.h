/* qnx/scene/scene_diff.h -- what changed between two looks at the scene block (pure, header-only,
 * no OS call). The events of /world/.wfs/events that come from the scene and not from a request:
 * appear, vanish, nudged, moved and state (filesystem-spec 6.2, content.md 7.1).
 *
 * Whoever serves the events (wfs-tree, from its 50 ms timer) calls sdiff_step() with each fresh
 * scene snapshot and turns the events it returns into lines. It is a header so wfs-tree takes it
 * without a build rule of its own. The rules:
 *
 *   appear  an object has been in the scene for WFS_SDIFF_CONFIRM_MS (the tracker has confirmed it
 *           already; this only keeps a one-look glitch out of the stream).
 *   vanish  an announced object has been out of the scene for WFS_SDIFF_CONFIRM_MS. Its path is
 *           the last one seen.
 *   state   an announced object's state word has differed from the last one said for
 *           WFS_SDIFF_STATE_MS. A glance of the arm over it does not make a line.
 *   nudged  an object came to rest (ST_RESTING after another state) more than WFS_MOVE_THRESH_M
 *           from where it last rested, under the same parent, and the arm did not carry it.
 *   moved   the same, under another parent: a person put it in another place.
 *
 * "The arm carried it" is read from the states alone: an object that was ST_HELD since it last
 * rested, or sits in one that was, is a job's. wfs-tree already says `moved` for its own jobs
 * (queue.c), so a carried object gets no nudged or moved line here, only its state lines.
 *
 * The first look takes a baseline and says nothing; so does the look after sdiff_reset(), which the
 * caller uses when the scene is stale or of another layout: a restarted wfs-scene starts with an
 * empty scene, and that is not a hundred vanish lines.
 *
 * Time is the caller's monotonic clock, passed in, so a test drives it. Memory is the caller's
 * (scene_diff_t is about 38 KB: allocate it once, never on a stack).
 */
#ifndef WFS_SCENE_DIFF_H
#define WFS_SCENE_DIFF_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "shm.h"

#ifndef WFS_SDIFF_CONFIRM_MS
#define WFS_SDIFF_CONFIRM_MS  100   /* CONFIG-REQUEST: move to config.h. Two 50 ms looks */
#endif
#ifndef WFS_SDIFF_STATE_MS
#define WFS_SDIFF_STATE_MS    300   /* CONFIG-REQUEST: move to config.h. Outlasts an arm's pass */
#endif

#define SDIFF_PATH_MAX        128   /* a path below /world; a longer one is cut at its end */
#define SDIFF_EVENTS_MAX      16    /* events one step can return; the rest wait for the next */
#define SDIFF_DEPTH_MAX       8     /* levels of parents followed */

typedef enum { SDIFF_APPEAR, SDIFF_VANISH, SDIFF_NUDGED, SDIFF_MOVED, SDIFF_STATE } sdiff_kind_e;

typedef struct {
    sdiff_kind_e kind;
    uint32_t     id;                      /* the object */
    uint32_t     state;                   /* SDIFF_STATE: the new wfs_state_e */
    double       dist_m;                  /* SDIFF_NUDGED and SDIFF_MOVED: how far it went */
    char         path[SDIFF_PATH_MAX];    /* the object ("shelf/gear"); SDIFF_MOVED: where it was */
    char         to_path[SDIFF_PATH_MAX]; /* SDIFF_MOVED only: where it is now */
} sdiff_event_t;

typedef struct {
    uint32_t id;                          /* 0 = free slot */
    uint8_t  announced;                   /* the appear line is said (a baseline needs none) */
    uint8_t  jobbed;                      /* the arm carried it since it last rested */
    uint8_t  in_rest;                     /* it was ST_RESTING at the last look */
    uint8_t  _pad;
    uint32_t said_state;                  /* the last state word said */
    uint32_t pend_state;                  /* a different state, waiting out WFS_SDIFF_STATE_MS */
    uint32_t rest_parent;                 /* where it was when it last rested */
    double   rest_pos[3];
    uint64_t t_first_ns;                  /* first look at it, until it is announced */
    uint64_t t_pend_ns;                   /* since when pend_state has held */
    uint64_t t_gone_ns;                   /* since when it has been out of the scene; 0 = in it */
    char     path[SDIFF_PATH_MAX];        /* its path at the last look: the text of a vanish line */
} sdiff_obj_t;

typedef struct {
    int         valid;                    /* a baseline exists */
    sdiff_obj_t obj[WFS_MAX_OBJECTS];
    wfs_scene_t cur;                      /* room for the caller to read the snapshot into */
} scene_diff_t;

static inline void sdiff_reset(scene_diff_t *sd) {
    sd->valid = 0;
    memset(sd->obj, 0, sizeof sd->obj);
}

static inline const char *sdiff_kind_word(sdiff_kind_e k) {
    switch (k) {
    case SDIFF_APPEAR: return "appear";
    case SDIFF_VANISH: return "vanish";
    case SDIFF_NUDGED: return "nudged";
    case SDIFF_MOVED:  return "moved";
    case SDIFF_STATE:  return "state";
    default:           return "";
    }
}

/* ---- paths ------------------------------------------------------------------------------- */

static inline const char *sdiff_name_of(const wfs_scene_t *s, uint32_t id, uint32_t *parent) {
    uint32_t np = s->n_places < WFS_MAX_PLACES ? s->n_places : WFS_MAX_PLACES;
    uint32_t no = s->n_objects < WFS_MAX_OBJECTS ? s->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < np; i++) {
        if (s->places[i].id == id) { *parent = s->places[i].parent_id; return s->places[i].name; }
    }
    for (uint32_t i = 0; i < no; i++) {
        if (s->objects[i].id == id) {
            *parent = s->objects[i].parent_id;
            return s->objects[i].name;
        }
    }
    return NULL;
}

/* The path of place or object `id` below /world, "shelf/upper/gear", into out. A parent id the
 * scene does not hold ends the chain there; a deeper chain than SDIFF_DEPTH_MAX loses its top. */
static inline void sdiff_path_of(const wfs_scene_t *s, uint32_t id, char *out, size_t cap) {
    const char *names[SDIFF_DEPTH_MAX];
    int n = 0;
    size_t used = 0;
    if (cap == 0) return;
    out[0] = '\0';
    for (uint32_t cur = id; cur != 0 && n < SDIFF_DEPTH_MAX;) {
        uint32_t parent = 0;
        const char *nm = sdiff_name_of(s, cur, &parent);
        if (nm == NULL) break;
        names[n++] = nm;
        cur = parent;
    }
    for (int i = n - 1; i >= 0 && used + 1 < cap; i--) {
        int w = snprintf(out + used, cap - used, "%s%.*s", used ? "/" : "", WFS_NAME_LEN - 1,
                         names[i]);
        if (w < 0) break;
        used = (size_t)w >= cap - used ? cap - 1 : used + (size_t)w;
    }
}

/* ---- the step ---------------------------------------------------------------------------- */

static inline sdiff_obj_t *sdiff_find(scene_diff_t *sd, uint32_t id) {
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {
        if (sd->obj[i].id == id) return &sd->obj[i];
    }
    return NULL;
}

static inline sdiff_event_t *sdiff_push(sdiff_event_t *ev, int cap, int *n, sdiff_kind_e kind,
                                        uint32_t id, const char *path) {
    if (*n >= cap) return NULL;
    sdiff_event_t *e = &ev[(*n)++];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->id = id;
    snprintf(e->path, sizeof e->path, "%s", path);
    return e;
}

static inline double sdiff_dist(const double a[3], const double b[3]) {
    double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrt(dx * dx + dy * dy + dz * dz);
}

/* One object that is in the scene and announced: its state word, then, if it has just come to rest,
 * whether it was nudged or moved. Returns 0 when the event array is full (nothing of this object's
 * state has changed, so the next step does the same work again). */
static inline int sdiff_object(scene_diff_t *sd, const wfs_scene_t *s, const wfs_object_t *o,
                               sdiff_obj_t *ob, uint64_t now_ns, sdiff_event_t *ev, int cap,
                               int *n) {
    const uint64_t state_ns = (uint64_t)WFS_SDIFF_STATE_MS * 1000000ull;
    if (o->state == ST_HELD) ob->jobbed = 1;
    if (!ob->jobbed && o->parent_id != 0) {                   /* in something the arm carried */
        const sdiff_obj_t *pa = sdiff_find(sd, o->parent_id);
        if (pa != NULL && pa->jobbed) ob->jobbed = 1;
    }
    if (o->state == ob->said_state) {
        ob->pend_state = o->state;
    } else if (o->state != ob->pend_state) {
        ob->pend_state = o->state;
        ob->t_pend_ns = now_ns;
    } else if (now_ns - ob->t_pend_ns >= state_ns) {
        sdiff_event_t *e = sdiff_push(ev, cap, n, SDIFF_STATE, o->id, ob->path);
        if (e == NULL) return 0;
        e->state = o->state;
        ob->said_state = o->state;
    }

    int rest = o->state == ST_RESTING;
    if (rest && !ob->in_rest) {                                /* it has just come to rest */
        double d = sdiff_dist(o->pose.p, ob->rest_pos);
        if (!ob->jobbed && d > WFS_MOVE_THRESH_M) {
            int same = o->parent_id == ob->rest_parent;
            sdiff_event_t *e = sdiff_push(ev, cap, n, same ? SDIFF_NUDGED : SDIFF_MOVED, o->id,
                                          ob->path);
            if (e == NULL) return 0;
            e->dist_m = d;
            if (!same) sdiff_path_of(s, o->id, e->to_path, sizeof e->to_path);
            /* "moved A -> B" says where it was: the old parent's path and its own name */
            if (!same) {
                char from[SDIFF_PATH_MAX];
                sdiff_path_of(s, ob->rest_parent, from, sizeof from);
                snprintf(e->path, sizeof e->path, "%s%s%.*s", from, from[0] ? "/" : "",
                         WFS_NAME_LEN - 1, o->name);
            }
            memcpy(ob->rest_pos, o->pose.p, sizeof ob->rest_pos);
            ob->rest_parent = o->parent_id;
        } else if (ob->jobbed) {                               /* the arm's move: a new baseline */
            memcpy(ob->rest_pos, o->pose.p, sizeof ob->rest_pos);
            ob->rest_parent = o->parent_id;
        } else {
            ob->rest_parent = o->parent_id;                    /* no distance: a parent flicker */
        }
        ob->jobbed = 0;
    }
    ob->in_rest = (uint8_t)rest;
    return 1;
}

/* One look. s is a fresh snapshot (not stale, version checked: the caller's job); now_ns is the
 * caller's monotonic clock. Fills ev with up to cap events and returns how many. */
static inline int sdiff_step(scene_diff_t *sd, const wfs_scene_t *s, uint64_t now_ns,
                             sdiff_event_t *ev, int cap) {
    const uint64_t confirm_ns = (uint64_t)WFS_SDIFF_CONFIRM_MS * 1000000ull;
    uint8_t seen[WFS_MAX_OBJECTS];
    int n = 0;
    int quiet = !sd->valid;
    uint32_t nobj = s->n_objects < WFS_MAX_OBJECTS ? s->n_objects : WFS_MAX_OBJECTS;

    memset(seen, 0, sizeof seen);
    for (uint32_t i = 0; i < nobj; i++) {
        const wfs_object_t *o = &s->objects[i];
        sdiff_obj_t *ob = o->id != 0 ? sdiff_find(sd, o->id) : NULL;
        if (o->id == 0) continue;
        if (ob == NULL) {
            ob = sdiff_find(sd, 0);
            if (ob == NULL) continue;                          /* no free slot: cannot happen */
            memset(ob, 0, sizeof *ob);
            ob->id = o->id;
            ob->announced = (uint8_t)quiet;
            ob->t_first_ns = now_ns;
            ob->said_state = ob->pend_state = o->state;
            ob->rest_parent = o->parent_id;
            memcpy(ob->rest_pos, o->pose.p, sizeof ob->rest_pos);
            ob->jobbed = (uint8_t)(o->state == ST_HELD);
            ob->in_rest = (uint8_t)(o->state == ST_RESTING);
        }
        seen[ob - sd->obj] = 1;
        ob->t_gone_ns = 0;
        sdiff_path_of(s, o->id, ob->path, sizeof ob->path);
        if (!ob->announced) {
            if (now_ns - ob->t_first_ns < confirm_ns) continue;
            if (sdiff_push(ev, cap, &n, SDIFF_APPEAR, o->id, ob->path) == NULL) continue;
            ob->announced = 1;
            ob->said_state = ob->pend_state = o->state;        /* its state as it appears */
            ob->rest_parent = o->parent_id;
            memcpy(ob->rest_pos, o->pose.p, sizeof ob->rest_pos);
            ob->in_rest = (uint8_t)(o->state == ST_RESTING);
            continue;
        }
        (void)sdiff_object(sd, s, o, ob, now_ns, ev, cap, &n);
    }
    for (int i = 0; i < WFS_MAX_OBJECTS; i++) {                /* those the scene lost */
        sdiff_obj_t *ob = &sd->obj[i];
        if (ob->id == 0 || seen[i]) continue;
        if (ob->t_gone_ns == 0) ob->t_gone_ns = now_ns;
        if (!ob->announced) {
            memset(ob, 0, sizeof *ob);                         /* never lasted to be said */
        } else if (now_ns - ob->t_gone_ns >= confirm_ns) {
            if (sdiff_push(ev, cap, &n, SDIFF_VANISH, ob->id, ob->path) != NULL) {
                memset(ob, 0, sizeof *ob);
            }
        }
    }
    sd->valid = 1;
    return n;
}

#endif /* WFS_SCENE_DIFF_H */
