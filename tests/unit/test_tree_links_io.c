// SOURCES: qnx/tree/links_io.c qnx/tree/links.c qnx/tree/views_logic.c qnx/tree/resolve.c qnx/tree/perm_logic.c qnx/tree/props.c qnx/eyes/sanitize.c qnx/eyes/color.c
/* tests/unit/test_tree_links_io.c -- the link table as text (FS-118): a round trip, a refusal of
 * every corrupt shape with its line number, and links that still work once restored. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../../qnx/tree/links.h"
#include "ut.h"

enum { P_SHELF = 1, P_UPPER, P_BENCH, O_GEAR = 20, O_MOTOR };

static wfs_scene_t sc;
static wfs_links_t lk, back;
static char err[160], txt[8192];

static const wfs_cred_t A = { 1001, 200, 0, { 0 } };

static void put(wfs_links_t *t, int slot, uint32_t dir, const char *name, uint32_t target,
                uint32_t uid, uint32_t gid, const char *path) {
    wfs_link_t *l = &t->e[slot];
    memset(l, 0, sizeof *l);
    l->dir_id = dir, l->target_id = target, l->uid = uid, l->gid = gid;
    snprintf(l->name, sizeof l->name, "%s", name);
    snprintf(l->last_path, sizeof l->last_path, "%s", path);
}

static int same(const wfs_links_t *a, const wfs_links_t *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

static int parse(const char *s) {
    return links_parse(s, strlen(s), &back, err, sizeof err);
}

static void test_format(void) {
    links_init(&lk);
    CHECK_EQ_INT(links_format(&lk, txt, sizeof txt), 0);
    CHECK_STR_EQ(txt, "");                                         /* an empty table: no lines */
    put(&lk, 0, P_BENCH, "shortcut", O_GEAR, 1001, 200, "/world/shelf/upper/gear");
    put(&lk, 3, P_SHELF, "m", O_MOTOR, 0, 0, "");                  /* a gap in the slots, no path */
    put(&lk, 4, P_UPPER, "gone", O_MOTOR, 4294967295u, 7, "/world/lost+found/motor");
    int n = links_format(&lk, txt, sizeof txt);
    CHECK_STR_EQ(txt, "link shortcut dir=3 target=20 uid=1001 gid=200 "
                      "path=/world/shelf/upper/gear\n"
                      "link m dir=1 target=21 uid=0 gid=0\n"
                      "link gone dir=2 target=21 uid=4294967295 gid=7 "
                      "path=/world/lost+found/motor\n");
    CHECK_EQ_INT(n, (int)strlen(txt));
    CHECK_EQ_INT(links_format(&lk, txt, (size_t)n), -1);           /* no room for the NUL */
    CHECK_STR_EQ(txt, "");
    CHECK_EQ_INT(links_format(&lk, txt, (size_t)n + 1), n);
    CHECK_EQ_INT(links_format(&lk, txt, 1), -1);
    CHECK_EQ_INT(links_format(&lk, txt, 0), -1);
    CHECK_EQ_INT(links_format(NULL, txt, sizeof txt), -1);
    CHECK_EQ_INT(links_format(&lk, NULL, sizeof txt), -1);
}

static void test_round_trip(void) {
    wfs_links_t t;
    links_init(&t);
    put(&t, 0, P_BENCH, "shortcut", O_GEAR, 1001, 200, "/world/shelf/upper/gear");
    put(&t, 1, P_SHELF, "m", O_MOTOR, 0, 0, "");
    put(&t, 2, P_UPPER, "gone", O_MOTOR, 4294967295u, 7, "/world/lost+found/motor");
    put(&t, 3, P_BENCH, "m", O_MOTOR, 5, 6, "/world/bench/m");     /* same name, another place */
    int n = links_format(&t, txt, sizeof txt);
    CHECK_EQ_INT(links_parse(txt, (size_t)n, &back, err, sizeof err), 4);
    CHECK_EQ_INT(same(&t, &back), 1);                              /* slots 0..3, byte for byte */
    char again[8192];
    CHECK_EQ_INT(links_format(&back, again, sizeof again), n);
    CHECK_STR_EQ(again, txt);                                      /* and the text is canonical */
    memset(&t.e[1], 0, sizeof t.e[1]);                             /* a hole: the rest close up */
    n = links_format(&t, txt, sizeof txt);
    CHECK_EQ_INT(links_parse(txt, (size_t)n, &back, err, sizeof err), 3);
    CHECK_STR_EQ(back.e[1].name, "gone");
    CHECK_EQ_INT(back.e[3].dir_id, 0);
    links_init(&t);                                                /* the table, full */
    for (int i = 0; i < WFS_LINKS_MAX; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "l%d", i);
        put(&t, i, P_BENCH, nm, O_GEAR, (uint32_t)i, 200, "/world/shelf/upper/gear");
    }
    n = links_format(&t, txt, sizeof txt);
    CHECK_EQ_INT(links_parse(txt, (size_t)n, &back, err, sizeof err), WFS_LINKS_MAX);
    CHECK_EQ_INT(same(&t, &back), 1);
}

