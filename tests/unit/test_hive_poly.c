// SOURCES: qnx/hive/poly1305.c qnx/hive/mem.c
/* tests/unit/test_hive_poly.c -- Poly1305 against RFC 8439: the worked example (2.5.2) and the
 * eleven vectors of Appendix A.3, which include the cases built to break a partial reduction (5
 * to 11) and the zero key (1) and zero r (2). The table was cut out of the RFC text by a script.
 * Then the same messages fed in pieces of every size, because the library buffers a short tail. */
#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/crypto.h"
#include "ut.h"

static size_t unhex(const char *h, uint8_t *out, size_t cap) {
    size_t n = strlen(h) / 2;
    if (n > cap) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        for (int k = 0; k < 2; k++) {
            char ch = h[2 * i + k];
            v = v * 16 + (unsigned)(ch >= 'a' ? ch - 'a' + 10 : ch >= 'A' ? ch - 'A' + 10 : ch - '0');
        }
        out[i] = (uint8_t)v;
    }
    return n;
}

typedef struct { const char *key, *msg, *tag; } poly_vec_t;

/* RFC 8439 A.3: key (r then s), message, tag */
static const poly_vec_t VECS[] = {
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "0000000000000000000000000000000000000000000000000000000000000000"
     "0000000000000000000000000000000000000000000000000000000000000000",
     "00000000000000000000000000000000"},
    {"0000000000000000000000000000000036e5f6b5c5e06070f0efca96227a863e",
     "416e79207375626d697373696f6e20746f20746865204945544620696e74656e"
     "6465642062792074686520436f6e7472696275746f7220666f72207075626c69"
     "636174696f6e20617320616c6c206f722070617274206f6620616e2049455446"
     "20496e7465726e65742d4472616674206f722052464320616e6420616e792073"
     "746174656d656e74206d6164652077697468696e2074686520636f6e74657874"
     "206f6620616e204945544620616374697669747920697320636f6e7369646572"
     "656420616e20224945544620436f6e747269627574696f6e222e205375636820"
     "73746174656d656e747320696e636c756465206f72616c2073746174656d656e"
     "747320696e20494554462073657373696f6e732c2061732077656c6c20617320"
     "7772697474656e20616e6420656c656374726f6e696320636f6d6d756e696361"
     "74696f6e73206d61646520617420616e792074696d65206f7220706c6163652c"
     "207768696368206172652061646472657373656420746f",
     "36e5f6b5c5e06070f0efca96227a863e"},
    {"36e5f6b5c5e06070f0efca96227a863e00000000000000000000000000000000",
     "416e79207375626d697373696f6e20746f20746865204945544620696e74656e"
     "6465642062792074686520436f6e7472696275746f7220666f72207075626c69"
     "636174696f6e20617320616c6c206f722070617274206f6620616e2049455446"
     "20496e7465726e65742d4472616674206f722052464320616e6420616e792073"
     "746174656d656e74206d6164652077697468696e2074686520636f6e74657874"
     "206f6620616e204945544620616374697669747920697320636f6e7369646572"
     "656420616e20224945544620436f6e747269627574696f6e222e205375636820"
     "73746174656d656e747320696e636c756465206f72616c2073746174656d656e"
     "747320696e20494554462073657373696f6e732c2061732077656c6c20617320"
     "7772697474656e20616e6420656c656374726f6e696320636f6d6d756e696361"
     "74696f6e73206d61646520617420616e792074696d65206f7220706c6163652c"
     "207768696368206172652061646472657373656420746f",
     "f3477e7cd95417af89a6b8794c310cf0"},
    {"1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "2754776173206272696c6c69672c20616e642074686520736c6974687920746f"
     "7665730a446964206779726520616e642067696d626c6520696e207468652077"
     "6162653a0a416c6c206d696d737920776572652074686520626f726f676f7665"
     "732c0a416e6420746865206d6f6d65207261746873206f757467726162652e",
     "4541669a7eaaee61e708dc7cbcc5eb62"},
    {"0200000000000000000000000000000000000000000000000000000000000000",
     "ffffffffffffffffffffffffffffffff",
     "03000000000000000000000000000000"},
    {"02000000000000000000000000000000ffffffffffffffffffffffffffffffff",
     "02000000000000000000000000000000",
     "03000000000000000000000000000000"},
    {"0100000000000000000000000000000000000000000000000000000000000000",
     "fffffffffffffffffffffffffffffffff0ffffffffffffffffffffffffffffff"
     "11000000000000000000000000000000",
     "05000000000000000000000000000000"},
    {"0100000000000000000000000000000000000000000000000000000000000000",
     "fffffffffffffffffffffffffffffffffbfefefefefefefefefefefefefefefe"
     "01010101010101010101010101010101",
     "00000000000000000000000000000000"},
    {"0200000000000000000000000000000000000000000000000000000000000000",
     "fdffffffffffffffffffffffffffffff",
     "faffffffffffffffffffffffffffffff"},
    {"0100000000000000040000000000000000000000000000000000000000000000",
     "e33594d7505e43b900000000000000003394d7505e4379cd0100000000000000"
     "0000000000000000000000000000000001000000000000000000000000000000",
     "14000000000000005500000000000000"},
    {"0100000000000000040000000000000000000000000000000000000000000000",
     "e33594d7505e43b900000000000000003394d7505e4379cd0100000000000000"
     "00000000000000000000000000000000",
     "13000000000000000000000000000000"},
};

