/* qnx/eyes/crop.h -- PNG crop encoder for the LABEL request to the coprocessor (pure).
 *
 * Writes a crop of an RGB24 frame as a PNG: 8-bit RGB (colour type 2), no interlace, filter 0 on
 * every row, one IDAT whose zlib stream holds STORED deflate blocks (no compression, so no
 * tables and no state), Adler-32, and a bitwise CRC-32 per chunk. The bytes are larger than a
 * compressed PNG; a crop is small, and a decoder needs nothing special. */
#ifndef WFS_CROP_H
#define WFS_CROP_H

#include <stddef.h>
#include <stdint.h>

/* Exact byte count crop_encode_png writes for a cw x ch crop, so the caller can size a buffer.
 * 0 when cw or ch is not positive or the crop is too large for one PNG chunk. */
size_t crop_png_size(int cw, int ch);

/* Encodes the cw x ch crop whose top-left pixel is (x0, y0) in an RGB24 frame of w x h pixels,
 * stride bytes per row (>= 3 * w). The crop is NOT clamped: the caller pads the box and keeps it
 * inside the frame. Returns the number of bytes written to out, or 0 when the crop is not
 * inside the frame, cw or ch is 0, an argument is bad, or out_sz is smaller than
 * crop_png_size(cw, ch). Writes nothing beyond that size. */
size_t crop_encode_png(const uint8_t *rgb, int w, int h, int stride, int x0, int y0,
                       int cw, int ch, uint8_t *out, size_t out_sz);

#endif /* WFS_CROP_H */