static void test_lenient_text(void) {
    CHECK_EQ_INT(parse(""), 0);                                    /* an empty file is a table */
    CHECK_EQ_INT(parse("\n\n   \n# only a comment\n"), 0);
    CHECK_EQ_INT(parse("link a dir=1 target=2"), 1);               /* no final newline */
    CHECK_EQ_INT(back.e[0].uid, 0);                                /* default owner: root */
    CHECK_EQ_INT(back.e[0].gid, 0);
    CHECK_STR_EQ(back.e[0].last_path, "");
    CHECK_EQ_INT(parse("# header\r\n\tlink\ta\r dir=1   target=2 # tail\r\nlink b target=3 dir=1 "
                       "gid=9 uid=8 path=/world/bench/x\r\n"), 2);   /* CRLF, tabs, any key order */
    CHECK_EQ_INT(back.e[1].uid, 8);
    CHECK_EQ_INT(back.e[1].gid, 9);
    CHECK_STR_EQ(back.e[1].last_path, "/world/bench/x");
    CHECK_EQ_INT(parse("link a dir=1 target=2\nlink a dir=2 target=2\n"), 2);   /* a name/place */
    CHECK_EQ_INT(parse("link a dir=1 target=2\nlink b dir=1 target=2\n"), 2);   /* target twice */
    CHECK_EQ_INT(parse("link a dir=1 target=2 path=/world/lost+found/a"), 1);
    CHECK_EQ_INT(parse("link a dir=1 target=2 path=/world/a-b.c/d0"), 1);
}

/* Every shape of damage: refused, the line named, the table left empty, nothing echoed. */
static void bad(const char *text, int line) {
    char want[24];
    memset(&back, 0x5A, sizeof back);
    CHECK_EQ_INT(parse(text), -1);
    snprintf(want, sizeof want, "line %d:", line);
    CHECK(strncmp(err, want, strlen(want)) == 0);
    CHECK(strstr(err, "EVIL") == NULL);                            /* SEC-84: no echo */
    links_init(&lk);
    CHECK_EQ_INT(same(&back, &lk), 1);                             /* fail closed: empty */
}

