/* qnx/eyes/jpeg.h -- baseline JPEG decoder for the plant's colour frames (pure C).
 *
 * The plant sends the colour image as a JPEG over TCP (decision D-86). Nothing here makes an OS
 * call, allocates, prints or keeps global state: the caller owns every byte it writes to. The
 * bytes come from a network link, so on ANY input the decoder stays inside the input and inside
 * the buffers it was given, always returns, and refuses what it does not support.
 *
 * Supported: baseline sequential DCT (SOF0), 8-bit samples, Huffman coding; 1 component (grey)
 * or 3 components read as YCbCr, with luma sampling 1x1, 2x1 or 2x2 and 1x1 chroma (4:4:4,
 * 4:2:2, 4:2:0); restart intervals (DRI, RST0..RST7); 8-bit DQT; APPn and COM segments are
 * skipped. Everything else is refused with its own code below.
 *
 * Output: RGB888, row-major, stride width * 3. Colour conversion is the JFIF BT.601 full-range
 * fixed-point conversion of libjpeg, the inverse DCT is its integer "islow" one, so grey and
 * 4:4:4 images come out bit for bit as libjpeg-turbo (Pillow) decodes them. Chroma upsampling
 * is REPLICATION (each chroma sample covers its 2x1 or 2x2 pixels); libjpeg-turbo interpolates
 * ("fancy upsampling"), so 4:2:2 and 4:2:0 differ from it at chroma edges. */
#ifndef WFS_JPEG_H
#define WFS_JPEG_H

#include <stddef.h>
#include <stdint.h>

/* ---- Result codes: 0 on success, a negative code for each way to refuse --------------------- */

#define JPEG_OK              0
#define JPEG_E_ARG          (-1)   /* NULL pointer where one is needed                        */
#define JPEG_E_NOT_JPEG     (-2)   /* does not start with the SOI marker                      */
#define JPEG_E_TRUNCATED    (-3)   /* the data ends before the decoder is done                */
#define JPEG_E_MARKER       (-4)   /* unexpected, unknown or malformed marker or segment      */
#define JPEG_E_EXTENDED     (-5)   /* SOF1 or SOF5: extended or differential sequential       */
#define JPEG_E_PROGRESSIVE  (-6)   /* SOF2 or SOF6: progressive                               */
#define JPEG_E_ARITH        (-7)   /* arithmetic coding (SOF9, 10, 13, 14, or a DAC segment)  */
#define JPEG_E_LOSSLESS     (-8)   /* lossless (SOF3, 7, 11, 15)                              */
#define JPEG_E_PRECISION    (-9)   /* sample precision other than 8 bits (for example 12)     */
#define JPEG_E_COMPONENTS   (-10)  /* a component count other than 1 or 3 (4 is CMYK)         */
#define JPEG_E_SAMPLING     (-11)  /* a sampling layout other than the three listed above     */
#define JPEG_E_DQT16        (-12)  /* a 16-bit quantisation table                             */
#define JPEG_E_NO_TABLE     (-13)  /* a table the scan needs was never defined                */
#define JPEG_E_HUFF         (-14)  /* a bad Huffman table (for example over-subscribed)       */
#define JPEG_E_SIZE         (-15)  /* zero size, or the image does not fit the caller's buffer */
#define JPEG_E_SCAN         (-16)  /* a scan that is not one interleaved baseline scan        */
#define JPEG_E_DATA         (-17)  /* corrupt entropy data (bad code, run past the block, junk) */

/* ---- Decoder state: the caller provides it, nothing else is ever allocated ------------------ */

#define JPEG_NTABLES 4   /* table ids 0..3 for quantisation and for each Huffman class */

typedef struct {
    int32_t  maxcode[17];   /* [l]: largest code of length l, -1 when there is none            */
    int32_t  valoff[17];    /* [l]: index of the first symbol of length l minus its first code */
    uint16_t nvals;
    uint8_t  val[256];
    uint8_t  defined;
} jpeg_huff_t;

typedef struct {
    uint8_t id, h, v, tq, td, ta;
} jpeg_comp_t;

typedef struct {
    uint32_t    w, h;
    int         ncomp;                  /* 1 or 3 */
    jpeg_comp_t comp[3];
} jpeg_frame_t;

