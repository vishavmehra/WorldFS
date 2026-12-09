/* qnx/eyes/intake.c -- camera frames over TCP.
 *
 * Wire (framerec.h): a 104-byte header, color_len bytes of JPEG, then depth_len bytes of raw
 * little-endian uint16 millimetres (none from a real webcam). framerec_parse_header() judges the
 * header, and its lengths, BEFORE anything is read into a buffer; jpeg.h decodes the colour.
 *
 * The peer is the plant's bridge, trusted less than the kernel: a violation closes the connection
 * (the stream has no other framing, so it can only be resynchronised by starting over).
 */
#include <string.h>

#include "eyes.h"
#include "intake_colour.h"
#include "jpeg.h"
#include "sockio.h"

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the depth section is little-endian and is read without conversion"
#endif

#define NPIX ((size_t)WFS_CAM_W * (size_t)WFS_CAM_H)

/* All static: no allocation per frame (about 1.5 MB). */
static uint8_t  hdr_buf[FRAMEREC_HDR_BYTES];
static uint8_t  jpeg_buf[FRAMEREC_MAX_JPEG_BYTES];
static uint16_t depth_buf[NPIX];
static uint8_t  rgb_buf[NPIX * 3u];
static jpeg_scratch_t jpeg_scratch;

int eyes_intake_connect(const char *host, uint16_t port) {
    return eyes_tcp_connect(host, port,
                            eyes_now_ns() + (uint64_t)WFS_EYES_CONNECT_TIMEOUT_MS * 1000000ULL);
}

int eyes_intake_read(int fd, eyes_frame_t *f) {
    /* One deadline for the whole record, from the moment this is called: a camera that has sent
     * nothing for this long is as good as gone. */
    uint64_t deadline = eyes_now_ns() + (uint64_t)WFS_EYES_FRAME_TIMEOUT_MS * 1000000ULL;
    memset(f, 0, sizeof *f);
    if (eyes_tcp_recv_all(fd, hdr_buf, sizeof hdr_buf, deadline) != 0) return -1;
    if (framerec_parse_header(hdr_buf, sizeof hdr_buf, &f->rec) != FRAMEREC_OK) return -1;
    /* The parser bounded jpeg_len by FRAMEREC_MAX_JPEG_BYTES and depth_len by the camera size. */
    if (eyes_tcp_recv_all(fd, jpeg_buf, f->rec.jpeg_len, deadline) != 0) return -1;
    if (f->rec.has_depth &&
        eyes_tcp_recv_all(fd, depth_buf, f->rec.depth_len, deadline) != 0) {
        return -1;
    }
    f->jpeg = jpeg_buf;
    f->jpeg_len = f->rec.jpeg_len;
    f->depth_mm = f->rec.has_depth ? depth_buf : NULL;
    /* SEC-89: a JPEG of another size than the header says is used for nothing, and the frame
     * with it is refused; one that does not decode gives no colour (intake_colour.h). */
    if (eyes_colour_decode(f->jpeg, f->jpeg_len, &jpeg_scratch, rgb_buf, sizeof rgb_buf,
                           f->rec.hdr.width, f->rec.hdr.height, f->rec.has_depth, &f->rgb) ==
        EYES_COLOUR_REFUSE) {
        return -1;
    }
    return 0;
}
