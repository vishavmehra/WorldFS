/* qnx/tree/zones.h -- zones: mkdir and rmdir inside a surface (pure; FS-24 to FS-28, FS-64).
 *
 * A zone is a place with is_zone set: a rectangle on a surface that the rules, and chmod on its
 * search bit, can close (feature A7). The scene block is wfs-scene's, so wfs-tree cannot add a
 * place itself. These functions decide, from one scene snapshot, whether the request is allowed
 * and what the new place looks like; the glue then asks wfs-scene to publish it (see the
 * ZONE_CREATE and ZONE_REMOVE messages proposed in the lane report) and replies with the
 * result. Nothing here changes the scene.
 *
 * The region (FS-24) is the largest free axis-aligned rectangle of the parent's top surface:
 * free of every place and zone below the parent (their own rectangles) and of every object that
 * rests on it (its footprint, as relations.c reads it). Free of objects so that a new zone never
 * takes an object into its directory without the arm moving it. The rectangle is at least
 * WFS_OBJ_MIN_M on each side, the smallest thing the system can see; with none that big the
 * request is ENOSPC. Ties go to the lowest x, then the lowest y, so the answer depends on the
 * geometry only, not on the order of the scene's arrays.
 *
 * Zones may be nested: a zone is a surface too. A container place is not (FS-25).
 */
#ifndef WFS_ZONES_H
#define WFS_ZONES_H

#include <stdint.h>

#include "links.h"
#include "perm_logic.h"
#include "resolve.h"
#include "shm.h"

/* FS-24: the mode of a new zone is the requested mode masked by this. A rule of the spec. */
#define WFS_ZONE_MODE_MASK 0775u

typedef struct {
    double cx, cy;     /* centre, metres, base frame */
    double w, d;       /* width along x, depth along y */
} zone_region_t;

/* The largest free rectangle on a place's top surface. 0, EINVAL (bad argument) or ENOSPC (no
 * free rectangle with both sides at least WFS_OBJ_MIN_M, or the place has no extent). */
int zones_find_region(const wfs_scene_t *sc, const wfs_place_t *parent, zone_region_t *out);

/* mkdir and mknod, from the glue's mknod handler (draft connect.c, "NOT DRAFTED" for FS-24).
 *   parent    resolve_split's parent of the new name
 *   leaf      resolve_split's last component
 *   req_mode  the permission bits of the request (msg->connect.mode & 07777)
 *   is_dir    1 for mkdir (S_ISDIR of the request), 0 for any other mknod
 *   lk        the user-link table, so a name a link holds is taken; may be NULL
 * On 0, *out is the zone to publish, with id 0 (wfs-scene gives the permanent id, FS-12,
 * FS-14): parent_id, name, pose (centre of the region, the parent's height and orientation),
 * extent, load limit (the parent's, so a zone never loosens it), owner (the caller's uid and
 * gid, FS-24), mode (req_mode & WFS_ZONE_MODE_MASK), is_zone 1.
 * Errors, in this order: EROFS (inside a view, D-96), ENOTDIR (parent is a file), EPERM (parent
 * is the root, an object, a container, lost+found or .wfs: FS-25; or is_dir is 0: FS-64),
 * EINVAL (leaf is not an FS-6 name, FS-10), EEXIST, EACCES (no w on the parent, FS-26),
 * ENOSPC (no room in the scene block, or no free region), EINVAL (bad argument). */
int zones_plan_mkdir(const wfs_scene_t *sc, const wfs_links_t *lk, const wfs_resolved_t *parent,
                     const char *leaf, const wfs_cred_t *cred, uint32_t req_mode, int is_dir,
                     wfs_place_t *out);

/* rmdir, from the glue's unlink handler (rmdir arrives there too; see FS-59 VERIFY): may the
 * caller remove the node resolve_path gave? 0 means it is an empty zone the caller may remove:
 * *zone_id is its id, to ask wfs-scene to drop (FS-27). Errors, in this order: EROFS (below a
 * view), ENOTDIR (a file), EPERM (the root, an object, a configured place or container, a view
 * directory, lost+found, .wfs: FS-29), EACCES (no w on the parent, or its sticky bit, FS-26),
 * ENOTEMPTY (an object, a place or zone, or a user link is in it: FS-28), EINVAL. lk may be
 * NULL. */
int zones_check_rmdir(const wfs_scene_t *sc, const wfs_links_t *lk, const wfs_resolved_t *node,
                      const wfs_cred_t *cred, uint32_t *zone_id);

#endif /* WFS_ZONES_H */
