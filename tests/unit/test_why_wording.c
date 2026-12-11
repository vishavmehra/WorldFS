// SOURCES: qnx/referee/why.c
/* tests/unit/test_why_wording.c -- the wording audit. docs/content.md wins on wording, so this
 * test READS docs/content.md section 4.2 at run time, fills each row's template with warehouse values
 * and compares the result byte for byte with what the why_format_* function prints. It also
 * checks the row's errno column against errmap.h. test_why_sentences.c keeps the sentences typed
 * out; this one catches a change on either side. A row nobody can find, or a stand-in left
 * unfilled, is a failure. The sentences that content.md does not have are listed as GAPs on
 * stdout (for L10), never invented here. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qnx/common/errmap.h"
#include "../../qnx/referee/why.h"
#include "ut.h"

#define W 512

static char g_doc[1 << 18];
static const char *g_sec;        /* start of 4.2 */
static const char *g_sec_end;

static int load_doc(void) {
    static const char *const paths[] = {"docs/content.md", "../../docs/content.md"};
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        FILE *f = fopen(paths[i], "rb");
        if (f == NULL) {
            continue;
        }
        size_t n = fread(g_doc, 1, sizeof g_doc - 1, f);
        fclose(f);
        g_doc[n] = '\0';
        g_sec = strstr(g_doc, "## 4.2 The strings");
        g_sec_end = g_sec != NULL ? strstr(g_sec, "## 4.3") : NULL;
        return g_sec != NULL && g_sec_end != NULL;
    }
    return 0;
}

typedef struct { const char *key, *val; } kv_t;

/* The row whose first column is exactly `row`. Fills the errno column and the template. */
static int find_row(const char *row, char *errno_col, size_t en, char *tmpl, size_t tn) {
    char head[96];
    snprintf(head, sizeof head, "\n| %s | ", row);
    const char *p = strstr(g_sec, head);
    if (p == NULL || p >= g_sec_end) {
        return 0;
    }
    p += strlen(head);
    const char *eol = strchr(p, '\n');
    const char *s2 = strstr(p, " | ");
    if (eol == NULL || s2 == NULL || s2 >= eol) {
        return 0;
    }
    snprintf(errno_col, en, "%.*s", (int)(s2 - p), p);
    const char *c = s2 + 3;
    const char *b1 = memchr(c, '`', (size_t)(eol - c));
    /* The template ends at the next backtick: 4.2.1 rows have a fourth column after it. */
    const char *b2 = b1 != NULL ? memchr(b1 + 1, '`', (size_t)(eol - b1 - 1)) : NULL;
    if (b1 == NULL || b2 == NULL) {
        return 0;
    }
    snprintf(tmpl, tn, "%.*s", (int)(b2 - b1 - 1), b1 + 1);
    return 1;
}

/* tmpl with every {key} replaced; returns 0 if a key has no warehouse value. */
static int fill(const char *tmpl, const kv_t *kv, char *out, size_t n) {
    size_t o = 0;
    for (const char *p = tmpl; *p != '\0'; p++) {
        if (*p != '{') {
            if (o + 1 < n) {
                out[o++] = *p;
            }
            continue;
        }
        const char *e = strchr(p, '}');
        if (e == NULL) {
            return 0;
        }
        int hit = 0;
        for (const kv_t *k = kv; k->key != NULL; k++) {
            size_t kl = strlen(k->key);
            if (kl == (size_t)(e - p - 1) && strncmp(k->key, p + 1, kl) == 0) {
                for (const char *v = k->val; *v != '\0' && o + 1 < n; v++) {
                    out[o++] = *v;
                }
                hit = 1;
                break;
            }
        }
        if (!hit) {
            return 0;
        }
        p = e;
    }
    if (o + 2 < n) {
        out[o++] = '\n';                  /* 4.1: a sentence ends with a full stop and a newline */
    }
    out[o] = '\0';
    return 1;
}

/* ---- One wrapper per why_format_* call, with its warehouse values ------------------------------ */

