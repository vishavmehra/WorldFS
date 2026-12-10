// SOURCES: qnx/hive/frame.c qnx/hive/mem.c
/* tests/unit/test_hive_frame.c -- machine names and the length-prefixed frame (qnx/hive/frame.c):
 * which names are safe path segments, the encoder's limits, and the reassembler fed whole, one byte
 * at a time, in random chunks, two frames in one read, and with a length it must refuse. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/hive.h"
#include "ut.h"

static uint32_t rng_state = 12345;
static uint32_t rnd(void) {                       /* xorshift: a fixed sequence, no libc rand */
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void test_names(void) {
    static const char *const GOOD[] = {"a", "0", "gate", "line-2", "arm.lab", "a-b.c-d", "7up",
                                       "abcdefghijklmnopqrstuvwxyz012345"};
    static const char *const BAD[] = {"", ".", "..", "-a", ".a", "a.", "A", "aB", "a b", "a/b", "a\\b",
                                      "a:b", "a_b", "a\t", "a\n", "\xc3\xa9", "../x", "a..", "~",
                                      "abcdefghijklmnopqrstuvwxyz0123456"};
    for (size_t i = 0; i < sizeof GOOD / sizeof GOOD[0]; i++) {
        CHECK(hive_id_valid(GOOD[i], strlen(GOOD[i])) == 1);
    }
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        CHECK(hive_id_valid(BAD[i], strlen(BAD[i])) == 0);
    }
    CHECK(strlen("abcdefghijklmnopqrstuvwxyz012345") == WFS_HIVE_ID_MAX);
    CHECK(hive_id_valid("ab\0c", 4) == 0);              /* a NUL inside is not a name */
    CHECK(hive_id_valid("ab\0c", 2) == 1);              /* the length decides, not the NUL */
    CHECK(hive_id_valid(NULL, 3) == 0);
    CHECK(hive_id_valid("a", 0) == 0);
}

static void test_encode(void) {
    uint8_t body[HIVE_BODY_MAX], out[HIVE_FRAME_MAX + 8];
    size_t n = 99;
    memset(body, 0xab, sizeof body);
    CHECK(hive_frame_encode(out, sizeof out, body, 1, &n) == HIVE_OK);
    CHECK(n == 3 && out[0] == 0 && out[1] == 1 && out[2] == 0xab);
    CHECK(hive_frame_encode(out, sizeof out, body, 300, &n) == HIVE_OK);
    CHECK(n == 302 && out[0] == 0x01 && out[1] == 0x2c);               /* 300 = 0x012c, big endian */
    CHECK(hive_frame_encode(out, sizeof out, body, HIVE_BODY_MAX, &n) == HIVE_OK);
    CHECK(n == HIVE_FRAME_MAX && ((size_t)out[0] << 8 | out[1]) == HIVE_BODY_MAX);
    CHECK(hive_frame_encode(out, sizeof out, body, HIVE_BODY_MAX + 1, &n) == HIVE_ERR_ARG);
    CHECK(hive_frame_encode(out, sizeof out, body, 0, &n) == HIVE_ERR_ARG);
    CHECK(hive_frame_encode(out, 2, body, 1, &n) == HIVE_ERR_SHORT);   /* room for the length only */
    CHECK(hive_frame_encode(out, 3, body, 1, &n) == HIVE_OK);          /* exactly enough */
    CHECK(hive_frame_encode(NULL, 9, body, 1, &n) == HIVE_ERR_ARG);
    CHECK(hive_frame_encode(out, 9, NULL, 1, &n) == HIVE_ERR_ARG);
    CHECK(hive_frame_encode(out, 9, body, 1, NULL) == HIVE_ERR_ARG);
    memcpy(out + 2, "inplace", 7);                                      /* body already at out + 2 */
    CHECK(hive_frame_encode(out, 9, out + 2, 7, &n) == HIVE_OK);
    CHECK(n == 9 && memcmp(out + 2, "inplace", 7) == 0 && out[1] == 7);
}

static void test_whole_frame_and_byte_at_a_time(void) {
    uint8_t body[200], frame[HIVE_FRAME_MAX];
    size_t fn, used;
    hive_rx_t rx;
    for (int i = 0; i < 200; i++) {
        body[i] = (uint8_t)(i * 3 + 1);
    }
    CHECK(hive_frame_encode(frame, sizeof frame, body, 200, &fn) == HIVE_OK);
    hive_rx_init(&rx);
    CHECK(hive_rx_body(&rx) == NULL && hive_rx_body_len(&rx) == 0);
    CHECK(hive_rx_feed(&rx, frame, fn, &used) == HIVE_RX_FRAME && used == fn);
    CHECK(hive_rx_body_len(&rx) == 200 && memcmp(hive_rx_body(&rx), body, 200) == 0);
    hive_rx_reset(&rx);
    CHECK(hive_rx_body(&rx) == NULL);
    for (size_t i = 0; i < fn; i++) {                                   /* one byte at a time */
        int rc = hive_rx_feed(&rx, frame + i, 1, &used);
        CHECK(used == 1);
        CHECK(rc == (i + 1 == fn ? HIVE_RX_FRAME : HIVE_RX_NEED));
    }
    CHECK(memcmp(hive_rx_body(&rx), body, 200) == 0);
}

