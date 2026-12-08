/* qnx/tree/perm_logic.c -- permission decisions (pure; see perm_logic.h). */
#include "perm_logic.h"

#include <errno.h>

static int in_groups(const uint32_t *gids, size_t n, uint32_t gid) {
    for (size_t i = 0; gids != NULL && i < n; i++) {
        if (gids[i] == gid) {
            return 1;
        }
    }
    return 0;
}

int perm_check_access(uint32_t uid, const uint32_t *gids, size_t ngroups,
                      uint32_t owner_uid, uint32_t owner_gid, uint32_t mode, unsigned want) {
    unsigned have;

    want &= PERM_R | PERM_W | PERM_X;
    if (uid == 0) {
        have = PERM_R | PERM_W | ((mode & 0111u) != 0 ? PERM_X : 0u);
    } else if (uid == owner_uid) {
        have = (mode >> 6) & 7u;
    } else if (in_groups(gids, ngroups, owner_gid)) {
        have = (mode >> 3) & 7u;
    } else {
        have = mode & 7u;
    }
    return (want & ~have) == 0 ? 0 : EACCES;
}

int perm_check_cred(const wfs_cred_t *cred, const perm_owner_t *node, unsigned want) {
    uint32_t all[WFS_IPC_MAX_GROUPS + 1];
    size_t n = 0;

    if (cred == NULL || node == NULL) {
        return EACCES;
    }
    all[n++] = cred->gid;
    for (uint32_t i = 0; i < cred->ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        all[n++] = cred->groups[i];
    }
    return perm_check_access(cred->uid, all, n, node->uid, node->gid, node->mode, want);
}

int perm_is_operator(const wfs_cred_t *cred, uint32_t operator_gid) {
    if (cred == NULL) {
        return 0;
    }
    if (cred->uid == 0 || cred->gid == operator_gid) {
        return 1;
    }
    for (uint32_t i = 0; i < cred->ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        if (cred->groups[i] == operator_gid) {
            return 1;
        }
    }
    return 0;
}

int perm_check_chmod(const wfs_cred_t *cred, const perm_owner_t *node, uint32_t operator_gid) {
    if (cred == NULL || node == NULL) {
        return EPERM;
    }
    return (cred->uid == node->uid || perm_is_operator(cred, operator_gid)) ? 0 : EPERM;
}

int perm_check_chown(const wfs_cred_t *cred, uint32_t operator_gid) {
    return perm_is_operator(cred, operator_gid) ? 0 : EPERM;
}

int perm_check_sticky(const wfs_cred_t *cred, const perm_owner_t *obj,
                      const perm_owner_t *src_parent, uint32_t operator_gid) {
    if (cred == NULL || obj == NULL || src_parent == NULL) {
        return EACCES;
    }
    if ((src_parent->mode & PERM_STICKY) == 0) {
        return 0;
    }
    if (cred->uid == obj->uid || cred->uid == src_parent->uid
        || perm_is_operator(cred, operator_gid)) {
        return 0;
    }
    return EACCES;
}

int perm_check_move(const wfs_cred_t *cred, const perm_owner_t *obj,
                    const perm_owner_t *src_parent, const perm_owner_t *dst_parent,
                    uint32_t operator_gid) {
    int rc = perm_check_cred(cred, obj, PERM_W);
    if (rc == 0) {
        rc = perm_check_cred(cred, src_parent, PERM_W);
    }
    if (rc == 0) {
        rc = perm_check_cred(cred, dst_parent, PERM_W);
    }
    if (rc == 0) {
        rc = perm_check_sticky(cred, obj, src_parent, operator_gid);
    }
    return rc;
}
