// SOURCES: qnx/armdrv/hw_proto.c
/* tests/unit/test_armdrv_hw_proto.c -- wire frames of the serial servo bus (P1-13).
 *
 * What it covers: the encoders against hand-computed bytes, the decoder fed whole, one byte at a
 * time and split at every position, damaged frames (checksum, length), noise between frames, and
 * a pass of random bytes. The counterpart is "emulated device, host": nothing here has talked to
 * a real servo. */
#include <string.h>

#include "../../qnx/armdrv/hw_proto.h"
#include "ut.h"

static int same(const uint8_t *a, const uint8_t *b, size_t n) { return memcmp(a, b, n) == 0; }

static void test_encoders(void) {
    uint8_t f[HW_FRAME_MAX];
    /* the well-known ping of servo 1 */
    static const uint8_t ping1[] = { 0xFF, 0xFF, 0x01, 0x02, 0x01, 0xFB };
    CHECK_EQ_INT(hw_enc_ping(1, f, sizeof f), 6);
    CHECK(same(f, ping1, 6));

    static const uint8_t read1[] = { 0xFF, 0xFF, 0x01, 0x04, 0x02, 0x38, 0x02, 0xBE };
    CHECK_EQ_INT(hw_enc_read(1, 0x38, 2, f, sizeof f), 8);
    CHECK(same(f, read1, 8));

    static const uint8_t d[2] = { 0x00, 0x08 };
    static const uint8_t write1[] = { 0xFF, 0xFF, 0x01, 0x05, 0x03, 0x2A, 0x00, 0x08, 0xC4 };
    CHECK_EQ_INT(hw_enc_write(1, 0x2A, d, 2, f, sizeof f), 9);
    CHECK(same(f, write1, 9));

    static const uint8_t ids[2] = { 1, 2 };
    static const uint8_t data[4] = { 0x00, 0x08, 0x00, 0x08 };
    static const uint8_t sync[] = { 0xFF, 0xFF, 0xFE, 0x0A, 0x83, 0x2A, 0x02,
                                    0x01, 0x00, 0x08, 0x02, 0x00, 0x08, 0x35 };
    CHECK_EQ_INT(hw_enc_sync_write(0x2A, 2, ids, data, 2, f, sizeof f), 14);
    CHECK(same(f, sync, 14));
}

static void test_encoder_refusals(void) {
    uint8_t f[HW_FRAME_MAX];
    uint8_t p[HW_PARAM_MAX + 1] = { 0 };
    CHECK_EQ_INT(hw_enc_ping(0xFF, f, sizeof f), 0);            /* 0xFF is the header byte */
    CHECK_EQ_INT(hw_enc_ping(1, f, 5), 0);                      /* does not fit            */
    CHECK_EQ_INT(hw_enc_ping(1, f, 6), 6);                      /* fits exactly            */
    CHECK_EQ_INT(hw_enc_ping(1, NULL, 6), 0);
    CHECK_EQ_INT(hw_enc_frame(1, 3, p, HW_PARAM_MAX, f, sizeof f), HW_PARAM_MAX + 6);
    CHECK_EQ_INT(hw_enc_frame(1, 3, p, HW_PARAM_MAX + 1, f, sizeof f), 0);
    CHECK_EQ_INT(hw_enc_frame(1, 3, NULL, 2, f, sizeof f), 0);
    CHECK_EQ_INT(hw_enc_read(1, 0x38, 0, f, sizeof f), 0);      /* a read of nothing       */
    CHECK_EQ_INT(hw_enc_write(1, 0x2A, p, 0, f, sizeof f), 0);
    CHECK_EQ_INT(hw_enc_write(1, 0x2A, p, HW_PARAM_MAX, f, sizeof f), 0);   /* addr + data > max */
    CHECK_EQ_INT(hw_enc_write(1, 0x2A, p, HW_PARAM_MAX - 1, f, sizeof f), HW_FRAME_MAX);

    uint8_t ids[2] = { 1, HW_ID_MAX + 1 };
    CHECK_EQ_INT(hw_enc_sync_write(0x2A, 1, ids, p, 2, f, sizeof f), 0);    /* 0xFE as a member */
    ids[1] = 2;
    CHECK_EQ_INT(hw_enc_sync_write(0x2A, 0, ids, p, 2, f, sizeof f), 0);
    CHECK_EQ_INT(hw_enc_sync_write(0x2A, 1, ids, p, 0, f, sizeof f), 0);
    CHECK_EQ_INT(hw_enc_sync_write(0x2A, 20, ids, p, 4, f, sizeof f), 0);   /* 2 + 4 * 21 > 60 */
}

