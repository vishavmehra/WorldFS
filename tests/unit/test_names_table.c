// SOURCES: qnx/scene/names.c qnx/eyes/sanitize.c
/* tests/unit/test_names_table.c -- the name table: technical-doc 3.5's own example, hostile and
 * damaged text, eviction, and the save/load round trip through a file under build/. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/scene/names.h"
#include "ut.h"

/* technical-doc 3.5, word for word. */
static const char EXAMPLE[] =
    "# id  name       class     uid  gid  mode  user_named\n"
    "17    gear       gear      1001 100  0664  0\n"
    "18    gear.2     gear      1001 100  0664  0\n"
    "23    solvent    bottle    1002 102  0660  1\n";

static wfs_name_entry_t entry(uint32_t id, const char *name, const char *cls, uint32_t mode,
                              int user) {
    wfs_name_entry_t e;
    memset(&e, 0, sizeof e);
    e.id = id;
    snprintf(e.name, sizeof e.name, "%s", name);
    snprintf(e.cls, sizeof e.cls, "%s", cls);
    e.uid = 1001;
    e.gid = 100;
    e.mode = mode;
    e.user_named = (uint8_t)user;
    return e;
}

static void test_parse_example(void) {
    static wfs_name_table_t t;
    int line = 0;

    CHECK_EQ_INT(names_parse(&t, EXAMPLE, sizeof EXAMPLE - 1, &line), 3);
    CHECK_EQ_INT(t.n, 3);
    CHECK_EQ_INT(t.e[0].id, 17);
    CHECK_STR_EQ(t.e[0].name, "gear");
    CHECK_STR_EQ(t.e[0].cls, "gear");
    CHECK_EQ_INT(t.e[0].uid, 1001);
    CHECK_EQ_INT(t.e[0].gid, 100);
    CHECK_EQ_INT(t.e[0].mode, 0664);
    CHECK_EQ_INT(t.e[0].user_named, 0);
    CHECK_STR_EQ(t.e[1].name, "gear.2");
    CHECK_EQ_INT(t.e[2].id, 23);
    CHECK_STR_EQ(t.e[2].name, "solvent");
    CHECK_STR_EQ(t.e[2].cls, "bottle");
    CHECK_EQ_INT(t.e[2].gid, 102);
    CHECK_EQ_INT(t.e[2].mode, 0660);
    CHECK_EQ_INT(t.e[2].user_named, 1);
    CHECK(names_find(&t, 23) == &t.e[2]);
    CHECK(names_find(&t, 24) == NULL);
    CHECK(names_find(&t, 0) == NULL);
}

static void test_format_is_the_example(void) {
    static wfs_name_table_t t;
    char out[WFS_NAMES_FILE_MAX];

    names_parse(&t, EXAMPLE, sizeof EXAMPLE - 1, NULL);
    CHECK_EQ_INT(names_format(&t, out, sizeof out), (int)sizeof EXAMPLE - 1);
    CHECK_STR_EQ(out, EXAMPLE);                       /* the same text back, byte for byte */
    names_init(&t);
    CHECK_EQ_INT(names_format(&t, out, sizeof out), 54);          /* just the header line */
    CHECK_STR_EQ(out, "# id  name       class     uid  gid  mode  user_named\n");
    CHECK_EQ_INT(names_parse(&t, out, strlen(out), NULL), 0);
}

static void test_parse_tolerances(void) {
    static wfs_name_table_t t;
    static const char text[] =
        "\n"
        "   # indented comment\n"
        "\t17\tgear\tgear\t1001\t100\t0664\t0\r\n"       /* tabs and CRLF */
        "\n"
        "  18   gear.2   gear  1001  100  0664  1   \n"   /* extra blanks */
        "19 x.1 a 0 0 0 0";                                /* no final newline; dots are allowed */
    CHECK_EQ_INT(names_parse(&t, text, sizeof text - 1, NULL), 3);
    CHECK_EQ_INT(t.e[1].user_named, 1);
    CHECK_STR_EQ(t.e[2].name, "x.1");
    CHECK_EQ_INT(t.e[2].mode, 0);
    CHECK_EQ_INT(names_parse(&t, "", 0, NULL), 0);
    CHECK_EQ_INT(names_parse(&t, NULL, 0, NULL), 0);
}

