// SOURCES: qnx/hive/chacha20.c qnx/hive/mem.c
/* tests/unit/test_hive_chacha.c -- ChaCha20 against RFC 8439: the block function (2.3.2), the cipher
 * (2.4.2), the Poly1305 key generation (2.6.2) and Appendix A.1, A.2 and A.4. The tables below were
 * cut out of the RFC text by a script, not typed. Then the edges: in place, in pieces, an empty
 * message, null arguments, and the counter that may not wrap. */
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

#define BUF 512

typedef struct { const char *key, *nonce; uint32_t ctr; const char *ks; } block_vec_t;
typedef struct { const char *key, *nonce; uint32_t ctr; const char *pt, *ct; } stream_vec_t;
typedef struct { const char *key, *nonce, *otk; } keygen_vec_t;

/* RFC 8439 A.1 */
static const block_vec_t BLOCKS[] = {
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 0u,
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"
     "da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"},
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 1u,
     "9f07e7be5551387a98ba977c732d080dcb0f29a048e3656912c6533e32ee7aed"
     "29b721769ce64e43d57133b074d839d531ed1f28510afb45ace10a1f4b794d6f"},
    {"0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000000", 1u,
     "3aeb5224ecf849929b9d828db1ced4dd832025e8018b8160b82284f3c949aa5a"
     "8eca00bbb4a73bdad192b5c42f73f2fd4e273644c8b36125a64addeb006c13a0"},
    {"00ff000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 2u,
     "72d54dfbf12ec44b362692df94137f328fea8da73990265ec1bbbea1ae9af0ca"
     "13b25aa26cb4a648cb9b9d1be65b2c0924a66c54d545ec1b7374f4872e99f096"},
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000002", 0u,
     "c2c64d378cd536374ae204b9ef933fcd1a8b2288b3dfa49672ab765b54ee27c7"
     "8a970e0e955c14f3a88e741b97c286f75f8fc299e8148362fa198a39531bed6d"},
};

/* RFC 8439 A.2 */
static const stream_vec_t STREAMS[] = {
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 0u,
     "0000000000000000000000000000000000000000000000000000000000000000"
     "0000000000000000000000000000000000000000000000000000000000000000",
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"
     "da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"},
    {"0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000002", 1u,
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
     "a3fbf07df3fa2fde4f376ca23e82737041605d9f4f4f57bd8cff2c1d4b7955ec"
     "2a97948bd3722915c8f3d337f7d370050e9e96d647b7c39f56e031ca5eb6250d"
     "4042e02785ececfa4b4bb5e8ead0440e20b6e8db09d881a7c6132f420e527950"
     "42bdfa7773d8a9051447b3291ce1411c680465552aa6c405b7764d5e87bea85a"
     "d00f8449ed8f72d0d662ab052691ca66424bc86d2df80ea41f43abf937d3259d"
     "c4b2d0dfb48a6c9139ddd7f76966e928e635553ba76c5c879d7b35d49eb2e62b"
     "0871cdac638939e25e8a1e0ef9d5280fa8ca328b351c3c765989cbcf3daa8b6c"
     "cc3aaf9f3979c92b3720fc88dc95ed84a1be059c6499b9fda236e7e818b04b0b"
     "c39c1e876b193bfe5569753f88128cc08aaa9b63d1a16f80ef2554d7189c411f"
     "5869ca52c5b83fa36ff216b9c1d30062bebcfd2dc5bce0911934fda79a86f6e6"
     "98ced759c3ff9b6477338f3da4f9cd8514ea9982ccafb341b2384dd902f3d1ab"
     "7ac61dd29c6f21ba5b862f3730e37cfdc4fd806c22f221"},
    {"1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "000000000000000000000002", 42u,
     "2754776173206272696c6c69672c20616e642074686520736c6974687920746f"
     "7665730a446964206779726520616e642067696d626c6520696e207468652077"
     "6162653a0a416c6c206d696d737920776572652074686520626f726f676f7665"
     "732c0a416e6420746865206d6f6d65207261746873206f757467726162652e",
     "62e6347f95ed87a45ffae7426f27a1df5fb69110044c0d73118effa95b01e5cf"
     "166d3df2d721caf9b21e5fb14c616871fd84c54f9d65b283196c7fe4f60553eb"
     "f39c6402c42234e32a356b3e764312a61a5532055716ead6962568f87d3f3f77"
     "04c6a8d1bcd1bf4d50d6154b6da731b187b58dfd728afa36757a797ac188d1"},
};

