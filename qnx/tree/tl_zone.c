/* qnx/tree/tl_zone.c -- mkdir and rmdir of a zone (FS-24 to FS-29; pure glue: no QNX header).
 *
 * connect.c hands over the clean path and the caller; this file takes one scene snapshot, lets the
 * pure rules of zones.c judge it (who may, where the region is), asks wfs-scene to publish the
 * change (ZONE_CREATE and ZONE_REMOVE in ipc.h: the scene block is wfs-scene's alone) and writes
 * the record of the refusal or the success (FS-111, FS-120).
 *
 * The sentences of a refusal are PLACEHOLDERS: content.md 4.2 has no row for a zone.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tree_ctx.h"
#include "zones.h"

static void why_zone(char *why, size_t n, const char *op, const char *path, int err) {
    switch (err) {
    case EROFS:
        snprintf(why, n, "Views are read-only. Zones are made and removed on a surface, not in a view.\n");
        break;
    case EPERM:
        snprintf(why, n, "%s needs a surface: only a place or a zone can hold a zone, and only "
                         "a zone can be removed (%s).\n", op, path);
        break;
    case EACCES:
        snprintf(why, n, "You may not change %s: a zone is made or removed by someone who may "
                         "write to the place it is in.\n", path);
        break;
    case EEXIST:
        snprintf(why, n, "The name %s is already taken in that place.\n", path);
        break;
    case ENOTEMPTY:
        snprintf(why, n, "The zone %s is not empty. Move what is in it first.\n", path);
        break;
    case ENOSPC:
        snprintf(why, n, "There is no free room for a zone there: the surface is full or the "
                         "scene holds no more places.\n");
        break;
    case EINVAL:
        snprintf(why, n, "The name is not valid. Names are lower case letters, digits, '-', '_' "
                         "and '.', and do not start with a dot.\n");
        break;
    default:
        why[0] = '\0';
        break;
    }
}

/* The record of a request that changed or tried to change zones. */
static int finish(tree_ctx_t *c, const tl_cred_t *cr, const char *op, const char *path, int err) {
    if (err != 0) {
        char why[WFS_WHY_LEN];
        why_zone(why, sizeof why, op, path, err);
        if (why[0] != '\0') tree_why_set(c, cr->uid, why);
        tree_event_refused(c, err, path);
    }
    tree_audit(c, cr, op, path, "", err, NULL, 0);
    return err;
}

static int take_snap(tree_ctx_t *c, wfs_scene_t **out) {
    wfs_scene_t *snap = malloc(sizeof *snap);
    if (snap == NULL) return ENOMEM;
    if (tree_snapshot(c, snap) != 0) { free(snap); return EAGAIN; }
    *out = snap;
    return 0;
}

int tree_zone_mkdir(tree_ctx_t *c, const tl_cred_t *cr, const char *path, uint32_t req_mode) {
    wfs_scene_t *snap;
    wfs_cred_t w;
    wfs_resolved_t parent;
    wfs_place_t zone;
    char leaf[WFS_NAME_LEN + 16];
    int err = take_snap(c, &snap);
    if (err) return err;
    tl_to_cred(cr, &w);
    err = resolve_split(snap, path, &w, &parent, leaf, sizeof leaf);
    if (err == 0) {
        pthread_mutex_lock(&c->lock);                        /* the link table is shared */
        err = zones_plan_mkdir(snap, &c->links, &parent, leaf, &w, req_mode, 1, &zone);
        pthread_mutex_unlock(&c->lock);
    }
    free(snap);
    if (err == 0) {
        wfs_msg_zone_create_req_t req;
        wfs_msg_zone_reply_t rep;
        memset(&req, 0, sizeof req);
        wfs_hdr_init(&req.hdr, WFS_MSG_ZONE_CREATE, 0);
        req.zone = zone;
        err = tree_send(c->scene_coid, &req, sizeof req, &rep, sizeof rep);
        if (err == 0) err = rep.err;
    }
    return finish(c, cr, "mkdir", path, err);
}

int tree_zone_rmdir(tree_ctx_t *c, const tl_cred_t *cr, const char *path) {
    wfs_scene_t *snap;
    wfs_cred_t w;
    wfs_resolved_t node;
    uint32_t zone_id = 0;
    int err = take_snap(c, &snap);
    if (err) return err;
    tl_to_cred(cr, &w);
    err = resolve_path(snap, path, &w, &node);
    if (err == 0) {
        pthread_mutex_lock(&c->lock);
        err = zones_check_rmdir(snap, &c->links, &node, &w, &zone_id);
        pthread_mutex_unlock(&c->lock);
    }
    free(snap);
    if (err == 0) {
        wfs_msg_zone_remove_req_t req;
        wfs_msg_status_t rep;
        memset(&req, 0, sizeof req);
        wfs_hdr_init(&req.hdr, WFS_MSG_ZONE_REMOVE, 0);
        req.zone_id = zone_id;
        req.uid = cr->uid;
        err = tree_send(c->scene_coid, &req, sizeof req, &rep, sizeof rep);
        if (err == 0) err = rep.err;
    }
    return finish(c, cr, "rmdir", path, err);
}