static int f_perm_obj(char *b, size_t n) {
    return why_format_perm_object(b, n, "solvent", "stock", "supervisor", 0770, "vishav", "stock");
}
static int f_perm_dst(char *b, size_t n) {
    return why_format_perm_dest(b, n, "orders/1042", "alex", "mover", "arjun", "stock");
}
static int f_observe(char *b, size_t n) { return why_format_observe(b, n); }
static int f_stopped(char *b, size_t n) { return why_format_stopped(b, n, "10:47:30"); }
static int f_stale(char *b, size_t n) { return why_format_scene_stale(b, n, 2.4, 2.0); }
static int f_unseen(char *b, size_t n) { return why_format_not_visible(b, n, "gear", 3.5); }
static int f_unsettled(char *b, size_t n) { return why_format_pos_uncertain(b, n, "gear"); }
static int f_busy(char *b, size_t n) { return why_format_busy_job(b, n, "gear", 7); }
static int f_queue(char *b, size_t n) { return why_format_queue_full(b, n, 32, 32); }
static int f_heavy(char *b, size_t n) {
    return why_format_too_heavy(b, n, "motor", 3.1, 1, 4.7, 3.0);
}
static int f_fragile(char *b, size_t n) {
    return why_format_fragile_heavy(b, n, "vial", 0.6, 0.5);
}
static int f_wide(char *b, size_t n) { return why_format_too_wide(b, n, "tray", 0.1, 0.08); }
static int f_on_top(char *b, size_t n) { return why_format_on_top(b, n, "bearing", "gear"); }
static int f_reach_obj(char *b, size_t n) {
    return why_format_reach_object(b, n, "apple", 0.93, 0.85);
}
static int f_reach_dst(char *b, size_t n) {
    return why_format_reach_dest(b, n, "orders/1044", 0.93, 0.85);
}
static int f_reach_wrap_obj(char *b, size_t n) {
    const double p[3] = {0.93, 0.0, 0.0};
    return why_format_reach(b, n, "apple", 0, p, 0.85);
}
static int f_reach_wrap_dst(char *b, size_t n) {
    const double p[3] = {0.93, 0.0, 0.0};
    return why_format_reach(b, n, "orders/1044", 1, p, 0.85);
}
static int f_no_room(char *b, size_t n) {
    return why_format_no_room(b, n, "vial", "shelf/top", 0.022, 0.010);
}
static int f_no_fit(char *b, size_t n) {
    return why_format_no_fit(b, n, "bottle", "orders/1042", 0.2, 0.12);
}
static int f_unstable(char *b, size_t n) {
    return why_format_unstable(b, n, "gear", "bench/ball-bearing", 0.03, 0.005);
}
static int f_load(char *b, size_t n) {
    return why_format_load_limit(b, n, "shelf/upper", 1.82, 2.0, "motor", 3.1);
}
static int f_rule(char *b, size_t n) {
    return why_format_rule(b, n, 3, "deny move class=solvent unless group=supervisor");
}
static int f_zone(char *b, size_t n) { return why_format_rule(b, n, 2, "zone orders closed"); }
static int f_path(char *b, size_t n) {
    return why_format_no_path(b, n, "shelf/upper", "orders/1043", 0.3);
}
static int f_path_wrap(char *b, size_t n) {
    return why_format_path(b, n, "shelf/upper", "orders/1043", 0.3);
}
static int f_grasp(char *b, size_t n) { return why_format_no_grasp(b, n, "vial", 8); }
static int f_not_place(char *b, size_t n) { return why_format_not_place(b, n, "shelf/gear"); }
static int f_create(char *b, size_t n) { return why_format_no_create(b, n); }
static int f_delete(char *b, size_t n) { return why_format_no_delete(b, n); }
static int f_copy(char *b, size_t n) { return why_format_no_copy(b, n, "bracket"); }
static int f_fixed(char *b, size_t n) { return why_format_fixed_place(b, n, "shelf"); }
static int f_slipped(char *b, size_t n) {
    return why_format_slipped(b, n, "gear", "bench (x=0.40 y=0.10)");
}
static int f_unconfirmed(char *b, size_t n) {
    return why_format_not_confirmed(b, n, "gear", "orders/1042", 1.5, "shelf/upper");
}
static int f_lost(char *b, size_t n) { return why_format_lost(b, n, "gear"); }
static int f_fault(char *b, size_t n) { return why_format_driver_fault(b, n, "10:49:10"); }
static int f_locked(char *b, size_t n) { return why_format_locked(b, n, "gear", 555); }
static int f_missing_obj(char *b, size_t n) { return why_format_missing(b, n, "object", 99); }
static int f_missing_place(char *b, size_t n) { return why_format_missing(b, n, "place", 99); }
static int f_frag_support(char *b, size_t n) { return why_format_fragile_support(b, n, "vial"); }
static int f_hu_stack(char *b, size_t n) {
    return why_format_height_unknown(b, n, "shelf/box", WHY_HU_STACK_ON);
}
static int f_hu_place_in(char *b, size_t n) {
    return why_format_height_unknown(b, n, "shelf/box", WHY_HU_PLACE_IN);
}
static int f_hu_fit(char *b, size_t n) {
    return why_format_height_unknown(b, n, "gear", WHY_HU_FIT);
}
static int f_hu_stand(char *b, size_t n) {
    return why_format_height_unknown(b, n, "gear", WHY_HU_STAND);
}
static int f_unsure(char *b, size_t n) {
    return why_format_rule_unsure(b, n, 1, "deny move class=solvent", "solvent");
}
static int f_rules_fail(char *b, size_t n) {
    return why_format_rules_failed(b, n, "/world/.wfs/rules", 0, "unknown rule word");
}
static int f_rules_fail_line(char *b, size_t n) {
    return why_format_rules_failed(b, n, "/world/.wfs/rules", 2, "unknown rule word");
}