#define N(a) (sizeof(a) / sizeof((a)[0]))
#define BUF 512

static void mac_in_pieces(const uint8_t key[32], const uint8_t *msg, size_t n, size_t piece,
                          uint8_t tag[16]) {
    poly1305_ctx_t c;
    poly1305_init(&c, key);
    for (size_t off = 0; off < n; off += piece) {
        poly1305_update(&c, msg + off, n - off < piece ? n - off : piece);
    }
    poly1305_final(&c, tag);
}

static void test_appendix_a3(void) {
    for (size_t i = 0; i < N(VECS); i++) {
        uint8_t key[32], msg[BUF], want[16], got[16];
        size_t n = unhex(VECS[i].msg, msg, sizeof msg);
        CHECK(unhex(VECS[i].key, key, sizeof key) == 32);
        CHECK(unhex(VECS[i].tag, want, sizeof want) == 16);
        mac_in_pieces(key, msg, n, n > 0 ? n : 1, got);
        CHECK(memcmp(got, want, 16) == 0);
        /* the same message, fed 1, 3, 15, 16, 17 and 64 bytes at a time */
        static const size_t PIECES[] = {1, 3, 15, 16, 17, 64};
        for (size_t p = 0; p < N(PIECES); p++) {
            mac_in_pieces(key, msg, n, PIECES[p], got);
            CHECK(memcmp(got, want, 16) == 0);
        }
    }
    CHECK(N(VECS) == 11);
}

static void test_rfc_2_5_2_example(void) {
    uint8_t key[32], msg[64], want[16], got[16];
    size_t n;
    CHECK(unhex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", key, sizeof key) == 32);
    n = unhex("43727970746f6772617068696320466f72756d2052657365617263682047726f"
        "7570", msg, sizeof msg);
    CHECK(n == 34);
    CHECK(unhex("a8061dc1305136c6c22b8baf0c0127a9", want, sizeof want) == 16);
    mac_in_pieces(key, msg, n, n, got);
    CHECK(memcmp(got, want, 16) == 0);
}

static void test_every_split_point_gives_one_answer(void) {
    uint8_t key[32], msg[200], whole[16], got[16];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)(i * 11 + 5);
    }
    for (int i = 0; i < 200; i++) {
        msg[i] = (uint8_t)(i * 3 + 1);
    }
    mac_in_pieces(key, msg, 200, 200, whole);
    for (size_t cut = 0; cut <= 200; cut++) {          /* two updates, split anywhere */
        poly1305_ctx_t c;
        poly1305_init(&c, key);
        poly1305_update(&c, msg, cut);
        poly1305_update(&c, msg + cut, 200 - cut);
        poly1305_final(&c, got);
        CHECK(memcmp(got, whole, 16) == 0);
    }
    for (size_t n = 0; n <= 40; n++) {                 /* every length, 0 to 40, differs from the next */
        uint8_t a[16], b[16];
        mac_in_pieces(key, msg, n, n > 0 ? n : 1, a);
        mac_in_pieces(key, msg, n + 1, n + 1, b);
        CHECK(memcmp(a, b, 16) != 0);
    }
}

static void test_final_wipes_the_context(void) {
    uint8_t key[32] = {9, 8, 7}, tag[16], zero[sizeof(poly1305_ctx_t)] = {0};
    poly1305_ctx_t c;
    poly1305_init(&c, key);
    poly1305_update(&c, "abc", 3);
    poly1305_final(&c, tag);
    CHECK(memcmp(&c, zero, sizeof c) == 0);            /* no key material left behind */
}

int main(void) {
    test_appendix_a3();
    test_rfc_2_5_2_example();
    test_every_split_point_gives_one_answer();
    test_final_wipes_the_context();
    return UT_DONE();
}
