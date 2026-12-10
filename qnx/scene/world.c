/* qnx/scene/world.c -- wfs-scene's world model, pure: no clock, no message passing, no file.
 * main.c moves bytes between this and the OS (scene.h says how).
 *
 * The model is the pure code next door: tracker.h (identities, states, grasp and release),
 * scene_model.h (the snapshot), verify.h (did the move end where it was meant to?) and names.h
 * (the persistent name table).
 *
 * Time base: every timestamp in the scene block is CLOCK_MONOTONIC nanoseconds, set when wfs-eyes
 * received the frame. It is not the plant's own clock and not the wall clock. The caller passes
 * "now" in the same base.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "scene.h"
#include "../eyes/sanitize.h"

void scene_world_init(scene_world_t *w) {
    memset(w, 0, sizeof *w);
    names_init(&w->names);
}

int scene_world_set_places(scene_world_t *w, const wfs_place_t *p, uint32_t n, char *why,
                           size_t why_sz) {
    if (n > WFS_MAX_PLACES + 1u) n = WFS_MAX_PLACES + 1u;
    memcpy(w->places, p, n * sizeof *p);
    w->n_places = n;
    w->n_config_places = n;
    return scene_model_check_places(w->places, w->n_places, why, why_sz);
}

int scene_world_set_classes(scene_world_t *w, const char *text, size_t len) {
    if (mass_parse_table(&w->classes, text, len) < 0) return -1;
    w->have_classes = 1;
    return 0;
}

/* The first object id: above every place id and every id in the name table (both are inode
 * numbers, tracker.h). */
void scene_world_start(scene_world_t *w) {
    uint32_t top = 0;
    for (uint32_t i = 0; i < w->n_places; i++) if (w->places[i].id > top) top = w->places[i].id;
    for (uint32_t i = 0; i < w->names.n; i++) if (w->names.e[i].id > top) top = w->names.e[i].id;
    tracker_init(&w->tracker, top + 1u);
}

/* ---- publishing ------------------------------------------------------------------------- */

int scene_world_build(scene_world_t *w) {
    static wfs_scene_name_t sn[WFS_NAMES_MAX];
    for (uint32_t i = 0; i < w->names.n; i++) {
        sn[i].id = w->names.e[i].id;
        snprintf(sn[i].name, sizeof sn[i].name, "%s", w->names.e[i].name);
        sn[i].uid = w->names.e[i].uid;
        sn[i].gid = w->names.e[i].gid;
        sn[i].mode = w->names.e[i].mode;
    }
    wfs_scene_params_t prm = { w->t_frame_ns, WFS_SCENE_OBJ_UID, WFS_SCENE_OBJ_GID,
                               WFS_SCENE_OBJ_MODE };
    return scene_model_build(&w->image, &w->tracker, w->places, w->n_places, sn, w->names.n,
                             w->have_classes ? &w->classes : NULL, &prm);
}

/* ---- names ------------------------------------------------------------------------------ */

/* 1 when some object in the scene has no name entry, or only the placeholder class a model has
 * since replaced: the only cases sync_names has work for. Checked on the tracker, which is
 * cheap, before the scene is built for the boot-name order. */