typedef struct {
    const char *row;               /* first column of the content.md 4.2 table */
    const char *errno_name;        /* what the errno column must say; NULL = not checked */
    int check;                     /* wfs_check_e whose errno must agree, or -1 */
    int (*fmt)(char *, size_t);
    kv_t kv[10];
} wording_t;

#define NOCHK (-1)

static const wording_t CASES[] = {
    {"Not permitted: object", "EACCES", WFS_CHECK_PERMISSION, f_perm_obj,
     {{"obj", "solvent"}, {"owner", "stock"}, {"group", "supervisor"}, {"mode", "0770"},
      {"user", "vishav"}, {"groups", "stock"}, {NULL, NULL}}},
    {"Not permitted: destination", "EACCES", WFS_CHECK_PERMISSION, f_perm_dst,
     {{"place", "orders/1042"}, {"owner", "alex"}, {"group", "mover"}, {"user", "arjun"},
      {"groups", "stock"}, {NULL, NULL}}},
    {"Read-only mode", "EROFS", WFS_CHECK_MODE, f_observe, {{NULL, NULL}}},
    {"Stopped", "ECANCELED", NOCHK, f_stopped, {{"time", "10:47:30"}, {NULL, NULL}}},
    {"Scene stale", "ESTALE", WFS_CHECK_FRESHNESS, f_stale,
     {{"age", "2.4"}, {"limit", "2.0"}, {NULL, NULL}}},
    {"Object not visible", "ESTALE", WFS_CHECK_FRESHNESS, f_unseen,
     {{"obj", "gear"}, {"age", "3.5"}, {NULL, NULL}}},
    {"Position uncertain", "ESTALE", WFS_CHECK_FRESHNESS, f_unsettled,
     {{"obj", "gear"}, {NULL, NULL}}},
    {"Being moved", "EBUSY", WFS_CHECK_AVAILABILITY, f_busy,
     {{"obj", "gear"}, {"id", "7"}, {NULL, NULL}}},
    {"Queue full", "EBUSY", NOCHK, f_queue, {{"n", "32"}, {"max", "32"}, {NULL, NULL}}},
    {"Too heavy", "EFBIG", WFS_CHECK_PAYLOAD, f_heavy,
     {{"obj", "motor"}, {"mass", "3.1"}, {"kind", "estimated"}, {"treated", "4.7"},
      {"limit", "3.0"}, {NULL, NULL}}},
    {"Fragile, over the fragile mass cap", "EFBIG", WFS_CHECK_PAYLOAD, f_fragile,
     {{"obj", "vial"}, {"g", "600"}, {"limit_g", "500"}, {NULL, NULL}}},
    {"Too big for the gripper", "ERANGE", WFS_CHECK_GRASPABLE, f_wide,
     {{"obj", "tray"}, {"width", "100"}, {"max", "80"}, {NULL, NULL}}},
    {"Something on top", "ENOTEMPTY", WFS_CHECK_CLEAR, f_on_top,
     {{"other", "bearing"}, {"obj", "gear"}, {NULL, NULL}}},
    {"Out of reach: object", "ERANGE", WFS_CHECK_REACH, f_reach_obj,
     {{"obj", "apple"}, {"dist", "0.93"}, {"reach", "0.85"}, {NULL, NULL}}},
    {"Out of reach: object", "ERANGE", WFS_CHECK_REACH, f_reach_wrap_obj,
     {{"obj", "apple"}, {"dist", "0.93"}, {"reach", "0.85"}, {NULL, NULL}}},
    {"Out of reach: destination", "ERANGE", WFS_CHECK_REACH, f_reach_dst,
     {{"place", "orders/1044"}, {"dist", "0.93"}, {"reach", "0.85"}, {NULL, NULL}}},
    {"Out of reach: destination", "ERANGE", WFS_CHECK_REACH, f_reach_wrap_dst,
     {{"place", "orders/1044"}, {"dist", "0.93"}, {"reach", "0.85"}, {NULL, NULL}}},
    {"No room", "ENOSPC", WFS_CHECK_CAPACITY, f_no_room,
     {{"obj", "vial"}, {"place", "shelf/top"}, {"margin", "22"}, {"clear", "10"}, {NULL, NULL}}},
    {"Would not fit a container", "ENOSPC", WFS_CHECK_FIT, f_no_fit,
     {{"obj", "bottle"}, {"h", "200"}, {"place", "orders/1042"}, {"max", "120"}, {NULL, NULL}}},
    {"Unstable", "ENOSPC", WFS_CHECK_STABILITY, f_unstable,
     {{"obj", "gear"}, {"place", "bench/ball-bearing"}, {"over", "30"}, {"margin", "5.0"},
      {NULL, NULL}}},
    {"Load limit", "ENOSPC", WFS_CHECK_LOAD, f_load,
     {{"place", "shelf/upper"}, {"now", "1.8"}, {"limit", "2.0"}, {"obj", "motor"},
      {"mass", "3.1"}, {NULL, NULL}}},
    {"Rule", NULL, NOCHK, f_rule,
     {{"n", "3"}, {"rule text", "deny move class=solvent unless group=supervisor"}, {NULL, NULL}}},
    /* The closed zone has no row of its own: it is a rule, so it reads as the Rule row. */
    {"Rule", NULL, NOCHK, f_zone, {{"n", "2"}, {"rule text", "zone orders closed"}, {NULL, NULL}}},
    {"No path", "EHOSTUNREACH", WFS_CHECK_PATH, f_path,
     {{"src", "shelf/upper"}, {"dst", "orders/1043"}, {"budget", "0.30"}, {NULL, NULL}}},
    {"No path", "EHOSTUNREACH", WFS_CHECK_PATH, f_path_wrap,
     {{"src", "shelf/upper"}, {"dst", "orders/1043"}, {"budget", "0.30"}, {NULL, NULL}}},
    {"No grasp", "EHOSTUNREACH", NOCHK, f_grasp, {{"obj", "vial"}, {"n", "8"}, {NULL, NULL}}},
    {"Not a place", "ENOTDIR", NOCHK, f_not_place, {{"dst", "shelf/gear"}, {NULL, NULL}}},
    {"Create", "EPERM", NOCHK, f_create, {{NULL, NULL}}},
    {"Delete", "EPERM", NOCHK, f_delete, {{NULL, NULL}}},
    {"Copy (create at destination)", "EPERM", NOCHK, f_copy,
     {{"obj", "bracket"}, {NULL, NULL}}},
    {"Move a place", "EPERM", NOCHK, f_fixed, {{"place", "shelf"}, {NULL, NULL}}},
    {"Slipped", "EIO", NOCHK, f_slipped,
     {{"obj", "gear"}, {"where", "bench (x=0.40 y=0.10)"}, {NULL, NULL}}},
    {"Not confirmed", "EIO", NOCHK, f_unconfirmed,
     {{"obj", "gear"}, {"place", "orders/1042"}, {"t", "1.5"}, {"where", "shelf/upper"},
      {NULL, NULL}}},
    {"Lost", "EIO", NOCHK, f_lost, {{"obj", "gear"}, {NULL, NULL}}},
    {"Driver fault", "EIO", NOCHK, f_fault, {{"time", "10:49:10"}, {NULL, NULL}}},
    /* The rows below are in 4.2.1, proposed by the lane that needed the sentence. They moved
     * here from the list of sentences with no row, as that list's comment said they would. */
    {"Reserved by another process", "EBUSY", NOCHK, f_locked,
     {{"obj", "gear"}, {"pid", "555"}, {NULL, NULL}}},
    {"Gone from the scene: object", "ENOENT", NOCHK, f_missing_obj, {{"id", "99"}, {NULL, NULL}}},
    {"Gone from the scene: place", "ENOENT", NOCHK, f_missing_place, {{"id", "99"}, {NULL, NULL}}},
    {"Fragile support", "ENOSPC", NOCHK, f_frag_support, {{"place", "vial"}, {NULL, NULL}}},
    {"Height unknown: stack", "ENOSPC", NOCHK, f_hu_stack, {{"name", "shelf/box"}, {NULL, NULL}}},
    {"Height unknown: place in", "ENOSPC", NOCHK, f_hu_place_in,
     {{"name", "shelf/box"}, {NULL, NULL}}},
    {"Height unknown: fit", "ENOSPC", NOCHK, f_hu_fit, {{"name", "gear"}, {NULL, NULL}}},
    {"Height unknown: stand", "ENOSPC", NOCHK, f_hu_stand, {{"name", "gear"}, {NULL, NULL}}},
    {"Rule, label uncertain", NULL, NOCHK, f_unsure,
     {{"n", "1"}, {"rule text", "deny move class=solvent"}, {"obj", "solvent"}, {NULL, NULL}}},
    {"Rules file did not load", "EACCES", NOCHK, f_rules_fail,
     {{"file", "/world/.wfs/rules"}, {"reason", "unknown rule word"}, {NULL, NULL}}},
    {"Rules file did not load, at a line", "EACCES", NOCHK, f_rules_fail_line,
     {{"file", "/world/.wfs/rules"}, {"n", "2"}, {"reason", "unknown rule word"}, {NULL, NULL}}},
};

