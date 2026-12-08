// SOURCES: qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c
// SOURCES: qnx/referee/rules.c qnx/referee/why.c qnx/referee/payload.c
// SOURCES: qnx/plan/kin.c qnx/plan/ik.c qnx/common/math3d.c qnx/common/matn.c
// SOURCES: qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c
/* tests/unit/test_moveset_referee.c -- the move set of testing.md 7, dry-run on the host.
 *
 * Every entry of tests/moves.yaml (as tests/gen_moves.py wrote it into moves_cases.gen.h) is run
 * as the tree would run it, without the arm and without QNX: the command line is resolved by the
 * real qnx/tree/resolve.c, the move is checked by the real perm_check_move, and what is left goes
 * to the real referee_judge(). The scene is built from the scene's ground truth, with the entry's
 * `setup` applied (mode, stop, busy, stale, rules, ...).
 *
 *   should-succeed   the tree and the referee approve (a relabel is tree-only: FS-56)
 *   should-refuse    the errno AND the first failing check are the expected ones
 *   reach, path      belong to wfs-plan. Not judged here: the referee must APPROVE the move, so
 *                    the planner is the one to refuse it; counted apart.
 *
 * The expected errno of each entry was fixed from filesystem-spec 8.1 (tests/gen_moves.py); a
 * mismatch is printed with the sentence the referee gave, and fails the test. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/referee/checks.h"
#include "../../qnx/tree/resolve.h"
#include "config.h"
#include "moves_cases.gen.h"
#include "ut.h"

#define SEC        1000000000ULL
#define NOW_NS     (100ULL * SEC)
#define CALLER_PID 4242u
#define PATH_MAX_  256

/* testing.md 7, by hand: the table this set must follow. */
static const struct { const char *group; int refuse; int count; } TABLE[] = {
    {"shelf-to-tote", 0, 40}, {"tote-to-tote", 0, 15}, {"bench-to-shelf", 0, 20},
    {"into-containers", 0, 15}, {"loaded-containers", 0, 10}, {"relabel", 0, 10},
    {"discard", 0, 10},
    {"mode", 1, 4}, {"existence", 1, 5}, {"permission", 1, 8}, {"freshness", 1, 4},
    {"busy", 1, 5}, {"rules", 1, 6}, {"payload", 1, 6}, {"graspable", 1, 5}, {"not-empty", 1, 5},
    {"capacity", 1, 6}, {"load", 1, 5}, {"fit", 1, 5}, {"stability", 1, 6}, {"reach", 1, 5},
    {"path", 1, 5},
};
#define N_TABLE ((int)(sizeof TABLE / sizeof TABLE[0]))
#define N_ENTRIES ((int)(sizeof MV_ENTRIES / sizeof MV_ENTRIES[0]))

static wfs_scene_t g_sc;
static placement_grid_t g_grid;
static wfs_rules_t g_rules;
static referee_request_t g_rq;
static referee_verdict_t g_v;

typedef struct {
    int  err;                       /* 0 = approved */
    char check[WFS_CHECK_LEN];      /* the refusing check, "" when approved */
    char why[WFS_WHY_LEN];
    uint32_t rule;
    int  asked_referee;             /* 0 for a relabel and for a refusal before the referee */
    int  dst_place;                 /* index into g_sc.places of the destination, -1 if an object */
    double placed[3];               /* where the referee says it will rest (approved only) */
} mv_result_t;

/* ---- The scene ------------------------------------------------------------------------- */

static uint32_t place_id_of(const char *path) {
    for (size_t i = 0; i < sizeof MV_PLACES / sizeof MV_PLACES[0]; i++) {
        if (strcmp(MV_PLACES[i].path, path) == 0) {
            return (uint32_t)i + 1;
        }
    }
    return 0;
}

