/* qnx/armdrv/hw_proto.h -- wire frames of the serial servo bus (pure).
 *
 * P1-13 hardware back end, layer (a). No QNX header, no OS call, no allocation: it builds and is
 * tested on the host. NEW FILE, next to the PROTECTED qnx/armdrv/ files; it edits none of them.
 *
 * PROPOSED DECISION (the docs name only "a low-cost arm on a serial servo bus", architecture 8.4,
 * and the SO-ARM100 class, datasets 3): the frame format below is the common half-duplex smart
 * servo format, the same family the SO-ARM100's servos speak:
 *
 *   host -> servo   FF FF id len instr  param... cksum        len = nparams + 2
 *   servo -> host   FF FF id len error  param... cksum        len = nparams + 2
 *   cksum = ~(id + len + instr_or_error + sum(params)) & 0xFF
 *
 * Every register address, the byte order and the unit scale are fields of hw_profile_t
 * (hw_cal.h), not constants here, so a servo of the same family with another register map needs
 * a calibration-file change, not a rebuild. VERIFY ON HARDWARE against the servo's datasheet:
 * the format of the frames, the instruction codes and every default register address.
 *
 * Nothing here has run on a real servo. The only counterpart it has been tested against is the
 * emulated device in host/hwemu/ and the emulated servos in tests/unit/: "emulated device, host".
 */
#ifndef WFS_ARMDRV_HW_PROTO_H
#define WFS_ARMDRV_HW_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define HW_HEADER_BYTE       0xFFu
#define HW_ID_BROADCAST      0xFEu
/* A servo id is at most 0xFD: 0xFE broadcasts and 0xFF is the header byte. */
#define HW_ID_MAX            0xFDu
#define HW_PARAM_MAX         60
#define HW_FRAME_MAX         (HW_PARAM_MAX + 6)       /* two header bytes, id, len, instr, cksum */

#define HW_INSTR_PING        0x01u
#define HW_INSTR_READ        0x02u
#define HW_INSTR_WRITE       0x03u
#define HW_INSTR_SYNC_WRITE  0x83u

/* ---- encoders: each returns the frame length, or 0 when the arguments cannot make a frame.
 * A frame that does not fit cap, a parameter list over HW_PARAM_MAX, or an id of 0xFF gives 0. */

uint8_t hw_checksum(const uint8_t *p, size_t n);   /* ~(sum of p[0..n-1]) */

size_t hw_enc_frame(uint8_t id, uint8_t instr, const uint8_t *params, size_t nparams,
                    uint8_t *out, size_t cap);
size_t hw_enc_ping(uint8_t id, uint8_t *out, size_t cap);
size_t hw_enc_read(uint8_t id, uint8_t addr, uint8_t nbytes, uint8_t *out, size_t cap);
size_t hw_enc_write(uint8_t id, uint8_t addr, const uint8_t *data, size_t n,
                    uint8_t *out, size_t cap);
/* One broadcast frame that writes `each` bytes at `addr` into n servos. ids[i] is a servo id
 * (at most HW_ID_MAX) and data[i * each .. i * each + each - 1] its bytes. The servos do not
 * answer a broadcast. */
size_t hw_enc_sync_write(uint8_t addr, uint8_t each, const uint8_t *ids, const uint8_t *data,
                         size_t n, uint8_t *out, size_t cap);

/* ---- two-byte register values --------------------------------------------------------- */

static inline void hw_put_u16(uint8_t *p, uint16_t v, int big_endian) {
    p[big_endian ? 0 : 1] = (uint8_t)(v >> 8);
    p[big_endian ? 1 : 0] = (uint8_t)(v & 0xFFu);
}

static inline uint16_t hw_get_u16(const uint8_t *p, int big_endian) {
    return big_endian ? (uint16_t)(((unsigned)p[0] << 8) | p[1])
                      : (uint16_t)(((unsigned)p[1] << 8) | p[0]);
}

/* Sign-and-magnitude value as some servos report speed and load: bit `sign_bit` is the sign and
 * the bits below it the magnitude. sign_bit 0 means the value is plain unsigned. */
int32_t hw_signmag(uint16_t v, unsigned sign_bit);

/* ---- decoder: one byte at a time, so a frame may arrive in any number of pieces -------- */

typedef enum {
    HW_P_H0 = 0,    /* waiting for the first header byte  */
    HW_P_H1,        /* got one, waiting for the second    */
    HW_P_ID,
    HW_P_LEN,
    HW_P_ERR,
    HW_P_PARAM,
    HW_P_CK
} hw_pstate_e;

typedef enum {
    HW_PARSE_NONE = 0,       /* need more bytes                                     */
    HW_PARSE_FRAME,          /* a whole frame with a good checksum: id, err, params */
    HW_PARSE_BAD_CKSUM,      /* a whole frame, wrong checksum: nothing of it is used */
    HW_PARSE_BAD_LEN         /* a length byte no frame can have: the frame is dropped */
} hw_parse_e;

typedef struct {
    hw_pstate_e st;
    uint8_t  id, len, err, np, sum;
    uint8_t  params[HW_PARAM_MAX];
    uint32_t n_frames, n_bad_cksum, n_bad_len, n_skipped;   /* since init, for the status log */
} hw_parser_t;

void hw_parser_init(hw_parser_t *p);

/* Feed one received byte. On HW_PARSE_FRAME, p->id, p->err, p->np and p->params hold the frame
 * until the next call. Bytes outside a frame are skipped; after a bad frame the decoder looks for
 * the next header, so one damaged frame costs one frame, not the stream. */
hw_parse_e hw_parser_feed(hw_parser_t *p, uint8_t byte);

#endif /* WFS_ARMDRV_HW_PROTO_H */
