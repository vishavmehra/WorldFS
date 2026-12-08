// SOURCES: qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c
/* tests/unit/test_jpeg_robust.c -- the JPEG decoder on input it must survive.
 *
 * The decoder parses bytes that arrive over a network link. On ANY input it must return, with 0
 * or one of its error codes, stay inside the input and inside the output buffer, and leave the
 * caller's scratch struct's neighbours alone. Here every small case from jpeg_cases.gen.h is
 *   - cut at every byte offset (a prefix of a file is never accepted),
 *   - mutated at random (bit flips, byte changes, inserted and deleted bytes, stray markers,
 *     biased towards the header part), 20000 mutants in all,
 *   - given its real headers and then random entropy data, and
 *   - fed random bytes.
 * Every call is checked: the code is one of the defined ones, 64 canary bytes before and after
 * the scratch struct are unchanged, 32 canary bytes after the output buffer are unchanged, and
 * an accepted image fits the buffer. The generator is a fixed-seed xorshift, so a failure
 * reproduces. The scratch is filled with garbage before every call, so the decoder cannot
 * depend on what a previous call left.
 *
 * On Windows the input and the output sit against a no-access guard page: one byte read or
 * written past either end is an access violation, not a silent overrun. Elsewhere they are
 * plain heap blocks and only the canaries catch a write. Run with -v for the outcome counts. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "../../qnx/eyes/jpeg.h"
#include "jpeg_cases.gen.h"
#include "ut.h"

#define MAXC      16384u        /* the largest small case */
#define MAXIN     (MAXC + 64u)
#define OUT_MAX   (64u * 64u * 3u)
#define CAN_OUT   32u
#define CAN_SC    64u
#define NMUTANTS  20000
#define NENTROPY  4000
#define NRANDOM   4000
#define NCODES    18

/* ---- A region whose end touches a guard page --------------------------------------------------- */