static void build_scene(const mv_scene_t *s) {
    memset(&g_sc, 0, sizeof g_sc);
    g_sc.version = WFS_SCENE_VERSION;
    g_sc.t_frame_ns = NOW_NS - SEC / 10;
    for (size_t i = 0; i < sizeof MV_PLACES / sizeof MV_PLACES[0]; i++) {
        const mv_place_t *m = &MV_PLACES[i];
        wfs_place_t *p = &g_sc.places[g_sc.n_places++];
        const char *slash = strrchr(m->path, '/');
        char prefix[PATH_MAX_] = "";
        if (slash != NULL) {
            snprintf(prefix, sizeof prefix, "%.*s", (int)(slash - m->path), m->path);
        }
        p->id = (uint32_t)i + 1;
        p->parent_id = place_id_of(prefix);
        snprintf(p->name, sizeof p->name, "%s", slash ? slash + 1 : m->path);
        memcpy(p->pose.p, m->p, sizeof p->pose.p);
        p->pose.q[0] = 1.0;
        memcpy(p->extent, m->extent, sizeof p->extent);
        memcpy(p->opening, m->opening, sizeof p->opening);
        p->is_container = m->kind == 2;
        p->is_zone = m->kind == 3;
        p->uid = 1001;
        p->gid = 100;
        p->mode = 0775;
    }
    for (uint32_t i = 0; i < s->n; i++) {
        const mv_obj_t *m = &s->obj[i];
        wfs_object_t *o = &g_sc.objects[g_sc.n_objects++];
        o->id = 101 + i;
        o->parent_id = place_id_of(m->parent);
        snprintf(o->name, sizeof o->name, "%s", m->name);
        snprintf(o->cls, sizeof o->cls, "%s", m->cls);
        o->shape = m->shape;
        memcpy(o->size, m->size, sizeof o->size);
        memcpy(o->pose.p, m->p, sizeof o->pose.p);
        memcpy(o->pose.q, m->q, sizeof o->pose.q);
        o->pos_var = 1e-6;
        o->mass_kg = m->mass_kg;
        o->mass_src = MASS_PRIOR;       /* what the system believes before it has weighed it */
        o->confidence = 0.9f;
        o->fragile = (uint8_t)m->fragile;
        o->state = ST_RESTING;
        o->uid = m->uid;
        o->gid = m->gid;
        o->mode = m->mode;
        o->t_first_ns = o->t_seen_ns = NOW_NS - SEC / 5;
    }
}

static wfs_object_t *obj_named(const char *name) {
    for (uint32_t i = 0; i < g_sc.n_objects; i++) {
        if (strcmp(g_sc.objects[i].name, name) == 0) {
            return &g_sc.objects[i];
        }
    }
    fprintf(stderr, "no object %s in the scene\n", name);
    UT_FAILED++;
    return &g_sc.objects[0];
}

static double half_height(const wfs_object_t *o) {
    placement_foot_t f;
    placement_foot_of(o, &f);
    return 0.5 * f.height;
}

static void set_mode_at(const char *path, uint32_t mode) {
    wfs_resolved_t r;
    if (resolve_path(&g_sc, path, NULL, &r) != 0 || r.idx < 0) {
        fprintf(stderr, "chmod: nothing at %s\n", path);
        UT_FAILED++;
    } else if (r.is_place) {
        g_sc.places[r.idx].mode = mode;
    } else {
        g_sc.objects[r.idx].mode = mode;
    }
}

static int group_has_name(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return (gid == 100 && strcmp(name, "stock") == 0) ||
           (gid == 101 && strcmp(name, "supervisor") == 0) ||
           (gid == 102 && strcmp(name, "operator") == 0);
}

