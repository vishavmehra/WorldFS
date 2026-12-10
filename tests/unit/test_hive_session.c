// SOURCES: qnx/hive/session.c qnx/hive/aead.c qnx/hive/chacha20.c qnx/hive/poly1305.c qnx/hive/mem.c
/* tests/unit/test_hive_session.c -- the record layer (qnx/hive/session.c): a record is one AEAD
 * message whose nonce is a counter and whose associated data is the length header, so anything an
 * attacker can do to the stream (flip, cut, repeat, swap, drop, reflect) kills the session, and a
 * clean close is told from a cut connection. The sessions here are built by hand with known keys;
 * the handshake that makes them is in test_hive_handshake.c. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/hive.h"
#include "ut.h"

#define U8(s) ((const uint8_t *)(s))
#define KEY_A 0x11
#define KEY_B 0x22

/* Two ends of one link: what a sends, b receives, and the other way round. */
static void pair(hive_session_t *a, hive_session_t *b) {
    memset(a, 0, sizeof *a);
    memset(b, 0, sizeof *b);
    memset(a->k_send, KEY_A, 32);
    memset(a->k_recv, KEY_B, 32);
    memset(b->k_send, KEY_B, 32);
    memset(b->k_recv, KEY_A, 32);
    a->limit = b->limit = WFS_HIVE_RECORD_LIMIT;
    a->state = b->state = HIVE_S_OPEN;
}

static int seal(hive_session_t *s, uint8_t kind, const void *p, size_t n, uint8_t *frame,
                size_t *fn) {
    return hive_seal(s, kind, p, n, frame, HIVE_FRAME_MAX, fn);
}

/* Takes the frame as a transport would give it back: the body after the two length bytes. */
static int open_frame(hive_session_t *s, uint8_t *frame, size_t fn, uint8_t *kind, uint8_t **p,
                      size_t *n) {
    return hive_open(s, frame + 2, fn - 2, kind, p, n);
}

static void test_a_record_round_trips_at_every_interesting_length(void) {
    static const size_t LENS[] = {0, 1, 15, 16, 17, 63, 64, 65, 1000, WFS_HIVE_PAYLOAD_MAX};
    hive_session_t a, b;
    uint8_t payload[WFS_HIVE_PAYLOAD_MAX], frame[HIVE_FRAME_MAX], kind;
    uint8_t *got;
    size_t fn, n;
    pair(&a, &b);
    for (size_t i = 0; i < WFS_HIVE_PAYLOAD_MAX; i++) {
        payload[i] = (uint8_t)(i * 7 + 3);
    }
    for (size_t i = 0; i < sizeof LENS / sizeof LENS[0]; i++) {
        CHECK(seal(&a, HIVE_KIND_DATA, payload, LENS[i], frame, &fn) == HIVE_OK);
        CHECK(fn == LENS[i] + 19);                                  /* 2 length + 1 kind + 16 tag */
        CHECK(((size_t)frame[0] << 8 | frame[1]) == LENS[i] + 17);
        CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_OK);
        CHECK(kind == HIVE_KIND_DATA && n == LENS[i] && memcmp(got, payload, n) == 0);
        CHECK(got == frame + 3);                                     /* opened in place */
    }
    CHECK(a.n_send == 10 && b.n_recv == 10 && a.n_recv == 0 && b.n_send == 0);
    CHECK(seal(&b, HIVE_KIND_DATA, "back", 4, frame, &fn) == HIVE_OK);           /* the other way */
    CHECK(open_frame(&a, frame, fn, &kind, &got, &n) == HIVE_OK && n == 4);
    CHECK(memcmp(got, "back", 4) == 0);
}

/* The record is exactly AEAD(key, 0000 || counter, aad = length, kind || payload): the layout the
 * header promises, checked with the RFC-tested AEAD called by hand. */
static void test_the_record_is_the_documented_aead_message(void) {
    hive_session_t a, b;
    uint8_t frame[64], want[64], plain[5] = {HIVE_KIND_DATA, 'h', 'e', 'l', 'p'}, nonce[12] = {0};
    size_t fn;
    pair(&a, &b);
    a.limit = ~(uint64_t)0;                                        /* the limit is not under test */
    for (int k = 0; k < 3; k++) {
        a.n_send = (uint64_t)k * 0x0101010101010101ull;           /* counters that use every byte */
        for (int i = 0; i < 8; i++) {
            nonce[4 + i] = (uint8_t)(a.n_send >> (56 - 8 * i));
        }
        CHECK(seal(&a, HIVE_KIND_DATA, "help", 4, frame, &fn) == HIVE_OK);
        want[0] = 0;
        want[1] = 21;
        CHECK(hive_aead_seal(a.k_send, nonce, want, 2, plain, 5, want + 2) == HIVE_OK);
        CHECK(fn == 23 && memcmp(frame, want, 23) == 0);
    }
}