static void expect_bad(const char *text, int want_line) {
    static wfs_name_table_t t;
    int line = -1;
    CHECK_EQ_INT(names_parse(&t, text, strlen(text), &line), NAMES_E_PARSE);
    CHECK_EQ_INT(line, want_line);
    CHECK_EQ_INT(t.n, 0);                              /* a damaged file is not half trusted */
}

static void test_parse_rejects_damage(void) {
    expect_bad("17 gear gear 1001 100 0664\n", 1);                        /* six fields */
    expect_bad("17 gear gear 1001 100 0664 0 extra\n", 1);                /* eight fields */
    expect_bad("# ok\n17 gear gear 1001 100 0664 0\n18 gear gear x 100 0664 0\n", 3);
    expect_bad("0 gear gear 1001 100 0664 0\n", 1);                       /* id 0 is no id */
    expect_bad("17 gear gear 1001 100 0664 0\n17 gear2 gear 1001 100 0664 0\n", 2);   /* repeat */
    expect_bad("17 gear gear 1001 100 0664 2\n", 1);                      /* user_named 0 or 1 */
    expect_bad("17 gear gear 1001 100 0668 0\n", 1);                      /* not octal */
    expect_bad("17 gear gear 1001 100 17777 0\n", 1);                     /* mode too big */
    expect_bad("17 gear gear 1001 100 -1 0\n", 1);
    expect_bad("17 gear gear 4294967296 100 0664 0\n", 1);                /* uid past 32 bits */
    expect_bad("17 gear gear 1001 100 0664 +1\n", 1);
    expect_bad("-17 gear gear 1001 100 0664 0\n", 1);
    /* Names and classes that are not valid names are refused: no path can come from the file. */
    expect_bad("17 ../x gear 1001 100 0664 0\n", 1);
    expect_bad("17 .hidden gear 1001 100 0664 0\n", 1);
    expect_bad("17 Gear gear 1001 100 0664 0\n", 1);
    expect_bad("17 gear Gear 1001 100 0664 0\n", 1);
    expect_bad("17 a;b gear 1001 100 0664 0\n", 1);
    expect_bad("17 caf\xc3\xa9 gear 1001 100 0664 0\n", 1);
    expect_bad("17 abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuv gear 1001 100 0664 0\n", 1);
    expect_bad("17 gear abcdefghijklmnopqrstuvwxyzabcdefg 1001 100 0664 0\n", 1);   /* class 33 */
}

static void test_parse_rejects_big_input(void) {
    static wfs_name_table_t t;
    static char big[WFS_NAMES_FILE_MAX * 2];
    int line = 0;

    memset(big, 'a', sizeof big);
    CHECK_EQ_INT(names_parse(&t, big, sizeof big, &line), NAMES_E_PARSE);   /* one 32 kB line */
    memset(big, '\n', sizeof big);
    CHECK_EQ_INT(names_parse(&t, big, sizeof big, &line), 0);               /* only blank lines */
    {
        static const char nul[] = "17 gear\0 gear 1001 100 0664 0\n";
        CHECK_EQ_INT(names_parse(&t, nul, sizeof nul - 1, &line), NAMES_E_PARSE);
    }
    /* More lines than the table holds. */
    size_t at = 0;
    for (unsigned i = 1; i <= WFS_NAMES_MAX + 1 && at + 64 < sizeof big; i++) {
        at += (size_t)snprintf(big + at, sizeof big - at, "%u n%u c 1 1 0664 0\n", i, i);
    }
    CHECK_EQ_INT(names_parse(&t, big, at, &line), NAMES_E_PARSE);
    CHECK_EQ_INT(line, WFS_NAMES_MAX + 1);
}