static void apply_setup(const mv_entry_t *e) {
    const mv_user_t *u = &MV_USERS[e->user];
    memset(&g_rq, 0, sizeof g_rq);
    g_rq.msg.uid = u->uid;
    g_rq.msg.gid = u->gid;
    g_rq.msg.ngroups = u->ngroups;
    memcpy(g_rq.msg.groups, u->groups, u->ngroups * sizeof u->groups[0]);
    g_rq.caller_pid = CALLER_PID;
    g_rq.gid_is_named = group_has_name;
    g_rq.world.act = e->observe ? 0 : 1;
    g_rq.world.hand_present = (uint32_t)e->hand_present;
    if (e->stopped_at != NULL) {
        g_rq.world.stopped = 1;
        snprintf(g_rq.world.estop_time, sizeof g_rq.world.estop_time, "%s", e->stopped_at);
    }
    if (e->scene_age_s > 0.0) {
        g_sc.t_frame_ns = NOW_NS - (uint64_t)(e->scene_age_s * 1e9);
    }
    if (e->unseen_obj != NULL) {
        obj_named(e->unseen_obj)->t_seen_ns = NOW_NS - (uint64_t)(e->unseen_age_s * 1e9);
    }
    if (e->unsettled_obj != NULL) {
        obj_named(e->unsettled_obj)->pos_var = 4e-4;    /* above WFS_POSVAR_MAX_M2 */
    }
    if (e->busy_obj != NULL) {
        obj_named(e->busy_obj)->state = e->busy_state == 1 ? ST_HELD : ST_MOVING;
        g_rq.world.busy = 1;
        g_rq.world.active_job_id = (uint32_t)e->busy_job;
    }
    if (e->locked_obj != NULL) {
        obj_named(e->locked_obj)->locked_by_pid = (uint32_t)e->locked_pid;
    }
    if (e->mass_obj != NULL) {
        wfs_object_t *o = obj_named(e->mass_obj);
        o->mass_kg = e->mass_kg;
        o->mass_src = (uint32_t)e->mass_src;
    }
    if (e->size_obj != NULL) {
        memcpy(obj_named(e->size_obj)->size, e->size, sizeof e->size);
    }
    if (e->top_obj != NULL) {            /* A rests on top of B, centred */
        wfs_object_t *a = obj_named(e->top_obj), *b = obj_named(e->top_of);
        a->parent_id = b->id;
        a->pose.p[0] = b->pose.p[0];
        a->pose.p[1] = b->pose.p[1];
        a->pose.p[2] = b->pose.p[2] + half_height(b) + half_height(a);
    }
    if (e->fell_obj != NULL) {           /* no place holds it any more: lost+found */
        wfs_object_t *o = obj_named(e->fell_obj);
        o->parent_id = 0;
        memcpy(o->pose.p, e->fell_pos, sizeof o->pose.p);
    }
    for (int i = 0; i < 2; i++) {
        if (e->chmod_path[i] != NULL) {
            set_mode_at(e->chmod_path[i], e->chmod_mode[i]);
        }
    }
    if (e->limit_place != NULL) {
        wfs_resolved_t r;
        if (resolve_path(&g_sc, e->limit_place, NULL, &r) == 0 && r.is_place) {
            g_sc.places[r.idx].load_limit_kg = e->limit_kg;
        } else {
            UT_FAILED++;
        }
    }
    const char *text = e->rules != NULL ? e->rules : MV_DEMO_RULES;
    wfs_rules_error_t perr;
    if (rules_parse(text, strlen(text), &g_rules, &perr) != 0) {
        fprintf(stderr, "%s: rules line %u: %s\n", e->id, perr.line, rules_error_text(perr.code));
        UT_FAILED++;
    }
}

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

static int is_dir_target(const wfs_resolved_t *n) {
    return n->kind == RES_PLACE || n->kind == RES_OBJECT;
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
    } else if (resolve_path(&g_sc, dst, &cr, &dst_node) == 0 && is_dir_target(&dst_node)) {
        dst_parent = dst_node;                              /* mv into a directory keeps the name */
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

/* ---- Judging an entry ------------------------------------------------------------------- */

static int entry_ok(const mv_entry_t *e, const mv_result_t *r) {
    if (strcmp(e->expect, "ok") == 0 || e->deferred) {
        return r->err == 0;          /* reach, path: the referee lets it through to wfs-plan */
    }
    return strcmp(wfs_errno_name(r->err), e->expect) == 0 && strcmp(r->check, e->check) == 0 &&
           (e->rule == 0 || r->rule == e->rule);
}

static int table_index(const char *group) {
    for (int i = 0; i < N_TABLE; i++) {
        if (strcmp(TABLE[i].group, group) == 0) {
            return i;
        }
    }
    return -1;
}

/* tests/scenes/demo.yaml: "tote 1042 starts nearly full: one more gear fits, a second does not".
 * The one test here that changes the scene between two judgements. It also pins the container
 * geometry the dry run assumes (opening = size - 2 x the 10 mm wall, depth = height - floor). */
static void test_tote_1042_takes_one_more_gear(void) {
    const mv_entry_t plain = {.user = 2};            /* vishav, demo rules, nothing set up */
    const mv_scene_t *demo = &MV_SCENES[0];
    CHECK_STR_EQ(demo->name, "demo");
    build_scene(demo);
    apply_setup(&plain);
    g_rq.msg.dst_id = place_id_of("orders/1042");
    g_rq.msg.object_id = obj_named("gear")->id;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), 0);
    wfs_object_t *g = obj_named("gear");              /* the first gear goes in where it was told */
    g->parent_id = g_rq.msg.dst_id;
    memcpy(g->pose.p, g_v.placement.p, sizeof g->pose.p);
    g_rq.msg.object_id = obj_named("gear.2")->id;
    CHECK_EQ_INT(referee_judge(&g_sc, &g_rq, NOW_NS, &g_rules, &g_grid, &g_v), ENOSPC);
    CHECK_STR_EQ(g_v.check, "capacity");
}

