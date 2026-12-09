/* qnx/tree/acl.c -- per-user and per-group grants (pure; see acl.h). */
#include "acl.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define PERM_ALL (PERM_R | PERM_W | PERM_X)

void acl_table_init(acl_table_t *t) {
    if (t != NULL) {
        memset(t, 0, sizeof *t);
    }
}

static acl_entry_t *find(acl_table_t *t, uint32_t node_id, acl_kind_e kind, uint32_t id) {
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->e[i].node_id == node_id && t->e[i].kind == kind && t->e[i].id == id) {
            return &t->e[i];
        }
    }
    return NULL;
}

int acl_grant(acl_table_t *t, uint32_t node_id, acl_kind_e kind, uint32_t id, unsigned perms) {
    perms &= PERM_ALL;
    if (t == NULL || node_id == 0 || (kind != ACL_USER && kind != ACL_GROUP) || perms == 0) {
        return -1;
    }
    acl_entry_t *e = find(t, node_id, kind, id);
    if (e == NULL) {
        if (t->n >= WFS_ACL_MAX_ENTRIES) {
            return -1;
        }
        e = &t->e[t->n++];
        e->node_id = node_id;
        e->kind = (uint16_t)kind;
        e->id = id;
    }
    e->perms = (uint16_t)perms;
    return 0;
}

int acl_revoke(acl_table_t *t, uint32_t node_id, acl_kind_e kind, uint32_t id) {
    acl_entry_t *e = (t != NULL) ? find(t, node_id, kind, id) : NULL;
    if (e == NULL) {
        return -1;
    }
    *e = t->e[--t->n];             /* order is not meaningful: fill the hole from the end */
    memset(&t->e[t->n], 0, sizeof t->e[0]);
    return 0;
}

size_t acl_drop_node(acl_table_t *t, uint32_t node_id) {
    size_t gone = 0;
    for (uint32_t i = 0; t != NULL && i < t->n; ) {
        if (t->e[i].node_id == node_id) {
            t->e[i] = t->e[--t->n];
            memset(&t->e[t->n], 0, sizeof t->e[0]);
            gone++;
        } else {
            i++;
        }
    }
    return gone;
}

static int caller_in_group(const wfs_cred_t *c, uint32_t gid) {
    if (c->gid == gid) {
        return 1;
    }
    for (uint32_t i = 0; i < c->ngroups && i < WFS_IPC_MAX_GROUPS; i++) {
        if (c->groups[i] == gid) {
            return 1;
        }
    }
    return 0;
}

unsigned acl_perms_of(const acl_table_t *t, uint32_t node_id, const wfs_cred_t *cred) {
    unsigned have = 0;
    if (t == NULL || cred == NULL || node_id == 0) {
        return 0;
    }
    for (uint32_t i = 0; i < t->n && i < WFS_ACL_MAX_ENTRIES; i++) {
        const acl_entry_t *e = &t->e[i];
        if (e->node_id != node_id) {
            continue;
        }
        if ((e->kind == ACL_USER && e->id == cred->uid) ||
            (e->kind == ACL_GROUP && caller_in_group(cred, e->id))) {
            have |= e->perms;
        }
    }
    return have & PERM_ALL;
}

int acl_check_cred(const acl_table_t *t, uint32_t node_id, const wfs_cred_t *cred,
                   const perm_owner_t *node, unsigned want) {
    static const unsigned BITS[3] = {PERM_R, PERM_W, PERM_X};
    unsigned have = 0;
    want &= PERM_ALL;
    if (perm_check_cred(cred, node, want) == 0) {
        return 0;                          /* P0 already says yes; this is also every NULL case */
    }
    if (cred == NULL || node == NULL) {
        return EACCES;
    }
    /* P0 answers for all wanted bits at once; the ACL may fill in only some of them, so ask for
     * each bit alone and keep what the class rule gives. */
    for (int i = 0; i < 3; i++) {
        if ((want & BITS[i]) != 0 && perm_check_cred(cred, node, BITS[i]) == 0) {
            have |= BITS[i];
        }
    }
    have |= acl_perms_of(t, node_id, cred);
    return (want & ~have) == 0 ? 0 : EACCES;
}

