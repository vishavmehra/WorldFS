/* qnx/eyes/thumb.h -- the thumbnail of one object, for its .image.jpg (feature C8; pure C).
 *
 * wfs-eyes cuts the object's box out of the colour frame, shrinks it to at most max_px on the
 * longer side and JPEG-encodes it (jpeg_enc.h) in at most max_bytes. The tree serves the bytes
 * without looking at pixels (qnx/tree/props_obj.h checks them against the same two limits). The
 * caller passes the limits, normally WFS_THUMB_MAX_PX and WFS_THUMB_MAX_BYTES from config.h, so
 * this file holds no number of the system and the limits can be shrunk in a test.
 *
 * No allocation, no OS call, no global state: the shrunk picture goes into the caller's work
 * buffer (THUMB_WORK_BYTES), the file into the caller's out buffer. */
#ifndef WFS_THUMB_H
#define WFS_THUMB_H

#include <stddef.h>
#include <stdint.h>

/* The quality ladder. CONFIG-REQUEST: move to config.h, section 8 "Tree and queue". The first
 * try is at WFS_THUMB_Q_START; each try that does not fit lowers the quality by WFS_THUMB_Q_STEP
 * down to WFS_THUMB_Q_MIN, and there are at most WFS_THUMB_TRIES tries. With 75, 15, 10 and 6
 * the qualities are 75, 60, 45, 30, 15, 10. A try that does not fit stops as soon as the buffer
 * is full, so the tries a big picture needs cost little. */
#define WFS_THUMB_Q_START   75   /* CONFIG-REQUEST: first JPEG quality of a thumbnail (1..100)  */
#define WFS_THUMB_Q_STEP    15   /* CONFIG-REQUEST: quality lost by each try that did not fit   */
#define WFS_THUMB_Q_MIN     10   /* CONFIG-REQUEST: lowest quality ever tried                   */
#define WFS_THUMB_TRIES     6    /* CONFIG-REQUEST: most encodes of one thumbnail               */

/* Bytes of work buffer for a thumbnail of at most max_px x max_px pixels. */
#define THUMB_WORK_BYTES(max_px) ((size_t)(max_px) * (size_t)(max_px) * 3u)

typedef struct {
    const uint8_t *rgb;     /* the frame, RGB888                                       */
    int            w, h;    /* its size in pixels                                      */
    int            stride;  /* bytes per row, at least 3 * w                           */
    int32_t        crop[4]; /* x, y, w, h of the box, as frame_detection_t.crop; the
                             * part outside the frame is cut off                       */
    int            gray;    /* non-zero: one grey component, else 4:2:0 colour         */
    int            max_px;  /* the shrunk picture is at most max_px x max_px           */
    size_t         max_bytes; /* the file is at most this long                         */
} thumb_req_t;

/* The size the shrunk picture will have: the box itself when both sides are at most max_px
 * (never enlarged), else scaled so that the longer side is max_px and the shape is kept, each
 * side at least 1. cw and ch are the box size after clipping to the frame. */
void thumb_fit_dims(int cw, int ch, int max_px, int *ow, int *oh);

/* Cuts, shrinks (each output pixel is the mean of the source pixels it covers) and encodes.
 * Returns the number of bytes written to out, at most min(out_sz, rq->max_bytes), and sets
 * *quality_used (may be NULL) to the quality that fitted. Returns 0, with nothing usable in
 * out, when an argument is bad, the box has no pixel inside the frame, work_sz is below
 * THUMB_WORK_BYTES(max_px), or nothing fitted at WFS_THUMB_Q_MIN (the caller then keeps the
 * thumbnail it had, or none). */
size_t thumb_encode(const thumb_req_t *rq, uint8_t *work, size_t work_sz, uint8_t *out,
                    size_t out_sz, int *quality_used);

/* The shrink step alone, exposed so a test can check its arithmetic: the cw x ch pixels at
 * (x0, y0) of an RGB888 image with row stride `stride` become ow x oh pixels in dst (packed,
 * 3 * ow bytes per row). Each output pixel is the rounded mean of the source rectangle it
 * covers; rectangles of neighbours share at most one row or column and every source pixel is
 * used. Needs 1 <= ow <= cw and 1 <= oh <= ch (it never enlarges) and a box inside the image;
 * thumb_encode guarantees both. */
void thumb_shrink_rgb(const uint8_t *rgb, int stride, int x0, int y0, int cw, int ch, uint8_t *dst,
                      int ow, int oh);

#endif /* WFS_THUMB_H */
