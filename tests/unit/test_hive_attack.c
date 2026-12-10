// SOURCES: qnx/hive/handshake.c qnx/hive/session.c qnx/hive/frame.c qnx/hive/aead.c qnx/hive/chacha20.c qnx/hive/poly1305.c qnx/hive/hkdf.c qnx/hive/mem.c qnx/tree/sha256.c
/* tests/unit/test_hive_attack.c -- the handshake (qnx/hive/handshake.c) against someone who is
 * not who they say, someone in the middle, someone who recorded an earlier conversation, and
 * plain damage. The rule under test: if either side finishes, the other side holds the same keys,
 * and the keys came from a peer that knew the pre-shared key and the names; everything else ends
 * in HIVE_ERR_FORMAT or HIVE_ERR_AUTH, a wiped handshake and no session. */
#include <stdint.h>
#include <string.h>

#include "hive_hs_case.h"
#include "ut.h"

static hs_case_t c, c2;                             /* big, so not on the stack */

static int is_refusal(int rc) {
    return rc == HIVE_ERR_FORMAT || rc == HIVE_ERR_AUTH;
}

static void test_a_wrong_key_is_refused_by_the_side_that_checks_first(void) {
    hs_defaults(&c);
    c.psk_r[31] ^= 1;                                   /* last byte differs */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
    CHECK(hs_is_wiped(&c.hi) && c.si.state == HIVE_S_NONE && c.sr.state == HIVE_S_NONE);
    CHECK(c.hi.state != 0);                             /* failed, not just never started */
    /* and it stays failed */
    CHECK(hive_hs_initiator_finish(&c.hi, c.m[1], c.ml[1], c.m[2], sizeof c.m[2], &c.ml[2],
                                   &c.si) == HIVE_ERR_STATE);
    hs_defaults(&c);
    c.psk_i[0] ^= 0x80;                                 /* first byte differs */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH && hs_is_wiped(&c.hi));
    hs_defaults(&c);
    c.len_r = 31;                                       /* one byte shorter, same prefix */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH && c.si.state == HIVE_S_NONE);
    hs_defaults(&c);
    /* the shortest allowed, a prefix of the other */
    c.len_i = 16;
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
}

static void test_the_name_the_initiator_expects_is_part_of_the_proof(void) {
    hs_defaults(&c);
    c.peer_i = "charlie";                               /* dialled bravo, expected charlie */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH && c.si.state == HIVE_S_NONE);
    hs_defaults(&c);
    c.peer_i = "bravo2";
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
    hs_defaults(&c);
    c.peer_i = "brav";                                  /* a prefix is not the name */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
}

static void test_a_proof_cannot_be_turned_round_into_the_other_role(void) {
    hs_defaults(&c);
    c.edit.msg = 3;
    c.edit.reflect = 1;                                 /* answer M2 with M2's own proof */
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
    CHECK(c.sr.state == HIVE_S_NONE && hs_is_wiped(&c.hr));
    CHECK(c.si.state == HIVE_S_OPEN);                   /* the honest side thinks it is through */
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    CHECK(memcmp(c.m[1] + 36, c.m[2] + 4, 32) != 0);    /* the two proofs are never equal */
    /* M1 sent back as M2 is the wrong length and the wrong type */
    {
        uint8_t m1[42];
        hs_defaults(&c);
        CHECK(hs_run(&c) == HIVE_OK && c.ml[0] == sizeof m1);
        memcpy(m1, c.m[0], sizeof m1);
        hs_defaults(&c);
        c.edit.msg = 2;
        c.edit.replace = m1;
        c.edit.len = sizeof m1;
        CHECK(hs_run(&c) == HIVE_ERR_FORMAT);
    }
}

static void test_an_old_third_message_does_not_open_a_new_conversation(void) {
    uint8_t old_m3[HIVE_M3_LEN], old_m2[HIVE_M2_LEN];
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    memcpy(old_m3, c.m[2], sizeof old_m3);
    memcpy(old_m2, c.m[1], sizeof old_m2);
    hs_defaults(&c);
    /* a fresh responder nonce: same everything else */
    c.nr[0] ^= 0x40;
    c.edit.msg = 3;
    c.edit.replace = old_m3;
    c.edit.len = sizeof old_m3;
    CHECK(hs_run(&c) == HIVE_ERR_AUTH && c.sr.state == HIVE_S_NONE);
    hs_defaults(&c);
    /* a fresh initiator nonce: an old M2 fails */
    c.ni[0] ^= 0x40;
    c.edit.msg = 2;
    c.edit.replace = old_m2;
    c.edit.len = sizeof old_m2;
    CHECK(hs_run(&c) == HIVE_ERR_AUTH && c.si.state == HIVE_S_NONE);
    /* an old M2 into a run whose responder differs */
    hs_defaults(&c);
    c.nr[5] ^= 1;
    c.edit.msg = 2;
    c.edit.replace = old_m2;
    c.edit.len = sizeof old_m2;
    CHECK(hs_run(&c) == HIVE_ERR_AUTH);
}

