// SOURCES: qnx/referee/rules_lint.c qnx/referee/rules.c qnx/referee/rules_match.c qnx/referee/rules_form.c
/* tests/unit/test_referee_rules_lint_claims.c -- the rule checker's claims against the matcher.
 *
 * For 400 random tables, every finding of rules_lint() is turned into the table WITHOUT the
 * flagged rule (the line is blanked, so the numbers of the others do not move; for a void unless,
 * the unless is cut off), and rules_match() must give the same answer on a grid of 6400 callers,
 * objects, places and hand states. A finding that changes the answer is a false claim.
 * The hand-worked cases are in test_referee_rules_lint.c. */
#include <stdio.h>
#include <string.h>

#include "../../qnx/referee/rules_lint.h"
#include "ut.h"

static uint32_t rnd(void) {
    static uint32_t s = 2463534242u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static const char *const POOL[] = {
    "deny move any",
    "deny place any",
    "deny move class=solvent",
    "deny move class=solvent unless group=supervisor",
    "deny move class=vial unless group=staff",
    "deny move class=gear unless uid=1002",
    "deny move class=gear unless group=100",
    "deny place any on fragile=1",
    "deny place any on fragile=1 unless group=staff",
    "deny move fragile=1",
    "deny move name=gear",
    "deny move name=gear.2",
    "deny move any on container=1",
    "deny move class=gear on container=1",
    "deny move any unless group=staff",
    "limit place on=shelf/upper load<=2000",
    "limit place on=shelf/upper load<=1500",
    "limit place on=bench/left load<=800",
    "limit place on=/bench/left/tray load<=800",
    "keep class=vial upright",
    "keep any upright",
    "keep fragile=1 upright",
    "slow fragile=1 speed<=0.25",
    "slow fragile=1 speed<=0.5",
    "slow any speed<=0.5",
    "slow any speed<=0.25",
    "slow class=vial speed<=0.5",
    "slow class=solvent speed<=0.25",
    "zone bench/left closed when hand_present",
    "zone bench closed",
    "zone bench/left closed",
    "zone bench closed when hand_present",
    "zone orders closed when hand_present",
};
#define POOL_N ((int)(sizeof POOL / sizeof POOL[0]))

static int gid_named(void *ctx, uint32_t gid, const char *name) {
    (void)ctx;
    return (gid == 100 && strcmp(name, "staff") == 0) ||
           (gid == 200 && strcmp(name, "supervisor") == 0);
}

typedef struct { const char *cls, *name; double conf; } obj_t;

/* Every answer the matcher gives for one table, over the whole grid, in a fixed order. */
#define GRID_MAX 7000
static int grid(const wfs_rules_t *t, wfs_rules_effect_t *out) {
    static const obj_t objs[] = {{"solvent", "solvent", 1.0}, {"vial", "vial", 1.0},
                                 {"gear", "gear", 1.0}, {"gear", "gear.2", 1.0},
                                 {"gear", "gear", 0.1}};
    static const char *const opath[] = {"shelf/upper", "bench/left"};
    static const char *const dpath[] = {"shelf/upper", "bench/left", "bench/left/tray",
                                        "orders/1042", "bench"};
    struct { uint32_t uid, gid, ng, g0; } who[] = {{1002, 100, 0, 0}, {1003, 200, 0, 0},
                                                   {1004, 300, 0, 0}, {1005, 300, 1, 100}};
    int n = 0;
    for (int w = 0; w < 4; w++) {
        wfs_rules_caller_t c;
        memset(&c, 0, sizeof c);
        c.uid = who[w].uid; c.gid = who[w].gid; c.ngroups = who[w].ng;
        c.groups[0] = who[w].g0; c.gid_is_named = gid_named;
        for (int o = 0; o < 5 * 2 * 2 * 2; o++) {
            wfs_rules_thing_t ot = {objs[o % 5].cls, objs[o % 5].name, opath[(o / 5) % 2],
                                    objs[o % 5].conf, (o / 10) % 2, (o / 20) % 2};
            for (int d = 0; d < 5 * 2 * 2; d++) {
                wfs_rules_thing_t dt = {"", "dst", dpath[d % 5], 1.0, (d / 5) % 2, (d / 10) % 2};
                for (int hand = 0; hand < 2; hand++) {
                    rules_match(t, &c, &ot, &dt, hand, &out[n++]);
                }
            }
        }
    }
    return n;
}

/* mode 0: everything equal. 1: refusal yes/no and the limit, speed and upright results equal
 * (lines may differ). 2: as 1, but only where the full table does not refuse. */
static int same_answers(const wfs_rules_effect_t *a, const wfs_rules_effect_t *b, int n, int mode) {
    for (int i = 0; i < n; i++) {
        if (mode == 0 && memcmp(&a[i], &b[i], sizeof a[i]) != 0) {
            return 0;
        }
        if (mode == 2 && a[i].deny_line != 0) {
            continue;
        }
        if (mode != 0 && ((a[i].deny_line != 0) != (b[i].deny_line != 0) ||
                          (a[i].limit_line != 0) != (b[i].limit_line != 0) ||
                          a[i].limit_kg != b[i].limit_kg || a[i].speed_frac != b[i].speed_frac ||
                          a[i].upright != b[i].upright)) {
            return 0;
        }
    }
    return 1;
}

/* The table text with line `line` (1-based) blanked, or with its " unless ..." cut off. */
static void variant(char lines[][96], int n, int line, int cut_unless, char *out) {
    out[0] = '\0';
    for (int i = 0; i < n; i++) {
        char one[96];
        strcpy(one, lines[i]);
        if (i + 1 == line) {
            char *u = strstr(one, " unless ");
            if (cut_unless && u != NULL) {
                *u = '\0';
            } else if (!cut_unless) {
                strcpy(one, "#");
            }
        }
        strcat(out, one);
        strcat(out, "\n");
    }
}

static void test_claims_hold_in_the_matcher(void) {
    static wfs_rules_effect_t full[GRID_MAX], alt[GRID_MAX];
    static wfs_rules_t tab, tab2;
    int seen[8] = {0}, claims = 0, points = 0;
    for (int it = 0; it < 400; it++) {
        char lines[8][96], text[8 * 96], text2[8 * 96];
        int n = 2 + (int)(rnd() % 6);
        text[0] = '\0';
        for (int i = 0; i < n; i++) {
            strcpy(lines[i], POOL[rnd() % (uint32_t)POOL_N]);
            strcat(text, lines[i]);
            strcat(text, "\n");
        }
        CHECK_EQ_INT(rules_parse(text, strlen(text), &tab, NULL), 0);
        wfs_lint_t lr;
        CHECK(rules_lint(&tab, NULL, 0, &lr) >= 0);
        points = grid(&tab, full);
        for (uint32_t k = 0; k < lr.n; k++) {
            const wfs_lint_finding_t *f = &lr.f[k];
            int mode = (f->kind == LINT_SHADOWED) ? 0 : (f->kind == LINT_DEAD ? 2 : 1);
            variant(lines, n, (int)f->line, f->kind == LINT_EXEMPTION_VOID, text2);
            CHECK_EQ_INT(rules_parse(text2, strlen(text2), &tab2, NULL), 0);
            grid(&tab2, alt);
            int ok = same_answers(full, alt, points, mode);
            if (!ok) {
                printf("false claim, kind %d on line %u (other %u) in:\n%s", f->kind,
                       (unsigned)f->line, (unsigned)f->other, text);
            }
            CHECK(ok);
            seen[f->kind]++;
            claims++;
        }
    }
    /* The run must have tested every kind, or it proves nothing about that kind. */
    CHECK(seen[LINT_SHADOWED] > 20);
    CHECK(seen[LINT_EXEMPTION_VOID] > 20);
    CHECK(seen[LINT_DEAD] > 20);
    CHECK(seen[LINT_REDUNDANT] > 20);
    printf("matcher check: %d claims over 400 tables x %d grid points each "
           "(shadowed %d, void %d, dead %d, redundant %d)\n", claims, points,
           seen[LINT_SHADOWED], seen[LINT_EXEMPTION_VOID], seen[LINT_DEAD], seen[LINT_REDUNDANT]);
}

int main(void) {
    test_claims_hold_in_the_matcher();
    return UT_DONE();
}
