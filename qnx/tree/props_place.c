/* qnx/tree/props_place.c -- .picklist, .status, .min and their events (pure; see props_place.h). */
#include "props_place.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../eyes/sanitize.h"
#include "events.h"

#define TIME_PREFIX 13   /* "HH:MM:SS.mmm ": events_format's fixed-width time and one space */

/* ---- scene counts ------------------------------------------------------------------------- */

static uint32_t scene_objects(const wfs_scene_t *s) {
    return s->n_objects > WFS_MAX_OBJECTS ? WFS_MAX_OBJECTS : s->n_objects;  /* damaged block */
}

static int in_place(const wfs_object_t *o, uint32_t place_id) {
    return o->parent_id == place_id && o->state != ST_LOST;
}

/* cls is a NUL-terminated field of WFS_CLASS_LEN bytes; c[0..len) is a whole class. */
static int cls_is(const wfs_object_t *o, const char *c, size_t len) {
    if (len > WFS_CLASS_LEN || memcmp(o->cls, c, len) != 0) {
        return 0;
    }
    return len == WFS_CLASS_LEN || o->cls[len] == '\0';
}

uint32_t props_count_in_place(const wfs_scene_t *s, uint32_t place_id) {
    uint32_t n = 0;

    if (s == NULL) {
        return 0;
    }
    for (uint32_t i = 0; i < scene_objects(s); i++) {
        n += in_place(&s->objects[i], place_id);
    }
    return n;
}

static uint32_t count_class(const wfs_scene_t *s, uint32_t place_id, const char *c, size_t len) {
    uint32_t n = 0;

    for (uint32_t i = 0; i < scene_objects(s); i++) {
        n += in_place(&s->objects[i], place_id) && cls_is(&s->objects[i], c, len);
    }
    return n;
}

/* ---- events ------------------------------------------------------------------------------- */

/* ponytail: events.c has no `low` or `short` kind (OP-7), so borrow its time field and its
 * cleaning of the subject by formatting a `state` line and swapping the kind word. Delete this
 * when EV_LOW and EV_SHORT exist and call events_format directly. */
int props_format_event(char *buf, size_t n, uint32_t ms_of_day, props_event_e ev,
                       const char *subject) {
    const char *word = ev == PROPS_EV_LOW ? "low" : (ev == PROPS_EV_SHORT ? "short" : NULL);
    const char *placeholder = events_kind_word(EV_STATE);
    char tmp[256];
    size_t skip;
    int len;

    if (buf == NULL || n == 0) {
        return 0;
    }
    buf[0] = '\0';
    if (word == NULL) {
        return 0;
    }
    skip = TIME_PREFIX + strlen(placeholder);
    if ((size_t)events_format(tmp, sizeof tmp, ms_of_day, EV_STATE, subject, NULL) < skip) {
        return 0;
    }
    len = snprintf(buf, n, "%.*s%s%s", TIME_PREFIX, tmp, word, tmp + skip);
    if (len < 0) {
        buf[0] = '\0';
        return 0;
    }
    return (size_t)len >= n ? (int)(n - 1) : len;
}

/* ---- .picklist ---------------------------------------------------------------------------- */

void props_init_order(wfs_order_t *o) {
    if (o != NULL) {
        memset(o, 0, sizeof *o);
    }
}

/* A class is valid only if sanitize_label would have made it, so a list entry can equal what the
 * tracker writes into the scene block. */
static int class_ok(const char *c, size_t len) {
    char out[WFS_LABEL_MAX + 1];

    return len <= WFS_LABEL_MAX && sanitize_label(c, len, out, sizeof out) == len &&
           memcmp(out, c, len) == 0;
}

int props_write_picklist(wfs_order_t *o, const char *data, size_t len) {
    char text[WFS_PICKLIST_BYTES_MAX + 1];
    uint32_t tl = 0, lines = 0;
    size_t i = 0;

    if (o == NULL || (data == NULL && len > 0) || len > WFS_PICKLIST_BYTES_MAX) {
        return EINVAL;
    }
    while (i < len) {
        const char *ln = data + i;
        const char *nl = memchr(ln, '\n', len - i);
        size_t ll = nl != NULL ? (size_t)(nl - ln) : len - i;

        i += ll + (nl != NULL ? 1u : 0u);
        if (ll == 0) {
            continue;
        }
        if (lines >= WFS_PICKLIST_LINES_MAX || !class_ok(ln, ll)) {
            return EINVAL;
        }
        memcpy(text + tl, ln, ll);
        text[tl + ll] = '\n';
        tl += (uint32_t)ll + 1;
        lines++;
    }
    text[tl] = '\0';
    if (tl != o->len || memcmp(text, o->text, tl) != 0) {   /* a new list starts the order again */
        o->was_complete = 0;
        o->short_sent = 0;
    }
    memcpy(o->text, text, (size_t)tl + 1);
    o->len = tl;
    o->lines = lines;
    return 0;
}