static void test_set_find_evict(void) {
    static wfs_name_table_t t;
    char name[16];

    names_init(&t);
    wfs_name_entry_t e = entry(1, "gear", "gear", 0664, 0);
    CHECK_EQ_INT(names_set(&t, &e), 0);
    e = entry(1, "sprocket", "gear", 0600, 1);                 /* same id: replaced, not added */
    CHECK_EQ_INT(names_set(&t, &e), 0);
    CHECK_EQ_INT(t.n, 1);
    CHECK_STR_EQ(names_find(&t, 1)->name, "sprocket");
    CHECK_EQ_INT(names_find(&t, 1)->mode, 0600);
    e = entry(0, "x", "gear", 0664, 0);
    CHECK_EQ_INT(names_set(&t, &e), NAMES_E_PARSE);
    e = entry(2, "Bad Name", "gear", 0664, 0);
    CHECK_EQ_INT(names_set(&t, &e), NAMES_E_PARSE);
    CHECK_EQ_INT(names_set(&t, NULL), NAMES_E_PARSE);
    CHECK_EQ_INT(t.n, 1);

    for (uint32_t i = 2; i <= WFS_NAMES_MAX; i++) {            /* fill: id 1 is user-named */
        snprintf(name, sizeof name, "n%u", i);
        e = entry(i, name, "c", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    e = entry(1000, "newest", "c", 0664, 0);
    CHECK_EQ_INT(names_set(&t, &e), NAMES_E_FULL);             /* never makes room (SEC-85) */
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 1000) == NULL && names_find(&t, 2) != NULL);
    CHECK_EQ_INT(names_set_live(&t, &e, NULL, 0), 0);          /* evicts the oldest non-user one */
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 1) != NULL);                          /* the user-named entry stays */
    CHECK(names_find(&t, 2) == NULL);                          /* oldest ordinary one is gone */
    CHECK(names_find(&t, 3) != NULL);
    CHECK(names_find(&t, 1000) != NULL);

    for (uint32_t i = 0; i < t.n; i++) {                       /* now everything is user-named */
        t.e[i].user_named = 1;
    }
    e = entry(2000, "overflow", "c", 0664, 0);
    CHECK_EQ_INT(names_set(&t, &e), NAMES_E_FULL);
    CHECK_EQ_INT(names_set_live(&t, &e, NULL, 0), NAMES_E_FULL);
    CHECK(names_find(&t, 2000) == NULL);
}

static void test_format_buffers(void) {
    static wfs_name_table_t t;
    char small[64];

    names_parse(&t, EXAMPLE, sizeof EXAMPLE - 1, NULL);
    CHECK_EQ_INT(names_format(&t, small, sizeof small), -1);
    CHECK_EQ_INT(names_format(&t, NULL, 100), -1);
    CHECK_EQ_INT(names_format(NULL, small, sizeof small), -1);
    CHECK_EQ_INT(names_format(&t, small, 0), -1);
}

/* A name of 47 characters fills its column: fields must still be told apart. */
static void test_wide_fields_round_trip(void) {
    static wfs_name_table_t a, b;
    char text[WFS_NAMES_FILE_MAX];
    char longname[WFS_NAME_LEN];
    char longclass[WFS_LABEL_MAX + 1];   /* the longest class: sanitize_label gives 32 at most */

    memset(longname, 'n', sizeof longname - 1);
    longname[sizeof longname - 1] = '\0';
    memset(longclass, 'c', sizeof longclass - 1);
    longclass[sizeof longclass - 1] = '\0';
    names_init(&a);
    wfs_name_entry_t e = entry(4000000000u, longname, longclass, 07777, 1);
    e.uid = 4294967295u;
    e.gid = 4294967295u;
    CHECK_EQ_INT(names_set(&a, &e), 0);
    CHECK(names_format(&a, text, sizeof text) > 0);
    CHECK_EQ_INT(names_parse(&b, text, strlen(text), NULL), 1);
    CHECK(memcmp(&a.e[0], &b.e[0], sizeof a.e[0]) == 0);
}

static void test_full_table_round_trip(void) {
    static wfs_name_table_t a, b;
    char text[WFS_NAMES_FILE_MAX];
    char name[16];

    names_init(&a);
    for (uint32_t i = 1; i <= WFS_NAMES_MAX; i++) {
        snprintf(name, sizeof name, "object-%u", i);
        wfs_name_entry_t e = entry(i * 7, name, "part", 0664, (int)(i % 2));
        e.uid = 1000 + i;
        CHECK_EQ_INT(names_set(&a, &e), 0);
    }
    int len = names_format(&a, text, sizeof text);
    CHECK(len > 0 && len < WFS_NAMES_FILE_MAX);     /* a full table fits the buffer */
    CHECK_EQ_INT(names_parse(&b, text, (size_t)len, NULL), WFS_NAMES_MAX);
    CHECK(memcmp(&a, &b, sizeof a) == 0);
}

