/* qnx/tree/perm_logic.h -- who may read, write or enter a node (pure; FS-20 to FS-46).
 *
 * The check is the ordinary Unix one. Credentials are the caller's real uid, gid and
 * supplementary groups from the message (FS-46, I-13). This file makes no OS call; the QNX
 * glue in perm.c fetches the credentials and calls these functions.
 *
 * Root (uid 0): read and write always pass. Search (x) passes only if some x bit is set in the
 * mode, as POSIX does for a plain file. Why: x on a place means "the arm may enter its volume",
 * and a place with no x bit for anyone is a keep-out zone that even root should not send the
 * arm into. Root counts as an operator for chmod, chown and the sticky bit (FS-38 names it).
 */
#ifndef WFS_PERM_LOGIC_H
#define WFS_PERM_LOGIC_H

#include <stddef.h>
#include <stdint.h>

#include "ipc.h"

#define PERM_R      4u
#define PERM_W      2u
#define PERM_X      1u
#define PERM_STICKY 01000u

/* Caller credentials, as ipc.h carries them. */
typedef struct {
    uint32_t uid;
    uint32_t gid;
    uint32_t ngroups;                     /* at most WFS_IPC_MAX_GROUPS */
    uint32_t groups[WFS_IPC_MAX_GROUPS];  /* supplementary groups */
} wfs_cred_t;

/* Owner, group and mode of a place or an object. */
typedef struct {
    uint32_t uid;
    uint32_t gid;
    uint32_t mode;
} perm_owner_t;

/* 0 if every bit in want (PERM_R | PERM_W | PERM_X) is allowed, else EACCES. gids holds ALL
 * the caller's groups, the primary one included. The first matching class decides: owner,
 * then group, then other (so an owner with fewer rights than the group stays limited). */
int perm_check_access(uint32_t uid, const uint32_t *gids, size_t ngroups,
                      uint32_t owner_uid, uint32_t owner_gid, uint32_t mode, unsigned want);

/* The same with a credential record and an owner record. */
int perm_check_cred(const wfs_cred_t *cred, const perm_owner_t *node, unsigned want);

/* 1 if the caller is root or a member of operator_gid. */
int perm_is_operator(const wfs_cred_t *cred, uint32_t operator_gid);

/* FS-34: owner or operator, else EPERM. */
int perm_check_chmod(const wfs_cred_t *cred, const perm_owner_t *node, uint32_t operator_gid);

/* FS-38: operator only, else EPERM. */
int perm_check_chown(const wfs_cred_t *cred, uint32_t operator_gid);

/* FS-44: if the source parent is sticky, the caller must own the object or the parent, or be
 * an operator; else EACCES. 0 when the parent is not sticky. */
int perm_check_sticky(const wfs_cred_t *cred, const perm_owner_t *obj,
                      const perm_owner_t *src_parent, uint32_t operator_gid);

/* FS-43 and FS-44: a move needs w on the object, w on the source parent and w on the
 * destination parent, and the sticky rule. Checked in that order; 0 or EACCES. */
int perm_check_move(const wfs_cred_t *cred, const perm_owner_t *obj,
                    const perm_owner_t *src_parent, const perm_owner_t *dst_parent,
                    uint32_t operator_gid);

#endif /* WFS_PERM_LOGIC_H */
