/* qnx/eyes/thumbpub.h -- the thumbnail of each object, written after its frame is published
 * (feature C8; pure: the shared blocks are mapped by main.c and handed in through the context).
 *
 * wfs-eyes is told no track ids (thumb_shm.h, KNOWN LIMIT): it names a detection by where it is,
 * against a consistent copy of the scene block it maps read-only. A detection that matches no
 * single published object gets no picture, and so do two detections of one frame that match the
 * same object: either might be a new object standing next to a published one, and a wrong
 * picture on an object is worse than an old one. */
#ifndef WFS_EYES_THUMBPUB_H
#define WFS_EYES_THUMBPUB_H

#include "eyes_priv.h"
#include "frame.h"

/* ids[i] = the id of the one published object at dets[i] (thumb_find_object_id), or 0 when none,
 * two or more are there, or another detection of the same frame names the same object. ids has
 * room for n <= WFS_MAX_OBJECTS entries. */
void eyes_thumb_ids(const wfs_scene_t *scene, const wfs_detection_t *dets, int n, uint32_t *ids);

/* Cuts, encodes (thumb_encode) and stores (thumb_shm_put_detection) the picture of each detection
 * that names one object. info[i] belongs to dets[i] (frame.h); t_ns is the frame's time, the
 * scene's time base. Nothing is stored when the block pointers are NULL, the frame has no colour,
 * or the scene copy is not consistent or has another version (logged once). Returns the number of
 * thumbnails stored. */
int eyes_thumbs_store(eyes_ctx_t *c, const eyes_frame_t *f, const wfs_detection_t *dets,
                      const frame_detection_t *info, int n, uint64_t t_ns);

#endif /* WFS_EYES_THUMBPUB_H */
