/* qnx/referee/rules_match.c -- site rules matcher (see rules.h). Pure: no I/O, no allocation. */
#include <ctype.h>
#include <math.h>
#include <string.h>

#include "config.h"
#include "rules.h"
#include "rules_form.h"

/* ---- Matching ---------------------------------------------------------------------------- */

static const char *strip_slash(const char *p) {
    while (*p == '/') {
        p++;
    }
    return p;
}

/* A condition answers no, yes, or "yes, because the label is uncertain" (SEC-01). */
enum { M_NO = 0, M_YES = 1, M_UNSURE = 2 };

/* The name the rule wrote, or the name with one trailing ".<digits>": the second gear is
 * "gear.2" and "name=gear" must cover it (SEC-02). A rule that writes the suffix, name=gear.2,
 * matches exactly that name. */
static int name_is(const char *name, const char *want) {
    if (name == NULL) {
        return 0;
    }
    if (strcmp(name, want) == 0) {
        return 1;
    }
    size_t n = strlen(name), i = n;
    while (i > 0 && isdigit((unsigned char)name[i - 1])) {
        i--;
    }
    if (i == n || i < 2 || name[i - 1] != '.') {
        return 0;
    }
    return strlen(want) == i - 1 && strncmp(name, want, i - 1) == 0;
}

static int is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/* SEC-78: the class text as the label a rule is written in. Lower-cases it and ignores white
 * space around it, so "Solvent", "SOLVENT" and "solvent " are the label "solvent". Writes the
 * label to out (WFS_LABEL_MAX + 1 bytes) and returns its length. Returns 0 when the text cannot be
 * made a label, in the form sanitize_label() writes (rules_label_ok): "sol vent", "solvent-", 33
 * characters, no end. The caller then fails closed. Reads at most WFS_LABEL_MAX + 1 bytes, so a
 * field with no NUL is not read on. */