static void test_corrupt(void) {
    char line[256], a48[WFS_NAME_LEN + 1];
    memset(a48, 'a', WFS_NAME_LEN);
    a48[WFS_NAME_LEN] = '\0';
    bad("link a dir=1 target=2\nbogus line EVIL\n", 2);
    bad("# fine\n\nlink a dir=1\n", 3);                            /* target missing */
    bad("link a target=2\n", 1);                                   /* dir missing */
    bad("links a dir=1 target=2\n", 1);                            /* wrong word */
    bad("link\n", 1);
    bad("link a dir=1 target=2 uid=1 gid=1 path=/world/a extra=EVIL\n", 1);   /* too many words */
    bad("link A dir=1 target=2\n", 1);                             /* FS-6 names */
    bad("link .hidden dir=1 target=2\n", 1);
    bad("link a/b dir=1 target=2\n", 1);
    bad("link EVIL! dir=1 target=2\n", 1);
    snprintf(line, sizeof line, "link %s dir=1 target=2\n", a48);       /* one past the limit */
    bad(line, 1);
    snprintf(line, sizeof line, "link %s dir=1 target=2\n", a48 + 1);   /* the longest name */
    CHECK_EQ_INT(parse(line), 1);
    bad("link a dir=0 target=2\n", 1);
    bad("link a dir=1 target=0\n", 1);
    bad("link a dir=1 target=4294967296\n", 1);                    /* one past 32 bits */
    bad("link a dir=-1 target=2\n", 1);
    bad("link a dir=+1 target=2\n", 1);
    bad("link a dir=0x10 target=2\n", 1);
    bad("link a dir=1.5 target=2\n", 1);
    bad("link a dir= target=2\n", 1);
    bad("link a dir=1 target=2 uid=EVIL\n", 1);
    bad("link a dir=1 dir=2 target=3\n", 1);                       /* repeated key */
    bad("link a dir=1 target=2 target=3\n", 1);
    bad("link a dir=1 target=2 colour=red\n", 1);                  /* unknown key */
    bad("link a dir=1 target=2 EVIL\n", 1);                        /* no '=' */
    bad("link a dir=1 target=2\nlink a dir=1 target=3\n", 2);      /* the same (dir, name) */
    bad("link a dir=1 target=2 path=world/a\n", 1);                /* the path rules */
    bad("link a dir=1 target=2 path=/etc/passwd\n", 1);
    bad("link a dir=1 target=2 path=/world\n", 1);
    bad("link a dir=1 target=2 path=/world/\n", 1);
    bad("link a dir=1 target=2 path=/world/a/\n", 1);
    bad("link a dir=1 target=2 path=/world//a\n", 1);
    bad("link a dir=1 target=2 path=/world/a/../b\n", 1);
    bad("link a dir=1 target=2 path=/world/./a\n", 1);
    bad("link a dir=1 target=2 path=/world/A\n", 1);
    bad("link a dir=1 target=2 path=/world/a/lost+found\n", 1);    /* only first, with a name */
    bad("link a dir=1 target=2 path=/world/lost+found/\n", 1);
    bad("link a dir=1 target=2 path=/world/lost+found\n", 1);
    bad("link a dir=1 target=2 path=\n", 1);
    bad("link a dir=1 target=2 path=/world/a\x01\n", 1);
    bad("link a dir=1 target=2 path=/world/a;rm\n", 1);
    snprintf(line, sizeof line, "link a dir=1 target=2 path=/world/%s\n", a48);
    bad(line, 1);                                                  /* a component too long */
}

static void test_limits(void) {
    char big[WFS_LINKS_MAX * 2 * 40 + 80], one[64];
    size_t used = 0;
    for (int i = 0; i < WFS_LINKS_MAX + 1; i++) {                  /* one past the table */
        used += (size_t)snprintf(big + used, sizeof big - used, "link l%d dir=1 target=2\n", i);
        if (i == WFS_LINKS_MAX - 1) {
            CHECK_EQ_INT(links_parse(big, used, &back, err, sizeof err), WFS_LINKS_MAX);
        }
    }
    CHECK_EQ_INT(links_parse(big, used, &back, err, sizeof err), -1);   /* refused, not cut */
    snprintf(one, sizeof one, "line %d:", WFS_LINKS_MAX + 1);
    CHECK(strncmp(err, one, strlen(one)) == 0);
    CHECK_EQ_INT(back.e[0].dir_id, 0);

    char nul[] = "link a dir=1 target=2\nlink b dir=1 targ\0t=3\n";   /* a NUL byte */
    CHECK_EQ_INT(links_parse(nul, sizeof nul - 1, &back, err, sizeof err), -1);
    CHECK(strstr(err, "NUL") != NULL);
    CHECK_EQ_INT(back.e[0].dir_id, 0);

    char longline[1024];                                           /* a line past the limit */
    memset(longline, 'x', sizeof longline);
    memcpy(longline, "# ", 2);
    longline[sizeof longline - 1] = '\n';
    CHECK_EQ_INT(links_parse("# ok\n", 5, &back, err, sizeof err), 0);
    CHECK_EQ_INT(links_parse(longline, sizeof longline, &back, err, sizeof err), -1);
    CHECK(strncmp(err, "line 1:", 7) == 0);

    CHECK_EQ_INT(links_parse(NULL, 0, &back, err, sizeof err), 0);
    CHECK_EQ_INT(links_parse(NULL, 4, &back, err, sizeof err), -1);
    CHECK_EQ_INT(links_parse("", 0, NULL, err, sizeof err), -1);
    CHECK_EQ_INT(links_parse("link a dir=1 target=2\n", 22, &back, NULL, 0), 1);  /* err optional */
    CHECK_EQ_INT(links_parse("bogus\n", 6, &back, NULL, 0), -1);
    CHECK_EQ_INT(links_parse("bogus\n", 6, &back, err, 0), -1);
}

