/* qnx/eyes/thumbpub.c -- see thumbpub.h. */
#include <stdio.h>

#include "sockio.h"
#include "thumb.h"
#include "thumb_shm.h"
#include "thumbpub.h"

/* The shrunk picture and the encoded file: static, so no allocation per frame and no big stack. */
static uint8_t work[THUMB_WORK_BYTES(WFS_THUMB_MAX_PX)];
static uint8_t file[WFS_THUMB_MAX_BYTES];

void eyes_thumb_ids(const wfs_scene_t *scene, const wfs_detection_t *dets, int n, uint32_t *ids) {
    uint32_t raw[WFS_MAX_OBJECTS];
    if (n > WFS_MAX_OBJECTS) n = WFS_MAX_OBJECTS;
    for (int i = 0; i < n; i++) raw[i] = thumb_find_object_id(scene, &dets[i]);
    for (int i = 0; i < n; i++) {
        ids[i] = raw[i];
        for (int j = 0; j < n && ids[i] != 0; j++) {
            if (j != i && raw[j] == raw[i]) ids[i] = 0;     /* the same object twice: neither */
        }
    }
}

/* A consistent copy of wfs-scene's block into c->scene_copy; 0 on success. */
static int scene_copy_refresh(eyes_ctx_t *c) {
    int log_now = 0;
    int r = wfs_seqlock_read_checked(&c->scene_gate, c->scene, &c->scene_copy, eyes_now_ns(),
                                     &log_now);
    if (log_now) {
        fprintf(stderr, "wfs-eyes: the scene block has another version, no thumbnails\n");
    }
    return r;
}

int eyes_thumbs_store(eyes_ctx_t *c, const eyes_frame_t *f, const wfs_detection_t *dets,
                      const frame_detection_t *info, int n, uint64_t t_ns) {
    uint32_t ids[WFS_MAX_OBJECTS];
    int stored = 0;
    if (c->thumbs == NULL || c->scene == NULL || f->rgb == NULL || n <= 0) return 0;
    if (n > WFS_MAX_OBJECTS) n = WFS_MAX_OBJECTS;
    if (scene_copy_refresh(c) != 0) return 0;
    eyes_thumb_ids(&c->scene_copy, dets, n, ids);
    const int w = (int)f->rec.hdr.width, h = (int)f->rec.hdr.height;
    for (int i = 0; i < n; i++) {
        if (ids[i] == 0 || info[i].crop[2] <= 0 || info[i].crop[3] <= 0) continue;
        thumb_req_t rq = { f->rgb, w, h, 3 * w,
                           { info[i].crop[0], info[i].crop[1], info[i].crop[2], info[i].crop[3] },
                           0, WFS_THUMB_MAX_PX, WFS_THUMB_MAX_BYTES };
        size_t len = thumb_encode(&rq, work, sizeof work, file, sizeof file, NULL);
        if (len == 0) continue;                     /* it did not fit: the old picture stays */
        if (thumb_shm_put_detection(c->thumbs, &c->scene_copy, &dets[i], file, len, t_ns) >= 0) {
            stored++;
        }
    }
    return stored;
}
