/* qnx/eyes/jpeg.c -- baseline JPEG decoder: headers, the MCU loop and colour conversion (pure).
 * See jpeg.h for what is supported. The entropy decode and the inverse DCT are in jpeg_huff.c.
 *
 * Every read from the input is checked against n first. Every write to rgb goes through the
 * loop bounds x < w and y < h, and w * h * 3 <= rgb_cap is checked before the scan starts. */
#include <string.h>

#include "jpeg.h"

#define MK_SOF0 0xC0
#define MK_DHT  0xC4
#define MK_DAC  0xCC
#define MK_SOI  0xD8
#define MK_EOI  0xD9
#define MK_SOS  0xDA
#define MK_DQT  0xDB
#define MK_DRI  0xDD
#define MK_APP0 0xE0
#define MK_APP15 0xEF
#define MK_COM  0xFE
#define MK_RST0 0xD0

/* libjpeg's fixed-point YCbCr to RGB, 16 fractional bits: FIX(x) = (int)(x * 65536 + 0.5). */
#define SCALEBITS 16
#define ONE_HALF  (1 << (SCALEBITS - 1))
#define FIX_1_40200 91881
#define FIX_1_77200 116130
#define FIX_0_71414 46802
#define FIX_0_34414 22554

static unsigned be16(const uint8_t *p) {
    return ((unsigned)p[0] << 8) | p[1];
}

/* ---- Marker walking ---------------------------------------------------------------------------- */

/* At *pos there must be 0xFF (fill bytes allowed), then the marker byte. */
static int next_marker(const uint8_t *d, size_t n, size_t *pos, int *marker) {
    size_t p = *pos;
    if (p >= n) {
        return JPEG_E_TRUNCATED;
    }
    if (d[p] != 0xFF) {
        return JPEG_E_MARKER;
    }
    while (p < n && d[p] == 0xFF) {
        p++;
    }
    if (p >= n) {
        return JPEG_E_TRUNCATED;
    }
    *marker = d[p];
    *pos = p + 1;
    return JPEG_OK;
}

/* At *pos there is a segment's 2-byte length. Gives its body and moves *pos past it. */
static int segment(const uint8_t *d, size_t n, size_t *pos, const uint8_t **seg, size_t *len) {
    const size_t p = *pos;
    if (n - p < 2) {
        return JPEG_E_TRUNCATED;
    }
    const size_t l = be16(d + p);
    if (l < 2) {
        return JPEG_E_MARKER;
    }
    if (n - p < l) {
        return JPEG_E_TRUNCATED;
    }
    *seg = d + p + 2;
    *len = l - 2;
    *pos = p + l;
    return JPEG_OK;
}

static int parse_dqt(jpeg_scratch_t *s, const uint8_t *seg, size_t len) {
    while (len > 0) {
        const unsigned pq = seg[0] >> 4, tq = seg[0] & 15u;
        if (pq == 1) {
            return JPEG_E_DQT16;
        }
        if (pq != 0 || tq >= JPEG_NTABLES || len < 65) {
            return JPEG_E_MARKER;
        }
        for (int k = 0; k < 64; k++) {
            s->qt[tq][k] = seg[1 + k];
        }
        s->qt_defined |= (uint8_t)(1u << tq);
        seg += 65;
        len -= 65;
    }
    return JPEG_OK;
}

static int parse_dht(jpeg_scratch_t *s, const uint8_t *seg, size_t len) {
    while (len > 0) {
        if (len < 17) {
            return JPEG_E_HUFF;
        }
        const unsigned tc = seg[0] >> 4, th = seg[0] & 15u;
        if (tc > 1 || th >= JPEG_NTABLES) {
            return JPEG_E_HUFF;
        }
        unsigned total = 0;
        for (int i = 1; i <= 16; i++) {
            total += seg[i];
        }
        if (total > 256 || len < 17u + total) {
            return JPEG_E_HUFF;
        }
        const int rc = jpeg_huff_build(tc ? &s->ac[th] : &s->dc[th], seg + 1, seg + 17, total);
        if (rc != JPEG_OK) {
            return rc;
        }
        seg += 17u + total;
        len -= 17u + total;
    }
    return JPEG_OK;
}