static void test_format_refuses_damage(void) {
    wfs_links_t t;
    links_init(&t);
    put(&t, 0, P_BENCH, "ok", O_GEAR, 1, 2, "/world/shelf/upper/gear");
    CHECK(links_format(&t, txt, sizeof txt) > 0);
    put(&t, 0, P_BENCH, "Bad", O_GEAR, 1, 2, "");                   /* each would not read back */
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "has space", O_GEAR, 1, 2, "");
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "", O_GEAR, 1, 2, "");
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "ok", 0, 1, 2, "");                         /* no target */
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "ok", O_GEAR, 1, 2, "relative/path");
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "ok", O_GEAR, 1, 2, "/world/a b");
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "ok", O_GEAR, 1, 2, "");
    memset(t.e[0].name, 'a', sizeof t.e[0].name);                   /* no NUL */
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
    put(&t, 0, P_BENCH, "ok", O_GEAR, 1, 2, "");
    memset(t.e[0].last_path, 'a', sizeof t.e[0].last_path);         /* no NUL */
    CHECK_EQ_INT(links_format(&t, txt, sizeof txt), -1);
}

/* ---- restored links work ---------------------------------------------------------------- */

static void add_place(uint32_t id, uint32_t parent, const char *name) {
    wfs_place_t *p = &sc.places[sc.n_places++];
    p->id = id, p->parent_id = parent, p->uid = 1001, p->gid = 200, p->mode = 0775;
    snprintf(p->name, sizeof p->name, "%s", name);
}

static void build(void) {
    memset(&sc, 0, sizeof sc);
    sc.version = WFS_SCENE_VERSION;
    add_place(P_SHELF, 0, "shelf");
    add_place(P_UPPER, P_SHELF, "upper");
    add_place(P_BENCH, 0, "bench");
    wfs_object_t *o = &sc.objects[sc.n_objects++];
    o->id = O_GEAR, o->parent_id = P_UPPER, o->uid = 1001, o->gid = 200, o->mode = 0775;
    o->state = ST_RESTING;
    snprintf(o->name, sizeof o->name, "%s", "gear");
    snprintf(o->cls, sizeof o->cls, "%s", "gear");
}