static size_t class_as_label(const char *cls, char *out) {
    size_t len = 0, b = 0, e, n;

    while (len <= WFS_LABEL_MAX && cls[len] != '\0') {
        len++;
    }
    if (len > WFS_LABEL_MAX) {
        return 0;
    }
    e = len;
    while (b < e && is_space(cls[b])) {
        b++;
    }
    while (e > b && is_space(cls[e - 1])) {
        e--;
    }
    n = e - b;
    for (size_t i = 0; i < n; i++) {
        char ch = cls[b + i];
        out[i] = (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
    }
    out[n] = '\0';
    return (n > 0 && rules_label_ok(out)) ? n : 0;
}

static int cond_match(const wfs_rule_cond_t *c, const wfs_rules_thing_t *x) {
    switch (c->key) {
    case RULE_KEY_ANY:
        return M_YES;
    case RULE_KEY_CLASS: {
        char label[WFS_LABEL_MAX + 1];
        /* Fail closed (SEC-01): below WFS_LABEL_CONF_MIN, NaN (the comparison is false) or no
         * class at all, the thing might be of this class, so the rule applies. */
        if (!(x->confidence >= WFS_LABEL_CONF_MIN) || x->cls == NULL) {
            return M_UNSURE;
        }
        /* Empty is how a place says it has no class (a destination); a moved object's empty
         * class is made unsure by its caller (SEC-47, confidence 0). */
        if (x->cls[0] == '\0') {
            return M_NO;
        }
        /* SEC-78: compare the label, not the raw text; text that is no label is unsure too. */
        if (class_as_label(x->cls, label) == 0) {
            return M_UNSURE;
        }
        return strcmp(label, c->val) == 0 ? M_YES : M_NO;
    }
    case RULE_KEY_NAME:
        return name_is(x->name, c->val) ? M_YES : M_NO;
    case RULE_KEY_FRAGILE:
        return (x->fragile != 0) == (c->num != 0) ? M_YES : M_NO;
    case RULE_KEY_CONTAINER:
        return (x->container != 0) == (c->num != 0) ? M_YES : M_NO;
    case RULE_KEY_ON:
        return x->path != NULL && strcmp(strip_slash(x->path), strip_slash(c->val)) == 0
                   ? M_YES : M_NO;
    default:
        return M_NO;
    }
}

static int unless_holds(const wfs_rule_t *r, const wfs_rules_caller_t *w) {
    if (r->unless_kind == RULE_UNLESS_NONE || w == NULL) {
        return 0;
    }
    if (r->unless_kind == RULE_UNLESS_UID) {
        return w->uid == r->unless_num;
    }
    uint32_t n = (w->ngroups < WFS_IPC_MAX_GROUPS) ? w->ngroups : WFS_IPC_MAX_GROUPS;
    for (uint32_t i = 0; i <= n; i++) {
        uint32_t g = (i == 0) ? w->gid : w->groups[i - 1];
        if (r->unless_is_num) {
            if (g == r->unless_num) {
                return 1;
            }
        } else if (w->gid_is_named != NULL && w->gid_is_named(w->ctx, g, r->unless_val)) {
            return 1;
        }
    }
    return 0;
}

/* Does the closed zone z cover p: p is z, or lies below it. Whole path components, so the zone
 * "orders" covers "orders/1042" and not "orders2" (SEC-04). */
static int zone_covers(const char *z, const char *p) {
    if (p == NULL) {
        return 0;
    }
    z = strip_slash(z);
    p = strip_slash(p);
    size_t zl = strlen(z);
    return zl > 0 && strncmp(p, z, zl) == 0 && (p[zl] == '\0' || p[zl] == '/');
}

/* A thing the caller did not supply is "no path, no class": every class= test on it is unsure and
 * every closed zone covers it, so a missing pointer fails closed instead of being dereferenced. */
static const wfs_rules_thing_t k_unknown = {NULL, NULL, NULL, 0.0, 0, 0};

/* A limit or slow rule whose number cannot be applied (NaN, infinite, or out of range: only a
 * damaged table holds one, rules_parse refuses them) refuses what it covers, by its own line, so
 * the sentence quotes it. Skipping it, as `r->value < x` does for NaN, would let the move go. */
static void refuse_corrupt(wfs_rules_effect_t *eff, const wfs_rule_t *r) {
    if (eff->deny_line == 0) {
        eff->deny_line = r->line;
        eff->deny_uncertain = 0;
    }
}

void rules_match(const wfs_rules_t *t, const wfs_rules_caller_t *who,
                 const wfs_rules_thing_t *obj, const wfs_rules_thing_t *dst, int hand_present,
                 wfs_rules_effect_t *eff) {
    const int obj_missing = (obj == NULL), dst_missing = (dst == NULL);
    memset(eff, 0, sizeof *eff);
    eff->speed_frac = 1.0;
    if (obj_missing) {
        obj = &k_unknown;
    }
    if (dst_missing) {
        dst = &k_unknown;
    }
    if (t != NULL && t->failed) {
        eff->unloaded = 1;                   /* the caller must refuse; n is 0 anyway */
        return;
    }
    for (uint32_t i = 0; t != NULL && i < t->n; i++) {
        const wfs_rule_t *r = &t->r[i];
        int a, b;
        switch (r->verb) {
        case RULE_DENY:
            a = cond_match(&r->subject, obj);
            b = (r->dest.key == RULE_KEY_ANY) ? M_YES : cond_match(&r->dest, dst);
            if (eff->deny_line == 0 && a != M_NO && b != M_NO && !unless_holds(r, who)) {
                eff->deny_line = r->line;
                eff->deny_uncertain = (a == M_UNSURE ? 1 : 0) | (b == M_UNSURE ? 2 : 0);
            }
            break;
        case RULE_ZONE:   /* closed zone: nothing goes in, nothing comes out */
            if (eff->deny_line == 0 && (!r->when_hand || hand_present)) {
                int in = zone_covers(r->zone, dst->path) || zone_covers(r->zone, obj->path);
                if (in || obj_missing || dst_missing) {
                    eff->deny_line = r->line;
                    eff->deny_uncertain = in ? 0 : (obj_missing ? 1 : 0) | (dst_missing ? 2 : 0);
                }
            }
            break;
        case RULE_LIMIT:
            if (cond_match(&r->dest, dst) == M_NO) {
                break;
            }
            if (!(isfinite(r->value) && r->value > 0.0)) {
                refuse_corrupt(eff, r);      /* not a load: `a < b` is false for NaN */
            } else if (eff->limit_line == 0 || r->value < eff->limit_kg) {
                eff->limit_line = r->line;
                eff->limit_kg = r->value;
            }
            break;
        case RULE_SLOW:
            a = cond_match(&r->subject, obj);
            if (a != M_NO && !(isfinite(r->value) && r->value > 0.0 && r->value <= 1.0)) {
                refuse_corrupt(eff, r);      /* not a speed fraction */
            } else if (a != M_NO && r->value < eff->speed_frac) {
                eff->slow_line = r->line;
                eff->speed_frac = r->value;
                eff->slow_uncertain = (a == M_UNSURE);
            }
            break;
        case RULE_KEEP:
            if (cond_match(&r->subject, obj) != M_NO) {
                eff->upright = 1;
                if (eff->upright_line == 0) {
                    eff->upright_line = r->line;
                }
            }
            break;
        default:
            break;
        }
    }
}
