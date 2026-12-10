/* qnx/tree/tl_propset.c -- a write to .class, .mass or .fragile (pure: no QNX header).
 *
 * C7, correcting the model: `echo mug > /world/shelf/gear/.class`. The checks are in the order of
 * props_check_write (props.h): the file is writable at all, the writer is an operator where the
 * file says so (SEC-03, the owner is refused too), the node's w bit. Then the text is read
 * (props_set.h) and handed to wfs-scene, which owns the class, mass and fragile flag of the
 * object. Each write is one request: a property write is a single line, so there is nothing to
 * buffer across writes.
 */
#include <errno.h>
#include <string.h>

#include "tree_ctx.h"
#include "props_set.h"

int tree_prop_is_set(const tl_node_t *n) {
    if (n == NULL || n->kind != TK_PROPERTY) return 0;
    return n->sel == PROP_CLASS || n->sel == PROP_MASS || n->sel == PROP_FRAGILE;
}

int tree_prop_set(tree_ctx_t *c, const tl_node_t *n, const tl_cred_t *cred, const char *path,
                  const char *data, size_t len) {
    wfs_cred_t w;
    props_set_t s;
    char shown[64] = "";
    const char *why = NULL;
    int err;

    if (!tree_prop_is_set(n)) return EACCES;
    tl_to_cred(cred, &w);
    perm_owner_t owner = { n->uid, n->gid, n->mode & 07777u };
    err = props_check_write((prop_id_e)n->sel, &w, &owner, WFS_GID_OPERATOR, &why);
    if (err == 0) {
        err = props_set_parse((prop_id_e)n->sel, data, len, perm_is_operator(&w, WFS_GID_OPERATOR),
                              &s);
        if (err == EACCES) why = PROPS_WHY_MEASURED_OPERATOR_ONLY;
    }
    if (err == 0) {
        wfs_msg_propset_req_t req;
        wfs_msg_status_t rep;
        memset(&req, 0, sizeof req);
        wfs_hdr_init(&req.hdr, WFS_MSG_PROPSET_REQ, 0);
        req.object_id = n->id;
        req.which = s.which;
        req.flags = s.flags;
        req.fragile = s.fragile;
        req.mass_kg = s.mass_kg;
        req.uid = cred->uid;
        memcpy(req.cls, s.cls, sizeof req.cls);
        props_set_describe(&s, shown, sizeof shown);
        err = tree_send(c->scene_coid, &req, sizeof req, &rep, sizeof rep);
        if (err == 0) err = rep.err;
    }
    if (err == EACCES && why != NULL) tree_why_set(c, cred->uid, why);
    tree_audit(c, cred, "set", path != NULL ? path : "", shown, err, NULL, 0);        /* FS-120 */
    return err;
}
