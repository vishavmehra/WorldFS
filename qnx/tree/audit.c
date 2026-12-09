/* qnx/tree/audit.c -- audit line text (pure; see audit.h). */
#include "audit.h"

#include <errno.h>
#include <stdio.h>

const char *audit_result_word(audit_result_e result) {
    switch (result) {
    case AUDIT_OK:      return "ok";
    case AUDIT_REFUSED: return "refused";
    case AUDIT_FAILED:  return "failed";
    default:            return NULL;
    }
}

/* One row per errno in filesystem-spec 8.1. */
static const struct { int err; const char *name; } errnames[] = {
    { ENOENT, "ENOENT" }, { EACCES, "EACCES" }, { EPERM, "EPERM" }, { EMLINK, "EMLINK" },
    { EEXIST, "EEXIST" }, { ENOTDIR, "ENOTDIR" }, { EINVAL, "EINVAL" }, { EFBIG, "EFBIG" },
    { ENOSPC, "ENOSPC" }, { ERANGE, "ERANGE" }, { EHOSTUNREACH, "EHOSTUNREACH" },
    { ENOTEMPTY, "ENOTEMPTY" }, { EBUSY, "EBUSY" }, { ESTALE, "ESTALE" }, { EIO, "EIO" },
    { ECANCELED, "ECANCELED" }, { EROFS, "EROFS" }, { EAGAIN, "EAGAIN" }, { EINTR, "EINTR" },
};

const char *audit_errno_name(int err) {
    for (size_t i = 0; i < sizeof errnames / sizeof errnames[0]; i++) {
        if (errnames[i].err == err) {
            return errnames[i].name;
        }
    }
    return NULL;
}

/* Copies src to dst; every control byte and every byte of 0x80 or above becomes '?', so a name
 * from a client never puts raw UTF-8 or an escape sequence into the log (SEC-07). */
static void clean(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src != NULL && src[i] != '\0' && i + 1 < n; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (c < 0x20 || c >= 0x7F) ? '?' : (char)c;
    }
    dst[i] = '\0';
}

int audit_format(char *buf, size_t n, const audit_rec_t *rec) {
    char user[96], op[48], src[256], dst[256], err[32], dur[32], when[40];
    const char *result;
    int off, len;

    if (buf == NULL || n == 0) {
        return 0;
    }
    buf[0] = '\0';
    result = rec != NULL ? audit_result_word(rec->result) : NULL;
    if (result == NULL) {
        return 0;
    }
    clean(user, sizeof user, rec->user);
    clean(op, sizeof op, rec->op);
    clean(src, sizeof src, rec->src);
    clean(dst, sizeof dst, rec->dst);
    clean(err, sizeof err, rec->errname);
    dur[0] = '\0';
    if (rec->dur_s >= 0.0) {
        snprintf(dur, sizeof dur, " %.1f s", rec->dur_s);
    }
    off = rec->when.utc_off_min;
    snprintf(when, sizeof when, "%04d-%02d-%02dT%02d:%02d:%02d%c%02d:%02d", rec->when.year,
             rec->when.mon, rec->when.day, rec->when.hour, rec->when.min, rec->when.sec,
             off < 0 ? '-' : '+', (off < 0 ? -off : off) / 60, (off < 0 ? -off : off) % 60);
    len = snprintf(buf, n, "%s %-6s %-7s %s %s%s%s%s%s%s", when, user, result, op, src,
                   dst[0] ? " -> " : "", dst, dur, err[0] ? " " : "", err);
    if (len < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)len >= n ? (int)(n - 1) : len;
}
