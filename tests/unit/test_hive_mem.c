// SOURCES: qnx/hive/mem.c
/* tests/unit/test_hive_mem.c -- hive_wipe and hive_ct_equal (qnx/hive/mem.c). */
#include <stdint.h>
#include <string.h>

#include "../../qnx/hive/crypto.h"
#include "ut.h"

static void test_wipe_clears_exactly_n_bytes(void) {
    uint8_t buf[40];
    memset(buf, 0xff, sizeof buf);
    hive_wipe(buf + 4, 32);
    for (size_t i = 0; i < sizeof buf; i++) {
        CHECK(buf[i] == ((i >= 4 && i < 36) ? 0 : 0xff));
    }
    hive_wipe(buf, 0);                                 /* nothing to do, nothing touched */
    CHECK(buf[0] == 0xff);
}

static void test_equal_is_true_only_for_identical_bytes(void) {
    uint8_t a[33], b[33];
    for (size_t i = 0; i < sizeof a; i++) {
        a[i] = b[i] = (uint8_t)(i * 13 + 7);
    }
    CHECK(hive_ct_equal(a, b, sizeof a) == 1);
    CHECK(hive_ct_equal(a, a, sizeof a) == 1);
    CHECK(hive_ct_equal(a, b, 0) == 1);                /* nothing to compare is equal */
    for (size_t i = 0; i < sizeof a; i++) {            /* a difference in any position, any bit */
        for (int bit = 0; bit < 8; bit++) {
            b[i] ^= (uint8_t)(1u << bit);
            CHECK(hive_ct_equal(a, b, sizeof a) == 0);
            b[i] ^= (uint8_t)(1u << bit);
        }
    }
    b[32] ^= 1;                                        /* a difference past n is not seen */
    CHECK(hive_ct_equal(a, b, 32) == 1);
}

int main(void) {
    test_wipe_clears_exactly_n_bytes();
    test_equal_is_true_only_for_identical_bytes();
    return UT_DONE();
}
