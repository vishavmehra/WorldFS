/* qnx/eyes/framerec.h -- parser for one record of the plant's TCP frame link (pure).
 *
 * The plant (host/plant/camera.py, bridges.pack_frame) sends, for every camera frame, one
 * record: a 104-byte little-endian header ('<IHHHHIQII4f7d', see wfs_frame_hdr_t in ipc.h), then
 * color_len bytes of JPEG, then depth_len bytes of raw uint16 millimetres (little-endian,
 * row-major, width * height values). A real webcam sends the same header with encoding JPEG
 * only and depth_len 0: no depth section follows, and has_depth is 0. The stream has no other
 * framing, so a reader takes the header first (framerec_parse_header says how many bytes
 * follow), then the rest.
 *
 * The bytes come from another machine and are not trusted. Every field is assembled byte by
 * byte, never through a pointer cast, and checked before any offset or length is returned.
 * Nothing here allocates, calls the OS or keeps state.
 *
 * technical-doc 6.4 describes the frame link as a "16-byte header" and "16-bit PNG" depth. The
 * plant sends the header above and RAW uint16 depth; this follows the plant. */
#ifndef WFS_FRAMEREC_H
#define WFS_FRAMEREC_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "ipc.h"

#define FRAMEREC_HDR_BYTES  104u   /* sizeof(wfs_frame_hdr_t), the plant's FRAME_HDR_SIZE */
#define FRAMEREC_VERSION    1u     /* the plant's FRAME_VERSION */
/* The two encodings this reader understands. Every other value is refused. */
#define FRAMEREC_ENCODING       (WFS_FRAME_ENC_JPEG | WFS_FRAME_ENC_DEPTH_RAW16)  /* the plant */
#define FRAMEREC_ENCODING_JPEG  (WFS_FRAME_ENC_JPEG)                  /* a real camera, no depth */
/* A JPEG larger than the raw RGB image it holds is not credible, so it is refused. */
#define FRAMEREC_MAX_JPEG_BYTES  ((uint32_t)WFS_CAM_W * (uint32_t)WFS_CAM_H * 3u)
/* A timestamp is nanoseconds since the plant started, kept in a signed 64-bit value downstream. */
#define FRAMEREC_T_NS_MAX   ((uint64_t)INT64_MAX)

/* WFS_FRAMEREC_Q_NORM_TOL (config.h section 4) is how far from 1 the norm of cam_to_bench.q
 * may be (SEC-62). A quaternion written with six decimals is off by about 1e-6. Used as a
 * rotation, a quaternion of norm 1 + e scales every length by about (1 + e)^2, so 1e-3 is 0.2%:
 * 2 mm at a camera 0.9 m up. Anything further is a corrupt or hand-edited pose, not a rounding
 * error. */

/* The largest record this reader can accept: the header, a JPEG as big as the raw RGB image
 * (FRAMEREC_MAX_JPEG_BYTES) and a raw 16-bit depth image. 1536104 bytes at 640 x 480. A caller
 * that buffers a whole record needs no more than this (SEC-90). Derived from the camera size,
 * not a tunable. */
#define FRAMEREC_MAX_RECORD_BYTES \
    ((size_t)FRAMEREC_HDR_BYTES + (size_t)FRAMEREC_MAX_JPEG_BYTES + \
     (size_t)WFS_CAM_W * (size_t)WFS_CAM_H * 2u)

/* The focal bounds are WFS_FRAME_FOCAL_MIN_PX and WFS_FRAME_FOCAL_MAX_PX in config.h (SEC-92). */

#define FRAMEREC_OK           0
#define FRAMEREC_E_ARG       (-1)   /* NULL pointer                                           */
#define FRAMEREC_E_SHORT     (-2)   /* fewer bytes than the header, or than the record needs  */
#define FRAMEREC_E_MAGIC     (-3)
#define FRAMEREC_E_VERSION   (-4)
#define FRAMEREC_E_ENCODING  (-5)   /* anything but JPEG + raw 16-bit depth, or JPEG alone     */
#define FRAMEREC_E_DIMS      (-6)   /* not WFS_CAM_W x WFS_CAM_H                              */
#define FRAMEREC_E_TIME      (-7)   /* timestamp above FRAMEREC_T_NS_MAX                      */
#define FRAMEREC_E_COLOR_LEN (-8)   /* zero, or above FRAMEREC_MAX_JPEG_BYTES                 */
#define FRAMEREC_E_DEPTH_LEN (-9)   /* not width * height * 2 (with depth) or not 0 (without)  */
#define FRAMEREC_E_FLOAT     (-10)  /* intrinsics or pose not finite, a focal length outside
                                     * WFS_FRAME_FOCAL_MIN_PX..MAX_PX, or a camera quaternion
                                     * whose norm is not 1 within tolerance */
#define FRAMEREC_E_TRAILING  (-11)  /* more bytes than the record holds                       */

typedef struct {
    wfs_frame_hdr_t hdr;    /* every header field, decoded */
    size_t jpeg_off;        /* offset of the JPEG section in the record */
    size_t jpeg_len;
    int has_depth;          /* 1: a depth section of WFS_CAM_W * WFS_CAM_H * 2 bytes follows */
    size_t depth_off;       /* offset of the depth section (the end of the JPEG when none) */
    size_t depth_len;       /* WFS_CAM_W * WFS_CAM_H * 2, or 0 when has_depth is 0 */
    size_t total_len;       /* the whole record: header + JPEG + depth */
} framerec_t;

/* Validates the header in the first FRAMEREC_HDR_BYTES bytes of buf (len may be larger) and
 * fills out, including the offsets, the lengths and total_len. Does not look at the sections:
 * a reader that has only the header calls this to learn that total_len bytes make the record.
 * Returns FRAMEREC_OK or a negative code. On any negative code *out is all zero, the whole
 * struct: a refusal hands back no decoded field (SEC-87). */
int framerec_parse_header(const uint8_t *buf, size_t len, framerec_t *out);

/* The same, for a complete record: len must equal total_len exactly (FRAMEREC_E_SHORT when
 * the buffer is too short, FRAMEREC_E_TRAILING when it is too long). A refusal leaves *out
 * all zero, as above. */
int framerec_parse(const uint8_t *buf, size_t len, framerec_t *out);

#endif /* WFS_FRAMEREC_H */
