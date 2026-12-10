// SOURCES: qnx/hive/handshake.c qnx/hive/session.c qnx/hive/frame.c qnx/hive/aead.c qnx/hive/chacha20.c qnx/hive/poly1305.c qnx/hive/hkdf.c qnx/hive/mem.c qnx/tree/sha256.c
/* tests/unit/test_hive_handshake.c -- the three-message handshake (qnx/hive/handshake.c) when
 * nothing goes wrong: the exact bytes, the keys it derives, what each side keeps and wipes, the
 * order of the steps, every argument check, and whole conversations through the frame reader.
 * What goes wrong on purpose is in test_hive_attack.c.
 *
 * The GOLD_* strings are not taken from this C code: tests/py/test_hive_crosscheck.py recomputes
 * them with Python's own hashlib and hmac and compares. */
#include <stdint.h>
#include <string.h>

#include "hive_hs_case.h"
#include "ut.h"

#define GOLD_M1 "5748010105616c7068610102030405060708090a0b0c0d0e0f1011121314" \
                "15161718191a1b1c1d1e1f20"
#define GOLD_M2 "57480102808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f" \
                "52fd9e4724c8af9bd06e80aea4e48411727abb9b284e054b4ab892498b40face"
#define GOLD_M3 "57480103327bf3763850ebf1ac4d83f08146c1dc61640399db3ae0d777e4e1eda5582da0"
#define GOLD_K_I2R "c4df8328395a3835bb4bd033dfa72c2df28e712a7c875e6dd577361eb4595393"
#define GOLD_K_R2I "27a52c6f7f51efce660ee8cbbe205972002c006cb1c6bf01741be105c4d5a2b2"
/* the initiator's first three records: "mv /world/shelf/gear", an empty data record, close */
#define GOLD_REC0 "00259e3d7190d830b8c62e07527958a46dae7b1a1165e07b4482bc9e4198cdd84125bf6e0d4244"
#define GOLD_REC1 "0011521cfc4ddd076a5ff7b6b2f8e84148104f"
#define GOLD_REC2 "00117c6d3cd481fed3f6b2c3329c1150913e6a"

static hs_case_t c;                                 /* big, so not on the stack */

static void test_the_messages_and_keys_are_the_reference_values(void) {
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    CHECK(c.ml[0] == 42 && c.ml[1] == HIVE_M2_LEN && c.ml[2] == HIVE_M3_LEN);
    CHECK(hex_is(c.m[0], c.ml[0], GOLD_M1));
    CHECK(hex_is(c.m[1], c.ml[1], GOLD_M2));
    CHECK(hex_is(c.m[2], c.ml[2], GOLD_M3));
    CHECK(hex_is(c.si.k_send, 32, GOLD_K_I2R) && hex_is(c.si.k_recv, 32, GOLD_K_R2I));
    CHECK(hex_is(c.sr.k_send, 32, GOLD_K_R2I) && hex_is(c.sr.k_recv, 32, GOLD_K_I2R));
    CHECK(c.si.state == HIVE_S_OPEN && c.sr.state == HIVE_S_OPEN);
    CHECK(c.si.limit == WFS_HIVE_RECORD_LIMIT && c.sr.limit == WFS_HIVE_RECORD_LIMIT);
    CHECK(c.si.n_send == 0 && c.si.n_recv == 0 && c.sr.n_send == 0 && c.sr.n_recv == 0);
    CHECK(c.si.sent_close == 0 && c.sr.sent_close == 0);
    CHECK_STR_EQ(c.peer_seen, "alpha");                 /* the responder learns the name from M1 */
}