#define FILE_PATH "build/host/test_names_table.txt"

static void test_save_and_load(void) {
    static wfs_name_table_t a, b;
    int line = 0;
    FILE *f;

    remove(FILE_PATH);
    remove(FILE_PATH ".tmp");
    CHECK_EQ_INT(names_load(&b, FILE_PATH, &line), NAMES_NOFILE);     /* first run: no file */
    CHECK_EQ_INT(b.n, 0);

    names_parse(&a, EXAMPLE, sizeof EXAMPLE - 1, NULL);
    CHECK_EQ_INT(names_save(&a, FILE_PATH), 0);
    f = fopen(FILE_PATH ".tmp", "rb");                                /* the temp file is gone */
    CHECK(f == NULL);
    if (f != NULL) {
        fclose(f);
    }
    CHECK_EQ_INT(names_load(&b, FILE_PATH, &line), 0);
    CHECK(memcmp(&a, &b, sizeof a) == 0);

    /* Save again over an existing file: the new table replaces the old. */
    wfs_name_entry_t e = entry(99, "newcomer", "part", 0644, 1);
    CHECK_EQ_INT(names_set(&a, &e), 0);
    CHECK_EQ_INT(names_save(&a, FILE_PATH), 0);
    CHECK_EQ_INT(names_load(&b, FILE_PATH, &line), 0);
    CHECK_EQ_INT(b.n, 4);
    CHECK_STR_EQ(names_find(&b, 99)->name, "newcomer");
    CHECK(memcmp(&a, &b, sizeof a) == 0);

    /* A damaged file: refused with a line number, table empty. */
    f = fopen(FILE_PATH, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs("# id name\n17 ../evil gear 1 1 0664 0\n", f);
        fclose(f);
    }
    CHECK_EQ_INT(names_load(&b, FILE_PATH, &line), NAMES_E_PARSE);
    CHECK_EQ_INT(line, 2);
    CHECK_EQ_INT(b.n, 0);

    CHECK_EQ_INT(names_save(&a, "build/host/no_such_dir/names.txt"), NAMES_E_IO);
    CHECK_EQ_INT(names_save(&a, NULL), NAMES_E_ARG);
    CHECK_EQ_INT(names_load(&b, NULL, &line), NAMES_E_ARG);
    remove(FILE_PATH);
    remove(FILE_PATH ".tmp");
}

static void test_load_refuses_oversize_file(void) {
    static wfs_name_table_t t;
    static char junk[WFS_NAMES_FILE_MAX + 100];
    FILE *f;

    memset(junk, '\n', sizeof junk);
    f = fopen(FILE_PATH, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        fwrite(junk, 1, sizeof junk, f);
        fclose(f);
    }
    CHECK_EQ_INT(names_load(&t, FILE_PATH, NULL), NAMES_E_ARG);
    remove(FILE_PATH);
}

/* SEC-13: names the tree uses itself, and names that would clash with a property file, are
 * refused by both doors (names_set and the parser). FS-5, FS-6, FS-10. */
static void test_reserved_names(void) {
    static wfs_name_table_t t;
    static const char *const bad[] = { "", ".", "..", ".wfs", ".hidden", ".x.y", ".class",
                                       "by-class", "by-color", "-x", "a b", "a/b", "A",
                                       "lost+found", "caf\xc3\xa9" };
    char line[128];

    names_init(&t);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        wfs_name_entry_t e = entry(7, bad[i], "gear", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), NAMES_E_PARSE);
        CHECK_EQ_INT(t.n, 0);
        if (bad[i][0] != '\0' && strchr(bad[i], ' ') == NULL) {   /* a line needs a name field */
            snprintf(line, sizeof line, "7 %s gear 1001 100 0664 0\n", bad[i]);
            expect_bad(line, 1);
        }
    }
    /* Only the exact reserved words: a name that merely contains or extends one is fine. */
    static const char *const good[] = { "by-class.2", "by-classes", "xby-class", "by-colour",
                                        "gear", "a", "0", "a.b", "a-b", "a.", "9.9" };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        wfs_name_entry_t e = entry(100 + (uint32_t)i, good[i], "gear", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    CHECK_EQ_INT(t.n, sizeof good / sizeof good[0]);
}