/* Feed a buffer split into pieces of `step` bytes; count frames, remember the last one. */
static int feed_all(hw_parser_t *p, const uint8_t *buf, size_t n, hw_parse_e *last) {
    int frames = 0;
    for (size_t i = 0; i < n; i++) {
        hw_parse_e e = hw_parser_feed(p, buf[i]);
        if (e != HW_PARSE_NONE) *last = e;
        if (e == HW_PARSE_FRAME) frames++;
    }
    return frames;
}

static void test_decoder_basic(void) {
    hw_parser_t p;
    hw_parser_init(&p);
    hw_parse_e last = HW_PARSE_NONE;
    static const uint8_t pong[] = { 0xFF, 0xFF, 0x01, 0x02, 0x00, 0xFC };
    CHECK_EQ_INT(feed_all(&p, pong, sizeof pong, &last), 1);
    CHECK_EQ_INT(p.id, 1);
    CHECK_EQ_INT(p.err, 0);
    CHECK_EQ_INT(p.np, 0);

    static const uint8_t rd[] = { 0xFF, 0xFF, 0x01, 0x04, 0x00, 0x00, 0x08, 0xF2 };
    CHECK_EQ_INT(feed_all(&p, rd, sizeof rd, &last), 1);
    CHECK_EQ_INT(p.np, 2);
    CHECK_EQ_INT(hw_get_u16(p.params, 0), 0x0800);
    CHECK_EQ_INT(hw_get_u16(p.params, 1), 0x0008);

    /* an error byte is data, not a decoder failure */
    uint8_t f[HW_FRAME_MAX];
    size_t n = hw_enc_frame(3, 0x20, NULL, 0, f, sizeof f);
    CHECK_EQ_INT(feed_all(&p, f, n, &last), 1);
    CHECK_EQ_INT(p.err, 0x20);
    CHECK_EQ_INT(p.n_frames, 3);
}

static void test_every_split_point(void) {
    uint8_t f[HW_FRAME_MAX], two[2 * HW_FRAME_MAX];
    const uint8_t params[6] = { 0xFF, 0xFF, 0x10, 0xFE, 0x00, 0x7F };   /* header bytes as data */
    size_t n = hw_enc_frame(7, 0, params, 6, f, sizeof f);
    CHECK_EQ_INT(n, 12);
    memcpy(two, f, n);
    memcpy(two + n, f, n);
    for (size_t cut = 0; cut <= 2 * n; cut++) {
        hw_parser_t p;
        hw_parser_init(&p);
        hw_parse_e last = HW_PARSE_NONE;
        int got = feed_all(&p, two, cut, &last);
        got += feed_all(&p, two + cut, 2 * n - cut, &last);
        CHECK_EQ_INT(got, 2);
        CHECK_EQ_INT(p.np, 6);
        CHECK(same(p.params, params, 6));
    }
}

static void test_damage_costs_one_frame(void) {
    uint8_t good[HW_FRAME_MAX], bad[HW_FRAME_MAX], seq[3 * HW_FRAME_MAX];
    const uint8_t params[2] = { 0x12, 0x34 };
    size_t n = hw_enc_frame(2, 0, params, 2, good, sizeof good);
    for (size_t flip = 2; flip < n; flip++) {          /* every byte after the header */
        memcpy(bad, good, n);
        bad[flip] ^= 0x01;
        memcpy(seq, bad, n);
        memcpy(seq + n, good, n);
        hw_parser_t p;
        hw_parser_init(&p);
        hw_parse_e last = HW_PARSE_NONE;
        int got = feed_all(&p, seq, 2 * n, &last);
        /* A damaged id, params, error or checksum byte costs exactly that frame. A damaged
         * length byte may swallow part of the next frame as well; the stream resynchronises
         * and never reports the damaged frame as good. */
        if (flip == 3) {
            CHECK(got <= 1);
        } else {
            CHECK_EQ_INT(got, 1);
            CHECK_EQ_INT(p.n_bad_cksum, 1);
        }
    }
}

