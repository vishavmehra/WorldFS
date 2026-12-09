/* qnx/tree/links.h -- user symbolic links inside /world (pure; FS-23, FS-61, FS-67 to FS-69).
 *
 * `ln -s /world/shelf/upper/gear /world/bench/shortcut` stores the OBJECT'S ID, not its path
 * (FS-68). The table lives in the tree's own state, not in the scene, so the scene snapshot is
 * unchanged; the caller owns the table, serialises access to it (the tree context lock) and
 * keeps it as long as wfs-tree runs. Across a restart it goes through links_format and
 * links_parse (FS-118: a link is a name, an owner and the id it points at).
 *
 *   FS-67  created in a place or zone the caller can write; target must be an object.
 *          Anywhere outside /world is the ordinary filesystem's business and never arrives here.
 *   FS-68  readlink gives the object's CURRENT absolute path, "/world/shelf/upper/gear".
 *   FS-69  object lost: readlink gives the last known path; resolving through it is ENOENT.
 *   FS-23  a path through a link resolves to where the object is NOW.
 *   FS-61  unlink of a link removes the link only.
 *
 * Views (by-class, by-color) are a different kind of link, computed from the scene
 * (views_logic.h); a user link may point at an object through a view entry.
 *
 * Links live only in places and zones. An object directory, lost+found, .wfs and the root hold
 * none (EPERM), a view holds none (EROFS, D-96). Real nodes win a name clash: a place, zone or
 * object with the link's name hides the link, but creating a link refuses a taken name (EEXIST).
 * A link's mode is 0777 and it has an owner, for sticky-directory removal (FS-44).
 */
#ifndef WFS_LINKS_H
#define WFS_LINKS_H

#include <stddef.h>
#include <stdint.h>

#include "perm_logic.h"
#include "resolve.h"
#include "shm.h"

#define WFS_LINKS_MAX      32    /* CONFIG-REQUEST: move to config.h (user links at once)      */
#define WFS_LINKS_HOP_MAX  8     /* CONFIG-REQUEST: move to config.h (links one path may pass) */
#define WFS_LINKS_PATH_MAX 512   /* CONFIG-REQUEST: move to config.h (longest absolute path)   */

typedef struct {
    uint32_t dir_id;          /* the place or zone that holds the link; 0 = free slot          */
    uint32_t target_id;       /* the object, by id (FS-68)                                     */
    uint32_t uid, gid;        /* whoever created it                                            */
    char     name[WFS_NAME_LEN];
    char     last_path[WFS_LINKS_PATH_MAX];   /* where the object was last seen (FS-69)        */
} wfs_link_t;

typedef struct {
    wfs_link_t e[WFS_LINKS_MAX];
} wfs_links_t;

void links_init(wfs_links_t *lk);

/* The slot of the link called name in the place dir_id, or -1. */
int links_lookup(const wfs_links_t *lk, uint32_t dir_id, const char *name);

/* Slots of the links in a place, sorted by name (FS-15). Returns the count, at most max. */
int links_list(const wfs_links_t *lk, uint32_t dir_id, int *idx_out, int max);

/* How many links a place holds: a place with a link in it is not empty (rmdir, FS-28). */
int links_count_in(const wfs_links_t *lk, uint32_t dir_id);

/* Removes every link held by a place that is gone. Returns how many. */
int links_drop_dir(wfs_links_t *lk, uint32_t dir_id);

/* 1 if the name is taken inside the place or zone dir_id by a place, a zone, an object the tree
 * still shows, or a link. lk may be NULL. */
int links_name_taken(const wfs_scene_t *sc, const wfs_links_t *lk, uint32_t dir_id,
                     const char *name);

/* The current absolute path of an object by id: "/world/shelf/upper/gear". Returns its length,
 * or -1 if the object is lost, gone, or its chain is broken (FS-69). out is "" then. */
int links_target_path(const wfs_scene_t *sc, uint32_t object_id, char *out, size_t n);

