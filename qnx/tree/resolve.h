/* qnx/tree/resolve.h -- path under /world to a typed node (pure; FS-21 to FS-23, section 8).
 *
 * The caller hands in ONE scene snapshot (FS-21), so every component of a path is looked up in
 * the same scene. Nothing here maps shared memory, reads a clock or calls the OS.
 *
 * Path forms understood (filesystem-spec 1.3, 1.2, 5.2, 6, 7):
 *   /world                              root
 *   /world/<place>/...                  places, nested places and zones
 *   /world/<place>/<object>             objects; objects nested in a container object
 *   <node>/.pos ...                     property dot-files, of an object (or of a place for the
 *                                       few place properties: .picklist .status .min)
 *   /world/.wfs and /world/.wfs/<file>  control directory and its ten files
 *   /world/lost+found/<object>          objects supported by no known place
 *   /world/by-class/<class>/<name>      views: a directory, a group, a symbolic link
 *   /world/by-color/<color>/<name>
 * The leading "/world" is optional (a resource manager sees the path below its mount point);
 * "." and ".." and repeated or trailing slashes behave as in POSIX.
 * User symbolic links (ln -s) live in the tree's own state, not in the scene: the glue handles
 * them before it calls the resolver.
 */
#ifndef WFS_RESOLVE_H
#define WFS_RESOLVE_H

#include <stddef.h>
#include <stdint.h>

#include "perm_logic.h"
#include "props.h"
#include "shm.h"

typedef enum {
    RES_ROOT,           /* /world                                         */
    RES_PLACE,          /* a place, a zone or a tote                      */
    RES_OBJECT,         /* an object (also when nested in a container)    */
    RES_PROPERTY,       /* a dot-file; id = the owner, prop = which       */
    RES_LOSTFOUND,      /* /world/lost+found                              */
    RES_VIEW_ROOT,      /* /world/by-class or /world/by-color             */
    RES_VIEW_GROUP,     /* /world/by-class/<class>, group = the class     */
    RES_VIEW_ENTRY,     /* a symbolic link; id = the object it points to  */
    RES_CONTROL_DIR,    /* /world/.wfs                                    */
    RES_CONTROL_FILE    /* /world/.wfs/<file>; ctl = which                */
} res_kind_e;

typedef enum {
    CTL_STATUS, CTL_MODE, CTL_ESTOP, CTL_WHY, CTL_PLAN,
    CTL_RULES, CTL_EVENTS, CTL_LOG, CTL_TIMING, CTL_VERSION, CTL_COUNT
} res_ctl_e;

#define RES_VIEW_CLASS 1
#define RES_VIEW_COLOR 2

/* The property selectors above prop_id_e: the files of props_actuate.h (P1-6, P1-7). A property's
 * prop (and tl_node_t.sel) is a prop_id_e below PROP_COUNT, or one of these. .door is on a
 * container place, .power on a place; whether the place really has one is the plant's table, which
 * the resolver does not see, so a read of one that has none answers ENOENT (tl_props actuate glue). */
#define RES_SEL_DOOR  100
#define RES_SEL_POWER 101

typedef struct {
    res_kind_e kind;
    uint32_t   id;          /* place or object id (owner of a property); 0 for the others   */
    uint32_t   parent_id;   /* id of the directory it lives in; 0 = /world or no parent    */
    int        idx;         /* index into scene->places or ->objects; -1 if neither        */
    int        is_place;    /* 1 if id and idx refer to scene->places                      */
    prop_id_e  prop;        /* RES_PROPERTY                                                */
    res_ctl_e  ctl;         /* RES_CONTROL_FILE                                            */
    int        view;        /* RES_VIEW_CLASS or RES_VIEW_COLOR for the three view kinds   */
    char       group[WFS_CLASS_LEN];  /* class or colour, for RES_VIEW_GROUP and _ENTRY    */
    size_t     rest_off;    /* RES_VIEW_ENTRY only: byte offset in path of what follows the
                               link (0 = nothing follows). The caller reads the link and
                               resolves the rest from its target.                         */
} wfs_resolved_t;

/* Resolve path. Returns 0 or a positive errno: ENOENT (a component does not exist, FS-90),
 * ENOTDIR (a file used as a directory), EACCES (cred lacks x on a directory it must enter,
 * FS-22). cred may be NULL to skip permission checks. */
int resolve_path(const wfs_scene_t *sc, const char *path, const wfs_cred_t *cred,
                 wfs_resolved_t *out);

/* Resolve everything but the last component, for a name that may not exist yet (the target of
 * rename, mkdir, symlink). parent gets the directory; leaf gets the last component (at most
 * leaf_sz-1 bytes). Returns 0, or EINVAL if the path has no last component (root, ".", "..")
 * or the component does not fit leaf_sz, or the errors of resolve_path for the parent. */
int resolve_split(const wfs_scene_t *sc, const char *path, const wfs_cred_t *cred,
                  wfs_resolved_t *parent, char *leaf, size_t leaf_sz);

/* The control files: name and st_mode permission bits (filesystem-spec section 6). */
const char *resolve_ctl_name(res_ctl_e ctl);
uint32_t resolve_ctl_mode(res_ctl_e ctl);

/* 1 if object index i has no known place or container above it (so it shows in lost+found). */
int resolve_in_lostfound(const wfs_scene_t *sc, int i);

#endif /* WFS_RESOLVE_H */