static void test_a_copy_of_a_session_made_earlier_cannot_be_read_now(void) {
    uint8_t frame[HIVE_FRAME_MAX], kind, *got;
    size_t fn, n;
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    hs_defaults(&c2);
    c2.nr[0] ^= 1;                                      /* the next conversation of the same two */
    CHECK(hs_run(&c2) == HIVE_OK);
    CHECK(hive_seal(&c.si, HIVE_KIND_DATA, (const uint8_t *)"stop", 4, frame, sizeof frame,
                    &fn) == HIVE_OK);
    CHECK(hive_open(&c2.sr, frame + 2, fn - 2, &kind, &got, &n) == HIVE_ERR_AUTH);
}

/* Every bit of every message, one at a time: nothing completes, and the way it fails is the one the
 * protocol promises for that part of the message. */
static void flip_all(int msg, size_t len, size_t last_header_byte, int want_after_header) {
    for (size_t byte = 0; byte < len; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            int rc;
            hs_defaults(&c);
            c.edit.msg = msg;
            c.edit.byte = byte;
            c.edit.xor_mask = (uint8_t)(1u << bit);
            rc = hs_run(&c);
            CHECK(rc != HIVE_OK);
            CHECK(c.sr.state == HIVE_S_NONE);
            if (msg < 3) {
                CHECK(c.si.state == HIVE_S_NONE);
            }
            if (byte <= last_header_byte) {
                CHECK(rc == HIVE_ERR_FORMAT);
            } else if (want_after_header != 0) {
                CHECK(rc == want_after_header);
            } else {
                CHECK(is_refusal(rc));
            }
        }
    }
}

static void test_no_single_changed_bit_in_any_message_gets_through(void) {
    /* magic, version, type, name length; then name and nonce */
    flip_all(1, 42, 4, 0);
    flip_all(2, HIVE_M2_LEN, 3, HIVE_ERR_AUTH);         /* header; then the nonce and the proof */
    flip_all(3, HIVE_M3_LEN, 3, HIVE_ERR_AUTH);
}

static void test_every_wrong_length_is_a_format_error(void) {
    for (int msg = 1; msg <= 3; msg++) {
        size_t good = msg == 1 ? 42 : msg == 2 ? HIVE_M2_LEN : HIVE_M3_LEN;
        for (size_t len = 0; len <= good + 4; len++) {
            if (len == good) {
                continue;
            }
            hs_defaults(&c);
            c.edit.msg = msg;
            c.edit.len = len;
            c.edit.zero_len = len == 0;
            CHECK(hs_run(&c) == HIVE_ERR_FORMAT);
            CHECK(c.sr.state == HIVE_S_NONE);
            CHECK(c.si.state == (msg == 3 ? HIVE_S_OPEN : HIVE_S_NONE));   /* M3 comes last */
        }
        hs_defaults(&c);
        c.edit.msg = msg;
        c.edit.len = (size_t)-1;                        /* a length that would wrap any sum */
        CHECK(hs_run(&c) == HIVE_ERR_FORMAT);
    }
}

static void build_m1(uint8_t *m, size_t *len, const uint8_t *name, size_t name_len,
                     uint8_t declared, const uint8_t *nonce) {
    m[0] = 'W';
    m[1] = 'H';
    m[2] = 1;
    m[3] = 1;
    m[4] = declared;
    memcpy(m + 5, name, name_len);
    memcpy(m + 5 + name_len, nonce, HIVE_NONCE_LEN);
    *len = 5 + name_len + HIVE_NONCE_LEN;
}

