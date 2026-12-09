/* qnx/tree/events.c -- event line text (pure; see events.h). */
#include "events.h"

#include <stdio.h>

#include "audit.h"

static const char *const kind_word[EV_COUNT] = {
    "appear", "vanish", "moved", "nudged", "renamed", "state", "mode", "stop", "clear", "proc",
    "refused", "low", "short",
};

const char *events_kind_word(event_kind_e kind) {
    return (unsigned)kind < EV_COUNT ? kind_word[kind] : NULL;
}

/* Copies src to dst; every control byte and every byte of 0x80 or above becomes '?' (SEC-07), so
 * no raw UTF-8 or escape sequence reaches the event stream. dst always ends with a NUL. */
static void clean(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src != NULL && src[i] != '\0' && i + 1 < n; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (c < 0x20 || c >= 0x7F) ? '?' : (char)c;
    }
    dst[i] = '\0';
}

int events_format(char *buf, size_t n, uint32_t ms_of_day, event_kind_e kind,
                  const char *subject, const char *detail) {
    char subj[192], det[192];
    unsigned ms, s, m, h;
    int len;

    if (buf == NULL || n == 0) {
        return 0;
    }
    buf[0] = '\0';
    if ((unsigned)kind >= EV_COUNT) {
        return 0;
    }
    ms_of_day %= 86400000u;
    ms = ms_of_day % 1000u;
    s = ms_of_day / 1000u % 60u;
    m = ms_of_day / 60000u % 60u;
    h = ms_of_day / 3600000u;
    clean(subj, sizeof subj, subject);
    clean(det, sizeof det, detail);
    len = snprintf(buf, n, "%02u:%02u:%02u.%03u %s%s%s%s%s", h, m, s, ms, kind_word[kind],
                   subj[0] ? " " : "", subj, det[0] ? " " : "", det);
    if (len < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)len >= n ? (int)(n - 1) : len;
}

int events_format_refused(char *buf, size_t n, uint32_t ms_of_day, int err, const char *path) {
    char other[16];
    const char *name;

    if (buf == NULL || n == 0) {
        return 0;
    }
    buf[0] = '\0';
    if (err <= 0) {
        return 0;
    }
    name = audit_errno_name(err);
    if (name == NULL) {
        snprintf(other, sizeof other, "E%d", err);
        name = other;
    }
    return events_format(buf, n, ms_of_day, EV_REFUSED, path, name);
}

int events_detail_nudge(char *buf, size_t n, double dist_m) {
    int len;

    if (buf == NULL || n == 0) {
        return 0;
    }
    len = snprintf(buf, n, "%.2f m", dist_m < 0 ? -dist_m : dist_m);
    if (len < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)len >= n ? (int)(n - 1) : len;
}
