/* qnx/whatif/past.c -- snapshot ring and time words for /past (see past.h). Pure logic. */
#include <errno.h>
#include <string.h>

#include "past.h"

/* ---- Calendar (proleptic Gregorian; days since 1970-01-01) --------------------------------- */

static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int64_t *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = yoe + era * 400 + (*m <= 2);
}

static int days_in_month(int64_t y, int m) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return dm[m - 1] + (m == 2 && leap);
}

/* floor division for a possibly negative numerator */
static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

int past_format_name(int64_t t_s, int32_t tz_off_s, char *out, size_t n) {
    if (out == NULL || n < WFS_PAST_NAME_LEN) {
        return -1;
    }
    int64_t local = t_s + tz_off_s;
    int64_t days = floor_div(local, 86400);
    int64_t sod = local - days * 86400;
    int64_t y;
    int m, d;
    civil_from_days(days, &y, &m, &d);
    if (y < 0 || y > 9999) {
        return -1;
    }
    int hh = (int)(sod / 3600), mm = (int)(sod % 3600 / 60), ss = (int)(sod % 60);
    out[0] = (char)('0' + y / 1000 % 10);
    out[1] = (char)('0' + y / 100 % 10);
    out[2] = (char)('0' + y / 10 % 10);
    out[3] = (char)('0' + y % 10);
    out[4] = (char)('0' + m / 10);
    out[5] = (char)('0' + m % 10);
    out[6] = (char)('0' + d / 10);
    out[7] = (char)('0' + d % 10);
    out[8] = '-';
    out[9] = (char)('0' + hh / 10);
    out[10] = (char)('0' + hh % 10);
    out[11] = (char)('0' + mm / 10);
    out[12] = (char)('0' + mm % 10);
    out[13] = (char)('0' + ss / 10);
    out[14] = (char)('0' + ss % 10);
    out[15] = '\0';
    return 15;
}

/* ---- Time words ---------------------------------------------------------------------------- */

#define TIME_WORD_MAX 24

/* Reads exactly n digits at s[*i] into *v. 0 on success. */
static int digits(const char *s, size_t *i, int n, int64_t *v) {
    int64_t r = 0;
    for (int k = 0; k < n; k++) {
        char c = s[*i + (size_t)k];
        if (c < '0' || c > '9') {
            return -1;
        }
        r = r * 10 + (c - '0');
    }
    *i += (size_t)n;
    *v = r;
    return 0;
}

static int hms_ok(int64_t h, int64_t m, int64_t s) {
    return h >= 0 && h <= 23 && m >= 0 && m <= 59 && s >= 0 && s <= 59;
}

/* -90s -5m -2h -1d */
static int parse_relative(const char *t, size_t len, int64_t now_s, int64_t *out) {
    int64_t v = 0;
    size_t i = 1;
    if (len < 3 || len > 9) {
        return -1;
    }
    for (; i + 1 < len; i++) {
        if (t[i] < '0' || t[i] > '9') {
            return -1;
        }
        v = v * 10 + (t[i] - '0');
    }
    int64_t unit = t[len - 1] == 's' ? 1 : t[len - 1] == 'm' ? 60 : t[len - 1] == 'h' ? 3600
                 : t[len - 1] == 'd' ? 86400 : 0;
    if (unit == 0) {
        return -1;
    }
    *out = now_s - v * unit;
    return 0;
}

/* H:MM, HH:MM, H:MM:SS, HH:MM:SS -> seconds into the day */
static int parse_clock(const char *t, size_t len, int64_t *sod) {
    size_t i = 0;
    int64_t h, m, s = 0;
    if (len >= 4 && t[1] == ':') {
        if (digits(t, &i, 1, &h) != 0) {
            return -1;
        }
    } else if (digits(t, &i, 2, &h) != 0) {
        return -1;
    }
    if (t[i] != ':') {
        return -1;
    }
    i++;
    if (digits(t, &i, 2, &m) != 0) {
        return -1;
    }
    if (t[i] == ':') {
        i++;
        if (digits(t, &i, 2, &s) != 0) {
            return -1;
        }
    }
    if (i != len || !hms_ok(h, m, s)) {
        return -1;
    }
    *sod = h * 3600 + m * 60 + s;
    return 0;
}

/* HHMM and HHMMSS -> seconds into the day */
static int parse_packed(const char *t, size_t len, int64_t *sod) {
    size_t i = 0;
    int64_t h, m, s = 0;
    if ((len != 4 && len != 6) || digits(t, &i, 2, &h) != 0 || digits(t, &i, 2, &m) != 0) {
        return -1;
    }
    if (len == 6 && digits(t, &i, 2, &s) != 0) {
        return -1;
    }
    if (!hms_ok(h, m, s)) {
        return -1;
    }
    *sod = h * 3600 + m * 60 + s;
    return 0;
}

/* YYYYMMDD-HHMMSS -> seconds since the epoch in the zone's local time */
static int parse_full(const char *t, size_t len, int64_t *local) {
    size_t i = 0;
    int64_t y, mo, d, h, mi, s;
    if (len != 15 || digits(t, &i, 4, &y) != 0 || digits(t, &i, 2, &mo) != 0 ||
        digits(t, &i, 2, &d) != 0 || t[i] != '-') {
        return -1;
    }
    i++;
    if (digits(t, &i, 2, &h) != 0 || digits(t, &i, 2, &mi) != 0 || digits(t, &i, 2, &s) != 0) {
        return -1;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > days_in_month(y, (int)mo) || !hms_ok(h, mi, s)) {
        return -1;
    }
    *local = days_from_civil(y, (int)mo, (int)d) * 86400 + h * 3600 + mi * 60 + s;
    return 0;
}

