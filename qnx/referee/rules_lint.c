/* qnx/referee/rules_lint.c -- the rule checker (pure; see rules_lint.h).
 *
 * Every test below is a SUBSET test on the conditions the matcher evaluates, taken from
 * rules_match.c: a rule is reported only when its conditions are provably inside another rule's. */
#include "rules_lint.h"

#include <stdio.h>
#include <string.h>

static const char *skip_slash(const char *p) {
    while (*p == '/') {
        p++;
    }
    return p;
}

/* Is every thing that matches a also matched by b. Different attributes are never compared. */
static int cond_within(const wfs_rule_cond_t *a, const wfs_rule_cond_t *b) {
    if (b->key == RULE_KEY_ANY) {
        return 1;
    }
    if (a->key != b->key) {
        return 0;
    }
    switch (a->key) {
    case RULE_KEY_FRAGILE:
    case RULE_KEY_CONTAINER:
        return a->num == b->num;
    case RULE_KEY_CLASS:
    case RULE_KEY_NAME:       /* the identical name only: see the header */
        return strcmp(a->val, b->val) == 0;
    case RULE_KEY_ON:
        return strcmp(skip_slash(a->val), skip_slash(b->val)) == 0;
    default:
        return 0;
    }
}

static int has_unless(const wfs_rule_t *r) {
    return r->unless_kind != RULE_UNLESS_NONE;
}

/* The same exemption: the same kind, and the same number or the same name. */
static int same_unless(const wfs_rule_t *a, const wfs_rule_t *b) {
    if (a->unless_kind != b->unless_kind) {
        return 0;
    }
    if (a->unless_kind == RULE_UNLESS_NONE) {
        return 1;
    }
    if (a->unless_is_num != b->unless_is_num) {
        return 0;
    }
    return a->unless_is_num ? a->unless_num == b->unless_num
                            : strcmp(a->unless_val, b->unless_val) == 0;
}

/* Does zone path z cover path p, by whole components (as rules_match.c's zone_covers). */
static int path_covers(const char *z, const char *p) {
    size_t zl;
    z = skip_slash(z);
    p = skip_slash(p);
    zl = strlen(z);
    return zl > 0 && strncmp(p, z, zl) == 0 && (p[zl] == '\0' || p[zl] == '/');
}

/* A deny that fires for everything and everyone: nothing after it can decide or apply. */
static int is_total_deny(const wfs_rule_t *r) {
    return r->verb == RULE_DENY && r->subject.key == RULE_KEY_ANY &&
           r->dest.key == RULE_KEY_ANY && !has_unless(r);
}

/* Does deny e fire wherever deny l fires, for every caller l fires for. l fires for the callers
 * outside its exemption; e fires for those outside its own, so e needs no exemption or l's. */
static int deny_covers(const wfs_rule_t *e, const wfs_rule_t *l) {
    return cond_within(&l->subject, &e->subject) && cond_within(&l->dest, &e->dest) &&
           (!has_unless(e) || same_unless(e, l));
}

static void add(wfs_lint_t *o, const wfs_rule_t *r, const wfs_rule_t *other, int kind,
                const char *cls) {
    wfs_lint_finding_t *f;
    if (o->n >= WFS_LINT_MAX) {
        o->dropped++;
        return;
    }
    f = &o->f[o->n++];
    memset(f, 0, sizeof *f);
    f->line = r->line;
    f->other = (other != NULL) ? other->line : 0;
    f->kind = (uint8_t)kind;
    f->error = (kind == LINT_EXEMPTION_VOID) ? 1 : 0;
    if (cls != NULL) {
        snprintf(f->cls, sizeof f->cls, "%s", cls);
    }
}

/* ---- One check per verb; each returns after its first finding ---------------------------- */

static void check_deny(const wfs_rules_t *t, uint32_t i, wfs_lint_t *o) {
    const wfs_rule_t *r = &t->r[i];
    if (has_unless(r)) {                          /* an exemption another deny takes away */
        for (uint32_t j = 0; j < t->n; j++) {
            const wfs_rule_t *x = &t->r[j];
            if (j != i && x->verb == RULE_DENY && !has_unless(x) &&
                cond_within(&r->subject, &x->subject) && cond_within(&r->dest, &x->dest)) {
                add(o, r, x, LINT_EXEMPTION_VOID, NULL);
                return;
            }
        }
    }
    for (uint32_t j = 0; j < i; j++) {
        if (t->r[j].verb == RULE_DENY && deny_covers(&t->r[j], r)) {
            add(o, r, &t->r[j], LINT_SHADOWED, NULL);
            return;
        }
    }
}