static void test_a_hello_that_is_not_a_hello_is_refused(void) {
    uint8_t m[160], z32[32] = {0};
    size_t n;
    hs_defaults(&c);
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);
    build_m1(m, &n, (const uint8_t *)"alpha", 5, 5, c.ni);
    m[2] = 2;                                           /* another protocol version */
    CHECK(hive_hs_responder_read_hello(&c.hr, m, n) == HIVE_ERR_FORMAT && hs_is_wiped(&c.hr));
    static const struct { const char *name; uint8_t declared; } BAD[] = {
        {"", 0}, {"Alpha", 5}, {"al pha", 6}, {"-alpha", 6}, {"alpha.", 6}, {"bravo", 5},
        {"a/b", 3}, {"abcdefghijklmnopqrstuvwxyz0123456", 33}, {"alpha", 4}, {"alpha", 6}};
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);
        build_m1(m, &n, (const uint8_t *)BAD[i].name, strlen(BAD[i].name), BAD[i].declared, c.ni);
        CHECK(hive_hs_responder_read_hello(&c.hr, m, n) == HIVE_ERR_FORMAT);
        CHECK(hive_hs_peer(&c.hr) == NULL);
    }
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);       /* an all-zero nonce */
    build_m1(m, &n, (const uint8_t *)"alpha", 5, 5, z32);
    CHECK(hive_hs_responder_read_hello(&c.hr, m, n) == HIVE_ERR_FORMAT);
    CHECK(hive_hs_start_responder(&c.hr, "bravo", c.nr) == HIVE_OK);       /* and the good one */
    build_m1(m, &n, (const uint8_t *)"alpha", 5, 5, c.ni);
    CHECK(hive_hs_responder_read_hello(&c.hr, m, n) == HIVE_OK);
}

static void test_a_second_message_with_no_nonce_is_refused(void) {
    static const uint8_t ZERO[32];
    uint8_t m2[HIVE_M2_LEN];
    hs_defaults(&c);
    CHECK(hs_run(&c) == HIVE_OK);
    memcpy(m2, c.m[1], sizeof m2);
    memcpy(m2 + 4, ZERO, 32);
    hs_defaults(&c);
    c.edit.msg = 2;
    c.edit.replace = m2;
    c.edit.len = sizeof m2;
    CHECK(hs_run(&c) == HIVE_ERR_FORMAT);
}

/* Random messages of the right shape are never accepted. */
static void test_random_proofs_never_pass(void) {
    uint32_t x = 12345;
    uint8_t m3[HIVE_M3_LEN];
    int accepted = 0;
    for (int round = 0; round < 300; round++) {
        hs_defaults(&c);
        c.nr[1] = (uint8_t)round;
        c.edit.msg = 3;
        c.edit.replace = m3;
        c.edit.len = sizeof m3;
        m3[0] = 'W';
        m3[1] = 'H';
        m3[2] = 1;
        m3[3] = 3;
        for (size_t i = 4; i < sizeof m3; i++) {
            x = x * 1103515245u + 12345u;
            m3[i] = (uint8_t)(x >> 16);
        }
        accepted += hs_run(&c) == HIVE_OK;
    }
    CHECK(accepted == 0);
}

/* Whatever the names, key lengths and nonces, both sides finish with mirrored keys. */
static void test_both_sides_agree_whatever_the_inputs(void) {
    static const char *const NAMES[] = {"a", "bravo", "z9.-8", "robot-arm.cell1", "x"};
    uint32_t x = 777;
    int done = 0;
    for (int round = 0; round < 200; round++) {
        hs_defaults(&c);
        c.id_i = NAMES[round % 5];
        c.id_r = c.peer_i = NAMES[(round + 1 + round / 5 % 4) % 5];
        c.len_i = c.len_r = WFS_HIVE_PSK_MIN + (size_t)(round % 49);
        for (size_t i = 0; i < WFS_HIVE_PSK_MAX; i++) {
            x = x * 1103515245u + 12345u;
            c.psk_i[i] = c.psk_r[i] = (uint8_t)(x >> 16);
        }
        for (size_t i = 0; i < HIVE_NONCE_LEN; i++) {
            x = x * 1103515245u + 12345u;
            c.ni[i] = (uint8_t)(x >> 16);
            c.nr[i] = (uint8_t)(x >> 8);
        }
        c.ni[0] |= 1;
        c.nr[0] |= 1;
        CHECK(hs_run(&c) == HIVE_OK);
        done++;
        CHECK(memcmp(c.si.k_send, c.sr.k_recv, 32) == 0);
        CHECK(memcmp(c.si.k_recv, c.sr.k_send, 32) == 0);
        CHECK(memcmp(c.si.k_send, c.si.k_recv, 32) != 0);
    }
    CHECK(done == 200);
}

int main(void) {
    test_a_wrong_key_is_refused_by_the_side_that_checks_first();
    test_the_name_the_initiator_expects_is_part_of_the_proof();
    test_a_proof_cannot_be_turned_round_into_the_other_role();
    test_an_old_third_message_does_not_open_a_new_conversation();
    test_a_copy_of_a_session_made_earlier_cannot_be_read_now();
    test_no_single_changed_bit_in_any_message_gets_through();
    test_every_wrong_length_is_a_format_error();
    test_a_hello_that_is_not_a_hello_is_refused();
    test_a_second_message_with_no_nonce_is_refused();
    test_random_proofs_never_pass();
    test_both_sides_agree_whatever_the_inputs();
    return UT_DONE();
}