static void test_every_row_byte_for_byte(void) {
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        const wording_t *c = &CASES[i];
        char en[96], tmpl[W], want[W], got[W];
        int have_row = find_row(c->row, en, sizeof en, tmpl, sizeof tmpl);
        if (!have_row) {
            UT_CHECKS++;
            UT_FAIL_HEAD();
            fprintf(stderr, "no row \"%s\" in content.md 4.2\n", c->row);
            continue;
        }
        if (!fill(tmpl, c->kv, want, sizeof want)) {
            UT_CHECKS++;
            UT_FAIL_HEAD();
            fprintf(stderr, "row \"%s\": a stand-in has no warehouse value: %s\n", c->row, tmpl);
            continue;
        }
        CHECK(c->fmt(got, sizeof got) > 0);
        if (strcmp(got, want) != 0) {
            UT_CHECKS++;
            UT_FAIL_HEAD();
            fprintf(stderr, "row \"%s\":\n  content.md: %s  code:       %s", c->row, want, got);
        } else {
            UT_CHECKS++;
        }
        if (c->errno_name != NULL) {
            char col[96];
            snprintf(col, sizeof col, "`%s`", c->errno_name);
            CHECK_STR_EQ(en, col);                       /* the errno column says what we expect */
            if (c->check != NOCHK) {
                CHECK_STR_EQ(wfs_errno_name(wfs_check_errno((wfs_check_e)c->check)),
                             c->errno_name);               /* ... and errmap.h agrees */
            }
        }
    }
}

