// SOURCES: qnx/tree/tl_adapter.c qnx/tree/views.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/tree/views_logic.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* The tl_* calls the tree glue makes, over the real pure modules: a path to a node with its
 * attributes, a directory listed entry by entry, a property or view link rendered and read back
 * as a link, the permission calls with the operator group and the keep-out mask. The move queue
 * is test_tl_queue.c. */
#include <errno.h>
#include <string.h>

#include "ut.h"
#include "../../qnx/tree/tree_api.h"
#include "../../qnx/tree/tree_ctx.h"
#include "../../qnx/tree/resolve.h"

enum { P_SHELF = 1, P_UPPER, P_LOCKED, P_BENCH };
enum { O_GEAR = 20, O_LOOSE };

static wfs_scene_t sc;
static const uint8_t RED[3] = { 200, 30, 30 };

static void add_place(uint32_t id, uint32_t parent, const char *name, uint32_t mode, uint32_t gid) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id;
    p->parent_id = parent;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->uid = 1001;
    p->gid = gid;
    p->mode = mode;
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    sc.t_frame_ns = 5000000000ULL;
    add_place(P_SHELF, 0, "shelf", 0775, 100);
    add_place(P_UPPER, P_SHELF, "upper", 0775, 100);
    add_place(P_LOCKED, 0, "locked", 0700, 101);
    add_place(P_BENCH, 0, "bench", 0775, 100);
    wfs_object_t *g = &sc.objects[sc.n_objects++];
    g->id = O_GEAR;
    g->parent_id = P_UPPER;
    snprintf(g->name, sizeof g->name, "gear");
    snprintf(g->cls, sizeof g->cls, "gear");
    memcpy(g->color_rgb, RED, 3);
    g->uid = 1001;
    g->gid = 100;
    g->mode = 0775;                             /* x so a caller can enter the object (FS-22) */
    g->mass_kg = 0.1234;
    g->state = ST_RESTING;
    g->t_moved_ns = 3000000000ULL;
    g->t_seen_ns = 4000000000ULL;
    g->t_first_ns = 1000000000ULL;
    g->size[0] = g->size[1] = g->size[2] = 0.04;
    g->pose.q[0] = 1.0;
    wfs_object_t *l = &sc.objects[sc.n_objects++];
    l->id = O_LOOSE;
    l->parent_id = 999;                         /* no such place: lost+found */
    snprintf(l->name, sizeof l->name, "loose");
    snprintf(l->cls, sizeof l->cls, "washer");
    l->uid = 1001;
    l->gid = 100;
    l->mode = 0664;
    l->container = 1;                           /* an object that holds others (FS-54) */
    l->state = ST_RESTING;
}

static tl_cred_t cred(uint32_t uid, uint32_t gid) {
    tl_cred_t c;
    memset(&c, 0, sizeof c);
    c.uid = uid;
    c.gid = gid;
    return c;
}

/* Every entry name of a directory, joined with a space, with a space on each end. */
static int list(const tl_node_t *dir, char *out, size_t cap) {
    char name[64];
    tl_node_t e;
    int n = 0;
    out[0] = ' ';
    out[1] = '\0';
    while (tl_dir_entry(&sc, dir, (uint32_t)n, name, sizeof name, &e)) {
        strncat(out, name, cap - strlen(out) - 2);
        strncat(out, " ", cap - strlen(out) - 1);
        n++;
    }
    return n;
}

static int has(const char *joined, const char *name) {
    char key[80];
    snprintf(key, sizeof key, " %s ", name);
    return strstr(joined, key) != NULL;
}