static void check_zone(const wfs_rules_t *t, uint32_t i, wfs_lint_t *o) {
    const wfs_rule_t *r = &t->r[i];
    for (uint32_t j = 0; j < i; j++) {
        const wfs_rule_t *x = &t->r[j];
        /* An earlier zone fires wherever this one does: it covers the path, and is closed
         * whenever this one is (always, or only with a hand and so is this one). */
        if (is_total_deny(x) || (x->verb == RULE_ZONE && path_covers(x->zone, r->zone) &&
                                 (!x->when_hand || r->when_hand))) {
            add(o, r, x, LINT_SHADOWED, NULL);
            return;
        }
    }
}

/* A rule that applies to a move which a deny refuses anyway, whatever the destination. */
static const wfs_rule_t *refusing_deny(const wfs_rules_t *t, const wfs_rule_cond_t *subject) {
    for (uint32_t j = 0; j < t->n; j++) {
        const wfs_rule_t *x = &t->r[j];
        if (x->verb == RULE_DENY && !has_unless(x) && x->dest.key == RULE_KEY_ANY &&
            cond_within(subject, &x->subject)) {
            return x;
        }
    }
    return NULL;
}

static void check_limit(const wfs_rules_t *t, uint32_t i, wfs_lint_t *o) {
    const wfs_rule_t *r = &t->r[i];
    /* a total deny, or a zone that is always closed */
    for (uint32_t j = 0; j < t->n; j++) {
        const wfs_rule_t *x = &t->r[j];
        if (is_total_deny(x) ||
            (x->verb == RULE_ZONE && !x->when_hand && path_covers(x->zone, r->dest.val))) {
            add(o, r, x, LINT_DEAD, NULL);
            return;
        }
    }
    for (uint32_t j = 0; j < t->n; j++) {         /* the tightest limit on the same place wins */
        const wfs_rule_t *x = &t->r[j];
        if (j != i && x->verb == RULE_LIMIT && cond_within(&r->dest, &x->dest) &&
            (x->value < r->value || (x->value == r->value && j < i))) {
            add(o, r, x, LINT_REDUNDANT, NULL);
            return;
        }
    }
}

static void check_slow_keep(const wfs_rules_t *t, uint32_t i, wfs_lint_t *o) {
    const wfs_rule_t *r = &t->r[i];
    const wfs_rule_t *x = refusing_deny(t, &r->subject);
    if (x != NULL) {
        add(o, r, x, LINT_DEAD, NULL);
        return;
    }
    for (uint32_t j = 0; j < t->n; j++) {
        x = &t->r[j];
        if (j == i || x->verb != r->verb || !cond_within(&r->subject, &x->subject)) {
            continue;
        }
        /* x covers every object r covers. A slow rule is redundant when x is strictly slower, or
         * when it is the later of two identical ones (a narrower rule of the same speed still
         * decides the uncertain-label sentence, so it is not redundant). A keep rule is redundant
         * when x is wider, or the earlier of two identical ones is kept. */
        int same = cond_within(&x->subject, &r->subject);
        int redundant = (r->verb == RULE_SLOW)
                            ? (x->value < r->value || (x->value == r->value && same && j < i))
                            : (!same || j < i);
        if (redundant) {
            add(o, r, x, LINT_REDUNDANT, NULL);
            return;
        }
    }
}

static int class_known(const char *c, const char *const *classes, size_t n) {
    for (size_t k = 0; k < n; k++) {
        if (classes[k] != NULL && strcmp(classes[k], c) == 0) {
            return 1;
        }
    }
    return 0;
}

static void check_classes(const wfs_rule_t *r, const char *const *classes, size_t n,
                          wfs_lint_t *o) {
    const wfs_rule_cond_t *c[2] = {&r->subject, &r->dest};
    if (r->verb == RULE_LIMIT || r->verb == RULE_ZONE) {
        return;                                   /* no class condition in these */
    }
    for (int k = 0; k < 2; k++) {
        if (c[k]->key == RULE_KEY_CLASS && !class_known(c[k]->val, classes, n)) {
            add(o, r, NULL, LINT_UNKNOWN_CLASS, c[k]->val);
            return;
        }
    }
}