static void test_any_flipped_bit_kills_the_session(void) {
    hive_session_t a, b;
    uint8_t frame[64], work[64], kind, *got, zero[32] = {0};
    size_t fn, n;
    pair(&a, &b);
    CHECK(seal(&a, HIVE_KIND_DATA, "unlock the arm", 14, frame, &fn) == HIVE_OK);
    for (size_t i = 2; i < fn; i++) {                                  /* every bit of the body */
        for (int bit = 0; bit < 8; bit++) {
            pair(&a, &b);
            memcpy(work, frame, fn);
            work[i] ^= (uint8_t)(1u << bit);
            CHECK(open_frame(&b, work, fn, &kind, &got, &n) == HIVE_ERR_AUTH);
            CHECK(b.state == HIVE_S_DEAD);
            CHECK(memcmp(b.k_recv, zero, 32) == 0 && memcmp(b.k_send, zero, 32) == 0);   /* wiped */
        }
    }
    pair(&a, &b);
    CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_OK);    /* the untouched one is fine */
    CHECK(seal(&b, HIVE_KIND_DATA, "x", 1, work, &n) == HIVE_OK);
}

static void test_the_length_is_authenticated(void) {
    hive_session_t a, b;
    uint8_t frame[64], kind, *got;
    size_t fn, n;
    pair(&a, &b);
    CHECK(seal(&a, HIVE_KIND_DATA, "twelve bytes", 12, frame, &fn) == HIVE_OK);
    CHECK(hive_open(&b, frame + 2, fn - 3, &kind, &got, &n) == HIVE_ERR_AUTH);  /* body cut short */
    pair(&a, &b);
    CHECK(seal(&a, HIVE_KIND_DATA, "twelve bytes", 12, frame, &fn) == HIVE_OK);
    frame[fn] = 0;                                                       /* one byte too many */
    CHECK(hive_open(&b, frame + 2, fn - 1, &kind, &got, &n) == HIVE_ERR_AUTH);
    /* The length is the associated data: the same key, nonce and plaintext sealed under another
     * length field is a different message, even though every ciphertext byte could match. */
    pair(&a, &b);
    {
        uint8_t nonce[12] = {0}, aad[2] = {0, 0}, body[17 + 1 + 12];
        uint8_t pt[13] = {HIVE_KIND_DATA, 't', 'w', 'e', 'l', 'v', 'e', ' ', 'b', 'y',
                          't', 'e', 's'};
        CHECK(hive_aead_seal(a.k_send, nonce, aad, 2, pt, 13, body) == HIVE_OK);
        CHECK(hive_open(&b, body, 29, &kind, &got, &n) == HIVE_ERR_AUTH);
        pair(&a, &b);
        aad[1] = 29;                                                     /* the true length */
        CHECK(hive_aead_seal(a.k_send, nonce, aad, 2, pt, 13, body) == HIVE_OK);
        CHECK(hive_open(&b, body, 29, &kind, &got, &n) == HIVE_OK && n == 12);
    }
}

/* Opens a copy, so the same wire bytes can be offered to more than one session. */
static int open_copy(hive_session_t *s, const uint8_t *frame, size_t fn, uint8_t *kind, uint8_t **p,
                     size_t *n) {
    static uint8_t scratch[HIVE_FRAME_MAX];
    memcpy(scratch, frame, fn);
    return hive_open(s, scratch + 2, fn - 2, kind, p, n);
}

static void test_a_repeated_dropped_or_reordered_record_is_refused(void) {
    hive_session_t a, b;
    uint8_t f0[64], f1[64], kind, *got;
    size_t n0, n1, n;
    pair(&a, &b);
    CHECK(seal(&a, HIVE_KIND_DATA, "one", 3, f0, &n0) == HIVE_OK);
    CHECK(seal(&a, HIVE_KIND_DATA, "two", 3, f1, &n1) == HIVE_OK);
    pair(&a, &b);                                                        /* in order is fine */
    CHECK(open_copy(&b, f0, n0, &kind, &got, &n) == HIVE_OK && memcmp(got, "one", 3) == 0);
    CHECK(open_copy(&b, f1, n1, &kind, &got, &n) == HIVE_OK && memcmp(got, "two", 3) == 0);
    pair(&a, &b);                                                        /* replay at once */
    CHECK(open_copy(&b, f0, n0, &kind, &got, &n) == HIVE_OK);
    CHECK(open_copy(&b, f0, n0, &kind, &got, &n) == HIVE_ERR_AUTH);
    CHECK(b.state == HIVE_S_DEAD);
    CHECK(open_copy(&b, f1, n1, &kind, &got, &n) == HIVE_ERR_STATE);    /* and nothing more works */
    pair(&a, &b);                                                        /* replay after progress */
    CHECK(open_copy(&b, f0, n0, &kind, &got, &n) == HIVE_OK);
    CHECK(open_copy(&b, f1, n1, &kind, &got, &n) == HIVE_OK);
    CHECK(open_copy(&b, f0, n0, &kind, &got, &n) == HIVE_ERR_AUTH);
    pair(&a, &b);                                                        /* swapped */
    CHECK(open_copy(&b, f1, n1, &kind, &got, &n) == HIVE_ERR_AUTH);
    pair(&a, &b);                                                        /* one gone missing */
    CHECK(open_copy(&b, f1, n1, &kind, &got, &n) == HIVE_ERR_AUTH);
    CHECK(b.state == HIVE_S_DEAD);
}