static uint8_t *guard_alloc(size_t usable) {
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const size_t page = si.dwPageSize;
    const size_t body = (usable + page - 1) / page * page;
    uint8_t *base = VirtualAlloc(NULL, body + page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (base == NULL) {
        return NULL;
    }
    DWORD old;
    if (!VirtualProtect(base + body, page, PAGE_NOACCESS, &old)) {
        return NULL;
    }
    return base + body - usable;          /* the last usable byte is the last byte before the guard */
#else
    return malloc(usable);
#endif
}

/* ---- Fixed-seed generator --------------------------------------------------------------------- */

static uint64_t g_rng = 0x9E3779B97F4A7C15ull;

static uint32_t rnd(void) {
    g_rng ^= g_rng >> 12;
    g_rng ^= g_rng << 25;
    g_rng ^= g_rng >> 27;
    return (uint32_t)((g_rng * 0x2545F4914F6CDD1Dull) >> 32);
}

static uint32_t below(uint32_t n) {
    return n ? rnd() % n : 0;
}

/* ---- One checked call ------------------------------------------------------------------------- */

static struct {
    uint8_t pre[CAN_SC];
    jpeg_scratch_t s;
    uint8_t post[CAN_SC];
} g_sc;

static uint8_t *g_in_end;                 /* one past the last byte of the guarded input region */
static uint8_t *g_out_end;                /* one past the last canary byte of the output region */
static int g_hist[NCODES];
static long g_calls;

static void check_sc(void) {
    int ok = 1;
    for (size_t i = 0; i < CAN_SC; i++) {
        ok &= g_sc.pre[i] == 0xC3 && g_sc.post[i] == 0xC3;
    }
    CHECK(ok);
}

/* Decodes n bytes of src with an output buffer of exactly cap bytes. Returns the code. */
static int call(const uint8_t *src, size_t n, size_t cap) {
    uint8_t *in = g_in_end - n;
    memcpy(in, src, n);
    uint8_t *out = g_out_end - CAN_OUT - cap;
    memset(out, 0xA5, cap + CAN_OUT);
    memset(g_sc.pre, 0xC3, CAN_SC);
    memset(g_sc.post, 0xC3, CAN_SC);
    memset(&g_sc.s, (int)(g_calls & 0xFF), sizeof g_sc.s);       /* garbage, different every call */
    g_calls++;
    uint32_t w = 0, h = 0;
    const int rc = jpeg_decode(in, n, &g_sc.s, out, cap, &w, &h);
    check_sc();
    int canary = 1;
    for (size_t i = 0; i < CAN_OUT; i++) {
        canary &= out[cap + i] == 0xA5;
    }
    CHECK(canary);
    CHECK(rc <= 0 && rc >= -(NCODES - 1));
    if (rc == JPEG_OK) {
        CHECK((uint64_t)w * h * 3 <= cap && w > 0 && h > 0);
    }
    g_hist[rc <= 0 && rc > -NCODES ? -rc : NCODES - 1]++;
    return rc;
}

/* ---- Cases -------------------------------------------------------------------------------------- */

typedef struct {
    uint8_t d[MAXC];
    size_t len;
    size_t head;       /* bytes up to the first entropy byte */
    size_t cap;
    const char *name;
} small_t;

static small_t g_small[JC_NCASES];
static int g_nsmall;

static size_t scan_start(const uint8_t *d, size_t n) {
    size_t i = 2;
    while (i + 4 <= n) {
        const size_t l = 2 + (((size_t)d[i + 2] << 8) | d[i + 3]);
        if (d[i + 1] == 0xDA) {
            return i + l;
        }
        i += l;
    }
    return n;
}

static void load_cases(void) {
    for (int i = 0; i < JC_NCASES; i++) {
        if (JC_CASES[i].w >= 640) {
            continue;                              /* the render-sized ones are for the speed test */
        }
        small_t *s = &g_small[g_nsmall++];
        s->len = jc_unhex(JC_CASES[i].jpeg_hex, s->d, sizeof s->d);
        CHECK(s->len < sizeof s->d);
        s->head = scan_start(s->d, s->len);
        s->cap = (size_t)JC_CASES[i].w * JC_CASES[i].h * 3;
        s->name = JC_CASES[i].name;
        CHECK(s->cap <= OUT_MAX);
    }
}

/* ---- The tests ------------------------------------------------------------------------------------ */

static void test_truncation(void) {
    long cuts = 0;
    for (int i = 0; i < g_nsmall; i++) {
        const small_t *s = &g_small[i];
        CHECK_EQ_INT(call(s->d, s->len, s->cap), JPEG_OK);
        int all_refused = 1;
        for (size_t n = 0; n < s->len; n++) {
            all_refused &= call(s->d, n, s->cap) < 0;
            cuts++;
        }
        if (!all_refused) {
            fprintf(stderr, "%s: a truncated file was accepted\n", s->name);
        }
        CHECK(all_refused);
    }
    CHECK(cuts > 20000);
}

static void mutate(uint8_t *b, size_t *n, size_t head) {
    const int edits = 1 + (int)below(3);
    for (int e = 0; e < edits; e++) {
        const size_t span = (below(2) && head > 0 && head < *n) ? head : *n;
        const size_t pos = below((uint32_t)span);
        switch (below(8)) {
        case 0:
            b[pos] ^= (uint8_t)(1u << below(8));
            break;
        case 1:
            b[pos] = (uint8_t)rnd();
            break;
        case 2:
            b[pos] = 0xFF;
            break;
        case 3:
            b[pos] = 0x00;
            break;
        case 4: {                                  /* insert up to 4 random bytes */
            const size_t k = 1 + below(4);
            if (*n + k < MAXC + 8) {
                memmove(b + pos + k, b + pos, *n - pos);
                for (size_t j = 0; j < k; j++) {
                    b[pos + j] = (uint8_t)rnd();
                }
                *n += k;
            }
            break;
        }
        case 5: {                                  /* delete up to 4 bytes */
            const size_t k = 1 + below(4);
            if (pos + k < *n) {
                memmove(b + pos, b + pos + k, *n - pos - k);
                *n -= k;
            }
            break;
        }
        case 6:                                    /* a marker where there was none */
            if (pos + 1 < *n) {
                b[pos] = 0xFF;
                b[pos + 1] = (uint8_t)(0xC0 + below(0x40));
            }
            break;
        default:                                   /* a restart marker or a stuffed byte */
            if (pos + 1 < *n) {
                b[pos] = 0xFF;
                b[pos + 1] = below(2) ? (uint8_t)(0xD0 + below(8)) : 0x00;
            }
            break;
        }
    }
}

static void test_mutants(void) {
    static uint8_t buf[MAXC + 16];
    int accepted = 0;
    for (int k = 0; k < NMUTANTS; k++) {
        const small_t *s = &g_small[below((uint32_t)g_nsmall)];
        memcpy(buf, s->d, s->len);
        size_t n = s->len;
        mutate(buf, &n, s->head);
        accepted += call(buf, n, s->cap) == JPEG_OK;
    }
    CHECK(accepted > 0);            /* some edits are harmless (a comment, an unused table) */
}

/* Real headers, then random bytes where the entropy data belongs, then an EOI. */
static void test_entropy_garbage(void) {
    static uint8_t buf[MAXC + 16];
    for (int k = 0; k < NENTROPY; k++) {
        const small_t *s = &g_small[below((uint32_t)g_nsmall)];
        memcpy(buf, s->d, s->head);
        size_t n = s->head;
        const size_t extra = below(400);
        const int mode = (int)below(3);
        for (size_t j = 0; j < extra; j++) {
            uint8_t v = (uint8_t)rnd();
            if (mode == 1) {
                v |= 0x55;                         /* many ones: long codes, FF bytes */
            } else if (mode == 2 && below(8) != 0) {
                v = 0;                             /* mostly zeros: the shortest codes */
            }
            buf[n++] = v;
        }
        buf[n++] = 0xFF;
        buf[n++] = 0xD9;
        call(buf, n, s->cap);
    }
}

static void test_random_bytes(void) {
    static uint8_t buf[512];
    for (int k = 0; k < NRANDOM; k++) {
        size_t n = below(sizeof buf);
        for (size_t j = 0; j < n; j++) {
            buf[j] = (uint8_t)rnd();
        }
        if (k % 2 == 0 && n >= 2) {
            buf[0] = 0xFF;
            buf[1] = 0xD8;
        }
        call(buf, n, OUT_MAX);
    }
}

/* A buffer that is too small for the image is refused before anything is written. */
static void test_small_caps(void) {
    for (int i = 0; i < g_nsmall; i++) {
        const small_t *s = &g_small[i];
        const size_t caps[] = {0, 1, s->cap / 2, s->cap - 1};
        for (size_t c = 0; c < sizeof caps / sizeof caps[0]; c++) {
            CHECK_EQ_INT(call(s->d, s->len, caps[c]), JPEG_E_SIZE);
        }
    }
}

/* Whatever the scratch held before, the same file gives the same pixels. */
static void test_scratch_independence(void) {
    const small_t *s = &g_small[g_nsmall - 1];
    static uint8_t a[OUT_MAX], b[OUT_MAX];
    uint32_t w, h;
    memset(&g_sc.s, 0x00, sizeof g_sc.s);
    CHECK_EQ_INT(jpeg_decode(s->d, s->len, &g_sc.s, a, s->cap, &w, &h), JPEG_OK);
    memset(&g_sc.s, 0xFF, sizeof g_sc.s);
    CHECK_EQ_INT(jpeg_decode(s->d, s->len, &g_sc.s, b, s->cap, &w, &h), JPEG_OK);
    CHECK(memcmp(a, b, s->cap) == 0);
}

int main(int argc, char **argv) {
    uint8_t *in = guard_alloc(MAXIN);
    uint8_t *out = guard_alloc(OUT_MAX + CAN_OUT);
    if (in == NULL || out == NULL) {
        fprintf(stderr, "guard_alloc failed\n");
        return 1;
    }
    g_in_end = in + MAXIN;
    g_out_end = out + OUT_MAX + CAN_OUT;
    load_cases();
    CHECK(g_nsmall >= 30);
    test_truncation();
    test_mutants();
    test_entropy_garbage();
    test_random_bytes();
    test_small_caps();
    test_scratch_independence();
    if (argc > 1 && strcmp(argv[1], "-v") == 0) {
        printf("%ld decode calls; outcomes by code:\n", g_calls);
        for (int c = 0; c < NCODES; c++) {
            printf("  %3d: %ld\n", -c, (long)g_hist[c]);
        }
    }
    CHECK(g_calls > 5000 + 20000);
    return UT_DONE();
}
