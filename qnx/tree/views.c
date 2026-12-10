/* qnx/tree/views.c -- symbolic links: the text a readlink gives (pure).
 *
 * Views (by-class, by-color) are computed on each read (FS-88) by views_logic.c, and a link's text
 * is the object's CURRENT absolute path (FS-86, FS-68), so it is rendered at readlink time and
 * never stored. User links (FS-67) keep their own table: links.c, wired in connect.c.
 */
#include <errno.h>
#include <string.h>

#include "tree_ctx.h"

int tree_readlink_node(const wfs_scene_t *snap, const tl_node_t *n, char *buf, size_t cap,
                       size_t *len) {
    if (n->kind != TK_VIEW_LINK && n->kind != TK_USER_LINK) return EINVAL;
    size_t k = tl_render_node(snap, n, buf, cap);
    if (k == 0) return ENOENT;                    /* FS-69: opening a lost object's link fails */
    while (k > 0 && buf[k - 1] == '\n') k--;       /* the target is text, not a line */
    *len = k;
    return 0;
}