int props_format_picklist(const wfs_order_t *o, char *buf, size_t n) {
    if (o == NULL || buf == NULL || o->len >= WFS_PICKLIST_BYTES_MAX + 1 || (size_t)o->len >= n) {
        return -1;
    }
    memcpy(buf, o->text, o->len);
    buf[o->len] = '\0';
    return (int)o->len;
}

/* ---- .status ------------------------------------------------------------------------------ */

/* The next class of the normalised list: text[*pos..) up to its newline. 0 at the end. */
static size_t next_class(const wfs_order_t *o, size_t *pos, const char **c) {
    const char *nl;
    size_t len;

    if (*pos >= o->len || o->len > WFS_PICKLIST_BYTES_MAX) {
        return 0;
    }
    nl = memchr(o->text + *pos, '\n', o->len - *pos);
    if (nl == NULL) {
        return 0;
    }
    *c = o->text + *pos;
    len = (size_t)(nl - *c);
    *pos += len + 1;
    return len;
}

static int picks_met(const wfs_order_t *o, const wfs_scene_t *s, uint32_t place_id) {
    size_t pos = 0, len;
    const char *c = NULL;

    if (o->lines == 0) {
        return 0;
    }
    while ((len = next_class(o, &pos, &c)) > 0) {
        size_t p2 = 0, l2;
        const char *c2 = NULL;
        uint32_t need = 0;

        while ((l2 = next_class(o, &p2, &c2)) > 0) {
            need += (l2 == len && memcmp(c, c2, len) == 0);
        }
        if (count_class(s, place_id, c, len) < need) {
            return 0;
        }
    }
    return 1;
}

props_event_e props_update_order(wfs_order_t *o, const wfs_scene_t *s, uint32_t place_id,
                                 wfs_order_status_e *status) {
    wfs_order_status_e st = ORDER_OPEN;
    props_event_e ev = PROPS_EV_NONE;

    if (o != NULL && s != NULL) {
        if (picks_met(o, s, place_id)) {
            o->was_complete = 1;
            o->short_sent = 0;
            st = ORDER_COMPLETE;
        } else if (o->was_complete) {
            st = ORDER_SHORT;
            if (!o->short_sent) {
                o->short_sent = 1;
                ev = PROPS_EV_SHORT;
            }
        }
    }
    if (status != NULL) {
        *status = st;
    }
    return ev;
}

int props_format_status(wfs_order_status_e status, char *buf, size_t n) {
    const char *w = status == ORDER_COMPLETE ? "complete\n" :
                    (status == ORDER_SHORT ? "short\n" : "open\n");
    size_t len = strlen(w);

    if (buf == NULL || len >= n) {
        return -1;
    }
    memcpy(buf, w, len + 1);
    return (int)len;
}

/* ---- .min --------------------------------------------------------------------------------- */

void props_init_stock(wfs_stock_t *k) {
    if (k != NULL) {
        memset(k, 0, sizeof *k);
    }
}

_Static_assert(WFS_STOCK_MIN_MAX <= 9999, "props_write_min reads at most four digits");

int props_write_min(wfs_stock_t *k, const char *data, size_t len) {
    uint32_t v = 0;

    if (k == NULL || data == NULL) {
        return EINVAL;
    }
    if (len > 0 && data[len - 1] == '\n') {
        len--;
    }
    if (len == 0 || len > 4) {
        return EINVAL;
    }
    for (size_t i = 0; i < len; i++) {
        if (data[i] < '0' || data[i] > '9') {
            return EINVAL;
        }
        v = v * 10 + (uint32_t)(data[i] - '0');
    }
    if (v > WFS_STOCK_MIN_MAX) {
        return EINVAL;
    }
    k->min = v;
    return 0;
}

int props_format_min(const wfs_stock_t *k, char *buf, size_t n) {
    int len;

    if (k == NULL || buf == NULL || n == 0) {
        return -1;
    }
    len = snprintf(buf, n, "%u\n", (unsigned)k->min);
    return (len < 0 || (size_t)len >= n) ? -1 : len;
}

props_event_e props_update_stock(wfs_stock_t *k, const wfs_scene_t *s, uint32_t place_id) {
    if (k == NULL || s == NULL) {
        return PROPS_EV_NONE;
    }
    if (k->min == 0 || props_count_in_place(s, place_id) >= k->min) {
        k->low = 0;                                 /* re-armed */
        return PROPS_EV_NONE;
    }
    if (k->low) {
        return PROPS_EV_NONE;
    }
    k->low = 1;
    return PROPS_EV_LOW;
}
