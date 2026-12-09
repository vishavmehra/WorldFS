/* qnx/tree/props_obj.c -- .history and .image.jpg (pure; see props_obj.h). */
#include "props_obj.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../eyes/jpeg.h"

#define UNIX_S_MAX 253402300799LL   /* 9999-12-31T23:59:59Z: the four-digit year of the format */

/* ---- time --------------------------------------------------------------------------------- */

/* Days since 1970-01-01 to a civil date (the proleptic Gregorian one), z >= 0. */
static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d) {
    int64_t zz = z + 719468;
    int64_t era = zz / 146097;
    unsigned doe = (unsigned)(zz - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;

    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)((int64_t)yoe + era * 400) + (*m <= 2);
}

/* ---- .history ----------------------------------------------------------------------------- */

/* Copies a path into out (WFS_HISTORY_PATH_MAX + 1 bytes), cleaning bytes and keeping the end. */
static void put_path(char *out, const char *path) {
    size_t len = strlen(path), from = 0, o = 0;

    if (len > WFS_HISTORY_PATH_MAX) {
        memcpy(out, "...", 3);
        o = 3;
        from = len - (WFS_HISTORY_PATH_MAX - 3);
    }
    for (size_t i = from; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        out[o++] = (c < 0x21 || c >= 0x7F) ? '?' : (char)c;
    }
    out[o] = '\0';
}

int props_format_history_line(char *buf, size_t n, int64_t unix_s, const char *src,
                              const char *dst, uint32_t uid) {
    char a[WFS_HISTORY_PATH_MAX + 1], b[WFS_HISTORY_PATH_MAX + 1];
    unsigned m, d, secs;
    int y, len;

    if (buf == NULL || n == 0) {
        return -1;
    }
    buf[0] = '\0';
    if (src == NULL || dst == NULL || src[0] == '\0' || dst[0] == '\0') {
        return -1;
    }
    unix_s = unix_s < 0 ? 0 : (unix_s > UNIX_S_MAX ? UNIX_S_MAX : unix_s);
    civil_from_days(unix_s / 86400, &y, &m, &d);
    secs = (unsigned)(unix_s % 86400);
    put_path(a, src);
    put_path(b, dst);
    len = snprintf(buf, n, "%04d-%02u-%02uT%02u:%02u:%02uZ %s -> %s uid=%u", y, m, d,
                   secs / 3600, secs / 60 % 60, secs % 60, a, b, (unsigned)uid);
    if (len < 0 || (size_t)len >= n) {
        buf[0] = '\0';
        return -1;
    }
    return len;
}

int props_push_history(logring_t *r, int64_t unix_s, const char *src, const char *dst,
                       uint32_t uid) {
    char line[WFS_HISTORY_LINE_MAX];

    if (props_format_history_line(line, sizeof line, unix_s, src, dst, uid) < 0) {
        return EINVAL;
    }
    return logring_push(r, line) == 0 ? EINVAL : 0;
}

int props_format_history(const logring_t *r, char *buf, size_t n) {
    size_t pos = 0;

    if (r == NULL || buf == NULL || n == 0) {
        return -1;
    }
    for (uint64_t seq = logring_oldest(r); seq < logring_next(r); seq++) {
        int len;

        if (n - pos < 2) {
            return -1;
        }
        len = logring_get(r, seq, buf + pos, n - pos - 1);   /* leaves room for the newline */
        if (len < 0) {
            return -1;
        }
        buf[pos + (size_t)len] = '\n';
        pos += (size_t)len + 1;
    }
    buf[pos] = '\0';
    return (int)pos;
}

/* ---- .image.jpg --------------------------------------------------------------------------- */

int props_check_image(const uint8_t *d, size_t n) {
    uint32_t w = 0, h = 0;

    if (d == NULL || n < 4 || n > WFS_THUMB_MAX_BYTES) {
        return EINVAL;
    }
    if (d[n - 2] != 0xFF || d[n - 1] != 0xD9) {
        return EINVAL;
    }
    if (jpeg_peek_size(d, n, &w, &h) != JPEG_OK) {
        return EINVAL;
    }
    return (w == 0 || h == 0 || w > WFS_THUMB_MAX_PX || h > WFS_THUMB_MAX_PX) ? EINVAL : 0;
}

size_t props_read_image(const uint8_t *d, size_t n, uint64_t off, uint8_t *buf, size_t cap) {
    size_t take;

    if (d == NULL || buf == NULL || off >= n) {
        return 0;
    }
    take = n - (size_t)off;
    if (take > cap) {
        take = cap;
    }
    memcpy(buf, d + (size_t)off, take);
    return take;
}