static void test_the_first_records_are_the_reference_records(void) {
    uint8_t f[HIVE_FRAME_MAX];
    size_t n;
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    CHECK(hive_seal(&c.si, HIVE_KIND_DATA, (const uint8_t *)"mv /world/shelf/gear", 20, f,
                    sizeof f, &n) == HIVE_OK);
    CHECK(hex_is(f, n, GOLD_REC0));
    CHECK(hive_seal(&c.si, HIVE_KIND_DATA, NULL, 0, f, sizeof f, &n) == HIVE_OK);
    CHECK(hex_is(f, n, GOLD_REC1));
    CHECK(hive_seal(&c.si, HIVE_KIND_CLOSE, NULL, 0, f, sizeof f, &n) == HIVE_OK);
    CHECK(hex_is(f, n, GOLD_REC2));
}

static void test_the_two_sessions_talk_both_ways(void) {
    uint8_t frame[HIVE_FRAME_MAX], kind, *got;
    size_t fn, n;
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    CHECK(hive_seal(&c.si, HIVE_KIND_DATA, (const uint8_t *)"mv /world/shelf/gear", 20, frame,
                    sizeof frame, &fn) == HIVE_OK);
    CHECK(hive_open(&c.sr, frame + 2, fn - 2, &kind, &got, &n) == HIVE_OK);
    CHECK(kind == HIVE_KIND_DATA && n == 20 && memcmp(got, "mv /world/shelf/gear", 20) == 0);
    CHECK(hive_seal(&c.sr, HIVE_KIND_DATA, (const uint8_t *)"0", 1, frame, sizeof frame, &fn) == 0);
    CHECK(hive_open(&c.si, frame + 2, fn - 2, &kind, &got, &n) == HIVE_OK);
    CHECK(n == 1 && got[0] == '0');
    /* a record from one direction is not valid in the other, even with the same counter */
    CHECK(hive_seal(&c.si, HIVE_KIND_DATA, (const uint8_t *)"x", 1, frame, sizeof frame, &fn) == 0);
    CHECK(hive_open(&c.si, frame + 2, fn - 2, &kind, &got, &n) == HIVE_ERR_AUTH);
}

static void test_the_two_sides_leave_no_secret_behind(void) {
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    CHECK(hs_is_wiped(&c.hi) && hs_is_wiped(&c.hr));
    CHECK(c.hi.state != 0 && c.hr.state != 0);          /* done, not never-started */
    CHECK(!contains(&c.hi, sizeof c.hi, c.psk_i, 32) && !contains(&c.hr, sizeof c.hr, c.psk_r, 32));
    CHECK(!contains(&c.si, sizeof c.si, c.psk_i, 16) && !contains(&c.sr, sizeof c.sr, c.psk_i, 16));
    CHECK(hive_hs_peer(&c.hr) == NULL);                 /* nothing to ask once it is over */
    /* a finished handshake cannot be driven again */
    CHECK(hive_hs_initiator_hello(&c.hi, c.m[0], sizeof c.m[0], &c.ml[0]) == HIVE_ERR_STATE);
    CHECK(hive_hs_responder_finish(&c.hr, c.m[2], c.ml[2], &c.sr) == HIVE_ERR_STATE);
}

static void test_the_same_inputs_give_the_same_keys_and_any_change_gives_others(void) {
    static hs_case_t d;
    uint8_t k1[32], k2[32];
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    memcpy(k1, c.si.k_send, 32);
    hs_defaults(&d);
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) == 0);
    CHECK(memcmp(c.si.k_send, c.si.k_recv, 32) != 0);   /* one key per direction */
    hs_defaults(&d);
    d.nr[31] ^= 1;                                      /* one bit of the responder's nonce */
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) != 0);
    memcpy(k2, d.si.k_send, 32);
    hs_defaults(&d);
    d.ni[0] ^= 0x80;                                    /* ... or of the initiator's */
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) != 0);
    CHECK(memcmp(d.si.k_send, k2, 32) != 0);
    hs_defaults(&d);
    d.psk_i[5] ^= 1;
    d.psk_r[5] ^= 1;                                    /* both sides share another key */
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) != 0);
    hs_defaults(&d);
    d.id_i = "alpha2";
    d.id_r = "bravo";                                   /* a different name is a different link */
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) != 0);
    hs_defaults(&d);                                    /* the key length is part of the key */
    d.len_i = d.len_r = 16;
    CHECK(hs_run(&d) == HIVE_OK && memcmp(d.si.k_send, k1, 32) != 0);
    hs_defaults(&d);
    d.len_i = d.len_r = WFS_HIVE_PSK_MAX;
    CHECK(hs_run(&d) == HIVE_OK);
}