int rules_lint(const wfs_rules_t *t, const char *const *classes, size_t nclasses,
               wfs_lint_t *out) {
    if (t == NULL || out == NULL || t->failed) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    for (uint32_t i = 0; i < t->n; i++) {
        switch (t->r[i].verb) {
        case RULE_DENY:  check_deny(t, i, out); break;
        case RULE_ZONE:  check_zone(t, i, out); break;
        case RULE_LIMIT: check_limit(t, i, out); break;
        case RULE_SLOW:
        case RULE_KEEP:  check_slow_keep(t, i, out); break;
        default: break;
        }
        if (classes != NULL) {
            check_classes(&t->r[i], classes, nclasses, out);
        }
    }
    return (int)out->n;
}

int rules_lint_text(const wfs_lint_finding_t *f, char *buf, size_t len) {
    if (f == NULL || (buf == NULL && len > 0)) {
        return -1;
    }
    switch (f->kind) {
    case LINT_SHADOWED:
        return snprintf(buf, len, "line %u never decides anything: line %u comes first and "
                        "covers every move it covers", (unsigned)f->line, (unsigned)f->other);
    case LINT_EXEMPTION_VOID:
        return snprintf(buf, len, "the unless on line %u exempts nobody: line %u refuses the same "
                        "moves to everyone", (unsigned)f->line, (unsigned)f->other);
    case LINT_DEAD:
        return snprintf(buf, len, "line %u never applies: line %u already refuses every move it "
                        "would apply to", (unsigned)f->line, (unsigned)f->other);
    case LINT_REDUNDANT:
        return snprintf(buf, len, "line %u changes nothing: line %u already gives the same or a "
                        "stricter result", (unsigned)f->line, (unsigned)f->other);
    case LINT_UNKNOWN_CLASS:
        return snprintf(buf, len, "line %u names the class %s, which is not in the class table, "
                        "so it only fires on uncertain labels", (unsigned)f->line, f->cls);
    default:
        return -1;
    }
}

/* ---- The report ------------------------------------------------------------------------- */

#define REPORT_LINE_MAX 320     /* one finding line: the file name, the sentence, the framing */
#define REPORT_NAME_MAX 64      /* a longer file name keeps its end behind "..." */

/* out holds REPORT_NAME_MAX + 1 bytes. The end of a path is the part that names the file. */
static void short_name(const char *file, char *out) {
    size_t n = strlen(file);
    if (n <= REPORT_NAME_MAX) {
        memcpy(out, file, n + 1);
        return;
    }
    memcpy(out, "...", 3);
    memcpy(out + 3, file + n - (REPORT_NAME_MAX - 3), REPORT_NAME_MAX - 3 + 1);
}

/* Appends one finding line if the whole line, and room for the summary after it, fits. */
static int append_finding(char *buf, size_t len, size_t *used, const char *file,
                          const wfs_lint_finding_t *f, size_t reserve) {
    char line[REPORT_LINE_MAX], sentence[REPORT_LINE_MAX - 120];
    int n;
    rules_lint_text(f, sentence, sizeof sentence);
    n = snprintf(line, sizeof line, "%s:%u: %s: %s.\n", file, (unsigned)f->line,
                 f->error ? "error" : "warning", sentence);
    if (n < 0 || (size_t)n >= sizeof line || *used + (size_t)n + reserve >= len) {
        return 0;
    }
    memcpy(buf + *used, line, (size_t)n + 1);
    *used += (size_t)n;
    return 1;
}

int rules_lint_report(const char *file, const wfs_lint_t *l, char *buf, size_t len) {
    size_t used = 0;
    unsigned errors = 0;
    char tail[REPORT_LINE_MAX], name[REPORT_NAME_MAX + 1];
    if (file == NULL || l == NULL || buf == NULL || len == 0) {
        return -1;
    }
    short_name(file, name);
    for (uint32_t i = 0; i < l->n; i++) {
        errors += l->f[i].error ? 1u : 0u;
    }
    if (l->n == 0) {
        snprintf(tail, sizeof tail, "%s: no findings\n", name);
    } else {
        snprintf(tail, sizeof tail, "%s: %u finding%s, %u error%s\n", name, (unsigned)l->n,
                 l->n == 1 ? "" : "s", errors, errors == 1 ? "" : "s");
    }
    buf[0] = '\0';
    for (uint32_t i = 0; i < l->n; i++) {
        if (!append_finding(buf, len, &used, name, &l->f[i], strlen(tail))) {
            break;
        }
    }
    if (used + strlen(tail) >= len) {         /* a buffer too small even for the summary */
        snprintf(buf, len, "%s", tail);
        return (int)strlen(buf);
    }
    memcpy(buf + used, tail, strlen(tail) + 1);
    return (int)(used + strlen(tail));
}