/* RFC 8439 A.4 */
static const keygen_vec_t KEYGENS[] = {
    {"0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000",
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"},
    {"0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000002",
     "ecfa254f845f647473d3cb140da9e87606cb33066c447b87bc2666dde3fbb739"},
    {"1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "000000000000000000000002",
     "965e3bc6f9ec7ed9560808f4d229f94b137ff275ca9b3fcbdd59deaad23310ae"},
};

#define N(a) (sizeof(a) / sizeof((a)[0]))

static void test_block_vectors(void) {
    for (size_t i = 0; i < N(BLOCKS); i++) {
        uint8_t key[32], nonce[12], want[64], got[64];
        CHECK(unhex(BLOCKS[i].key, key, sizeof key) == 32);
        CHECK(unhex(BLOCKS[i].nonce, nonce, sizeof nonce) == 12);
        CHECK(unhex(BLOCKS[i].ks, want, sizeof want) == 64);
        chacha20_block(key, BLOCKS[i].ctr, nonce, got);
        CHECK(memcmp(got, want, 64) == 0);
    }
}

static void test_rfc_2_3_2_block(void) {
    uint8_t key[32], nonce[12], want[64], got[64];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)i;
    }
    unhex("000000090000004a00000000", nonce, sizeof nonce);   /* RFC 8439 2.3.2: Nonce */
    CHECK(unhex("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e", want, 64) == 64);
    chacha20_block(key, 1, nonce, got);
    CHECK(memcmp(got, want, 64) == 0);
}

static void test_stream_vectors(void) {
    for (size_t i = 0; i < N(STREAMS); i++) {
        uint8_t key[32], nonce[12], pt[BUF], ct[BUF], got[BUF];
        size_t n = unhex(STREAMS[i].pt, pt, sizeof pt);
        CHECK(unhex(STREAMS[i].key, key, sizeof key) == 32);
        CHECK(unhex(STREAMS[i].nonce, nonce, sizeof nonce) == 12);
        CHECK(n > 0 && unhex(STREAMS[i].ct, ct, sizeof ct) == n);
        CHECK(chacha20_xor(key, STREAMS[i].ctr, nonce, pt, got, n) == HIVE_OK);
        CHECK(memcmp(got, ct, n) == 0);
        CHECK(chacha20_xor(key, STREAMS[i].ctr, nonce, ct, got, n) == HIVE_OK);   /* and back */
        CHECK(memcmp(got, pt, n) == 0);
        memcpy(got, pt, n);                                                       /* in place */
        CHECK(chacha20_xor(key, STREAMS[i].ctr, nonce, got, got, n) == HIVE_OK);
        CHECK(memcmp(got, ct, n) == 0);
    }
}

static void test_rfc_2_4_2_sunscreen(void) {
    uint8_t key[32], nonce[12], pt[128], ct[128], got[128];
    size_t n;
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)i;
    }
    unhex("000000000000004a00000000", nonce, sizeof nonce);
    n = unhex("4c616469657320616e642047656e746c656d656e206f662074686520636c6173"
            "73206f66202739393a204966204920636f756c64206f6666657220796f75206f"
            "6e6c79206f6e652074697020666f7220746865206675747572652c2073756e73"
            "637265656e20776f756c642062652069742e", pt, sizeof pt);
    CHECK(n == 114);
    CHECK(unhex("6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b"
            "f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
            "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
            "5af90bbf74a35be6b40b8eedf2785e42874d", ct, sizeof ct) == n);
    CHECK(chacha20_xor(key, 1, nonce, pt, got, n) == HIVE_OK);
    CHECK(memcmp(got, ct, n) == 0);
}