int main(void) {
    build();
    tl_cred_t u = cred(1002, 100), stranger = cred(1003, 7), root = cred(0, 0), owner = cred(1001, 100);
    tl_node_t n, parent;
    char leaf[64], text[512], names[1024];

    /* An object: attributes of filesystem-spec 3.1. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear", &n), 0);
    CHECK_EQ_INT(n.kind, TK_OBJECT);
    CHECK_EQ_INT(n.id, O_GEAR);
    CHECK_EQ_INT(n.is_dir, 1);
    CHECK_EQ_INT(n.size, 123);                                  /* FS-30: mass in grams */
    CHECK_EQ_INT(n.mode, 0775);
    CHECK_EQ_INT(n.mtime_ns, 3000000000ULL);                    /* FS-31 */
    CHECK_EQ_INT(n.atime_ns, 4000000000ULL);                    /* FS-32 */
    CHECK_EQ_INT(n.ctime_ns, 1000000000ULL);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/nothing", &n), ENOENT);

    /* A place: size is the contained mass, kind is place. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper", &n), 0);
    CHECK_EQ_INT(n.kind, TK_PLACE);
    CHECK_EQ_INT(n.size, 123);

    /* A property: owned like its object, 0444 or 0664, its size the length of its text. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear/.mass", &n), 0);
    CHECK_EQ_INT(n.kind, TK_PROPERTY);
    CHECK_EQ_INT(n.uid, 1001);
    size_t len = tl_render_node(&sc, &n, text, sizeof text);
    CHECK(len > 0 && text[len - 1] == '\n');
    CHECK_EQ_INT(n.size, (long long)len);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear/.pos", &n), 0);
    CHECK_EQ_INT(n.writable, 0);

    /* The control directory and its files. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, ".wfs/mode", &n), 0);
    CHECK_EQ_INT(n.kind, TK_CTRL_FILE);
    CHECK_EQ_INT(n.sel, TC_MODE);
    CHECK_EQ_INT(n.writable, 1);
    CHECK_EQ_INT(n.gid, WFS_GID_OPERATOR);
    CHECK_EQ_INT(tl_resolve(&sc, &u, ".wfs/events", &n), 0);
    CHECK_EQ_INT(n.sel, TC_EVENTS);
    CHECK_EQ_INT(n.streaming, 1);

    /* The parent and the new leaf of a path that does not exist yet. */
    CHECK_EQ_INT(tl_resolve_parent(&sc, &u, "shelf/upper/new", &parent, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(parent.id, P_UPPER);
    CHECK_STR_EQ(leaf, "new");

    /* Directory listings. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "", &n), 0);
    CHECK_EQ_INT(n.kind, TK_ROOT);
    CHECK_EQ_INT(list(&n, names, sizeof names), 7);
    CHECK(has(names, ".wfs") && has(names, "lost+found") && has(names, "by-class"));
    CHECK(has(names, "by-color") && has(names, "shelf") && has(names, "locked"));
    CHECK(has(names, "bench"));
    CHECK(!has(names, "upper"));
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper", &n), 0);
    list(&n, names, sizeof names);
    CHECK(has(names, "gear") && has(names, ".status") && has(names, ".picklist"));
    CHECK(!has(names, ".mass"));
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear", &n), 0);
    list(&n, names, sizeof names);
    CHECK(has(names, ".mass") && has(names, ".pos") && has(names, ".class"));
    CHECK_EQ_INT(tl_resolve(&sc, &u, "lost+found", &n), 0);
    CHECK_EQ_INT(list(&n, names, sizeof names), 1);
    CHECK(has(names, "loose"));
    CHECK_EQ_INT(tl_resolve(&sc, &u, ".wfs", &n), 0);
    CHECK_EQ_INT(list(&n, names, sizeof names), CTL_COUNT);
    CHECK(has(names, "status") && has(names, "events"));

    /* The views: a group directory and a link whose text is the object's current path. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "by-class", &n), 0);
    list(&n, names, sizeof names);
    CHECK(has(names, "gear") && has(names, "washer"));
    CHECK_EQ_INT(tl_resolve(&sc, &u, "by-class/gear", &n), 0);
    CHECK_EQ_INT(n.kind, TK_VIEW_DIR);
    CHECK_EQ_INT(list(&n, names, sizeof names), 1);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "by-class/gear/gear", &n), 0);
    CHECK_EQ_INT(n.kind, TK_VIEW_LINK);
    len = tl_render_node(&sc, &n, text, sizeof text);
    CHECK_EQ_INT(len, strlen("/world/shelf/upper/gear"));
    CHECK_STR_EQ(text, "/world/shelf/upper/gear");
    CHECK_EQ_INT(n.size, (long long)len);

    /* readlink (views.c): the target without a newline; only a link has one. */
    {
        size_t rl = 0;
        char tgt[TL_MAX_PATH];
        CHECK_EQ_INT(tree_readlink_node(&sc, &n, tgt, sizeof tgt, &rl), 0);
        CHECK_EQ_INT(rl, strlen("/world/shelf/upper/gear"));
        CHECK(memcmp(tgt, "/world/shelf/upper/gear", rl) == 0);
        tl_node_t file = n;
        file.kind = TK_OBJECT;
        CHECK_EQ_INT(tree_readlink_node(&sc, &file, tgt, sizeof tgt, &rl), EINVAL);
    }

    /* A node that vanished is ENOENT on refresh (FS-69), and a lost object is not listed. */
    CHECK_EQ_INT(tl_refresh(&sc, &n), 0);
    sc.objects[0].state = ST_LOST;
    CHECK_EQ_INT(tl_refresh(&sc, &n), ENOENT);
    {
        size_t rl = 0;
        char tgt[TL_MAX_PATH];
        CHECK_EQ_INT(tree_readlink_node(&sc, &n, tgt, sizeof tgt, &rl), ENOENT);   /* FS-69 */
    }
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear", &n), ENOENT);
    sc.objects[0].state = ST_RESTING;

    /* Permissions: the ordinary Unix check with the owner, the group, then other. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear", &n), 0);
    CHECK_EQ_INT(tl_check_access(&u, &n, TL_W), 0);              /* group rw */
    CHECK_EQ_INT(tl_check_access(&stranger, &n, TL_R), 0);       /* other r  */
    CHECK_EQ_INT(tl_check_access(&stranger, &n, TL_W), EACCES);
    CHECK_EQ_INT(tl_check_access(&root, &n, TL_W), 0);
    CHECK_EQ_INT(tl_check_chmod(&owner, &n), 0);                 /* FS-34 */
    CHECK_EQ_INT(tl_check_chmod(&stranger, &n), EPERM);
    CHECK_EQ_INT(tl_check_chown(&stranger, &n), EPERM);          /* FS-38 */
    CHECK_EQ_INT(tl_check_chown(&u, &n), 0);                     /* gid 100 is the operator group */
    tl_node_t src, dst;
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper", &src), 0);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "bench", &dst), 0);
    CHECK_EQ_INT(tl_check_move(&u, &n, &src, &dst), 0);          /* FS-43 */
    CHECK_EQ_INT(tl_check_move(&stranger, &n, &src, &dst), EACCES);

    /* FS-45: a place the caller may not enter is a keep-out for the planner. */
    CHECK_EQ_INT(tl_keepout_mask(&sc, &stranger), 1u << 2);     /* "locked" is places[2], 0700 */
    CHECK_EQ_INT(tl_keepout_mask(&sc, &owner), 0);              /* locked is gid 101: owner is uid 1001 */

    /* Names: FS-6 and FS-10. */
    CHECK_EQ_INT(tl_valid_name("gear-2"), 0);
    CHECK_EQ_INT(tl_valid_name(".hidden"), EINVAL);
    CHECK_EQ_INT(tl_valid_name("Gear"), EINVAL);
    CHECK_EQ_INT(tl_valid_name(""), EINVAL);

    /* FS-54: a place or a container object takes objects; a plain object, a property, the root
     * and a view do not. */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 1);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "lost+found/loose", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 1);                 /* container object */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 0);                 /* plain object */
    CHECK_EQ_INT(tl_resolve(&sc, &u, "shelf/upper/gear/.mass", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 0);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 0);
    CHECK_EQ_INT(tl_resolve(&sc, &u, "by-class", &n), 0);
    CHECK_EQ_INT(tl_is_destination(&sc, &n), 0);

    /* FS-55: below means anywhere in the chain of parents. gear is in upper, upper in shelf. */
    CHECK_EQ_INT(tl_is_inside(&sc, O_GEAR, O_GEAR), 1);
    CHECK_EQ_INT(tl_is_inside(&sc, P_SHELF, P_UPPER), 1);
    CHECK_EQ_INT(tl_is_inside(&sc, P_SHELF, O_GEAR), 1);         /* two levels down */
    CHECK_EQ_INT(tl_is_inside(&sc, O_GEAR, P_UPPER), 0);         /* the other way round */
    CHECK_EQ_INT(tl_is_inside(&sc, P_BENCH, O_GEAR), 0);
    CHECK_EQ_INT(tl_is_inside(&sc, P_SHELF, 0), 0);              /* the root is inside nothing */

    return UT_DONE();
}
