/* qnx/eyes/coproc_detect.c -- the DETECT verb of the coprocessor line protocol, QNX side: the
 * request formatter and the DETS / DET reply parsers. Pure logic; see coproc_proto.h. Shared line
 * helpers are in coproc_common.c. */
#include <stdio.h>
#include <string.h>

#include "coproc_common.h"
#include "coproc_proto.h"
#include "shm.h"

int coproc_parse_dets_head(const char *line, size_t len, uint32_t want_id,
                           wfs_coproc_dets_t *out) {
    wfs_coproc_dets_t tmp;
    tok_t t[COPROC_MAX_FIELDS];
    uint32_t v;
    size_t n = 0;
    int kf, err;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (coproc_line_body(line, len, &n) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    err = coproc_take_err(line, n, out->reason);
    if (err != 0) {
        out->kind = err > 0 ? WFS_COPROC_KIND_ERR : WFS_COPROC_KIND_BAD;
        return out->kind;
    }
    kf = coproc_split_fields(line, n, t, COPROC_MAX_FIELDS);
    if (kf < 2 || coproc_parse_id(&t[1], &tmp.id) != 0 || tmp.id != want_id) {
        return WFS_COPROC_KIND_BAD;
    }
    if (coproc_tok_is(&t[0], "NONE") && kf == 2) {
        tmp.kind = WFS_COPROC_KIND_NONE;
    } else if (coproc_tok_is(&t[0], "DETS") && kf == 3 && coproc_parse_id(&t[2], &v) == 0
               && v <= (uint32_t)WFS_COPROC_DET_MAX) {
        tmp.kind = WFS_COPROC_KIND_OK;
        tmp.k = (int)v;
    } else {
        return WFS_COPROC_KIND_BAD;
    }
    *out = tmp;
    return out->kind;
}

/* One coordinate: a canonical decimal in 0..limit. */
static int parse_coord(const tok_t *t, int limit, int *v) {
    uint32_t x;

    if (coproc_parse_id(t, &x) != 0 || x > (uint32_t)limit) {
        return -1;
    }
    *v = (int)x;
    return 0;
}

static int parse_det_fields(const tok_t *t, uint32_t want_id, uint32_t want_i, int w, int h,
                            wfs_coproc_det_t *tmp) {
    uint32_t id, i;

    if (coproc_parse_id(&t[1], &id) != 0 || id != want_id || coproc_parse_id(&t[2], &i) != 0
        || i != want_i || i >= (uint32_t)WFS_COPROC_DET_MAX || t[3].n > WFS_LABEL_MAX) {
        return -1;
    }
    tmp->id = id;
    tmp->index = (int)i;
    memcpy(tmp->label, t[3].p, t[3].n);
    tmp->label[t[3].n] = '\0';
    if (coproc_parse_number(&t[4], &tmp->conf) != 0 || !(tmp->conf >= 0.0 && tmp->conf <= 1.0)) {
        return -1;
    }
    if (tmp->conf == 0.0) {
        tmp->conf = 0.0;                    /* -0 becomes +0 */
    }
    if (parse_coord(&t[5], w, &tmp->x0) != 0 || parse_coord(&t[6], h, &tmp->y0) != 0
        || parse_coord(&t[7], w, &tmp->x1) != 0 || parse_coord(&t[8], h, &tmp->y1) != 0
        || tmp->x0 >= tmp->x1 || tmp->y0 >= tmp->y1) {
        return -1;
    }
    return 0;
}

int coproc_parse_det_line(const char *line, size_t len, uint32_t want_id, uint32_t want_i,
                          int w, int h, wfs_coproc_det_t *out) {
    wfs_coproc_det_t tmp;
    tok_t t[COPROC_MAX_FIELDS];
    size_t n = 0;

    if (out == NULL) {
        return WFS_COPROC_KIND_BAD;
    }
    memset(out, 0, sizeof *out);
    memset(&tmp, 0, sizeof tmp);
    if (w < 1 || w > WFS_COPROC_FRAME_MAX || h < 1 || h > WFS_COPROC_FRAME_MAX
        || coproc_line_body(line, len, &n) != 0
        || coproc_split_fields(line, n, t, COPROC_MAX_FIELDS) != 9
        || !coproc_tok_is(&t[0], "DET") || parse_det_fields(t, want_id, want_i, w, h, &tmp) != 0) {
        return WFS_COPROC_KIND_BAD;
    }
    tmp.kind = WFS_COPROC_KIND_OK;
    *out = tmp;
    return out->kind;
}

int coproc_format_detect(char *buf, size_t cap, uint32_t id, int w, int h, uint32_t n) {
    int len;

    if (buf == NULL || cap == 0) {
        return -1;
    }
    buf[0] = '\0';
    if (id > WFS_COPROC_ID_MAX || w < 1 || w > WFS_COPROC_FRAME_MAX || h < 1
        || h > WFS_COPROC_FRAME_MAX || n < 1 || n > WFS_COPROC_JPEG_MAX) {
        return -1;
    }
    len = snprintf(buf, cap, "DETECT %lu %d %d %lu\n", (unsigned long)id, w, h,
                   (unsigned long)n);
    if (len < 0 || (size_t)len >= cap) {
        buf[0] = '\0';
        return -1;
    }
    return len;
}