/* content.md 4.1 says "about" goes before an ESTIMATED value only. The row's template reads
 * "about {mass} kg ({kind}, ...)" for both kinds, so a measured mass cannot be byte for byte with
 * the template: the code drops "about", as 4.1 asks. Flagged for L10 (see the GAP list). */
static void test_measured_mass_follows_rule_4_1(void) {
    char tmpl[W], en[32], got[W];
    CHECK(find_row("Too heavy", en, sizeof en, tmpl, sizeof tmpl));
    why_format_too_heavy(got, sizeof got, "motor", 3.1, 0, 3.7, 3.0);
    CHECK_STR_EQ(got, "motor is 3.1 kg (measured, treated as 3.7 kg). "
                      "The arm's limit is 3.0 kg.\n");
    CHECK(strstr(tmpl, "is about {mass} kg") != NULL);   /* the template has "about" regardless */
}

/* The 4.3 examples are lines of the same section: the file must still contain each one, and the
 * code must print it. */
static void test_examples_are_in_the_doc(void) {
    static const char *const ex[] = {
        "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.",
        "orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m.",
        "bearing is on top of gear. Move bearing first.",
        "The scene is 2.4 s old. Requests are refused after 2.0 s.",
        "No free spot for vial on shelf/top: it needs 22 mm from every edge and 10 mm from "
        "neighbours.",
        "solvent belongs to stock:supervisor with mode 0770. You are vishav (groups: stock).",
    };
    char got[W];
    int (*const fmt[])(char *, size_t) = {f_heavy, f_reach_dst, f_on_top, f_stale, f_no_room,
                                          f_perm_obj};
    for (size_t i = 0; i < sizeof ex / sizeof ex[0]; i++) {
        CHECK(strstr(g_sec_end, ex[i]) != NULL);
        fmt[i](got, sizeof got);
        got[strlen(got) - 1] = '\0';                      /* the example has no trailing newline */
        CHECK_STR_EQ(got, ex[i]);
    }
}