static void test_poly_key_generation(void) {
    uint8_t key[32], nonce[12], want[64], block[64];
    CHECK(unhex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key, 32) == 32);
    CHECK(unhex("000000000001020304050607", nonce, 12) == 12);                /* RFC 8439 2.6.2 */
    CHECK(unhex("8ad5a08b905f81cc815040274ab29471a833b637e3fd0da508dbb8e2fdd1a646", want, 32) == 32);
    chacha20_block(key, 0, nonce, block);
    CHECK(memcmp(block, want, 32) == 0);
    for (size_t i = 0; i < N(KEYGENS); i++) {                                  /* A.4 */
        uint8_t k[32], n12[12], otk[32];
        CHECK(unhex(KEYGENS[i].key, k, 32) == 32);
        CHECK(unhex(KEYGENS[i].nonce, n12, 12) == 12);
        CHECK(unhex(KEYGENS[i].otk, otk, 32) == 32);
        chacha20_block(k, 0, n12, block);
        CHECK(memcmp(block, otk, 32) == 0);
    }
}

static void test_pieces_and_edges(void) {
    uint8_t key[32], nonce[12], in[300], whole[300], parts[300];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)(i * 7 + 1);
    }
    for (int i = 0; i < 12; i++) {
        nonce[i] = (uint8_t)(i + 3);
    }
    for (int i = 0; i < 300; i++) {
        in[i] = (uint8_t)(i * 5);
    }
    CHECK(chacha20_xor(key, 9, nonce, in, whole, 300) == HIVE_OK);
    /* the same stream cut at a block boundary: 128 bytes from block 9, then the rest from block 11 */
    CHECK(chacha20_xor(key, 9, nonce, in, parts, 128) == HIVE_OK);
    CHECK(chacha20_xor(key, 11, nonce, in + 128, parts + 128, 172) == HIVE_OK);
    CHECK(memcmp(whole, parts, 300) == 0);
    /* every length from 0 to 130 gives the prefix of the long stream */
    for (size_t n = 0; n <= 130; n++) {
        uint8_t cut[300];
        memset(cut, 0xaa, sizeof cut);
        CHECK(chacha20_xor(key, 9, nonce, in, cut, n) == HIVE_OK);
        CHECK(memcmp(cut, whole, n) == 0);
        CHECK(cut[n] == 0xaa);                                  /* nothing written past the end */
    }
    CHECK(chacha20_xor(key, 0, nonce, NULL, NULL, 0) == HIVE_OK);   /* empty: no buffer needed */
}

static void test_bad_arguments_and_the_counter_limit(void) {
    uint8_t key[32] = {1}, nonce[12] = {2}, in[130] = {0}, out[130];
    CHECK(chacha20_xor(NULL, 0, nonce, in, out, 4) == HIVE_ERR_ARG);
    CHECK(chacha20_xor(key, 0, NULL, in, out, 4) == HIVE_ERR_ARG);
    CHECK(chacha20_xor(key, 0, nonce, NULL, out, 4) == HIVE_ERR_ARG);
    CHECK(chacha20_xor(key, 0, nonce, in, NULL, 4) == HIVE_ERR_ARG);
    /* blocks 2^32-1 only: one block fits, two would wrap to block 0 */
    CHECK(chacha20_xor(key, 0xffffffffu, nonce, in, out, 64) == HIVE_OK);
    CHECK(chacha20_xor(key, 0xffffffffu, nonce, in, out, 65) == HIVE_ERR_ARG);
    CHECK(chacha20_xor(key, 0xfffffffeu, nonce, in, out, 128) == HIVE_OK);
    CHECK(chacha20_xor(key, 0xfffffffeu, nonce, in, out, 129) == HIVE_ERR_ARG);
}

int main(void) {
    test_block_vectors();
    test_rfc_2_3_2_block();
    test_stream_vectors();
    test_rfc_2_4_2_sunscreen();
    test_poly_key_generation();
    test_pieces_and_edges();
    test_bad_arguments_and_the_counter_limit();
    return UT_DONE();
}