static void test_two_frames_in_one_read_and_random_chunks(void) {
    uint8_t stream[3 * HIVE_FRAME_MAX], body[3][HIVE_BODY_MAX];
    size_t lens[3] = {5, HIVE_BODY_MAX, 1}, total = 0, fn, pos = 0, used;
    int got = 0;
    hive_rx_t rx;
    for (int f = 0; f < 3; f++) {
        for (size_t i = 0; i < lens[f]; i++) {
            body[f][i] = (uint8_t)rnd();
        }
        CHECK(hive_frame_encode(stream + total, sizeof stream - total, body[f], lens[f], &fn) == HIVE_OK);
        total += fn;
    }
    hive_rx_init(&rx);
    while (pos < total && got < 3) {            /* chunks of 1 to 700 bytes; used may be less */
        size_t chunk = 1 + rnd() % 700;
        int rc;
        if (chunk > total - pos) {
            chunk = total - pos;
        }
        rc = hive_rx_feed(&rx, stream + pos, chunk, &used);
        CHECK(rc == HIVE_RX_NEED || rc == HIVE_RX_FRAME);
        pos += used;
        if (rc == HIVE_RX_FRAME) {
            CHECK(hive_rx_body_len(&rx) == lens[got]);
            CHECK(memcmp(hive_rx_body(&rx), body[got], lens[got]) == 0);
            hive_rx_reset(&rx);
            got++;
        }
    }
    CHECK(got == 3 && pos == total);
}

static void test_one_read_holding_two_frames_stops_at_the_first(void) {
    uint8_t two[40], b1[5] = {1, 2, 3, 4, 5}, b2[3] = {9, 8, 7};
    size_t n1, n2, used;
    hive_rx_t rx;
    CHECK(hive_frame_encode(two, sizeof two, b1, 5, &n1) == HIVE_OK);
    CHECK(hive_frame_encode(two + n1, sizeof two - n1, b2, 3, &n2) == HIVE_OK);
    hive_rx_init(&rx);
    CHECK(hive_rx_feed(&rx, two, n1 + n2, &used) == HIVE_RX_FRAME);
    CHECK(used == n1);                                       /* the second frame was not touched */
    hive_rx_reset(&rx);
    CHECK(hive_rx_feed(&rx, two + used, n1 + n2 - used, &used) == HIVE_RX_FRAME && used == n2);
    CHECK(memcmp(hive_rx_body(&rx), b2, 3) == 0);
}

static void test_a_bad_length_is_refused_as_soon_as_it_is_read(void) {
    uint8_t zero[2] = {0, 0}, big[8] = {0x10, 0x12, 1, 2, 3, 4, 5, 6}, edge[3] = {0x10, 0x11, 7};
    size_t used;
    hive_rx_t rx;
    hive_rx_init(&rx);
    CHECK(hive_rx_feed(&rx, zero, 2, &used) == HIVE_ERR_FORMAT && used == 2);
    CHECK(hive_rx_feed(&rx, zero, 2, &used) == HIVE_ERR_STATE && used == 0);   /* the stream is dead */
    hive_rx_init(&rx);
    CHECK(HIVE_BODY_MAX == 0x1011);                                            /* 4096 + 17 */
    CHECK(hive_rx_feed(&rx, big, 8, &used) == HIVE_ERR_FORMAT);
    CHECK(used == 2);                                        /* refused after the length, no body read */
    hive_rx_init(&rx);
    CHECK(hive_rx_feed(&rx, edge, 3, &used) == HIVE_RX_NEED && used == 3);     /* 0x1011: the most */
    hive_rx_init(&rx);                                       /* a length split across two reads */
    CHECK(hive_rx_feed(&rx, zero, 1, &used) == HIVE_RX_NEED && used == 1);
    CHECK(hive_rx_feed(&rx, zero, 1, &used) == HIVE_ERR_FORMAT && used == 1);
}

static void test_state_and_argument_checks(void) {
    uint8_t f[4] = {0, 2, 5, 6}, more[1] = {1};
    size_t used = 7;
    hive_rx_t rx;
    hive_rx_init(&rx);
    CHECK(hive_rx_feed(&rx, f, 4, &used) == HIVE_RX_FRAME);
    CHECK(hive_rx_feed(&rx, more, 1, &used) == HIVE_ERR_STATE && used == 0);   /* a frame is waiting */
    hive_rx_reset(&rx);
    CHECK(hive_rx_feed(&rx, f, 4, &used) == HIVE_RX_FRAME);                    /* usable again */
    hive_rx_reset(&rx);
    CHECK(hive_rx_feed(NULL, f, 4, &used) == HIVE_ERR_ARG);
    CHECK(hive_rx_feed(&rx, NULL, 4, &used) == HIVE_ERR_ARG);
    CHECK(hive_rx_feed(&rx, f, 4, NULL) == HIVE_ERR_ARG);
    CHECK(hive_rx_feed(&rx, NULL, 0, &used) == HIVE_RX_NEED && used == 0);     /* nothing to take */
}

static void test_reset_wipes_what_was_in_the_buffer(void) {
    uint8_t body[16], frame[32], zero[HIVE_FRAME_MAX] = {0};
    size_t fn, used;
    hive_rx_t rx;
    memset(body, 0x5c, sizeof body);
    CHECK(hive_frame_encode(frame, sizeof frame, body, 16, &fn) == HIVE_OK);
    hive_rx_init(&rx);
    memset(rx.buf, 0, sizeof rx.buf);
    CHECK(hive_rx_feed(&rx, frame, fn, &used) == HIVE_RX_FRAME);
    hive_rx_reset(&rx);
    CHECK(memcmp(rx.buf, zero, sizeof rx.buf) == 0);          /* an opened body leaves nothing behind */
}

int main(void) {
    test_names();
    test_encode();
    test_whole_frame_and_byte_at_a_time();
    test_two_frames_in_one_read_and_random_chunks();
    test_one_read_holding_two_frames_stops_at_the_first();
    test_a_bad_length_is_refused_as_soon_as_it_is_read();
    test_state_and_argument_checks();
    test_reset_wipes_what_was_in_the_buffer();
    return UT_DONE();
}