int main(void) {
    int in_group[N_TABLE] = {0}, pass_group[N_TABLE] = {0};
    int judged = 0, judged_ok = 0, deferred = 0, deferred_ok = 0, tree_only = 0;
    int succeed = 0, succeed_ok = 0, referred = 0, placed_n = 0, placed_in = 0;
    CHECK_EQ_INT(N_ENTRIES, 200);
    test_tote_1042_takes_one_more_gear();
    for (int i = 0; i < N_ENTRIES; i++) {
        const mv_entry_t *e = &MV_ENTRIES[i];
        const mv_scene_t *sc = NULL;
        mv_result_t r;
        for (size_t k = 0; k < sizeof MV_SCENES / sizeof MV_SCENES[0]; k++) {
            if (strcmp(MV_SCENES[k].name, e->scene) == 0) {
                sc = &MV_SCENES[k];
            }
        }
        CHECK(sc != NULL);
        if (sc == NULL) {
            continue;
        }
        build_scene(sc);
        apply_setup(e);
        run_entry(e, &r);
        referred += r.asked_referee;
        if (r.asked_referee && r.err == 0 && r.dst_place >= 0) {     /* where it will rest */
            const wfs_place_t *d = &g_sc.places[r.dst_place];
            placed_n++;
            placed_in += fabs(r.placed[0] - d->pose.p[0]) <= 0.5 * d->extent[0] + 1e-9 &&
                         fabs(r.placed[1] - d->pose.p[1]) <= 0.5 * d->extent[1] + 1e-9;
        }
        if (r.asked_referee && r.err != 0) {                         /* every refusal says why */
            CHECK(r.why[0] != '\0' && r.why[strlen(r.why) - 1] == '\n');
        }
        int g = table_index(e->group), ok = entry_ok(e, &r);
        CHECK(g >= 0);
        if (g >= 0) {
            in_group[g]++;
            pass_group[g] += ok;
        }
        if (strcmp(e->expect, "ok") == 0) {
            succeed++;
            succeed_ok += ok;
            tree_only += (strcmp(e->group, "relabel") == 0 && ok);
        } else if (e->deferred) {
            deferred++;
            deferred_ok += ok;
        } else {
            judged++;
            judged_ok += ok;
        }
        CHECK(ok);
        if (!ok) {
            fprintf(stderr, "%s [%s] %s: %s\n    expected %s%s%s, got %s (%s)%s%s\n", e->id,
                    e->scene, e->group, e->cmd, e->expect, e->check[0] ? " / " : "", e->check,
                    wfs_errno_name(r.err), r.check[0] ? r.check : "-", r.why[0] ? "  " : "", r.why);
        }
    }
    for (int i = 0; i < N_TABLE; i++) {
        CHECK_EQ_INT(in_group[i], TABLE[i].count);
    }
    printf("move set: %d entries; the testing.md 7 table: 120 should-succeed, 80 should-refuse\n",
           N_ENTRIES);
    printf("  %-18s %5s %7s %5s  %s\n", "group", "table", "entries", "right", "expected");
    for (int i = 0; i < N_TABLE; i++) {
        const mv_entry_t *first = NULL;
        for (int k = 0; k < N_ENTRIES && first == NULL; k++) {
            first = strcmp(MV_ENTRIES[k].group, TABLE[i].group) == 0 ? &MV_ENTRIES[k] : NULL;
        }
        printf("  %-18s %5d %7d %5d  %s%s%s\n", TABLE[i].group, TABLE[i].count, in_group[i],
               pass_group[i], first->expect, first->check[0] ? " / " : "", first->check);
    }
    printf("should-succeed approved: %d of %d (%d relabels answered by the tree alone, FS-56)\n",
           succeed_ok, succeed, tree_only);
    printf("should-refuse judged here: right errno and first failing check: %d of %d\n", judged_ok,
           judged);
    printf("reach and path (wfs-plan's): referee approved and passed on: %d of %d\n", deferred_ok,
           deferred);
    printf("entries that reached referee_judge(): %d; approved ones placed inside their "
           "destination place: %d of %d\n", referred, placed_in, placed_n);
    CHECK_EQ_INT(placed_in, placed_n);
    return UT_DONE();
}
