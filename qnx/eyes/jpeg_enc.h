/* qnx/eyes/jpeg_enc.h -- baseline JPEG encoder (pure C).
 *
 * The twin of jpeg.h: it writes what that decoder reads. Baseline sequential DCT, 8-bit samples,
 * Huffman coding with the standard tables (ITU T.81 annex K), one interleaved scan, no restart
 * markers, JFIF header. Colour images are YCbCr 4:2:0 (luma 2x2, chroma 1x1, BT.601 full range,
 * the inverse of the decoder's conversion); grey images are one component.
 *
 * Nothing here makes an OS call, allocates, prints or keeps global state: the output goes into
 * the caller's buffer, the working set (a few kilobytes of tables and one MCU) is on the stack,
 * and a call that runs out of room stops and returns 0 instead of writing past the end. Floating
 * point is `float`, as the perception code may use it (CLAUDE.md 4.1).
 */
#ifndef WFS_JPEG_ENC_H
#define WFS_JPEG_ENC_H

#include <stddef.h>
#include <stdint.h>

#define JPEG_ENC_MAX_DIM 65535   /* a baseline frame header holds 16 bits per side */

/* Encodes the w x h RGB888 image at rgb (row stride `stride` bytes, at least 3 * w) into out.
 * quality is 1 to 100 and scales the standard quantisation tables the way libjpeg does (50 is the
 * table as printed, 100 is nearly lossless). gray != 0 converts to luma and writes one component;
 * otherwise 4:2:0 colour. An image whose sides are not a multiple of the 8 (grey) or 16 (colour)
 * pixel block is padded by repeating its last column and row, and the header keeps the true size.
 *
 * Returns the number of bytes written, or 0 when an argument is bad (NULL, a side of 0 or over
 * JPEG_ENC_MAX_DIM, stride below 3 * w, quality outside 1..100) or the image does not fit
 * out_sz. A 0 return leaves out holding a partial file that must be discarded. */
size_t jpeg_encode(const uint8_t *rgb, int w, int h, int stride, int quality, int gray,
                   uint8_t *out, size_t out_sz);

/* ---- Internals shared by jpeg_enc.c and jpeg_enc_tab.c (not for other callers) ---- */

/* One Huffman table as a DHT segment holds it: the count of codes of each length 1..16 and the
 * symbols in code order. */
typedef struct {
    uint8_t bits[16];
    uint8_t n;               /* symbols: the sum of bits */
    uint8_t vals[162];
} jpeg_enc_spec_t;

#define JPEG_ENC_DC_LUMA    0
#define JPEG_ENC_DC_CHROMA  1
#define JPEG_ENC_AC_LUMA    2
#define JPEG_ENC_AC_CHROMA  3

extern const jpeg_enc_spec_t jpeg_enc_spec[4];   /* the standard tables of T.81 annex K.3 */
extern const uint8_t jpeg_enc_qt_luma[64];       /* annex K.1, natural order                */
extern const uint8_t jpeg_enc_qt_chroma[64];     /* annex K.2, natural order                */
extern const uint8_t jpeg_enc_zigzag[64];        /* natural-order index of zigzag position k */

#endif /* WFS_JPEG_ENC_H */