/* FS-67: creates the link `leaf` in `parent`, pointing at `target`.
 *   parent     what resolve_split gave for the link's path
 *   link_path  the link's whole path as the client sent it; a relative target is read from the
 *              directory it names
 *   target     the text of symlink(): "/world/..." or relative to the link's directory
 * Errors, in this order: EROFS (parent is in a view), EPERM (parent is not a place or zone: the
 * root, an object, lost+found, .wfs), EINVAL (leaf is not an FS-6 name), EEXIST (name taken),
 * EACCES (no w on the parent), ENOSPC (table full), ENOENT (empty or dangling target), ELOOP,
 * EPERM (target is outside /world, or is not an object: a place, a property, a control file),
 * and what resolving the target gives (EACCES on a directory it cannot search, ENOTDIR).
 * On 0 *idx_out is the new slot. */
int links_create(const wfs_scene_t *sc, wfs_links_t *lk, const wfs_resolved_t *parent,
                 const char *leaf, const char *link_path, const char *target,
                 const wfs_cred_t *cred, int *idx_out);

/* FS-61: removes slot idx and nothing else. Needs w on the holding place, and the sticky rule
 * (FS-44) if that place is sticky; a holder that is gone leaves the link's owner and operators.
 * 0, ENOENT (no such slot) or EACCES. */
int links_remove(wfs_links_t *lk, const wfs_scene_t *sc, int idx, const wfs_cred_t *cred);

/* readlink: the object's current absolute path, or the last known one if it is lost (FS-68,
 * FS-69). *len is the length. 0, ENOENT (no such slot, or lost with no path ever known) or
 * ENAMETOOLONG (does not fit n). Remembers the path it found as the last known one. */
int links_read(wfs_links_t *lk, const wfs_scene_t *sc, int idx, char *out, size_t n,
               size_t *len);

/* Remembers where every link's object is now, so a link whose object is lost later can still
 * say where it was (FS-69). Cheap: call it on each snapshot the tree takes. */
void links_refresh(wfs_links_t *lk, const wfs_scene_t *sc);

/* FS-118: the table as text, one line per link, in slot order:
 *     link <name> dir=<id> target=<id> uid=<n> gid=<n> [path=<last known absolute path>]
 * Returns the length written (buf is NUL-terminated), or -1 if it does not fit cap or a slot
 * would not read back (a name or path that is not clean). */
int links_format(const wfs_links_t *lk, char *buf, size_t cap);

/* The other direction, for the tree's own state file, which is untrusted text (SEC-84): '#'
 * starts a comment; uid and gid default to 0; path= is optional but must be "/world/..." made of
 * FS-6 names (readlink hands it to clients). A bad line, a repeated (dir, name), a zero id, an
 * unknown or repeated key, a NUL byte or more than WFS_LINKS_MAX links refuses the whole file.
 * Returns the number of links, or -1 with "line N: ..." in err (may be NULL) and *lk EMPTY.
 * The links fill slots 0.. in file order. */
int links_parse(const char *text, size_t len, wfs_links_t *lk, char *err, size_t err_sz);

/* After links_parse: drops every link whose holding place is not in the scene (a places file
 * that changed would otherwise leave links nobody can reach holding slots). Returns how many. */
int links_prune(wfs_links_t *lk, const wfs_scene_t *sc);

typedef struct {
    wfs_resolved_t node;      /* what the path names once every link on it is followed       */
    int  link_idx;            /* follow_last == 0 and the path ends at a link: its slot, and
                                 node is the place that holds it. Else -1.                 */
    int  hops;                /* links followed                                              */
    char path[WFS_LINKS_PATH_MAX];  /* node's own path below /world, link-free; "" is /world.
                                 For a RES_VIEW_ENTRY with rest_off != 0, rest_off counts into
                                 THIS path, not the one the client sent.                    */
} links_res_t;

/* FS-23: resolve_path that also goes through user links. A real place, zone or object wins over
 * a link of the same name. follow_last 0 stops AT a link that is the last component (unlink,
 * readlink, lstat); 1 follows it (open, stat). Returns 0, or the errors of resolve_path, plus
 * ENOENT when a link's object is lost (FS-69) and ELOOP after WFS_LINKS_HOP_MAX links. cred
 * may be NULL, as for resolve_path; with it the caller's x on every directory it enters is
 * checked, so a link name is never shown to someone who cannot search the place holding it. */
int links_resolve(const wfs_scene_t *sc, const wfs_links_t *lk, const char *path,
                  const wfs_cred_t *cred, int follow_last, links_res_t *out);

#endif /* WFS_LINKS_H */