static void test_a_record_reflected_back_to_its_sender_is_refused(void) {
    hive_session_t a, b;
    uint8_t frame[64], kind, *got;
    size_t fn, n;
    pair(&a, &b);
    CHECK(seal(&a, HIVE_KIND_DATA, "mine", 4, frame, &fn) == HIVE_OK);
    /* the keys differ by direction */
    CHECK(open_frame(&a, frame, fn, &kind, &got, &n) == HIVE_ERR_AUTH);
}

static void test_close_is_a_record_and_nothing_follows_it(void) {
    hive_session_t a, b;
    uint8_t frame[64], later[64], kind, *got;
    size_t fn, ln, n;
    pair(&a, &b);
    /* a close has no payload */
    CHECK(seal(&a, HIVE_KIND_CLOSE, "x", 1, frame, &fn) == HIVE_ERR_ARG);
    CHECK(seal(&a, HIVE_KIND_CLOSE, NULL, 0, frame, &fn) == HIVE_OK);
    CHECK(fn == 19 && a.sent_close == 1);
    CHECK(seal(&a, HIVE_KIND_DATA, "after", 5, later, &ln) == HIVE_ERR_STATE);   /* said goodbye */
    CHECK(seal(&a, HIVE_KIND_CLOSE, NULL, 0, later, &ln) == HIVE_ERR_STATE);
    CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_OK);
    CHECK(kind == HIVE_KIND_CLOSE && n == 0 && b.state == HIVE_S_CLOSED);
    CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_ERR_STATE);    /* nothing more comes */
    /* The peer's close ends what we hear, not what we say: we answer, then close in our turn. */
    CHECK(seal(&b, HIVE_KIND_DATA, "still", 5, later, &ln) == HIVE_OK);
    CHECK(open_frame(&a, later, ln, &kind, &got, &n) == HIVE_OK && n == 5);
    CHECK(seal(&b, HIVE_KIND_CLOSE, NULL, 0, later, &ln) == HIVE_OK);
    CHECK(open_frame(&a, later, ln, &kind, &got, &n) == HIVE_OK && kind == HIVE_KIND_CLOSE);
    CHECK(a.state == HIVE_S_CLOSED && b.state == HIVE_S_CLOSED && a.sent_close && b.sent_close);
}

/* An authentic record of a kind we never send, or a close with a payload, is still refused. */
static void test_an_authentic_record_of_an_unknown_shape_is_refused(void) {
    hive_session_t a, b;
    uint8_t frame[64], kind, *got, nonce[12] = {0};
    uint8_t odd[3][4] = {{2, 'x', 0, 0}, {HIVE_KIND_CLOSE, 'x', 0, 0}, {255, 0, 0, 0}};
    size_t lens[3] = {2, 2, 1}, n;
    for (int i = 0; i < 3; i++) {
        pair(&a, &b);
        frame[0] = 0;
        frame[1] = (uint8_t)(lens[i] + 16);
        CHECK(hive_aead_seal(a.k_send, nonce, frame, 2, odd[i], lens[i], frame + 2) == HIVE_OK);
        CHECK(open_frame(&b, frame, 2 + lens[i] + 16, &kind, &got, &n) == HIVE_ERR_FORMAT);
        CHECK(b.state == HIVE_S_DEAD);
    }
}

static void test_the_record_limit_is_enforced_both_ways(void) {
    hive_session_t a, b;
    uint8_t frame[64], kind, *got;
    size_t fn, n;
    pair(&a, &b);
    a.limit = b.limit = 3;
    for (int i = 0; i < 3; i++) {
        CHECK(seal(&a, HIVE_KIND_DATA, "r", 1, frame, &fn) == HIVE_OK);
        CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_OK);
    }
    /* shake hands again */
    CHECK(seal(&a, HIVE_KIND_DATA, "r", 1, frame, &fn) == HIVE_ERR_EXHAUSTED);
    a.limit = 4;                                                            /* a peer that cheats */
    CHECK(seal(&a, HIVE_KIND_DATA, "r", 1, frame, &fn) == HIVE_OK);
    CHECK(open_frame(&b, frame, fn, &kind, &got, &n) == HIVE_ERR_EXHAUSTED);
    CHECK(b.state == HIVE_S_DEAD);
}