static void test_names_at_their_limits(void) {
    hs_defaults(&c);
    c.id_i = "a";
    c.id_r = c.peer_i = "b";
    CHECK(hs_run(&c) == HIVE_OK && strcmp(c.peer_seen, "a") == 0);
    hs_defaults(&c);
    c.id_i = "abcdefghijklmnopqrstuvwxyz012345";          /* 32 characters */
    c.id_r = c.peer_i = "z9.-8";
    CHECK(strlen(c.id_i) == WFS_HIVE_ID_MAX);
    CHECK(hs_run(&c) == HIVE_OK && strcmp(c.peer_seen, c.id_i) == 0);
    CHECK(c.ml[0] == 5 + WFS_HIVE_ID_MAX + HIVE_NONCE_LEN && c.ml[0] == HIVE_M1_MAX);
}

static void test_every_step_out_of_order_is_refused_and_changes_nothing(void) {
    hive_hs_t hi, hr;
    hive_session_t s;
    uint8_t buf[160];
    size_t n;
    hs_defaults(&c);
    memset(&hi, 0, sizeof hi);
    memset(&hr, 0, sizeof hr);
    memset(&s, 0, sizeof s);
    CHECK(hive_hs_initiator_hello(&hi, buf, sizeof buf, &n) == HIVE_ERR_STATE);
    CHECK(hive_hs_initiator_finish(&hi, c.m[1], HIVE_M2_LEN, buf, sizeof buf, &n, &s) ==
          HIVE_ERR_STATE);
    CHECK(hive_hs_responder_read_hello(&hr, c.m[0], 42) == HIVE_ERR_STATE);
    CHECK(hive_hs_responder_reply(&hr, c.psk_r, 32, buf, sizeof buf, &n) == HIVE_ERR_STATE);
    CHECK(hive_hs_responder_finish(&hr, c.m[2], HIVE_M3_LEN, &s) == HIVE_ERR_STATE);
    CHECK(s.state == HIVE_S_NONE);

    CHECK(hive_hs_start_initiator(&hi, "alpha", "bravo", c.psk_i, 32, c.ni) == HIVE_OK);
    CHECK(hive_hs_initiator_finish(&hi, c.m[1], HIVE_M2_LEN, buf, sizeof buf, &n, &s) ==
          HIVE_ERR_STATE);
    CHECK(hive_hs_initiator_hello(&hi, buf, sizeof buf, &n) == HIVE_OK);
    CHECK(hive_hs_initiator_hello(&hi, buf, sizeof buf, &n) == HIVE_ERR_STATE);     /* once only */

    CHECK(hive_hs_start_responder(&hr, "bravo", c.nr) == HIVE_OK);
    CHECK(hive_hs_responder_reply(&hr, c.psk_r, 32, buf, sizeof buf, &n) == HIVE_ERR_STATE);
    /* buf holds M1 */
    CHECK(hive_hs_responder_read_hello(&hr, buf, 42) == HIVE_OK);
    CHECK(hive_hs_responder_read_hello(&hr, buf, 42) == HIVE_ERR_STATE);
    CHECK(hive_hs_responder_finish(&hr, c.m[2], HIVE_M3_LEN, &s) == HIVE_ERR_STATE);
    CHECK(hive_hs_responder_reply(&hr, c.psk_r, 32, buf, sizeof buf, &n) == HIVE_OK);
    CHECK(hive_hs_responder_reply(&hr, c.psk_r, 32, buf, sizeof buf, &n) == HIVE_ERR_STATE);
    CHECK(s.state == HIVE_S_NONE);                      /* no session came out of any of it */
}