static void test_restored_links_work(void) {
    wfs_resolved_t parent;
    char leaf[WFS_NAME_LEN], buf[WFS_LINKS_PATH_MAX];
    links_res_t r;
    size_t len = 0;
    int idx = -1, n;

    build();
    links_init(&lk);
    CHECK_EQ_INT(resolve_split(&sc, "/world/bench/shortcut", &A, &parent, leaf, sizeof leaf), 0);
    CHECK_EQ_INT(links_create(&sc, &lk, &parent, leaf, "/world/bench/shortcut",
                              "/world/shelf/upper/gear", &A, &idx), 0);
    links_refresh(&lk, &sc);                                       /* FS-69: last known path */
    n = links_format(&lk, txt, sizeof txt);                        /* the tree saves ... */
    CHECK(n > 0);
    CHECK_EQ_INT(links_parse(txt, (size_t)n, &back, err, sizeof err), 1);   /* ... and restarts */
    CHECK_EQ_INT(links_prune(&back, &sc), 0);                      /* every holder still exists */
    CHECK_EQ_INT(links_resolve(&sc, &back, "/world/bench/shortcut", &A, 1, &r), 0);
    CHECK_EQ_INT(r.node.kind, RES_OBJECT);
    CHECK_EQ_INT(r.hops, 1);
    CHECK_STR_EQ(r.path, "/shelf/upper/gear");
    CHECK_EQ_INT(links_read(&back, &sc, 0, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/shelf/upper/gear");
    sc.objects[0].parent_id = P_BENCH;                             /* moved: the link follows */
    CHECK_EQ_INT(links_read(&back, &sc, 0, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/bench/gear");
    sc.objects[0].state = ST_LOST;                                 /* lost: the saved path stays */
    CHECK_EQ_INT(links_read(&back, &sc, 0, buf, sizeof buf, &len), 0);
    CHECK_STR_EQ(buf, "/world/bench/gear");
    n = links_format(&back, txt, sizeof txt);                      /* saved again, then restored */
    CHECK_EQ_INT(links_parse(txt, (size_t)n, &lk, err, sizeof err), 1);
    sc.objects[0].state = ST_RESTING;
    CHECK_EQ_INT(links_resolve(&sc, &lk, "/world/bench/shortcut", &A, 1, &r), 0);
    CHECK_STR_EQ(r.path, "/bench/gear");
}

static void test_prune(void) {
    wfs_links_t t;
    build();
    links_init(&t);
    put(&t, 0, P_BENCH, "a", O_GEAR, 1, 2, "");
    put(&t, 1, 99, "b", O_GEAR, 1, 2, "");                         /* its place is gone */
    put(&t, 2, P_UPPER, "c", O_GEAR, 1, 2, "");
    put(&t, 3, 98, "d", O_GEAR, 1, 2, "");
    CHECK_EQ_INT(links_prune(&t, &sc), 2);
    CHECK_EQ_INT(t.e[0].dir_id, P_BENCH);
    CHECK_EQ_INT(t.e[1].dir_id, 0);
    CHECK_EQ_INT(t.e[2].dir_id, P_UPPER);
    CHECK_EQ_INT(t.e[3].dir_id, 0);
    CHECK_EQ_INT(links_prune(&t, &sc), 0);
    CHECK_EQ_INT(links_prune(NULL, &sc), 0);
    CHECK_EQ_INT(links_prune(&t, NULL), 0);
    sc.n_places = 0;                                               /* an empty scene drops all */
    CHECK_EQ_INT(links_prune(&t, &sc), 2);
}

/* Damage a good file at random: it is refused or it reads back; it never crashes, and what it
 * reads back writes out and reads back the same. */
static uint32_t rng = 20261209u;
static uint32_t rnd(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

static void test_fuzz(void) {
    static const char junk[] = " \t\n\r#=/-+.\x01\xff" "0123456789abcdz";
    char good[1024], mut[1024], back_txt[8192];
    wfs_links_t t, empty;
    int n, good_n, accepted = 0, refused = 0;

    links_init(&empty);
    links_init(&t);
    put(&t, 0, P_BENCH, "shortcut", O_GEAR, 1001, 200, "/world/shelf/upper/gear");
    put(&t, 1, P_SHELF, "m", O_MOTOR, 3, 4, "");
    put(&t, 2, P_UPPER, "gone", O_MOTOR, 5, 6, "/world/lost+found/motor");
    good_n = links_format(&t, good, sizeof good);
    for (int round = 0; round < 3000; round++) {
        memcpy(mut, good, (size_t)good_n);
        for (int k = 1 + (int)(rnd() % 4); k > 0; k--) {
            mut[rnd() % (uint32_t)good_n] = junk[rnd() % (sizeof junk - 1)];
        }
        n = links_parse(mut, (size_t)good_n, &back, err, sizeof err);
        if (n < 0) {
            refused++;
            CHECK_EQ_INT(same(&back, &empty), 1);
            continue;
        }
        accepted++;
        int m = links_format(&back, back_txt, sizeof back_txt);
        CHECK(m >= 0);
        wfs_links_t again;
        CHECK_EQ_INT(links_parse(back_txt, (size_t)m, &again, err, sizeof err), n);
        CHECK_EQ_INT(same(&again, &back), 1);
    }
    CHECK(accepted > 100 && refused > 100);
}

int main(void) {
    test_format();
    test_round_trip();
    test_lenient_text();
    test_corrupt();
    test_limits();
    test_format_refuses_damage();
    test_restored_links_work();
    test_prune();
    test_fuzz();
    return UT_DONE();
}