static int parse_sof0(jpeg_frame_t *fr, const uint8_t *seg, size_t len) {
    if (len < 6) {
        return JPEG_E_MARKER;
    }
    if (seg[0] != 8) {
        return JPEG_E_PRECISION;
    }
    const unsigned nf = seg[5];
    if (nf != 1 && nf != 3) {
        return JPEG_E_COMPONENTS;
    }
    if (len != 6u + 3u * nf) {
        return JPEG_E_MARKER;
    }
    fr->h = be16(seg + 1);
    fr->w = be16(seg + 3);
    fr->ncomp = (int)nf;
    for (unsigned i = 0; i < nf; i++) {
        jpeg_comp_t *c = &fr->comp[i];
        c->id = seg[6 + 3 * i];
        c->h = seg[7 + 3 * i] >> 4;
        c->v = seg[7 + 3 * i] & 15u;
        c->tq = seg[8 + 3 * i];
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) {
            return JPEG_E_SAMPLING;
        }
        for (unsigned j = 0; j < i; j++) {
            if (fr->comp[j].id == c->id) {
                return JPEG_E_COMPONENTS;
            }
        }
        if (c->tq >= JPEG_NTABLES) {
            return JPEG_E_MARKER;
        }
    }
    if (fr->w == 0 || fr->h == 0) {
        return JPEG_E_SIZE;
    }
    if (nf == 1) {
        fr->comp[0].h = fr->comp[0].v = 1;   /* a lone component's MCU is one block */
        return JPEG_OK;
    }
    const jpeg_comp_t *y = &fr->comp[0];
    const int luma_ok = (y->h == 1 && y->v == 1) || (y->h == 2 && y->v == 1) ||
                        (y->h == 2 && y->v == 2);
    for (int i = 1; i < 3; i++) {
        if (fr->comp[i].h != 1 || fr->comp[i].v != 1) {
            return JPEG_E_SAMPLING;
        }
    }
    return luma_ok ? JPEG_OK : JPEG_E_SAMPLING;
}

/* Frame types other than SOF0. Returns the refusal, or 0 if m is not one of them. */
static int refuse_sof(int m, const uint8_t *seg, size_t len) {
    switch (m) {
    case 0xC1:
        return len >= 1 && seg[0] != 8 ? JPEG_E_PRECISION : JPEG_E_EXTENDED;
    case 0xC5:
        return JPEG_E_EXTENDED;
    case 0xC2: case 0xC6:
        return JPEG_E_PROGRESSIVE;
    case 0xC3: case 0xC7: case 0xCB: case 0xCF:
        return JPEG_E_LOSSLESS;
    case 0xC9: case 0xCA: case 0xCD: case 0xCE:
        return JPEG_E_ARITH;
    default:
        return 0;
    }
}

static int parse_sos(jpeg_scratch_t *s, const uint8_t *seg, size_t len) {
    jpeg_frame_t *fr = &s->fr;
    const unsigned ns = len > 0 ? seg[0] : 0;
    if (ns != (unsigned)fr->ncomp) {
        return JPEG_E_SCAN;                   /* one interleaved scan holding every component */
    }
    if (len != 4u + 2u * ns) {
        return JPEG_E_MARKER;
    }
    for (unsigned i = 0; i < ns; i++) {
        jpeg_comp_t *c = &fr->comp[i];
        c->td = seg[2 + 2 * i] >> 4;
        c->ta = seg[2 + 2 * i] & 15u;
        if (seg[1 + 2 * i] != c->id) {
            return JPEG_E_SCAN;
        }
        if (c->td >= JPEG_NTABLES || c->ta >= JPEG_NTABLES || !s->dc[c->td].defined ||
            !s->ac[c->ta].defined || !(s->qt_defined & (1u << c->tq))) {
            return JPEG_E_NO_TABLE;
        }
    }
    const uint8_t *tail = seg + 1 + 2 * ns;
    if (tail[0] != 0 || tail[1] != 63 || tail[2] != 0) {
        return JPEG_E_SCAN;                   /* spectral selection and approximation: baseline only */
    }
    return JPEG_OK;
}

/* Walks the headers from SOI. s == NULL is the peek mode: table segments are skipped unread and
 * the walk ends at the frame header. Otherwise it ends after the SOS header and *scan_pos is
 * the offset of the first entropy-coded byte. */