/* SEC-13: no two identities hold one name (FS-7: unique in the whole world, so within a parent
 * too). A rename that keeps the identity's own name is not a duplicate. */
static void test_duplicate_names(void) {
    static wfs_name_table_t t, u;
    wfs_name_entry_t a = entry(1, "gear", "gear", 0664, 0);
    wfs_name_entry_t b = entry(2, "gear", "gear", 0664, 0);
    wfs_name_entry_t c = entry(2, "gear.2", "gear", 0664, 0);
    char text[WFS_NAMES_FILE_MAX];

    names_init(&t);
    CHECK_EQ_INT(names_set(&t, &a), 0);
    CHECK_EQ_INT(names_set(&t, &b), NAMES_E_DUP);              /* another id, same name */
    CHECK_EQ_INT(t.n, 1);
    CHECK(names_find(&t, 2) == NULL);                          /* and nothing was stored */
    CHECK_EQ_INT(names_set(&t, &c), 0);
    CHECK_EQ_INT(names_set(&t, &a), 0);                        /* same id, same name: replaces */
    CHECK_EQ_INT(t.n, 2);
    c = entry(2, "gear", "gear", 0664, 1);                     /* renaming 2 onto 1's name */
    CHECK_EQ_INT(names_set(&t, &c), NAMES_E_DUP);
    CHECK_STR_EQ(names_find(&t, 2)->name, "gear.2");           /* the old name is unchanged */
    c = entry(1, "gear.2", "gear", 0664, 1);                   /* and 1 onto 2's name */
    CHECK_EQ_INT(names_set(&t, &c), NAMES_E_DUP);
    CHECK_STR_EQ(names_find(&t, 1)->name, "gear");

    /* A damaged file with two identities on one name is not half trusted. */
    expect_bad("1 gear gear 1001 100 0664 0\n2 gear gear 1001 100 0664 0\n", 2);
    expect_bad("1 a gear 1001 100 0664 0\n2 b gear 1001 100 0664 0\n3 a gear 1001 100 0664 0\n", 3);
    CHECK_EQ_INT(names_format(&t, text, sizeof text) > 0, 1);
    CHECK_EQ_INT(names_parse(&u, text, strlen(text), NULL), 2);   /* what was saved loads again */
    CHECK_EQ_INT(names_parse(&u, EXAMPLE, sizeof EXAMPLE - 1, NULL), 3);
}

/* SEC-79 (FS-9): the person's rename wins. A model's entry never replaces a user-named one, by
 * either door, and not even to change the owner or the mode; a person may rename again. */
static void test_user_rename_wins(void) {
    static wfs_name_table_t t;
    wfs_name_entry_t model = entry(1, "gear", "gear", 0664, 0);
    wfs_name_entry_t person = entry(1, "my-gear", "gear", 0600, 1);
    wfs_name_entry_t again = entry(1, "my-gear", "gear", 0664, 0);   /* a model agrees: no */
    wfs_name_entry_t other = entry(2, "sprocket", "gear", 0664, 0);
    const wfs_name_entry_t *f;

    names_init(&t);
    CHECK_EQ_INT(names_set(&t, &model), 0);
    CHECK_EQ_INT(names_set(&t, &person), 0);                   /* a person renames it */
    CHECK_EQ_INT(names_set(&t, &other), 0);
    model.name[0] = 'x';                                       /* "xear": a different model label */
    CHECK_EQ_INT(names_set(&t, &model), NAMES_E_USERNAMED);
    CHECK_EQ_INT(names_set_live(&t, &model, NULL, 0), NAMES_E_USERNAMED);
    CHECK_EQ_INT(names_set(&t, &again), NAMES_E_USERNAMED);
    f = names_find(&t, 1);
    CHECK(f != NULL && f->user_named == 1 && f->mode == 0600);
    CHECK_STR_EQ(f != NULL ? f->name : "(none)", "my-gear");
    CHECK_EQ_INT(t.n, 2);
    person = entry(1, "our-gear", "gear", 0600, 1);            /* the person renames again */
    CHECK_EQ_INT(names_set(&t, &person), 0);
    CHECK_STR_EQ(names_find(&t, 1)->name, "our-gear");
    other = entry(2, "sprocket-2", "gear", 0664, 1);           /* a person renames a model's name */
    CHECK_EQ_INT(names_set(&t, &other), 0);
    CHECK_EQ_INT(names_find(&t, 2)->user_named, 1);
    other = entry(2, "sprocket-3", "gear", 0664, 0);           /* and now it is theirs too */
    CHECK_EQ_INT(names_set(&t, &other), NAMES_E_USERNAMED);
    CHECK_STR_EQ(names_find(&t, 2)->name, "sprocket-2");
}

