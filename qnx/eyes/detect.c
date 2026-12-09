/* qnx/eyes/detect.c -- the DETECT exchange with the coprocessor.
 *
 * For a camera without depth (a real webcam) the whole frame goes to the model, which answers
 * with labelled boxes in pixels. The request line, the head and every DET line are built and
 * parsed by lane L4's coproc_proto (pure); this file sends, reads the lines inside ONE deadline
 * and counts them, which coproc_parse_det_line leaves to the glue (coproc_proto.h): the reply is
 * BAD, and every box dropped, if any line is BAD or fewer than k lines arrive in time.
 *
 * Turning the boxes into records is rgbrec.c (plane_box_footprint of lane L14c, pure); the call
 * is rgb_frame() in pipeline.c. L14c's own frame_rgb_detect() is not on main; if it lands, it
 * replaces rgbrec.c.
 */
#include <string.h>

#include "eyes.h"
#include "sockio.h"

/* The longest line of a reply, with its "\n" and room to see that it is too long. */
#define EYES_LINE_CAP  (WFS_COPROC_REPLY_MAX + 2u)

int eyes_coproc_detect(int fd, uint32_t id, const eyes_frame_t *f, wfs_coproc_det_t *dets,
                       int max_dets, int *n) {
    char line[EYES_LINE_CAP];
    *n = 0;
    if (f->jpeg == NULL || f->jpeg_len == 0) return EYES_DETECT_FAIL;
    int w = (int)f->rec.hdr.width, h = (int)f->rec.hdr.height;
    int hl = coproc_format_detect(line, sizeof line, id, w, h, (uint32_t)f->jpeg_len);
    if (hl < 0) return EYES_DETECT_FAIL;                /* a frame the protocol cannot carry */
    uint64_t deadline = eyes_now_ns() + (uint64_t)WFS_COPROC_TIMEOUT_MS * 1000000ULL;
    if (eyes_tcp_send_all(fd, line, (size_t)hl, deadline) != 0 ||
        eyes_tcp_send_all(fd, f->jpeg, f->jpeg_len, deadline) != 0) {
        return EYES_DETECT_FAIL;
    }
    int len = eyes_tcp_read_line(fd, line, sizeof line - 1u, deadline);
    if (len < 0) return EYES_DETECT_FAIL;
    wfs_coproc_dets_t head;
    int kind = coproc_parse_dets_head(line, (size_t)len, id, &head);
    if (kind == WFS_COPROC_KIND_NONE) return EYES_DETECT_NONE;
    if (kind != WFS_COPROC_KIND_OK || head.k > max_dets) return EYES_DETECT_FAIL;
    for (int i = 0; i < head.k; i++) {
        len = eyes_tcp_read_line(fd, line, sizeof line - 1u, deadline);
        if (len < 0 ||
            coproc_parse_det_line(line, (size_t)len, id, (uint32_t)i, w, h, &dets[i]) !=
                WFS_COPROC_KIND_OK) {
            memset(dets, 0, (size_t)head.k * sizeof dets[0]);       /* k <= max_dets */
            return EYES_DETECT_FAIL;                    /* one bad or missing line: drop all */
        }
    }
    *n = head.k;
    return EYES_DETECT_ANSWER;
}