static int parse_headers(jpeg_scratch_t *s, jpeg_frame_t *fr, const uint8_t *d, size_t n,
                         size_t *scan_pos) {
    if (n < 2) {
        return JPEG_E_TRUNCATED;
    }
    if (d[0] != 0xFF || d[1] != MK_SOI) {
        return JPEG_E_NOT_JPEG;
    }
    size_t pos = 2;
    int have_sof = 0;
    for (;;) {
        int m = 0, rc;
        const uint8_t *seg = NULL;
        size_t len = 0;
        if ((rc = next_marker(d, n, &pos, &m)) != JPEG_OK) {
            return rc;
        }
        if (m == MK_DAC) {
            return JPEG_E_ARITH;
        }
        if (m > MK_SOF0 && m <= 0xCF && m != MK_DHT) {   /* every frame type but SOF0 */
            size_t after = pos;
            if (segment(d, n, &after, &seg, &len) != JPEG_OK) {
                seg = NULL;
                len = 0;
            }
            rc = refuse_sof(m, seg, len);
            return rc ? rc : JPEG_E_MARKER;       /* 0xC8 is the reserved JPG marker */
        }
        if (m != MK_SOF0 && m != MK_DHT && m != MK_SOS && m != MK_DQT && m != MK_DRI &&
            m != MK_COM && !(m >= MK_APP0 && m <= MK_APP15)) {
            return JPEG_E_MARKER;                 /* SOI again, EOI, RSTn, TEM, reserved, ... */
        }
        if ((rc = segment(d, n, &pos, &seg, &len)) != JPEG_OK) {
            return rc;
        }
        switch (m) {
        case MK_SOF0:
            if (have_sof) {
                return JPEG_E_MARKER;
            }
            if ((rc = parse_sof0(fr, seg, len)) != JPEG_OK) {
                return rc;
            }
            have_sof = 1;
            if (!s) {
                return JPEG_OK;
            }
            break;
        case MK_DQT:
            rc = s ? parse_dqt(s, seg, len) : JPEG_OK;
            break;
        case MK_DHT:
            rc = s ? parse_dht(s, seg, len) : JPEG_OK;
            break;
        case MK_DRI:
            if (len != 2) {
                return JPEG_E_MARKER;
            }
            if (s) {
                s->restart_interval = be16(seg);
            }
            break;
        case MK_SOS:
            if (!have_sof || !s) {
                return JPEG_E_MARKER;
            }
            if ((rc = parse_sos(s, seg, len)) != JPEG_OK) {
                return rc;
            }
            *scan_pos = pos;
            return JPEG_OK;
        default:
            break;                                /* APPn and COM: skipped */
        }
        if (rc != JPEG_OK) {
            return rc;
        }
    }
}

int jpeg_peek_size(const uint8_t *d, size_t n, uint32_t *w, uint32_t *h) {
    if (!d || !w || !h) {
        return JPEG_E_ARG;
    }
    jpeg_frame_t fr;
    memset(&fr, 0, sizeof fr);
    const int rc = parse_headers(NULL, &fr, d, n, NULL);
    if (rc != JPEG_OK) {
        return rc;
    }
    *w = fr.w;
    *h = fr.h;
    return JPEG_OK;
}

/* ---- Scan: MCU loop and colour conversion ------------------------------------------------------- */

/* Natural-order position of the k-th zigzag coefficient, by walking the diagonals. */
static void make_zigzag(uint8_t zz[64]) {
    int x = 0, y = 0, up = 1;
    for (int k = 0; k < 64; k++) {
        zz[k] = (uint8_t)(y * 8 + x);
        if (up) {
            if (x == 7) { y++; up = 0; }
            else if (y == 0) { x++; up = 0; }
            else { x++; y--; }
        } else {
            if (y == 7) { x++; up = 1; }
            else if (x == 0) { y++; up = 1; }
            else { x--; y++; }
        }
    }
}

static uint8_t clamp8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void ycc_to_rgb(int y, int cb, int cr, uint8_t *o) {
    cb -= 128;
    cr -= 128;
    o[0] = clamp8(y + ((FIX_1_40200 * cr + ONE_HALF) >> SCALEBITS));
    o[1] = clamp8(y + ((-FIX_0_34414 * cb + ONE_HALF - FIX_0_71414 * cr) >> SCALEBITS));
    o[2] = clamp8(y + ((FIX_1_77200 * cb + ONE_HALF) >> SCALEBITS));
}

/* Decodes every block of one MCU into s->samp. hb x vb is the luma block layout. */
static int decode_mcu(jpeg_scratch_t *s, jpeg_bits_t *b, int hb, int vb) {
    for (int c = 0; c < s->fr.ncomp; c++) {
        const jpeg_comp_t *cp = &s->fr.comp[c];
        const int nh = c == 0 ? hb : 1, nv = c == 0 ? vb : 1;
        const int stride = c == 0 ? 16 : 8;
        uint8_t *base = c == 0 ? s->samp : s->samp + 256 + 64 * (c - 1);
        for (int by = 0; by < nv; by++) {
            for (int bx = 0; bx < nh; bx++) {
                const int rc = jpeg_block_decode(b, &s->dc[cp->td], &s->ac[cp->ta], s->qt[cp->tq],
                                                 s->zigzag, &s->pred[c], s->coef);
                if (rc != JPEG_OK) {
                    return rc;
                }
                jpeg_idct8(s->coef, s->ws, base + by * 8 * stride + bx * 8, stride);
            }
        }
    }
    return JPEG_OK;
}