static void test_noise_and_bad_length(void) {
    hw_parser_t p;
    hw_parser_init(&p);
    hw_parse_e last = HW_PARSE_NONE;
    uint8_t f[HW_FRAME_MAX], s[HW_FRAME_MAX + 16];
    size_t n = hw_enc_ping(5, f, sizeof f);
    static const uint8_t noise[] = { 0x00, 0x13, 0xFF, 0x42, 0xFF, 0xFF, 0xFF };
    memcpy(s, noise, sizeof noise);                       /* ends in FF FF FF: a long header */
    memcpy(s + sizeof noise, f + 2, n - 2);               /* the frame body after its header */
    CHECK_EQ_INT(feed_all(&p, s, sizeof noise + n - 2, &last), 1);
    CHECK_EQ_INT(p.id, 5);
    CHECK_EQ_INT(p.n_skipped, 3);                       /* 00, 13 and the 42 after a lone FF */

    for (int len = 0; len < 256; len++) {
        if (len >= 2 && len <= HW_PARAM_MAX + 2) continue;
        hw_parser_init(&p);
        const uint8_t head[4] = { 0xFF, 0xFF, 0x01, (uint8_t)len };
        last = HW_PARSE_NONE;
        feed_all(&p, head, sizeof head, &last);
        CHECK_EQ_INT(last, HW_PARSE_BAD_LEN);
        CHECK_EQ_INT(p.st, HW_P_H0);
    }
}

static void test_random_bytes(void) {
    hw_parser_t p;
    hw_parser_init(&p);
    uint32_t x = 2463534242u;
    int frames = 0;
    for (int i = 0; i < 400000; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;         /* xorshift32: fixed seed, repeatable */
        uint8_t b = (uint8_t)(x >> 11);
        if (i % 7 == 0) b = 0xFF;                        /* more headers than chance gives */
        hw_parse_e e = hw_parser_feed(&p, b);
        if (p.np > HW_PARAM_MAX) { CHECK(0); break; }
        if (e != HW_PARSE_FRAME) continue;
        /* a frame that gets through must honestly carry the checksum that was sent with it */
        unsigned s = p.id + (unsigned)p.np + 2u + p.err;
        for (int k = 0; k < p.np; k++) s += p.params[k];
        CHECK_EQ_INT((uint8_t)~s, b);
        frames++;
    }
    CHECK(p.n_bad_cksum + p.n_bad_len > 100);            /* the noise did reach the checks */
    CHECK_EQ_INT(p.n_frames, frames);
}

static void test_values(void) {
    uint8_t b[2];
    hw_put_u16(b, 0x0801, 0);
    CHECK_EQ_INT(b[0], 0x01);
    CHECK_EQ_INT(b[1], 0x08);
    hw_put_u16(b, 0x0801, 1);
    CHECK_EQ_INT(b[0], 0x08);
    CHECK_EQ_INT(b[1], 0x01);
    CHECK_EQ_INT(hw_signmag(0x8005, 15), -5);
    CHECK_EQ_INT(hw_signmag(0x0005, 15), 5);
    CHECK_EQ_INT(hw_signmag(0x0405, 10), -5);
    CHECK_EQ_INT(hw_signmag(0x7FFF, 15), 0x7FFF);
    CHECK_EQ_INT(hw_signmag(0xFFFF, 0), 0xFFFF);          /* sign_bit 0: plain unsigned */
}

int main(void) {
    test_encoders();
    test_encoder_refusals();
    test_decoder_basic();
    test_every_split_point();
    test_damage_costs_one_frame();
    test_noise_and_bad_length();
    test_random_bytes();
    test_values();
    return UT_DONE();
}