/* SEC-80: reserved names and names held by another identity are refused by names_set and by the
 * parser alike, whoever holds the name and whether or not the line is user-named. (The two rules
 * came in with SEC-13; test_reserved_names and test_duplicate_names go further.) */
static void test_set_and_parse_agree(void) {
    static wfs_name_table_t t;
    static const char *const reserved[] = { "by-class", "by-color" };
    char line[128];

    for (size_t i = 0; i < 2; i++) {
        for (int user = 0; user <= 1; user++) {
            wfs_name_entry_t e = entry(3, reserved[i], "gear", 0664, user);
            names_init(&t);
            CHECK_EQ_INT(names_set(&t, &e), NAMES_E_PARSE);
            CHECK_EQ_INT(names_set_live(&t, &e, NULL, 0), NAMES_E_PARSE);
            snprintf(line, sizeof line, "3 %s gear 1001 100 0664 %d\n", reserved[i], user);
            expect_bad(line, 1);
        }
    }
    for (int user = 0; user <= 1; user++) {                    /* the first holder either way */
        wfs_name_entry_t a = entry(1, "gear", "gear", 0664, user);
        wfs_name_entry_t b = entry(2, "gear", "gear", 0664, 1 - user);
        names_init(&t);
        CHECK_EQ_INT(names_set(&t, &a), 0);
        CHECK_EQ_INT(names_set(&t, &b), NAMES_E_DUP);
        CHECK_EQ_INT(names_set_live(&t, &b, NULL, 0), NAMES_E_DUP);
        snprintf(line, sizeof line, "1 gear gear 1001 100 0664 %d\n2 gear gear 1001 100 0664 %d\n",
                 user, 1 - user);
        expect_bad(line, 2);
    }
}

/* SEC-85 (FS-8): a full table never drops the name of an object that is in the scene. */
static void test_full_table_keeps_live_names(void) {
    static wfs_name_table_t t;
    wfs_name_entry_t e;
    uint32_t live[WFS_NAMES_MAX];
    char name[16];

    names_init(&t);
    for (uint32_t i = 1; i <= WFS_NAMES_MAX; i++) {
        snprintf(name, sizeof name, "n%u", i);
        e = entry(i, name, "c", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    e = entry(1000, "newest", "c", 0664, 0);
    for (uint32_t i = 0; i < WFS_NAMES_MAX; i++) {
        live[i] = i + 1;                                       /* every id is in the scene ... */
    }
    CHECK_EQ_INT(names_set_live(&t, &e, live, WFS_NAMES_MAX), NAMES_E_FULL);   /* nothing goes */
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 1000) == NULL && names_find(&t, 1) != NULL);
    live[6] = 0;                                               /* ... except 7: not the oldest */
    CHECK_EQ_INT(names_set_live(&t, &e, live, WFS_NAMES_MAX), 0);
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    CHECK(names_find(&t, 7) == NULL);
    CHECK(names_find(&t, 1) != NULL && names_find(&t, 8) != NULL && names_find(&t, 1000) != NULL);
    CHECK_STR_EQ(names_find(&t, 1000)->name, "newest");

    /* An idle user-named one is never the one: 3 is idle and the oldest, 1000 is idle too. */
    live[2] = 0;
    t.e[2].user_named = 1;
    e = entry(1001, "newer", "c", 0664, 0);
    CHECK_EQ_INT(names_set_live(&t, &e, live, WFS_NAMES_MAX), 0);
    CHECK(names_find(&t, 3) != NULL);                          /* user-named: kept */
    CHECK(names_find(&t, 8) != NULL);                          /* 8 is live */
    CHECK(names_find(&t, 1000) == NULL);                       /* idle, not user-named: dropped */
    CHECK(names_find(&t, 1001) != NULL);
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);

    /* An id that is already in the table is replaced in place, however full it is. */
    e = entry(4, "n4", "c", 0600, 0);
    CHECK_EQ_INT(names_set(&t, &e), 0);
    CHECK_EQ_INT(names_find(&t, 4)->mode, 0600);
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    CHECK_EQ_INT(names_set_live(&t, &e, NULL, 0), 0);
}

