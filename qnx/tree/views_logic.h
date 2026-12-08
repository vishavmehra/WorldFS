/* qnx/tree/views_logic.h -- /world/by-class and /world/by-color as pure functions
 * (filesystem-spec FS-5, FS-86 to FS-89; feature A8). The glue (views.c) wraps these.
 *
 * Views are computed from ONE scene snapshot on every call (FS-88); nothing is cached here.
 * The colour of an object is NOT computed here: the caller passes one colour word per object
 * (the glue uses lane L3's color_name_rgb). The words are the eleven of D-72; anything else is
 * ignored, so a bad word can never become a directory name.
 *
 * Objects the tree has dropped (state lost) are not in a view, as in resolve.c. An entry or a
 * group name that does not match the file-name pattern (FS-6) is skipped, never returned.
 */
#ifndef WFS_VIEWS_LOGIC_H
#define WFS_VIEWS_LOGIC_H

#include <stddef.h>

#include "resolve.h"   /* RES_VIEW_CLASS, RES_VIEW_COLOR */
#include "shm.h"

#define VIEWS_N_COLORS 11
extern const char *const views_color_words[VIEWS_N_COLORS];   /* D-72 */

/* 1 if word is one of the eleven colour words. */
int views_color_ok(const char *word);

/* The groups present in a view, sorted by name, each once (FS-86, FS-87). view is RES_VIEW_CLASS
 * or RES_VIEW_COLOR. colors[i] is the colour word of sc->objects[i] (NULL = none); it is read for
 * RES_VIEW_COLOR only and may be NULL for RES_VIEW_CLASS. The returned pointers point into sc and
 * colors, so they are valid as long as those are. Returns the count (at most max), or -1 on a
 * bad argument. A view with no object is empty: the view directory itself always exists (FS-5). */
int views_groups(const wfs_scene_t *sc, int view, const char *const *colors,
                 const char **out, int max);

/* Indexes into sc->objects of the objects in one group, sorted by name (then id). Returns the
 * count (at most max), or -1 on a bad argument. 0 means no such group or an empty one. */
int views_entries(const wfs_scene_t *sc, int view, const char *group, const char *const *colors,
                  int *idx_out, int max);

/* The current absolute path of object index idx, "/world/shelf/upper/gear" (FS-86: what the link
 * points to). An object no place supports is "/world/lost+found/<name>". Returns the length, or
 * -1 if the chain is broken (a lost container, a loop, an unsafe name) or n is too small; then
 * out is "". */
int views_target(const wfs_scene_t *sc, int idx, char *out, size_t n);

/* What a caller tried to do inside a view or on a view node. */
typedef enum {
    VOP_CREATE,        /* open with O_CREAT, mknod                       */
    VOP_SYMLINK,       /* symlink created in a view                      */
    VOP_MKDIR,
    VOP_RMDIR,
    VOP_LINK,          /* hard link                                      */
    VOP_RENAME_FROM,   /* a view node is the source of a rename          */
    VOP_RENAME_INTO,   /* a view directory is the target of a rename/mv  */
    VOP_UNLINK,        /* unlink of a view entry                         */
    VOP_CHMOD,
    VOP_CHOWN,
    VOP_COUNT
} views_op_e;

/* The errno for a refused change to a node BELOW a view directory (D-96): EROFS for every
 * operation, EMLINK for link() (FS-65, FS-93). Always non-zero. Unknown op: EINVAL. Not for the
 * view directories themselves (/world/by-class, /world/by-color): those keep the fixed-directory
 * rows (rmdir EPERM, FS-29), which the glue applies. */
int views_op_errno(views_op_e op);

#endif /* WFS_VIEWS_LOGIC_H */
