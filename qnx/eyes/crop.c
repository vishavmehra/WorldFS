/* qnx/eyes/crop.c -- PNG encoder with stored deflate blocks (pure, no allocation, no data). */
#include <string.h>

#include "crop.h"

#define STORED_MAX   65535u        /* most bytes a stored deflate block can hold */
#define SIG_LEN      8
#define IHDR_LEN     13
#define ZLIB_HDR_LEN 2
#define PNG_MAX_RAW  0x7FFFFFF0ull /* keeps every chunk length well inside 31 bits */

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* Bitwise CRC-32 (reflected, polynomial 0xEDB88320): no table, so no file-scope data. */
static uint32_t crc32_bitwise(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n-- > 0) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

/* Closes a chunk: start points at its length field, data_end just past its data. Fills in the
 * length, appends the CRC over type + data and returns the position after the chunk. */
static uint8_t *chunk_close(uint8_t *start, uint8_t *data_end) {
    put_be32(start, (uint32_t)(data_end - (start + 8)));
    put_be32(data_end, crc32_bitwise(start + 4, (size_t)(data_end - (start + 4))));
    return data_end + 4;
}

static uint64_t raw_size(int cw, int ch) {
    return (uint64_t)ch * (1u + 3u * (uint64_t)cw);        /* filter byte + RGB per row */
}

size_t crop_png_size(int cw, int ch) {
    if (cw <= 0 || ch <= 0 || (uint64_t)cw > 0xFFFFFFu || (uint64_t)ch > 0xFFFFFFu) {
        return 0;
    }
    const uint64_t raw = raw_size(cw, ch);
    if (raw > PNG_MAX_RAW) {
        return 0;
    }
    const uint64_t blocks = (raw + STORED_MAX - 1) / STORED_MAX;
    /* signature, IHDR chunk, IDAT chunk (zlib header, blocks, Adler-32), IEND chunk */
    return (size_t)(SIG_LEN + (12 + IHDR_LEN) + (12 + ZLIB_HDR_LEN + 5 * blocks + raw + 4) + 12);
}

/* The zlib stream: header, stored blocks over the filtered rows, Adler-32. Returns its end. */
static uint8_t *write_zlib(const uint8_t *src, int stride, int cw, int ch, uint8_t *p) {
    const uint64_t raw = raw_size(cw, ch);
    uint64_t done = 0, left = 0;
    uint32_t a = 1, b = 0;
    *p++ = 0x78;                      /* deflate, 32 KiB window */
    *p++ = 0x01;                      /* no preset dictionary, fastest; 0x7801 % 31 == 0 */
    for (int y = 0; y < ch; y++) {
        const uint8_t *row = src + (size_t)y * (size_t)stride;
        for (size_t i = 0; i <= 3u * (size_t)cw; i++) {
            if (left == 0) {                                   /* open the next stored block */
                const uint64_t n = (raw - done) > STORED_MAX ? STORED_MAX : (raw - done);
                *p++ = (n == raw - done) ? 1 : 0;              /* BFINAL, BTYPE 00 */
                *p++ = (uint8_t)n; *p++ = (uint8_t)(n >> 8);
                *p++ = (uint8_t)~n; *p++ = (uint8_t)(~n >> 8);
                left = n;
            }
            const uint8_t byte = i == 0 ? 0 : row[i - 1];     /* filter type 0, then pixels */
            *p++ = byte;
            a = (a + byte) % 65521u;
            b = (b + a) % 65521u;
            left--;
            done++;
        }
    }
    put_be32(p, (b << 16) | a);
    return p + 4;
}

size_t crop_encode_png(const uint8_t *rgb, int w, int h, int stride, int x0, int y0,
                       int cw, int ch, uint8_t *out, size_t out_sz) {
    if (rgb == NULL || out == NULL || w <= 0 || h <= 0 || (int64_t)stride < 3 * (int64_t)w ||
        cw <= 0 || ch <= 0 || x0 < 0 || y0 < 0 || cw > w - x0 || ch > h - y0) {
        return 0;
    }
    const size_t need = crop_png_size(cw, ch);
    if (need == 0 || out_sz < need) {
        return 0;
    }
    uint8_t *p = out;
    memcpy(p, "\x89PNG\r\n\x1a\n", SIG_LEN);
    p += SIG_LEN;
    uint8_t *c = p;                                            /* IHDR */
    memcpy(c + 4, "IHDR", 4);
    put_be32(c + 8, (uint32_t)cw);
    put_be32(c + 12, (uint32_t)ch);
    /* bit depth 8, colour type 2 (RGB), deflate, filter method 0, no interlace */
    c[16] = 8; c[17] = 2; c[18] = 0; c[19] = 0; c[20] = 0;
    p = chunk_close(c, c + 8 + IHDR_LEN);
    c = p;                                                     /* IDAT */
    memcpy(c + 4, "IDAT", 4);
    const uint8_t *src = rgb + (size_t)y0 * (size_t)stride + 3 * (size_t)x0;
    p = chunk_close(c, write_zlib(src, stride, cw, ch, c + 8));
    c = p;                                                     /* IEND */
    memcpy(c + 4, "IEND", 4);
    p = chunk_close(c, c + 8);
    return (size_t)(p - out);
}