static void test_an_output_buffer_that_is_too_small_is_a_retry_not_a_failure(void) {
    uint8_t buf[160];
    size_t n;
    hs_defaults(&c);
    CHECK(hive_hs_start_initiator(&c.hi, "alpha", "bravo", c.psk_i, 32, c.ni) == HIVE_OK);
    CHECK(hive_hs_initiator_hello(&c.hi, buf, 41, &n) == HIVE_ERR_SHORT);
    CHECK(hive_hs_initiator_hello(&c.hi, buf, 42, &n) == HIVE_OK && n == 42);
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);
    CHECK(hive_hs_responder_read_hello(&c.hr, buf, n) == HIVE_OK);
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, c.m[1], HIVE_M2_LEN - 1, &n) ==
          HIVE_ERR_SHORT);
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, c.m[1], HIVE_M2_LEN, &n) == HIVE_OK);
    CHECK(hive_hs_initiator_finish(&c.hi, c.m[1], n, c.m[2], HIVE_M3_LEN - 1, &n, &c.si) ==
          HIVE_ERR_SHORT);
    /* nothing lost */
    CHECK(c.si.state == HIVE_S_NONE && !hs_is_wiped(&c.hi));
    CHECK(hive_hs_initiator_finish(&c.hi, c.m[1], HIVE_M2_LEN, c.m[2], HIVE_M3_LEN, &n, &c.si) ==
          HIVE_OK);
    CHECK(n == HIVE_M3_LEN && hive_hs_responder_finish(&c.hr, c.m[2], n, &c.sr) == HIVE_OK);
}

static void test_who_is_calling_is_known_only_after_the_hello(void) {
    uint8_t m1[42];
    size_t n;
    hs_defaults(&c);
    CHECK(hive_hs_peer(NULL) == NULL);
    memset(&c.hr, 0, sizeof c.hr);
    /* never started */
    CHECK(hive_hs_peer(&c.hr) == NULL);
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);
    /* no hello yet */
    CHECK(hive_hs_peer(&c.hr) == NULL);
    CHECK(hive_hs_start_initiator(&c.hi, "alpha", "bravo", c.psk_i, 32, c.ni) == HIVE_OK);
    CHECK(hive_hs_peer(&c.hi) != NULL && strcmp(hive_hs_peer(&c.hi), "bravo") == 0);
    CHECK(hive_hs_initiator_hello(&c.hi, m1, sizeof m1, &n) == HIVE_OK);
    CHECK(hive_hs_responder_read_hello(&c.hr, m1, n) == HIVE_OK);
    CHECK(strcmp(hive_hs_peer(&c.hr), "alpha") == 0);
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, c.m[1], sizeof c.m[1], &n) == HIVE_OK);
    /* still known */
    CHECK(strcmp(hive_hs_peer(&c.hr), "alpha") == 0);
    CHECK(hive_hs_responder_finish(&c.hr, c.m[1], n, &c.sr) == HIVE_ERR_FORMAT);    /* M2, not M3 */
    /* failed: gone */
    CHECK(hive_hs_peer(&c.hr) == NULL);
}

