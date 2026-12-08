/* tests/unit/moveset_front.h -- the wfs-tree front end for test_moveset_referee.c: what the tree
 * does with a command line before the referee is asked (filesystem-spec 4.1, 4.2, 4.3). Included
 * once, after the scene, request and result types of that test; not a test by itself. */
#ifndef WFS_MOVESET_FRONT_H
#define WFS_MOVESET_FRONT_H

/* ---- The tree's front end: resolve, classify, permit (filesystem-spec 4.1, 4.2, 4.3) ------- */

static void stop_with(mv_result_t *r, int err, const char *check) {
    r->err = err;
    snprintf(r->check, sizeof r->check, "%s", check);
}

static const char *check_of(int resolve_err) {
    return resolve_err == EACCES ? "permission" : resolve_err == ENOENT ? "existence" : "tree";
}

static perm_owner_t owner_of(const wfs_resolved_t *n) {
    perm_owner_t o = {1001u, 100u, 0775u};          /* /world, lost+found: nobody's but stock's */
    if (n->idx >= 0 && n->is_place) {
        o.uid = g_sc.places[n->idx].uid;
        o.gid = g_sc.places[n->idx].gid;
        o.mode = g_sc.places[n->idx].mode;
    } else if (n->idx >= 0) {
        o.uid = g_sc.objects[n->idx].uid;
        o.gid = g_sc.objects[n->idx].gid;
        o.mode = g_sc.objects[n->idx].mode;
    }
    return o;
}

/* FS-54: a destination parent must be a place or a container object (a tote). An object that is
 * not a container is not a directory a move can go into: ENOTDIR from the tree, before the
 * referee. (Design-doc 11.2 stacks on objects; the filesystem spec is the contract and wins.) */
static int is_dir_target(const wfs_resolved_t *n) {
    if (n->kind == RES_PLACE) {
        return 1;
    }
    return n->kind == RES_OBJECT && n->idx >= 0 && g_sc.objects[n->idx].container != 0;
}

static int name_ok(const char *s) {                 /* FS-6, FS-10 */
    size_t n = strlen(s);
    if (n == 0 || n > 48 || s[0] == '.' || s[0] == '-') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static void relabel(const mv_entry_t *e, const wfs_cred_t *cr, const wfs_resolved_t *obj,
                    const wfs_resolved_t *parent, const char *leaf, mv_result_t *r) {
    perm_owner_t oo = owner_of(obj), po = owner_of(parent);
    (void)e;
    if (!name_ok(leaf)) {
        stop_with(r, EINVAL, "tree");
    } else if (perm_check_cred(cr, &oo, PERM_W) != 0 || perm_check_cred(cr, &po, PERM_W) != 0) {
        stop_with(r, EACCES, "permission");           /* FS-57 */
    } else {
        for (uint32_t i = 0; i < g_sc.n_objects; i++) {
            if (&g_sc.objects[i] != &g_sc.objects[obj->idx] &&
                strcmp(g_sc.objects[i].name, leaf) == 0) {
                stop_with(r, EEXIST, "tree");
                return;
            }
        }
    }
}

static void run_entry(const mv_entry_t *e, mv_result_t *r) {
    char src[PATH_MAX_] = "", dst[PATH_MAX_] = "", leaf[WFS_NAME_LEN + 16];
    const mv_user_t *u = &MV_USERS[e->user];
    wfs_cred_t cr;
    wfs_resolved_t obj, src_parent, dst_node, dst_parent;
    memset(r, 0, sizeof *r);
    cr.uid = u->uid;
    cr.gid = u->gid;
    cr.ngroups = u->ngroups;
    memcpy(cr.groups, u->groups, u->ngroups * sizeof u->groups[0]);

    int is_mv = sscanf(e->cmd, "mv %255s %255s", src, dst) == 2;
    if (!is_mv && sscanf(e->cmd, "rm -r %255s", src) != 1 &&
        sscanf(e->cmd, "wfs rm %255s", src) != 1) {
        stop_with(r, EINVAL, "tree");
        return;
    }
    int err = resolve_path(&g_sc, src, &cr, &obj);
    if (err == 0) {
        err = resolve_split(&g_sc, src, &cr, &src_parent, leaf, sizeof leaf);
    }
    if (err != 0) {
        stop_with(r, err, check_of(err));
        return;
    }
    if (obj.kind != RES_OBJECT) {
        stop_with(r, EPERM, "tree");
        return;
    }
    if (!is_mv) {                                           /* FS-59: a move to /world/bin */
        err = resolve_path(&g_sc, "/world/bin", &cr, &dst_parent);
        if (err != 0) {
            stop_with(r, EROFS, "mode");                    /* FS-60 */
            return;
        }
    } else if (resolve_path(&g_sc, dst, &cr, &dst_node) == 0 &&
               (dst_node.kind == RES_PLACE || dst_node.kind == RES_OBJECT)) {
        dst_parent = dst_node;      /* mv into an existing directory keeps the name; FS-54 below */
        snprintf(leaf, sizeof leaf, "%s", g_sc.objects[obj.idx].name);
    } else {
        err = resolve_split(&g_sc, dst, &cr, &dst_parent, leaf, sizeof leaf);
        if (err != 0) {
            stop_with(r, err, check_of(err));
            return;
        }
    }
    if (!is_dir_target(&dst_parent)) {
        stop_with(r, ENOTDIR, "tree");                      /* FS-54 */
        return;
    }
    if (src_parent.kind == dst_parent.kind && src_parent.id == dst_parent.id) {
        relabel(e, &cr, &obj, &src_parent, leaf, r);        /* FS-56: no referee, no motion */
        return;
    }
    perm_owner_t oo = owner_of(&obj), so = owner_of(&src_parent), dso = owner_of(&dst_parent);
    if (perm_check_move(&cr, &oo, &so, &dso, MV_OPERATOR_GID) != 0) {
        stop_with(r, EACCES, "permission");                 /* FS-43, FS-44 */
        return;
    }
    g_rq.msg.object_id = obj.id;
    g_rq.msg.dst_id = dst_parent.id;
    r->asked_referee = 1;
    r->dst_place = dst_parent.is_place ? dst_parent.idx : -1;
    int rc = referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v);
    r->err = rc;
    memcpy(r->placed, g_v.placement.p, sizeof r->placed);
    r->rule = g_v.rule_line;
    snprintf(r->check, sizeof r->check, "%s", g_v.check);
    snprintf(r->why, sizeof r->why, "%s", g_v.why);
}

#endif /* WFS_MOVESET_FRONT_H */