static void test_arguments_and_buffer_sizes(void) {
    hive_session_t a, b;
    uint8_t frame[64], big[WFS_HIVE_PAYLOAD_MAX + 1] = {0}, kind, *got, outbuf[HIVE_FRAME_MAX + 8];
    size_t fn, n;
    pair(&a, &b);
    /* needs 22 */
    CHECK(hive_seal(&a, HIVE_KIND_DATA, U8("abc"), 3, frame, 21, &fn) == HIVE_ERR_SHORT);
    CHECK(hive_seal(&a, HIVE_KIND_DATA, U8("abc"), 3, frame, 22, &fn) == HIVE_OK);
    CHECK(a.n_send == 1);                                      /* the refused call used no number */
    CHECK(hive_seal(&a, HIVE_KIND_DATA, big, WFS_HIVE_PAYLOAD_MAX + 1, outbuf, sizeof outbuf, &fn)
          == HIVE_ERR_ARG);
    CHECK(hive_seal(&a, HIVE_KIND_DATA, big, WFS_HIVE_PAYLOAD_MAX, outbuf, sizeof outbuf,
                    &fn) == HIVE_OK);
    /* no such kind */
    CHECK(hive_seal(&a, 2, U8("x"), 1, frame, sizeof frame, &fn) == HIVE_ERR_ARG);
    CHECK(hive_seal(NULL, HIVE_KIND_DATA, U8("x"), 1, frame, sizeof frame, &fn) == HIVE_ERR_ARG);
    CHECK(hive_seal(&a, HIVE_KIND_DATA, NULL, 1, frame, sizeof frame, &fn) == HIVE_ERR_ARG);
    CHECK(hive_seal(&a, HIVE_KIND_DATA, U8("x"), 1, NULL, 64, &fn) == HIVE_ERR_ARG);
    CHECK(hive_seal(&a, HIVE_KIND_DATA, U8("x"), 1, frame, 64, NULL) == HIVE_ERR_ARG);
    CHECK(hive_open(NULL, frame, 20, &kind, &got, &n) == HIVE_ERR_ARG);
    CHECK(hive_open(&b, NULL, 20, &kind, &got, &n) == HIVE_ERR_ARG);
    CHECK(hive_open(&b, frame, 20, NULL, &got, &n) == HIVE_ERR_ARG);
    CHECK(hive_open(&b, frame, 20, &kind, NULL, &n) == HIVE_ERR_ARG);
    CHECK(hive_open(&b, frame, 20, &kind, &got, NULL) == HIVE_ERR_ARG);
    CHECK(b.state == HIVE_S_OPEN);                             /* bad arguments are not an attack */
    /* shorter than kind + tag */
    CHECK(hive_open(&b, frame, 16, &kind, &got, &n) == HIVE_ERR_FORMAT);
    CHECK(b.state == HIVE_S_DEAD);
    pair(&a, &b);
    CHECK(hive_open(&b, outbuf, HIVE_BODY_MAX + 1, &kind, &got, &n) == HIVE_ERR_FORMAT);
}

static void test_a_session_that_never_opened_or_was_wiped_does_nothing(void) {
    hive_session_t a, b, zero;
    uint8_t frame[64], kind, *got;
    size_t fn, n;
    memset(&zero, 0, sizeof zero);
    CHECK(seal(&zero, HIVE_KIND_DATA, "x", 1, frame, &fn) == HIVE_ERR_STATE);
    CHECK(open_frame(&zero, frame, 30, &kind, &got, &n) == HIVE_ERR_STATE);
    pair(&a, &b);
    hive_session_wipe(&a);
    CHECK(memcmp(&a, &zero, sizeof a) == 0);
    CHECK(seal(&a, HIVE_KIND_DATA, "x", 1, frame, &fn) == HIVE_ERR_STATE);
}

int main(void) {
    test_a_record_round_trips_at_every_interesting_length();
    test_the_record_is_the_documented_aead_message();
    test_any_flipped_bit_kills_the_session();
    test_the_length_is_authenticated();
    test_a_repeated_dropped_or_reordered_record_is_refused();
    test_a_record_reflected_back_to_its_sender_is_refused();
    test_close_is_a_record_and_nothing_follows_it();
    test_an_authentic_record_of_an_unknown_shape_is_refused();
    test_the_record_limit_is_enforced_both_ways();
    test_arguments_and_buffer_sizes();
    test_a_session_that_never_opened_or_was_wiped_does_nothing();
    return UT_DONE();
}
