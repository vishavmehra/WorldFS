/* qnx/eyes/rgbrec.c -- see rgbrec.h. Pure. */
#include <string.h>

#include "rgbrec.h"
#include "sanitize.h"

/* 1 when the model's word survives sanitize_label (it is then a class the name table accepts). */
static int label_nameable(const wfs_coproc_det_t *d) {
    char word[WFS_LABEL_MAX + 1];
    return sanitize_label(d->label, strnlen(d->label, sizeof d->label), word, sizeof word) > 0;
}

static void to_record(wfs_cluster_rec_t *r, const wfs_detection_t *d) {
    memset(r, 0, sizeof *r);
    r->shape = d->shape;
    memcpy(r->size, d->size, sizeof r->size);
    memcpy(r->pose.p, d->centre, sizeof r->pose.p);    /* p[2] is the desk: the bottom */
    r->pose.q[0] = 1.0;
    r->height_unknown = 1;
    memcpy(r->label, d->label, sizeof r->label);
    r->label[sizeof r->label - 1] = '\0';
    r->confidence = d->label[0] != '\0' ? d->confidence : 0.0f;
}

uint32_t eyes_rgb_records(const framerec_t *rec, const wfs_coproc_det_t *dets, int ndets,
                          double z0_m, const wfs_desk_rect_t *desk, wfs_cluster_rec_t *recs,
                          uint32_t cap) {
    wfs_coproc_det_t kept[WFS_COPROC_DET_MAX];
    wfs_detection_t out[WFS_COPROC_DET_MAX];
    int nk = 0;

    if (rec == NULL || desk == NULL || recs == NULL || cap == 0 || (ndets > 0 && dets == NULL)) {
        return 0;
    }
    for (int i = 0; i < ndets && nk < WFS_COPROC_DET_MAX; i++) {
        if (label_nameable(&dets[i])) kept[nk++] = dets[i];
    }
    int max_out = cap < (uint32_t)WFS_COPROC_DET_MAX ? (int)cap : WFS_COPROC_DET_MAX;
    int n = frame_rgb_detect(rec, z0_m, desk, kept, nk, out, max_out, NULL);
    if (n < 0) return 0;
    for (int i = 0; i < n; i++) to_record(&recs[i], &out[i]);
    return (uint32_t)n;
}