/* Sentences that began as PLACEHOLDERs in the code. They have proposed rows in content.md 4.2.1
 * (audited in CASES) and are also pinned here by exact string. */
static void test_standins_and_gaps(void) {
    char b[W];
    why_format_rule_unsure(b, sizeof b, 1, "deny move class=solvent", "solvent");
    CHECK_STR_EQ(b, "Rule 1 in /world/.wfs/rules: deny move class=solvent. The label of solvent "
                    "is uncertain, so the rule applies to be safe.\n");
    why_format_rules_failed(b, sizeof b, "/world/.wfs/rules", 2, "unknown rule word");
    CHECK_STR_EQ(b, "The site rules in /world/.wfs/rules did not load: line 2, unknown rule word. "
                    "Every move is refused until the file is fixed.\n");
    why_format_locked(b, sizeof b, "gear", 555);
    CHECK_STR_EQ(b, "gear is reserved by process 555.\n");
    why_format_missing(b, sizeof b, "object", 99);
    CHECK_STR_EQ(b, "No object with id 99 is in the scene.\n");
    why_format_fragile_support(b, sizeof b, "vial");
    CHECK_STR_EQ(b, "vial is fragile. Nothing can be stacked on it.\n");
    why_format_height_unknown(b, sizeof b, "gear", WHY_HU_FIT);
    CHECK_STR_EQ(b, "gear was seen by a camera without depth, so its height is unknown; fitting it "
                    "into a container is refused to be safe.\n");
    why_format_height_unknown(b, sizeof b, "shelf/box", WHY_HU_STACK_ON);
    CHECK(strstr(b, "so its height is unknown; stacking onto it is refused") != NULL);
    why_format_height_unknown(b, sizeof b, "shelf/box", WHY_HU_PLACE_IN);
    CHECK(strstr(b, "so its height is unknown; placing anything in it is refused") != NULL);
    why_format_height_unknown(b, sizeof b, "gear", WHY_HU_STAND);
    CHECK(strstr(b, "so its height is unknown; standing it on a surface is refused") != NULL);
    /* Each of these now has a row in content.md 4.2.1 and is audited byte for byte in CASES.
     * The exact strings above stay: they pin the code, the rows pin the doc. */
}

int main(void) {
    if (!load_doc()) {
        UT_CHECKS++;
        UT_FAIL_HEAD();
        fprintf(stderr, "docs/content.md 4.2 not found (run from the repository root)\n");
        return UT_DONE();
    }
    test_every_row_byte_for_byte();
    test_measured_mass_follows_rule_4_1();
    test_examples_are_in_the_doc();
    test_standins_and_gaps();
    return UT_DONE();
}