/* SEC-13: names_make_name is the one door to a new name. It always gives a name that names_set
 * accepts, whatever the label is. */
static void test_make_name(void) {
    static wfs_name_table_t t;
    char name[WFS_NAME_LEN];
    static const char *const hostile[] = { "", ".", "..", ".wfs", "../../etc", "by-class",
                                           "BY-COLOR", "by-color", "Gear!", "caf\xc3\xa9", "a/b",
                                           "\x1b[2J", "gear", "gear.2" };

    names_init(&t);
    CHECK_EQ_INT(names_make_name(&t, 1, "Gear", 4, "gear", name), 0);
    CHECK_STR_EQ(name, "gear");
    {
        wfs_name_entry_t e = entry(1, name, "gear", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    CHECK_EQ_INT(names_make_name(&t, 2, "gear", 4, "gear", name), 0);
    CHECK_STR_EQ(name, "gear.2");                               /* FS-7 */
    CHECK_EQ_INT(names_make_name(&t, 1, "gear", 4, "gear", name), 0);
    CHECK_STR_EQ(name, "gear");                                 /* its own name is free to it */
    CHECK_EQ_INT(names_make_name(&t, 2, "by-class", 8, NULL, name), 0);
    CHECK_STR_EQ(name, "by-class.2");                           /* a reserved word is suffixed */
    CHECK_EQ_INT(names_make_name(&t, 2, "..", 2, NULL, name), 0);
    CHECK_STR_EQ(name, "unknown");                              /* nothing usable: FS-11 */
    CHECK_EQ_INT(names_make_name(&t, 2, "..", 2, "Bottle", name), 0);
    CHECK_STR_EQ(name, "bottle");

    CHECK_EQ_INT(names_make_name(NULL, 2, "x", 1, NULL, name), NAMES_E_ARG);
    CHECK_EQ_INT(names_make_name(&t, 2, "x", 1, NULL, NULL), NAMES_E_ARG);

    /* Many objects, hostile labels: every name is valid, unique, and accepted by names_set. */
    names_init(&t);
    for (uint32_t id = 1; id <= WFS_NAMES_MAX; id++) {
        const char *l = hostile[id % (sizeof hostile / sizeof hostile[0])];
        wfs_name_entry_t e;
        CHECK_EQ_INT(names_make_name(&t, id, l, strlen(l), "part", name), 0);
        e = entry(id, name, "part", 0664, 0);
        CHECK_EQ_INT(names_set(&t, &e), 0);
    }
    CHECK_EQ_INT(t.n, WFS_NAMES_MAX);
    for (uint32_t i = 0; i < t.n; i++) {
        CHECK(t.e[i].name[0] != '.' && t.e[i].name[0] != '\0');
        for (uint32_t j = i + 1; j < t.n; j++) {
            CHECK(strcmp(t.e[i].name, t.e[j].name) != 0);
        }
    }
}

int main(void) {
    test_reserved_names();
    test_duplicate_names();
    test_user_rename_wins();
    test_set_and_parse_agree();
    test_full_table_keeps_live_names();
    test_make_name();
    test_parse_example();
    test_format_is_the_example();
    test_parse_tolerances();
    test_parse_rejects_damage();
    test_parse_rejects_big_input();
    test_set_find_evict();
    test_format_buffers();
    test_wide_fields_round_trip();
    test_full_table_round_trip();
    test_save_and_load();
    test_load_refuses_oversize_file();
    return UT_DONE();
}