int acl_check_move(const acl_table_t *t, const wfs_cred_t *cred, uint32_t obj_id,
                   const perm_owner_t *obj, uint32_t src_id, const perm_owner_t *src_parent,
                   uint32_t dst_id, const perm_owner_t *dst_parent, uint32_t operator_gid) {
    int rc = acl_check_cred(t, obj_id, cred, obj, PERM_W);
    if (rc == 0) {
        rc = acl_check_cred(t, src_id, cred, src_parent, PERM_W);
    }
    if (rc == 0) {
        rc = acl_check_cred(t, dst_id, cred, dst_parent, PERM_W);
    }
    if (rc == 0) {
        rc = perm_check_sticky(cred, obj, src_parent, operator_gid);
    }
    return rc;
}

/* ---- Text form ---------------------------------------------------------------------------- */

int acl_table_format(const acl_table_t *t, char *buf, size_t n) {
    size_t used = 0;
    if (t == NULL || buf == NULL || n == 0) {
        return -1;
    }
    buf[0] = '\0';
    for (uint32_t i = 0; i < t->n && i < WFS_ACL_MAX_ENTRIES; i++) {
        const acl_entry_t *e = &t->e[i];
        int w = snprintf(buf + used, n - used, "%u %s %u %c%c%c\n", (unsigned)e->node_id,
                         e->kind == ACL_USER ? "user" : "group", (unsigned)e->id,
                         (e->perms & PERM_R) ? 'r' : '-', (e->perms & PERM_W) ? 'w' : '-',
                         (e->perms & PERM_X) ? 'x' : '-');
        if (w < 0 || (size_t)w >= n - used) {
            buf[0] = '\0';
            return -1;
        }
        used += (size_t)w;
    }
    return (int)used;
}

/* All of s[0..n) is decimal digits and fits uint32_t. */
static int parse_u32(const char *s, size_t n, uint32_t *out) {
    uint64_t v = 0;
    if (n == 0 || n > 10) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        if (!isdigit((unsigned char)s[i])) {
            return -1;
        }
        v = v * 10 + (uint64_t)(s[i] - '0');
    }
    if (v > UINT32_MAX) {
        return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

static int parse_perms(const char *s, size_t n, unsigned *out) {
    static const char LET[3] = {'r', 'w', 'x'};
    static const unsigned BIT[3] = {PERM_R, PERM_W, PERM_X};
    unsigned p = 0;
    if (n != 3) {
        return -1;
    }
    for (int i = 0; i < 3; i++) {
        if (s[i] == LET[i]) {
            p |= BIT[i];
        } else if (s[i] != '-') {
            return -1;
        }
    }
    *out = p;
    return p != 0 ? 0 : -1;
}

/* One line (no newline, '#' already cut): four words or none. */
static int parse_line(const char *s, size_t n, acl_table_t *t) {
    const char *w[4];
    size_t wl[4];
    int nw = 0;
    for (size_t i = 0; i < n; ) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
            i++;
        }
        if (i >= n) {
            break;
        }
        if (nw == 4) {
            return -1;
        }
        w[nw] = s + i;
        while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '\r') {
            i++;
        }
        wl[nw] = (size_t)(s + i - w[nw]);
        nw++;
    }
    if (nw == 0) {
        return 0;
    }
    uint32_t node, id;
    unsigned perms;
    acl_kind_e kind;
    if (nw != 4 || parse_u32(w[0], wl[0], &node) != 0 || parse_u32(w[2], wl[2], &id) != 0 ||
        parse_perms(w[3], wl[3], &perms) != 0) {
        return -1;
    }
    if (wl[1] == 4 && memcmp(w[1], "user", 4) == 0) {
        kind = ACL_USER;
    } else if (wl[1] == 5 && memcmp(w[1], "group", 5) == 0) {
        kind = ACL_GROUP;
    } else {
        return -1;
    }
    return acl_grant(t, node, kind, id, perms);
}

int acl_table_parse(const char *text, size_t len, acl_table_t *t, uint32_t *bad_line) {
    uint32_t lineno = 0;
    size_t pos = 0;
    if (bad_line != NULL) {
        *bad_line = 0;
    }
    if (t == NULL) {
        return -1;
    }
    acl_table_init(t);
    if (text == NULL && len > 0) {
        return -1;
    }
    while (pos < len) {
        size_t end = pos, cut;
        while (end < len && text[end] != '\n') {
            end++;
        }
        cut = pos;
        while (cut < end && text[cut] != '#') {
            cut++;
        }
        lineno++;
        if (parse_line(text + pos, cut - pos, t) != 0) {
            acl_table_init(t);              /* nothing half-loaded grants anything */
            if (bad_line != NULL) {
                *bad_line = lineno;
            }
            return -1;
        }
        pos = end + 1;
    }
    return 0;
}