static void test_arguments_are_checked(void) {
    static const char *const BAD[] = {"", "Alpha", "a b", "-a", ".a", "a.", "a/b", "a_b", "a\n",
                                      "abcdefghijklmnopqrstuvwxyz0123456"};   /* 33 characters */
    hive_hs_t hs, zero;
    uint8_t m[160], z32[32] = {0}, k15[15] = {1}, k65[65] = {1};
    size_t n;
    hs_defaults(&c);
    memset(&zero, 0, sizeof zero);
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        memset(&hs, 0, sizeof hs);
        CHECK(hive_hs_start_initiator(&hs, BAD[i], "bravo", c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
        CHECK(hive_hs_start_initiator(&hs, "alpha", BAD[i], c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
        CHECK(hive_hs_start_responder(&hs, BAD[i], c.nr) == HIVE_ERR_ARG);
        CHECK(memcmp(&hs, &zero, sizeof hs) == 0);                                  /* untouched */
    }
    CHECK(hive_hs_start_initiator(&hs, "alpha", "alpha", c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", k15, 15, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", k65, 65, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", c.psk_i, 0, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", NULL, 32, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", c.psk_i, 32, z32) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", c.psk_i, 32, NULL) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(NULL, "alpha", "bravo", c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, NULL, "bravo", c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_initiator(&hs, "alpha", NULL, c.psk_i, 32, c.ni) == HIVE_ERR_ARG);
    /* 16: smallest */
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", k15, 16, c.ni) == HIVE_OK);
    /* 64: largest */
    CHECK(hive_hs_start_initiator(&hs, "alpha", "bravo", k65, 64, c.ni) == HIVE_OK);
    CHECK(hive_hs_start_responder(&hs, "bravo", z32) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_responder(&hs, "bravo", NULL) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_responder(&hs, NULL, c.nr) == HIVE_ERR_ARG);
    CHECK(hive_hs_start_responder(NULL, "bravo", c.nr) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_hello(NULL, m, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_hello(&hs, NULL, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_hello(&hs, m, sizeof m, NULL) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_read_hello(NULL, m, 42) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_read_hello(&hs, NULL, 42) == HIVE_ERR_ARG);
    hs_run(&c);
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);
    CHECK(hive_hs_responder_read_hello(&c.hr, c.m[0], c.ml[0]) == HIVE_OK);
    CHECK(hive_hs_responder_reply(&c.hr, k15, 15, m, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_reply(&c.hr, k65, 65, m, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_reply(&c.hr, NULL, 32, m, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, NULL, sizeof m, &n) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, m, sizeof m, NULL) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_reply(NULL, c.psk_r, 32, m, sizeof m, &n) == HIVE_ERR_ARG);
    /* still usable */
    CHECK(hive_hs_responder_reply(&c.hr, c.psk_r, 32, m, sizeof m, &n) == HIVE_OK);
    CHECK(hive_hs_responder_finish(NULL, c.m[2], HIVE_M3_LEN, &c.sr) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_finish(&c.hr, NULL, HIVE_M3_LEN, &c.sr) == HIVE_ERR_ARG);
    CHECK(hive_hs_responder_finish(&c.hr, c.m[2], HIVE_M3_LEN, NULL) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_finish(NULL, c.m[1], 68, m, sizeof m, &n, &c.si) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_finish(&hs, NULL, 68, m, sizeof m, &n, &c.si) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_finish(&hs, c.m[1], 68, NULL, sizeof m, &n, &c.si) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_finish(&hs, c.m[1], 68, m, sizeof m, NULL, &c.si) == HIVE_ERR_ARG);
    CHECK(hive_hs_initiator_finish(&hs, c.m[1], 68, m, sizeof m, &n, NULL) == HIVE_ERR_ARG);
    hive_hs_wipe(&hs);
    CHECK(hs_is_wiped(&hs));
}

/* A conversation through the frame reader, bytes arriving in awkward pieces, then a clean close. */
static void feed_stream(hive_rx_t *rx, hive_session_t *s, const uint8_t *stream, size_t len,
                        const size_t *sizes, size_t *seen, int *closed) {
    size_t pos = 0, used, k = 0;
    uint8_t kind, *got;
    size_t n;
    while (pos < len) {
        size_t chunk = 1 + (size_t)(k++ * 7 % 37);
        int rc;
        if (chunk > len - pos) {
            chunk = len - pos;
        }
        rc = hive_rx_feed(rx, stream + pos, chunk, &used);
        pos += used;
        if (rc == HIVE_RX_FRAME) {
            CHECK(hive_open(s, hive_rx_body(rx), hive_rx_body_len(rx), &kind, &got, &n) == HIVE_OK);
            if (kind == HIVE_KIND_CLOSE) {
                *closed = 1;
            } else {
                CHECK(n == sizes[*seen]);
                for (size_t i = 0; i < n; i++) {
                    CHECK(got[i] == (uint8_t)(i + *seen));
                }
                (*seen)++;
            }
            hive_rx_reset(rx);
        } else {
            CHECK(rc == HIVE_RX_NEED);
        }
    }
}

static void test_a_conversation_survives_any_chunking_and_ends_cleanly(void) {
    static const size_t SIZES[] = {0, 1, 17, 100, 4096, 3, 0, 2500};
    static uint8_t stream[8 * HIVE_FRAME_MAX + 64], payload[WFS_HIVE_PAYLOAD_MAX];
    static hive_rx_t rx;
    size_t total = 0, fn, seen = 0, cut;
    int closed = 0;
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    for (size_t r = 0; r < sizeof SIZES / sizeof SIZES[0]; r++) {
        for (size_t i = 0; i < SIZES[r]; i++) {
            payload[i] = (uint8_t)(i + r);
        }
        CHECK(hive_seal(&c.si, HIVE_KIND_DATA, payload, SIZES[r], stream + total,
                        sizeof stream - total, &fn) == HIVE_OK);
        total += fn;
    }
    cut = total;                                        /* where the close record starts */
    CHECK(hive_seal(&c.si, HIVE_KIND_CLOSE, NULL, 0, stream + total, sizeof stream - total,
                    &fn) == HIVE_OK);
    total += fn;
    hive_rx_init(&rx);
    feed_stream(&rx, &c.sr, stream, total, SIZES, &seen, &closed);
    CHECK(seen == sizeof SIZES / sizeof SIZES[0] && closed == 1 && c.sr.state == HIVE_S_CLOSED);

    /* the same bytes with the connection cut inside the close record: all data, no goodbye */
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    total = 0;
    for (size_t r = 0; r < sizeof SIZES / sizeof SIZES[0]; r++) {
        for (size_t i = 0; i < SIZES[r]; i++) {
            payload[i] = (uint8_t)(i + r);
        }
        CHECK(hive_seal(&c.si, HIVE_KIND_DATA, payload, SIZES[r], stream + total,
                        sizeof stream - total, &fn) == HIVE_OK);
        total += fn;
    }
    CHECK(total == cut);
    CHECK(hive_seal(&c.si, HIVE_KIND_CLOSE, NULL, 0, stream + total, sizeof stream - total,
                    &fn) == HIVE_OK);
    hive_rx_init(&rx);
    seen = 0;
    closed = 0;
    feed_stream(&rx, &c.sr, stream, total + fn - 3, SIZES, &seen, &closed);
    CHECK(seen == sizeof SIZES / sizeof SIZES[0] && closed == 0);
    /* the caller sees EOF and a session still open */
    CHECK(c.sr.state == HIVE_S_OPEN);
}

int main(void) {
    test_the_messages_and_keys_are_the_reference_values();
    test_the_first_records_are_the_reference_records();
    test_the_two_sessions_talk_both_ways();
    test_the_two_sides_leave_no_secret_behind();
    test_the_same_inputs_give_the_same_keys_and_any_change_gives_others();
    test_names_at_their_limits();
    test_every_step_out_of_order_is_refused_and_changes_nothing();
    test_an_output_buffer_that_is_too_small_is_a_retry_not_a_failure();
    test_who_is_calling_is_known_only_after_the_hello();
    test_arguments_are_checked();
    test_a_conversation_survives_any_chunking_and_ends_cleanly();
    return UT_DONE();
}