int past_parse_time(const char *text, int64_t now_s, int32_t tz_off_s, int64_t *t_s) {
    if (text == NULL || t_s == NULL) {
        return EINVAL;
    }
    size_t len = 0;
    while (len <= TIME_WORD_MAX && text[len] != '\0') {
        len++;
    }
    if (len == 0 || len > TIME_WORD_MAX) {
        return EINVAL;
    }
    int64_t t = 0, sod = 0, local = 0;
    if (strcmp(text, "now") == 0) {
        t = now_s;
    } else if (text[0] == '-') {
        if (parse_relative(text, len, now_s, &t) != 0) {
            return EINVAL;
        }
    } else if (parse_full(text, len, &local) == 0) {
        t = local - tz_off_s;
    } else if (parse_clock(text, len, &sod) == 0 || parse_packed(text, len, &sod) == 0) {
        int64_t midnight = floor_div(now_s + tz_off_s, 86400) * 86400 - tz_off_s;
        t = midnight + sod;
    } else {
        return EINVAL;
    }
    if (t > now_s) {
        return EINVAL;
    }
    *t_s = t;
    return 0;
}

/* ---- The ring ------------------------------------------------------------------------------ */

void past_init(wfs_past_t *p) {
    if (p != NULL) {
        p->head = 0;
        p->count = 0;
    }
}

uint32_t past_count(const wfs_past_t *p) {
    return p != NULL ? p->count : 0;
}

const wfs_past_snap_t *past_at(const wfs_past_t *p, uint32_t i) {
    if (p == NULL || i >= p->count) {
        return NULL;
    }
    return &p->snap[(p->head + WFS_PAST_MAX - p->count + i) % WFS_PAST_MAX];
}

const wfs_past_snap_t *past_find(const wfs_past_t *p, int64_t t_s) {
    const wfs_past_snap_t *best = NULL;
    for (uint32_t i = 0; p != NULL && i < p->count; i++) {
        const wfs_past_snap_t *s = past_at(p, i);
        if (s->t_s <= t_s) {
            best = s;           /* oldest first, so the last match is the newest */
        }
    }
    return best;
}

static const wfs_object_t *obj_by_id(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->objects[i].id == id) {
            return &sc->objects[i];
        }
    }
    return NULL;
}

static const wfs_place_t *place_by_id(const wfs_scene_t *sc, uint32_t id) {
    uint32_t n = sc->n_places < WFS_MAX_PLACES ? sc->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < n; i++) {
        if (sc->places[i].id == id) {
            return &sc->places[i];
        }
    }
    return NULL;
}

static int same_name(const char *a, const char *b) {
    return strncmp(a, b, WFS_NAME_LEN) == 0;
}

static int objects_same(const wfs_scene_t *a, const wfs_scene_t *b) {
    uint32_t n = a->n_objects < WFS_MAX_OBJECTS ? a->n_objects : WFS_MAX_OBJECTS;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_object_t *x = &a->objects[i];
        const wfs_object_t *y = obj_by_id(b, x->id);
        if (y == NULL || x->parent_id != y->parent_id || !same_name(x->name, y->name)) {
            return 0;
        }
        double d2 = 0.0;
        for (int k = 0; k < 3; k++) {
            double d = x->pose.p[k] - y->pose.p[k];
            d2 += d * d;
        }
        if (d2 > WFS_MOVE_THRESH_M * WFS_MOVE_THRESH_M) {
            return 0;
        }
    }
    return 1;
}

static int places_same(const wfs_scene_t *a, const wfs_scene_t *b) {
    uint32_t n = a->n_places < WFS_MAX_PLACES ? a->n_places : WFS_MAX_PLACES;
    for (uint32_t i = 0; i < n; i++) {
        const wfs_place_t *x = &a->places[i];
        const wfs_place_t *y = place_by_id(b, x->id);
        if (y == NULL || x->parent_id != y->parent_id || !same_name(x->name, y->name)) {
            return 0;
        }
    }
    return 1;
}

int past_same_arrangement(const wfs_scene_t *a, const wfs_scene_t *b) {
    if (a == NULL || b == NULL) {
        return 0;
    }
    /* Equal counts plus "every one of a is in b" is "the same set". Ids are unique in a scene. */
    return a->n_objects == b->n_objects && a->n_places == b->n_places && objects_same(a, b) &&
           places_same(a, b);
}

int past_record(wfs_past_t *p, const wfs_scene_t *sc, int64_t t_s) {
    if (p == NULL || sc == NULL) {
        return -1;
    }
    if (p->count > 0) {
        wfs_past_snap_t *newest = &p->snap[(p->head + WFS_PAST_MAX - 1) % WFS_PAST_MAX];
        if (past_same_arrangement(&newest->scene, sc)) {
            return PAST_NOT_STORED;
        }
        if (t_s <= newest->t_s) {              /* same second: the later arrangement wins */
            memcpy(&newest->scene, sc, sizeof newest->scene);
            newest->scene.seq = 0;
            return PAST_STORED;
        }
    }
    wfs_past_snap_t *slot = &p->snap[p->head];
    slot->t_s = t_s;
    memcpy(&slot->scene, sc, sizeof slot->scene);
    slot->scene.seq = 0;
    p->head = (p->head + 1) % WFS_PAST_MAX;
    if (p->count < WFS_PAST_MAX) {
        p->count++;
    }
    return PAST_STORED;
}