typedef struct {
    uint16_t     qt[JPEG_NTABLES][64];  /* zigzag order, as in the file */
    uint8_t      qt_defined;            /* bit i: table i is defined    */
    jpeg_huff_t  dc[JPEG_NTABLES];
    jpeg_huff_t  ac[JPEG_NTABLES];
    jpeg_frame_t fr;
    uint32_t     restart_interval;      /* MCUs between restart markers, 0 = none */
    uint8_t      zigzag[64];            /* natural-order index of the k-th zigzag coefficient */
    int32_t      pred[3];               /* DC predictors */
    int32_t      coef[64];              /* one dequantised block */
    int32_t      ws[64];                /* inverse DCT workspace */
    uint8_t      samp[256 + 64 + 64];   /* one MCU of samples: luma 16x16, then Cb 8x8, Cr 8x8 */
} jpeg_scratch_t;

/* ---- Public API ------------------------------------------------------------------------------ */

/* Reads the image size from the frame header without decoding. Validates only the headers up to
 * and including the frame header (no tables, no scan), so a JPEG that decode would refuse later
 * can still report its size here. Returns JPEG_OK and sets *w and *h, or a negative code. */
int jpeg_peek_size(const uint8_t *d, size_t n, uint32_t *w, uint32_t *h);

/* Decodes the n bytes at d into rgb (RGB888, stride w * 3). s is the caller's scratch; it is
 * overwritten and holds nothing worth keeping afterwards. rgb_cap is the size of rgb in bytes:
 * an image with w * h * 3 > rgb_cap is refused with JPEG_E_SIZE before anything is written.
 * Returns JPEG_OK and sets *w and *h, or a negative code. *w and *h are set once the headers
 * were read and accepted, also when the size check or the scan then fails. On failure the
 * contents of rgb are unspecified (part of it may have been written), but nothing outside
 * rgb[0..rgb_cap) is. */
int jpeg_decode(const uint8_t *d, size_t n, jpeg_scratch_t *s, uint8_t *rgb, size_t rgb_cap,
                uint32_t *w, uint32_t *h);

/* ---- Internals shared by jpeg.c and jpeg_huff.c (not for other callers) ---------------------- */

#define JPEG_M_END 0x100   /* jpeg_bits_t.marker: the input ended without a marker */

typedef struct {
    const uint8_t *p, *end;
    uint32_t       acc;      /* the low nbits bits are valid, most recent bit last */
    int            nbits;
    int            marker;   /* 0, a marker code the entropy data ran into, or JPEG_M_END */
} jpeg_bits_t;

/* Fills a table from the 16 code-length counts and the symbols. JPEG_OK or JPEG_E_HUFF. */
int jpeg_huff_build(jpeg_huff_t *t, const uint8_t counts[16], const uint8_t *vals, unsigned total);

void jpeg_bits_init(jpeg_bits_t *b, const uint8_t *p, const uint8_t *end);

/* Positions on the marker that ends the current entropy segment, which the bit reader may not
 * have reached yet. Whole unused bytes before it are junk and refused (JPEG_E_DATA). Returns
 * JPEG_OK with *marker set (the marker byte; the 0xFF before it is the byte at b->p), or
 * JPEG_E_TRUNCATED / JPEG_E_DATA. */
int jpeg_bits_sync(jpeg_bits_t *b, int *marker);

/* Decodes one 8x8 block: the DC difference and the AC run-lengths, dequantised with qt (zigzag
 * order) and stored in natural order in coef. *pred is the DC predictor. zz maps a zigzag
 * index to its natural-order index. */
int jpeg_block_decode(jpeg_bits_t *b, const jpeg_huff_t *dc, const jpeg_huff_t *ac,
                      const uint16_t qt[64], const uint8_t zz[64], int32_t *pred,
                      int32_t coef[64]);

/* Integer inverse DCT of one dequantised block into an 8x8 sample block (level shift and clamp
 * included). out has stride bytes per row; ws is 64 words of workspace. */
void jpeg_idct8(const int32_t coef[64], int32_t ws[64], uint8_t *out, int stride);

#endif /* WFS_JPEG_H */
