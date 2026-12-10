/* qnx/tree/tl_log.c -- the event ring behind .wfs/events and the audit line behind .wfs/log, for
 * the tree glue. It formats nothing itself; the text
 * of a line is events.c and audit.c (pure). This file adds what they leave to the caller: the
 * ring, the local time of day, the user's name, and the UTC offset.
 *
 * The time zone and the user table are main.c's (tl_log.h), so this file stays pure.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "tree_api.h"
#include "audit.h"
#include "events.h"
#include "tl_log.h"



/* Case-insensitive equality of two words (strcasecmp is in strings.h, not on the allowed list). */
static int same_word(const char *a, const char *b) {
    for (; *a != 0 && *b != 0; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    }
    return *a == *b;
}

/* ---- events -------------------------------------------------------------------------------- */

void tl_events_init(tl_events_t *e) {
    memset(e, 0, sizeof *e);
}

/* The glue names its events as it likes ("REFUSED", "RENAME", "mode", "stop", "clear"); events.h
 * has eleven kinds. An unknown word is dropped, never invented into the stream. */
static int kind_of(const char *type, event_kind_e *kind) {
    static const struct { const char *word; event_kind_e kind; } alias[] = {
        { "rename", EV_RENAMED },
    };
    for (int k = 0; k < EV_COUNT; k++) {
        if (same_word(type, events_kind_word((event_kind_e)k))) {
            *kind = (event_kind_e)k;
            return 1;
        }
    }
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; i++) {
        if (same_word(type, alias[i].word)) {
            *kind = alias[i].kind;
            return 1;
        }
    }
    return 0;
}

void tl_events_push(tl_events_t *e, uint64_t t_ns, const char *type, const char *path,
                    const char *detail) {
    event_kind_e kind;
    wfs_civil_t civ;
    uint32_t ms;
    if (type == NULL || !kind_of(type, &kind)) return;
    (void)tree_civil_of(t_ns, &civ, &ms);        /* on failure the epoch: the line still goes in */
    char *dst = e->line[e->head % WFS_EVENT_RING];
    int n = events_format(dst, TL_EVENT_LINE - 1, ms, kind, path, detail);
    if (n <= 0) return;
    dst[n] = '\n';
    dst[n + 1] = '\0';
    e->head++;
}

size_t tl_events_read(const tl_events_t *e, uint32_t *cursor, char *buf, size_t cap) {
    size_t used = 0;
    uint32_t from = *cursor;
    if (e->head - from > WFS_EVENT_RING) from = e->head - WFS_EVENT_RING;   /* overwritten */
    while (from != e->head) {
        const char *line = e->line[from % WFS_EVENT_RING];
        size_t len = strlen(line);
        if (used + len > cap) break;
        memcpy(buf + used, line, len);
        used += len;
        from++;
    }
    *cursor = from;
    return used;
}

/* ---- audit --------------------------------------------------------------------------------- */

/* FS-8.1: a refusal is a rule or permission saying no; a failure is the world or a process
 * going wrong. PLACEHOLDER split: the spec lists the errno values but not which is which. */
static audit_result_e result_of(int verdict) {
    switch (verdict) {
    case 0:         return AUDIT_OK;
    case EIO:
    case ESTALE:
    case EINTR:
    case EAGAIN:    return AUDIT_FAILED;
    default:        return AUDIT_REFUSED;
    }
}

const char *tl_result_word(int verdict) {
    return audit_result_word(result_of(verdict));
}

size_t tl_audit_format(char *buf, size_t cap, uint64_t t_ns, const tl_cred_t *c, const char *op,
                       const char *src, const char *dst, int verdict, const char *rule,
                       uint32_t dur_ms) {
    char user[32];
    uint32_t ms;
    audit_rec_t rec;
    (void)rule;      /* audit_rec_t (content.md 7.2) has no field for the rule that decided */
    memset(&rec, 0, sizeof rec);
    (void)tree_civil_of(t_ns, &rec.when, &ms);
    if (c == NULL || tree_user_name(c->uid, user, sizeof user) != 0) {
        snprintf(user, sizeof user, "uid%u", c != NULL ? (unsigned)c->uid : 0u);
    }
    rec.user = user;
    rec.result = result_of(verdict);
    rec.op = op;
    rec.src = src;
    rec.dst = dst;
    rec.dur_s = (double)dur_ms / 1000.0;
    rec.errname = verdict != 0 ? audit_errno_name(verdict) : NULL;
    int n = audit_format(buf, cap, &rec);
    if (n <= 0 || (size_t)n + 2 > cap) return 0u;
    buf[n] = '\n';                       /* audit_format gives the line without its newline */
    buf[n + 1] = '\0';
    return (size_t)n + 1;
}