/* Writes the part of the MCU at (mx, my) that lies inside the image. Chroma is replicated. */
static void emit_mcu(const jpeg_scratch_t *s, uint8_t *rgb, uint32_t mx, uint32_t my, int hb,
                     int vb) {
    const jpeg_frame_t *fr = &s->fr;
    const uint32_t x0 = mx * 8u * (uint32_t)hb, y0 = my * 8u * (uint32_t)vb;
    const uint32_t pw = fr->w - x0 < 8u * (uint32_t)hb ? fr->w - x0 : 8u * (uint32_t)hb;
    const uint32_t ph = fr->h - y0 < 8u * (uint32_t)vb ? fr->h - y0 : 8u * (uint32_t)vb;
    const int hs = hb - 1, vs = vb - 1;
    for (uint32_t py = 0; py < ph; py++) {
        uint8_t *o = rgb + ((size_t)(y0 + py) * fr->w + x0) * 3;
        for (uint32_t px = 0; px < pw; px++, o += 3) {
            const int y = s->samp[py * 16 + px];
            if (fr->ncomp == 1) {
                o[0] = o[1] = o[2] = (uint8_t)y;
            } else {
                const uint32_t ci = (py >> vs) * 8 + (px >> hs);
                ycc_to_rgb(y, s->samp[256 + ci], s->samp[320 + ci], o);
            }
        }
    }
}

/* At a restart point: the next marker must be the expected RSTn. */
static int restart(jpeg_scratch_t *s, jpeg_bits_t *b, unsigned *next_rst) {
    int marker = 0;
    const int rc = jpeg_bits_sync(b, &marker);
    if (rc != JPEG_OK) {
        return rc;
    }
    if (marker != MK_RST0 + (int)(*next_rst & 7u)) {
        return JPEG_E_MARKER;
    }
    b->p += 2;                 /* p is on the 0xFF before the marker byte */
    b->marker = 0;
    (*next_rst)++;
    memset(s->pred, 0, sizeof s->pred);
    return JPEG_OK;
}

static int decode_scan(jpeg_scratch_t *s, jpeg_bits_t *b, uint8_t *rgb) {
    const jpeg_frame_t *fr = &s->fr;
    const int hb = fr->ncomp == 3 ? fr->comp[0].h : 1;
    const int vb = fr->ncomp == 3 ? fr->comp[0].v : 1;
    const uint32_t mcu_w = 8u * (uint32_t)hb, mcu_h = 8u * (uint32_t)vb;
    const uint32_t nx = (fr->w + mcu_w - 1) / mcu_w, ny = (fr->h + mcu_h - 1) / mcu_h;
    uint32_t in_interval = 0;
    unsigned next_rst = 0;
    for (uint32_t my = 0; my < ny; my++) {
        for (uint32_t mx = 0; mx < nx; mx++) {
            int rc = JPEG_OK;
            if (s->restart_interval != 0 && in_interval == s->restart_interval) {
                rc = restart(s, b, &next_rst);
                in_interval = 0;
            }
            if (rc == JPEG_OK) {
                rc = decode_mcu(s, b, hb, vb);
            }
            if (rc != JPEG_OK) {
                return rc;
            }
            emit_mcu(s, rgb, mx, my, hb, vb);
            in_interval++;
        }
    }
    int marker = 0;
    const int rc = jpeg_bits_sync(b, &marker);   /* the scan must end with EOI */
    if (rc != JPEG_OK) {
        return rc;
    }
    return marker == MK_EOI ? JPEG_OK : JPEG_E_MARKER;
}

int jpeg_decode(const uint8_t *d, size_t n, jpeg_scratch_t *s, uint8_t *rgb, size_t rgb_cap,
                uint32_t *w, uint32_t *h) {
    if (!d || !s || !rgb || !w || !h) {
        return JPEG_E_ARG;
    }
    memset(s, 0, sizeof *s);
    size_t scan_pos = 0;
    const int rc = parse_headers(s, &s->fr, d, n, &scan_pos);
    if (rc != JPEG_OK) {
        return rc;
    }
    *w = s->fr.w;
    *h = s->fr.h;
    if ((uint64_t)s->fr.w * s->fr.h * 3u > (uint64_t)rgb_cap) {
        return JPEG_E_SIZE;
    }
    make_zigzag(s->zigzag);
    jpeg_bits_t b;
    jpeg_bits_init(&b, d + scan_pos, d + n);
    return decode_scan(s, &b, rgb);
}