static int names_work_due(const scene_world_t *w) {
    for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
        const wfs_track_t *t = &w->tracker.tracks[i];
        if (!t->used || t->tentative || t->id == 0) continue;
        const wfs_name_entry_t *old = names_find(&w->names, t->id);
        if (old == NULL) return 1;
        if (!old->user_named && t->cls[0] != '\0' &&
            strcmp(old->cls, SCENE_CLASS_UNKNOWN) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The first class word a model gives an object that was named before there was one: its name
 * and class follow the word, through the one door to a name (names_make_name_in, which also
 * keeps the name off the places and zones of its directory, SEC-81). A person's name
 * (user_named) is never touched (FS-9). */
static void refine_unknown_names(scene_world_t *w, const names_cand_t *c, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const wfs_name_entry_t *old = names_find(&w->names, c[i].id);
        if (old == NULL || old->user_named || c[i].cls == NULL || c[i].cls[0] == '\0' ||
            strcmp(old->cls, SCENE_CLASS_UNKNOWN) != 0) {
            continue;
        }
        wfs_name_entry_t e = *old;
        uint32_t parent = c[i].place_rank < w->n_places ? w->places[c[i].place_rank].id : 0;
        if (names_make_name_in(&w->names, e.id, c[i].cls, strlen(c[i].cls), NULL, w->places,
                               w->n_places, parent, e.name) != NAMES_OK ||
            sanitize_label(c[i].cls, strlen(c[i].cls), e.cls, sizeof e.cls) == 0) {
            continue;
        }
        /* The id is in the table already, so names_set replaces it and needs no room. */
        if (names_set(&w->names, &e) == NAMES_OK) w->names_dirty = 1;
    }
}

/* Every confirmed object has an entry. New ones are named by names_assign (names.h): the ones
 * confirmed in the first WFS_NAMES_SETTLE_MS after the first accepted frame as one batch in the
 * order of the layout, so the first gear on the shelf is "gear" on every boot; later ones in the
 * order they were confirmed. The window starts at the first accepted frame, not at process
 * start: a slow wfs-eyes start must not push every object into the late path, whose order
 * depends on timing. A name is never reused and never a place or zone name of the object's
 * directory; a full table drops only an entry whose object is not in the scene (SEC-85). */
static int sync_names(scene_world_t *w, uint64_t now_ns) {
    static names_cand_t cand[WFS_MAX_OBJECTS];
    if (!names_work_due(w)) return 0;
    (void)scene_world_build(w);         /* parent_id of each object: the directory it is in */
    size_t n = 0;
    for (uint32_t i = 0; i < w->image.n_objects && i < WFS_MAX_OBJECTS; i++) {
        const wfs_object_t *o = &w->image.objects[i];
        cand[n].id = o->id;
        cand[n].cls = o->cls;           /* "" when no model named it: names_assign takes NULL too */
        cand[n].place_rank = names_place_rank(w->places, w->n_places, o->parent_id);
        cand[n].x = o->pose.p[0];
        cand[n].y = o->pose.p[1];
        /* The tracker keeps no separate confirmation time; first seen orders the same, as every
         * track needs the same number of hits. */
        cand[n].confirmed_ns = o->t_first_ns;
        n++;
    }
    int rc = names_assign(&w->names, cand, n, w->places, w->n_places, w->names_start_ns, now_ns,
                          WFS_SCENE_OBJ_UID, WFS_SCENE_OBJ_GID, WFS_SCENE_OBJ_MODE);
    if (rc > 0) w->names_dirty = 1;
    refine_unknown_names(w, cand, n);
    return rc;
}

/* ---- a frame ---------------------------------------------------------------------------- */

static void to_detections(scene_world_t *w, const wfs_cluster_block_t *b) {
    for (uint32_t i = 0; i < b->n && i < WFS_MAX_OBJECTS; i++) {
        const wfs_cluster_rec_t *r = &b->rec[i];
        wfs_detection_t *d = &w->dets[i];
        memset(d, 0, sizeof *d);
        memcpy(d->centre, r->pose.p, sizeof d->centre);
        memcpy(d->size, r->size, sizeof d->size);
        d->shape = r->shape;
        d->height_unknown = r->height_unknown != 0;    /* centre[2] is then the desk (tracker.h) */
        if (r->has_color) memcpy(d->color_rgb, r->color_rgb, sizeof d->color_rgb);
        snprintf(d->label, sizeof d->label, "%s", r->label);
        d->confidence = r->label[0] != '\0' ? r->confidence : 0.0f;
    }
}

int scene_world_frame(scene_world_t *w, const wfs_cluster_block_t *b, const wfs_pose_t *tool,
                      uint64_t now_ns) {
    to_detections(w, b);
    const wfs_tracker_frame_t frame = { b->t_frame_ns, w->dets,
                                        b->n < WFS_MAX_OBJECTS ? b->n : WFS_MAX_OBJECTS,
                                        tool, NULL, NULL };
    tracker_update_frame(&w->tracker, &frame);
    w->t_frame_ns = b->t_frame_ns;
    if (w->names_start_ns == 0) w->names_start_ns = now_ns;
    return sync_names(w, now_ns);
}

/* ---- release times and parked VERIFY requests ------------------------------------------- */

/* The time wfs-ctrl let go of the object, once; now_ns if no release was seen. */
static uint64_t take_release(scene_world_t *w, uint32_t id, uint64_t now_ns) {
    for (int i = 0; i < WFS_SCENE_RELEASES_MAX; i++) {
        if (w->releases[i].id == id) {
            w->releases[i].id = 0;
            return w->releases[i].t_ns;
        }
    }
    return now_ns;
}

/* A new grasp ends the story of the last release: if the release pulse of THIS move is lost, the
 * old time would start the next verification window in the past and let an old sighting confirm
 * the new move. Without a note the window starts when the request arrives. */
static void drop_release(scene_world_t *w, uint32_t id) {
    for (int i = 0; i < WFS_SCENE_RELEASES_MAX; i++) {
        if (w->releases[i].id == id) w->releases[i].id = 0;
    }
}

static void note_release(scene_world_t *w, uint32_t id, uint64_t t_ns) {
    int slot = 0;
    for (int i = 0; i < WFS_SCENE_RELEASES_MAX; i++) {
        if (w->releases[i].id == id || w->releases[i].id == 0) { slot = i; break; }
        if (w->releases[i].t_ns < w->releases[slot].t_ns) slot = i;   /* else: replace the oldest */
    }
    w->releases[slot].id = id;
    w->releases[slot].t_ns = t_ns;
}

int scene_world_hold(scene_world_t *w, uint32_t v, const wfs_pose_t *tool, uint64_t now_ns) {
    uint32_t id = v & WFS_HOLD_ID_MASK;
    const wfs_track_t *t = tracker_find_track(&w->tracker, id);
    if (t == NULL) return -1;                       /* not a track we know: nothing to follow */
    if (v & WFS_HOLD_HELD_BIT) {
        drop_release(w, id);
        /* The object's pose is the track's now; from here the arm gives it (tracker_attach). */
        wfs_pose_t at = t->pose;
        if (tool == NULL || tracker_attach(&w->tracker, id, tool, &at) != 0) {
            (void)tracker_set_held(&w->tracker, id, 1);     /* no arm pose: the frames' tool */
        }
    } else if (tracker_detach(&w->tracker, id, NULL, now_ns) == 0) {
        /* NULL: the carried pose is the expected one; the planner's goal pose is not known here */
        note_release(w, id, now_ns);
    }
    return 0;
}

int scene_world_verify(scene_world_t *w, int rcvid, const wfs_msg_verify_req_t *req,
                       uint64_t now_ns) {
    scene_pending_t *p = NULL;
    for (int i = 0; i < WFS_SCENE_PENDING_MAX && p == NULL; i++) {
        if (!w->pending[i].used) p = &w->pending[i];
    }
    if (tracker_find_track(&w->tracker, req->object_id) == NULL) return ENOENT;
    if (p == NULL) return EBUSY;
    p->used = 1;
    p->rcvid = rcvid;                               /* no reply now: scene_world_settle answers */
    p->req_id = req->hdr.req_id;
    scene_verify_start(&p->verify, req->object_id, req->expected_parent, &req->expected,
                       take_release(w, req->object_id, now_ns));
    return 0;
}

/* A refused VERIFY is still answered in the shape of a verify reply, with confirmed 0. The status
 * reply (wfs_msg_status_t) puts its errno at byte 8, where a verify reply has `confirmed`: a
 * caller that reads the reply as a verify reply would take ENOENT (2) or EBUSY (16) for "the
 * camera confirmed it" and let the move be reported as done (FS-49 says zero only after the camera
 * confirmed the object at the destination). */
void scene_verify_reply_no(wfs_msg_verify_reply_t *rep, uint32_t req_id) {
    memset(rep, 0, sizeof *rep);
    wfs_hdr_init(&rep->hdr, (uint16_t)(WFS_MSG_VERIFY_REQ | WFS_MSG_REPLY_BIT), req_id);
}

int scene_world_settle(scene_world_t *w, uint64_t now_ns, scene_settled_t *out, int cap) {
    int n = 0;
    for (int i = 0; i < WFS_SCENE_PENDING_MAX && n < cap; i++) {
        scene_pending_t *p = &w->pending[i];
        wfs_verify_result_t res;
        if (!p->used) continue;
        int st = scene_verify_move(&p->verify, &w->image, now_ns, &res);
        if (st == WFS_VERIFY_NOT_YET) continue;
        scene_settled_t *s = &out[n++];
        memset(s, 0, sizeof *s);
        s->rcvid = p->rcvid;
        s->failed = st == WFS_VERIFY_FAILED;
        s->obj_id = p->verify.obj_id;
        s->why = res.why;
        s->dist_m = res.dist_m;
        wfs_hdr_init(&s->reply.hdr, (uint16_t)(WFS_MSG_VERIFY_REQ | WFS_MSG_REPLY_BIT), p->req_id);
        s->reply.confirmed = st == WFS_VERIFY_VERIFIED;
        if (res.where_known) {
            s->reply.actual_parent = res.where_parent;
            s->reply.actual = res.where;
        }
        p->used = 0;
    }
    return n;
}

/* ---- the other requests ------------------------------------------------------------------ */

/* Changes one entry through names_set (which refuses an entry that would not parse back, a name
 * another identity holds, and a model replacing a person's name). */
static int store_entry(scene_world_t *w, const wfs_name_entry_t *e) {
    int rc = names_set(&w->names, e);
    if (rc == NAMES_OK) {
        w->names_dirty = 1;
        return 0;
    }
    if (rc == NAMES_E_FULL) return ENOSPC;
    if (rc == NAMES_E_DUP) return EEXIST;            /* another identity holds the name (SEC-13) */
    if (rc == NAMES_E_USERNAMED) return EPERM;       /* a model may not replace a person's name */
    return EINVAL;
}

int scene_world_rename(scene_world_t *w, const wfs_msg_rename_req_t *req) {
    int err = EINVAL;
    const wfs_name_entry_t *old = names_find(&w->names, req->object_id);
    /* The tree checked the name already; this process owns names, so it checks again (I-11). */
    if (memchr(req->name, '\0', sizeof req->name) != NULL &&
        sanitize_name_ok(req->name, WFS_NAME_LEN - 1) && !sanitize_is_reserved(req->name)) {
        err = old == NULL ? ENOENT : 0;
        for (uint32_t i = 0; err == 0 && i < w->names.n; i++) {
            if (w->names.e[i].id != req->object_id &&
                strcmp(w->names.e[i].name, req->name) == 0) {
                err = EEXIST;
            }
        }
    }
    if (err != 0) return err;
    wfs_name_entry_t e = *old;
    snprintf(e.name, sizeof e.name, "%s", req->name);
    e.user_named = req->user_named != 0;
    return store_entry(w, &e);
}

int scene_world_setattr(scene_world_t *w, const wfs_msg_setattr_req_t *req) {
    const wfs_name_entry_t *old = names_find(&w->names, req->object_id);
    if (old == NULL) return ENOENT;
    wfs_name_entry_t e = *old;
    if (req->which & WFS_ATTR_UID) e.uid = req->uid;
    if (req->which & WFS_ATTR_GID) e.gid = req->gid;
    if (req->which & WFS_ATTR_MODE) e.mode = req->mode;
    return store_entry(w, &e);
}

int scene_world_propset(scene_world_t *w, const wfs_msg_propset_req_t *req) {
    if (tracker_find_track(&w->tracker, req->object_id) == NULL) return ENOENT;
    switch (req->which) {
    case WFS_PROPSET_CLASS: {
        char cls[WFS_CLASS_LEN];
        /* A class is a sanitised word already; one that changes when sanitised again is not. */
        if (memchr(req->cls, '\0', sizeof req->cls) == NULL) return EINVAL;
        size_t n = strlen(req->cls);
        if (sanitize_label(req->cls, n, cls, sizeof cls) != n || memcmp(cls, req->cls, n) != 0) {
            return EINVAL;
        }
        if (tracker_set_class(&w->tracker, req->object_id, cls) != 0) return EINVAL;
        /* The table keeps the class too: it is saved, and a name still waiting for a model's word
         * (class "unknown") must not be renamed by the next frame over a person's correction. */
        const wfs_name_entry_t *old = names_find(&w->names, req->object_id);
        if (old != NULL && strcmp(old->cls, cls) != 0) {
            wfs_name_entry_t e = *old;
            memcpy(e.cls, cls, sizeof e.cls);
            (void)store_entry(w, &e);   /* a full or odd table keeps its old class: not an error */
        }
        return 0;
    }
    case WFS_PROPSET_MASS:
        if (!isfinite(req->mass_kg) || req->mass_kg <= 0.0 ||
            req->mass_kg > WFS_SCENE_MASS_MAX_KG) {
            return EINVAL;
        }
        return tracker_set_mass(&w->tracker, req->object_id, req->mass_kg,
                                (req->flags & WFS_PROPSET_F_MEASURED) ? MASS_MEASURED : MASS_VLM)
                   == 0 ? 0 : ENOENT;
    case WFS_PROPSET_FRAGILE:
        if (req->fragile > 1u) return EINVAL;
        return tracker_set_fragile(&w->tracker, req->object_id, (int)req->fragile) == 0
                   ? 0 : ENOENT;
    default:
        return EINVAL;
    }
}

/* ---- zones ------------------------------------------------------------------------------ */

#define ZONE_EPS 1e-6                       /* metres: edges closer than this touch, not overlap */

static const wfs_place_t *place_by_id(const scene_world_t *w, uint32_t id) {
    for (uint32_t i = 0; id != 0 && i < w->n_places; i++) {
        if (w->places[i].id == id) return &w->places[i];
    }
    return NULL;
}

static int finite_pose(const wfs_pose_t *p) {
    for (int k = 0; k < 3; k++) if (!isfinite(p->p[k])) return 0;
    for (int k = 0; k < 4; k++) if (!isfinite(p->q[k])) return 0;
    return 1;
}

/* A zone's rectangle against the surface it is on: inside it, and clear of its siblings. */
static int zone_fits(const scene_world_t *w, const wfs_place_t *par, const wfs_place_t *z) {
    double hx = 0.5 * z->extent[0], hy = 0.5 * z->extent[1];
    if (fabs(z->pose.p[0] - par->pose.p[0]) + hx > 0.5 * par->extent[0] + ZONE_EPS ||
        fabs(z->pose.p[1] - par->pose.p[1]) + hy > 0.5 * par->extent[1] + ZONE_EPS) {
        return EINVAL;                              /* the tree never sends this */
    }
    for (uint32_t i = 0; i < w->n_places; i++) {
        const wfs_place_t *q = &w->places[i];
        if (q->parent_id != par->id || !(q->extent[0] > 0.0) || !(q->extent[1] > 0.0)) continue;
        if (fabs(z->pose.p[0] - q->pose.p[0]) < hx + 0.5 * q->extent[0] - ZONE_EPS &&
            fabs(z->pose.p[1] - q->pose.p[1]) < hy + 0.5 * q->extent[1] - ZONE_EPS) {
            return ENOSPC;                          /* something took the room since the tree looked */
        }
    }
    return 0;
}

int scene_world_zone_create(scene_world_t *w, const wfs_msg_zone_create_req_t *req,
                            uint32_t *id_out) {
    wfs_place_t z = req->zone;
    char why[96];
    *id_out = 0;
    if (memchr(z.name, '\0', sizeof z.name) == NULL) return EINVAL;
    const wfs_place_t *par = place_by_id(w, z.parent_id);
    if (par == NULL) return ENOENT;
    if (par->is_container) return EPERM;                         /* FS-25 */
    if (w->n_places >= WFS_MAX_PLACES || w->tracker.next_id == 0) return ENOSPC;
    if (!finite_pose(&z.pose) || !isfinite(z.extent[0]) || !isfinite(z.extent[1]) ||
        !isfinite(z.load_limit_kg) || z.load_limit_kg < 0.0 || z.extent[0] < WFS_OBJ_MIN_M ||
        z.extent[1] < WFS_OBJ_MIN_M) {
        return EINVAL;
    }
    /* The name must be free in its directory: among the places, and among the objects shown there
     * (the tree checks links, which are its own). */
    for (uint32_t i = 0; i < w->n_places; i++) {
        if (w->places[i].parent_id == par->id && strncmp(w->places[i].name, z.name, WFS_NAME_LEN) == 0) {
            return EEXIST;
        }
    }
    (void)scene_world_build(w);
    for (uint32_t i = 0; i < w->image.n_objects && i < WFS_MAX_OBJECTS; i++) {
        if (w->image.objects[i].parent_id == par->id &&
            strncmp(w->image.objects[i].name, z.name, WFS_NAME_LEN) == 0) {
            return EEXIST;
        }
    }
    int fit = zone_fits(w, par, &z);
    if (fit != 0) return fit;
    z.id = w->tracker.next_id;                                    /* one id space with the objects */
    z.is_zone = 1;
    z.is_container = 0;
    memset(z.opening, 0, sizeof z.opening);
    memset(z._pad0, 0, sizeof z._pad0);
    z.mode &= 0775u;                                               /* FS-24 */
    z.t_changed_ns = w->t_frame_ns;
    w->places[w->n_places] = z;
    /* The reserved names and the FS-6 pattern: the same check the places file went through. */
    if (scene_model_check_places(w->places, w->n_places + 1, why, sizeof why) != 0) {
        memset(&w->places[w->n_places], 0, sizeof w->places[0]);
        return EINVAL;
    }
    w->n_places++;
    w->tracker.next_id++;
    *id_out = z.id;
    return 0;
}

int scene_world_zone_remove(scene_world_t *w, const wfs_msg_zone_remove_req_t *req) {
    uint32_t idx = w->n_places;
    for (uint32_t i = 0; req->zone_id != 0 && i < w->n_places; i++) {
        if (w->places[i].id == req->zone_id) idx = i;
    }
    if (idx == w->n_places) return ENOENT;
    if (idx < w->n_config_places || !w->places[idx].is_zone) return EPERM;   /* FS-29 */
    for (uint32_t i = 0; i < w->n_places; i++) {
        if (w->places[i].parent_id == req->zone_id) return ENOTEMPTY;       /* FS-28 */
    }
    (void)scene_world_build(w);
    for (uint32_t i = 0; i < w->image.n_objects && i < WFS_MAX_OBJECTS; i++) {
        if (w->image.objects[i].parent_id == req->zone_id) return ENOTEMPTY;
    }
    memmove(&w->places[idx], &w->places[idx + 1], (w->n_places - idx - 1) * sizeof w->places[0]);
    w->n_places--;
    memset(&w->places[w->n_places], 0, sizeof w->places[0]);
    return 0;
}

int scene_world_save_due(const scene_world_t *w, uint64_t now_ns, uint64_t last_save_ns) {
    return w->names_dirty &&
           now_ns >= last_save_ns + (uint64_t)WFS_NAMETABLE_SAVE_S * 1000000000ULL;
}
