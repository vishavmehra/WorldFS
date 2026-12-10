/* qnx/tree/acl.h -- per-user and per-group grants beyond owner, group and other (P1-11, pure).
 *
 * docs/features.md P1-11 says only "per-user grants beyond owner and group". This is the
 * smallest design that keeps the P0 contract (perm_logic.h) exactly as it is:
 *
 *   - An entry names one node (object or place id), one user or group, and the bits r, w, x it
 *     GRANTS. An entry can only add: the answer is what perm_check_cred() already allows, plus
 *     what the matching entries grant. There are no deny entries and no mask, so chmod and
 *     chown keep meaning what FS-34 to FS-39 say, and removing every entry gives back P0.
 *   - The first-matching-class rule of P0 is untouched: the bits of the class that matches the
 *     caller are worked out by perm_check_cred(), one bit at a time, and the ACL is OR-ed in.
 *   - It never touches chmod, chown, the sticky rule or the operator check: an ACL decides
 *     only r, w and x. Who may CHANGE an ACL is the caller's decision (propose: chmod's, FS-34).
 *   - Root and the x-bit rule are as in P0; an explicit x entry for uid 0 does grant x.
 *
 * The table lives in the tree process; it is persisted as text (acl_table_format) next to the
 * name table. Capacity is fixed: no allocation. Linear scans: the table is small and the tree
 * is not the real-time path.
 */
#ifndef WFS_ACL_H
#define WFS_ACL_H

#include <stddef.h>
#include <stdint.h>

#include "perm_logic.h"

/* CONFIG-REQUEST: move to config.h. Entries in the whole table. 96 nodes (64 objects, 32 places)
 * at one grant each is 96; the rest is room for a second grant on the busiest places. */
#define WFS_ACL_MAX_ENTRIES 128

typedef enum { ACL_USER = 1, ACL_GROUP = 2 } acl_kind_e;

typedef struct {
    uint32_t node_id;     /* object or place id (shm.h ids start at 1)   */
    uint16_t kind;        /* acl_kind_e                                  */
    uint16_t perms;       /* PERM_R | PERM_W | PERM_X, never 0           */
    uint32_t id;          /* a uid for ACL_USER, a gid for ACL_GROUP     */
} acl_entry_t;

typedef struct {
    uint32_t    n;
    acl_entry_t e[WFS_ACL_MAX_ENTRIES];
} acl_table_t;

void acl_table_init(acl_table_t *t);

/* Grants perms (PERM_R | PERM_W | PERM_X; other bits are dropped) on node_id to the user or
 * group id. An entry for the same node, kind and id is replaced, not duplicated. Returns 0, or
 * -1 for a NULL table, a node_id of 0, a kind that is not ACL_USER or ACL_GROUP, no bits left,
 * or a full table. */
int acl_grant(acl_table_t *t, uint32_t node_id, acl_kind_e kind, uint32_t id, unsigned perms);

/* Removes that entry. 0, or -1 when there was none. */
int acl_revoke(acl_table_t *t, uint32_t node_id, acl_kind_e kind, uint32_t id);

/* Removes every entry of a node, for an object that is gone. Returns how many went. */
size_t acl_drop_node(acl_table_t *t, uint32_t node_id);

/* The r, w, x bits the entries of node_id grant this caller: those naming the caller's uid, and
 * those naming its primary or any supplementary group, OR-ed together. 0 for a NULL argument. */
unsigned acl_perms_of(const acl_table_t *t, uint32_t node_id, const wfs_cred_t *cred);

/* perm_check_cred() with the ACL added: 0 when every bit in want is allowed by the owner, group
 * or other class or granted by an entry, else EACCES. A NULL table is the plain P0 answer. */
int acl_check_cred(const acl_table_t *t, uint32_t node_id, const wfs_cred_t *cred,
                   const perm_owner_t *node, unsigned want);

/* perm_check_move() with the ACL added on the three w checks, in the same order (object, source
 * parent, destination parent). The sticky rule (FS-44) is perm_check_sticky(), unchanged: an ACL
 * never lets a caller remove another user's object from a sticky place. */
int acl_check_move(const acl_table_t *t, const wfs_cred_t *cred, uint32_t obj_id,
                   const perm_owner_t *obj, uint32_t src_id, const perm_owner_t *src_parent,
                   uint32_t dst_id, const perm_owner_t *dst_parent, uint32_t operator_gid);

/* ---- Text form, one entry per line, for the file that keeps the table across restarts ------ */
/*   <node id> user|group <id> <rwx>        e.g.   18 user 1002 rw-      4 group 101 r-x
 * Blank lines and '#' comments are ignored. The three characters are r, w, x or '-' in that
 * order; "---" is refused (use acl_revoke). */

/* Writes the table in entry order into buf (n bytes, NUL-terminated). Returns the length, or -1
 * when buf is too small (nothing useful is left in it) or an argument is NULL. */
int acl_table_format(const acl_table_t *t, char *buf, size_t n);

/* Parses text into *t (cleared first). Returns 0, or -1 with *bad_line (may be NULL) set to the
 * 1-based line that failed; *t is then empty, so a half-read file never grants anything. */
int acl_table_parse(const char *text, size_t len, acl_table_t *t, uint32_t *bad_line);

#endif /* WFS_ACL_H */
