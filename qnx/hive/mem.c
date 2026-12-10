/* qnx/hive/mem.c -- wipe and constant-time compare (pure; see crypto.h). */
#include "crypto.h"

void hive_wipe(void *p, size_t n) {
    volatile uint8_t *q = p;     /* volatile: the compiler may not see the stores as dead */
    while (n-- > 0) {
        *q++ = 0;
    }
}

int hive_ct_equal(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        diff |= (uint8_t)(x[i] ^ y[i]);
    }
    return diff == 0;
}
