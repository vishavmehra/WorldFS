// SOURCES: qnx/eyes/coproc_common.c qnx/eyes/coproc_label.c qnx/eyes/coproc_detect.c
/* tests/unit/test_coproc_detect_fuzz.c -- random hostile replies to the DETECT verb.
 *
 * 100000 mutants of the DETS head and 100000 of the DET line, from a fixed seed. Each line is
 * copied to the very end of a page that is followed by a no-access page, so a read one byte past
 * len stops the program on the spot (the same job a guard page does for a fuzzer). The result
 * must equal an independent reading of the grammar written below from the header's text, not
 * from the parser: same kind, same fields when accepted, an untouched-zero output when BAD. So
 * the parsers neither crash, nor read past the length, nor accept what the grammar refuses, nor
 * refuse what it allows. Line and field rules: coproc_proto.h. */
#if !defined(_WIN32)
#define _DEFAULT_SOURCE 1
#endif
#include <math.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "test_coproc_detect.h"   /* after windows.h: it defines W and H */

#define MUTANTS 100000

/* ---- a buffer whose end is a cliff ------------------------------------------------------- */

typedef struct { unsigned char *base; size_t page; } guard_t;

static int guard_open(guard_t *g) {
#ifdef _WIN32
    SYSTEM_INFO si;
    DWORD old;

    GetSystemInfo(&si);
    g->page = si.dwPageSize;
    g->base = VirtualAlloc(NULL, 2 * g->page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    return g->base != NULL && VirtualProtect(g->base + g->page, g->page, PAGE_NOACCESS, &old)
           ? 0 : -1;
#else
    void *m;

    g->page = (size_t)sysconf(_SC_PAGESIZE);
    m = mmap(NULL, 2 * g->page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) {
        return -1;
    }
    g->base = m;
    return mprotect(g->base + g->page, g->page, PROT_NONE) == 0 ? 0 : -1;
#endif
}

/* The line's last byte is the last readable byte of the page. The bytes before it are poison
 * digits, so a read before the start would not look like a terminator either. */
static const char *guard_put(const guard_t *g, const char *s, size_t n) {
    unsigned char *p = g->base + g->page - n;

    memset(g->base, '7', g->page - n);
    memcpy(p, s, n);
    return (const char *)p;
}

/* ---- random numbers: xorshift64*, fixed seed --------------------------------------------- */

static uint64_t g_rng = 0x5EEDC0DE12345678ull;

static uint32_t rnd(uint32_t n) {
    g_rng ^= g_rng >> 12;
    g_rng ^= g_rng << 25;
    g_rng ^= g_rng >> 27;
    return (uint32_t)(((g_rng * 0x2545F4914F6CDD1Dull) >> 33) % n);
}

/* ---- the grammar, read again from the header's text -------------------------------------- */

typedef struct {
    int kind;                 /* WFS_COPROC_KIND_* */
    uint32_t id;
    int k, index, x0, y0, x1, y1;
    double conf;
    char text[WFS_LABEL_MAX + 1];   /* the label (DET) or the start of the reason (ERR) */
} ref_t;

typedef struct { const char *p; size_t n; } fld_t;

/* 1..256 bytes with an optional "\n" or "\r\n" at the end, the rest printable ASCII. */
static int r_body(const char *s, size_t n, size_t *bn) {
    size_t b = n;

    if (n < 1 || n > 256) {
        return 0;
    }
    if (s[b - 1] == '\n') {
        b -= (b >= 2 && s[b - 2] == '\r') ? 2 : 1;
    }
    for (size_t i = 0; i < b; i++) {
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7E) {
            return 0;
        }
    }
    *bn = b;
    return b > 0;
}

/* Splits on single spaces; 0 if any field is empty or there are more than 10. */
static int r_split(const char *s, size_t n, fld_t *f, int *nf) {
    int c = 0;
    size_t start = 0;

    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == ' ') {
            if (i == start || c == 10) {
                return 0;
            }
            f[c].p = s + start;
            f[c].n = i - start;
            c++;
            start = i + 1;
        }
    }
    *nf = c;
    return 1;
}

static int r_is(const fld_t *f, const char *w) {
    return f->n == strlen(w) && memcmp(f->p, w, f->n) == 0;
}

/* 1 to 9 digits, no leading zero unless the number is "0". */
static int r_uint(const fld_t *f, uint32_t *v) {
    uint64_t x = 0;

    if (f->n < 1 || f->n > 9 || (f->n > 1 && f->p[0] == '0')) {
        return 0;
    }
    for (size_t i = 0; i < f->n; i++) {
        if (f->p[i] < '0' || f->p[i] > '9') {
            return 0;
        }
        x = x * 10 + (uint64_t)(f->p[i] - '0');
    }
    *v = (uint32_t)x;
    return 1;
}

/* At most 24 characters of digits . e E + -, all read by strtod, finite, within 0..1. */
static int r_conf(const fld_t *f, double *v) {
    char b[32];
    char *e;
    double x;

    if (f->n < 1 || f->n > 24) {
        return 0;
    }
    for (size_t i = 0; i < f->n; i++) {
        if (!strchr("0123456789.eE+-", f->p[i])) {
            return 0;
        }
    }
    memcpy(b, f->p, f->n);
    b[f->n] = '\0';
    x = strtod(b, &e);
    if (*e != '\0' || !isfinite(x) || x < 0.0 || x > 1.0) {
        return 0;
    }
    *v = x == 0.0 ? 0.0 : x;
    return 1;
}

static void r_text(ref_t *r, const char *p, size_t n) {
    n = n > WFS_LABEL_MAX ? WFS_LABEL_MAX : n;
    memcpy(r->text, p, n);
    r->text[n] = '\0';
}

static ref_t ref_head(const char *s, size_t n, uint32_t id) {
    ref_t r;
    fld_t f[10];
    size_t b;
    int nf;
    uint32_t v;

    memset(&r, 0, sizeof r);
    if (!r_body(s, n, &b)) {
        return r;
    }
    if (b >= 3 && memcmp(s, "ERR", 3) == 0 && (b == 3 || s[3] == ' ')) {
        if (b >= 5 && s[4] != ' ') {
            r.kind = WFS_COPROC_KIND_ERR;
            r_text(&r, s + 4, b - 4);
        }
        return r;
    }
    if (!r_split(s, b, f, &nf) || nf < 2 || !r_uint(&f[1], &r.id) || r.id != id) {
        memset(&r, 0, sizeof r);
        return r;
    }
    if (nf == 2 && r_is(&f[0], "NONE")) {
        r.kind = WFS_COPROC_KIND_NONE;
    } else if (nf == 3 && r_is(&f[0], "DETS") && r_uint(&f[2], &v) && v <= 16) {
        r.kind = WFS_COPROC_KIND_OK;
        r.k = (int)v;
    } else {
        memset(&r, 0, sizeof r);
    }
    return r;
}

static ref_t ref_det(const char *s, size_t n, uint32_t id, uint32_t i, int w, int h) {
    ref_t r;
    fld_t f[10];
    size_t b;
    int nf;
    uint32_t id_f, i_f, c[4];

    memset(&r, 0, sizeof r);
    if (w < 1 || w > 4096 || h < 1 || h > 4096 || !r_body(s, n, &b) || !r_split(s, b, f, &nf)
        || nf != 9 || !r_is(&f[0], "DET") || !r_uint(&f[1], &id_f) || id_f != id
        || !r_uint(&f[2], &i_f) || i_f != i || i_f >= 16 || f[3].n > WFS_LABEL_MAX
        || !r_conf(&f[4], &r.conf) || !r_uint(&f[5], &c[0]) || !r_uint(&f[6], &c[1])
        || !r_uint(&f[7], &c[2]) || !r_uint(&f[8], &c[3])) {
        memset(&r, 0, sizeof r);
        return r;
    }
    if (c[0] >= c[2] || c[2] > (uint32_t)w || c[1] >= c[3] || c[3] > (uint32_t)h) {
        memset(&r, 0, sizeof r);
        return r;
    }
    r.kind = WFS_COPROC_KIND_OK;
    r.id = id_f;
    r.index = (int)i_f;
    r.x0 = (int)c[0];
    r.y0 = (int)c[1];
    r.x1 = (int)c[2];
    r.y1 = (int)c[3];
    r_text(&r, f[3].p, f[3].n);
    return r;
}

/* ---- lines to start from, and the ways to damage them ------------------------------------ */

static const char *const HEADS[] = {
    "DETS 123 0\n", "DETS 123 3\n", "DETS 123 16\n", "DETS 123 17\n", "NONE 123\n",
    "ERR model unavailable\n", "ERR x\n", "DETS 123 3\r\n", "NONE 123\r\n", "DETS 123 3",
    "DETS 12 3\n", "DETS 123 03\n", "DETS 123 3 4\n", "OK 123 gear 0.9 0 -\n", "ERR\n",
};

static const char *const DETS_[] = {
    "DET 123 0 gear 0.91 120 80 220 190\n", "DET 123 1 bracket 0.88 300 200 360 280\n",
    "DET 123 15 ball-bearing 1 600 400 640 480\n", "DET 123 3 vial 0 0 0 1 1\n",
    "DET 123 0 gear 0.91 120 80 220 190\r\n", "DET 123 0 a 0.5 0 0 640 480",
    "DET 123 0 gear 0.91 120 80 220\n", "DET 123 0 gear 1.5 120 80 220 190\n",
};

static const char SPICE[] = { 0, '\n', '\r', ' ', '\t', 0x7F, (char)0x80, (char)0xFF, '-', '+',
                              '.', 'e', 'E', '0', '9', 'x', '1', 'n', 'a', 'D', 'T', 'S' };

static char pick_byte(void) {
    return rnd(2) ? SPICE[rnd(sizeof SPICE)] : (char)rnd(256);
}

/* One to four edits to the line in buf (length *n, capacity cap). */
static void mutate(char *buf, size_t *n, size_t cap) {
    int edits = 1 + (int)rnd(4);

    while (edits--) {
        size_t p = *n ? rnd((uint32_t)*n) : 0;
        switch (rnd(8)) {
        case 0: if (*n) { buf[p] = pick_byte(); } break;
        case 1: if (*n + 1 < cap) { memmove(buf + p + 1, buf + p, *n - p); buf[p] = pick_byte();
                                    (*n)++; } break;
        case 2: if (*n) { memmove(buf + p, buf + p + 1, *n - p - 1); (*n)--; } break;
        case 3: *n = p; break;
        case 4: if (*n * 2 < cap) { memcpy(buf + *n, buf, *n); *n *= 2; } break;
        case 5: if (*n > 1) { size_t q = rnd((uint32_t)*n); char t = buf[p]; buf[p] = buf[q];
                              buf[q] = t; } break;
        case 6: if (*n) { buf[p] = (char)(buf[p] + (rnd(2) ? 1 : -1)); } break;
        default: if (*n + 2 < cap) { static const char *const E[] = {"\n", "\r\n", "\r", "\n\n"};
                                     const char *e = E[rnd(4)]; size_t l = strlen(e);
                                     memcpy(buf + *n, e, l); *n += l; } break;
        }
    }
}

static const char *const IDS[] = {"123", "123", "123", "12", "1230", "0", "4294967419", "0123",
                                  "-123", "+123", "x", "1.0"};
static const char *const IDXS[] = {"0", "1", "2", "15", "16", "00", "-1", "4294967296", "x", "01"};
static const char *const LABELS[] = {"gear", "a", "ball-bearing", "../x", "%s%n", "1", "gear.2",
                                     "abcdefghijklmnopqrstuvwxyzabcdef",
                                     "abcdefghijklmnopqrstuvwxyzabcdefg", "a\x01" "b", "a\x80" "b"};
static const char *const CONFS[] = {"0", "1", "0.5", "0.91", "1.0", "0.00", "1.0000000000000002",
                                    "0.9999999999999999", "-0", "-0.0", "1e0", "5e-1", "2",
                                    "-1", "nan", "inf", "1e309", "0x1p-1", "+0.5", "0.", ".5",
                                    "1.", "1e", "0.5.5", "0,5", ""};
static const char *const COORDS[] = {"0", "1", "5", "639", "640", "641", "479", "480", "481",
                                     "4096", "4097", "-1", "01", "1.0", "1e2", "+5", "x",
                                     "4294967297", "999999999", "1000000000"};
#define PICK(a) ((a)[rnd(sizeof(a) / sizeof((a)[0]))])

/* A line with every field well-formed except what the dice damage. */
static size_t structured_det(char *buf, size_t cap, uint32_t want_i) {
    char idx[16], c[4][16];

    snprintf(idx, sizeof idx, "%u", (unsigned)want_i);
    for (int k = 0; k < 4; k++) {
        int hi = k & 1 ? 480 : 640;
        int v = (int)rnd((uint32_t)hi + 1);
        snprintf(c[k], sizeof c[k], "%d", v);
        if (rnd(4) == 0) {
            snprintf(c[k], sizeof c[k], "%s", PICK(COORDS));
        } else if (k >= 2 && rnd(2)) {                       /* make a plausible box */
            snprintf(c[k], sizeof c[k], "%d", atoi(c[k - 2]) + 1 + (int)rnd(40));
        }
    }
    return (size_t)snprintf(buf, cap, "DET %s %s %s %s %s %s %s %s%s",
                            rnd(8) ? "123" : PICK(IDS), rnd(4) ? idx : PICK(IDXS),
                            rnd(6) ? "gear" : PICK(LABELS), rnd(5) ? "0.75" : PICK(CONFS),
                            c[0], c[1], c[2], c[3], rnd(5) ? "\n" : rnd(2) ? "\r\n" : "");
}

static size_t structured_head(char *buf, size_t cap) {
    static const char *const KS[] = {"0", "1", "3", "15", "16", "17", "18", "99", "100", "-1",
                                     "01", "1e1", "4294967296", "x", ""};
    int shape = (int)rnd(10);

    if (shape < 6) {
        return (size_t)snprintf(buf, cap, "DETS %s %s%s", rnd(8) ? "123" : PICK(IDS), PICK(KS),
                                rnd(5) ? "\n" : "\r\n");
    }
    if (shape < 8) {
        return (size_t)snprintf(buf, cap, "NONE %s%s", rnd(6) ? "123" : PICK(IDS),
                                rnd(5) ? "\n" : "");
    }
    return (size_t)snprintf(buf, cap, "ERR %s\n", rnd(2) ? "reason" : "a b c");
}

/* ---- the run ----------------------------------------------------------------------------- */

typedef struct { int ok, none, err, bad; } tally_t;

static void count(tally_t *t, int kind) {
    t->ok += kind == WFS_COPROC_KIND_OK;
    t->none += kind == WFS_COPROC_KIND_NONE;
    t->err += kind == WFS_COPROC_KIND_ERR;
    t->bad += kind == WFS_COPROC_KIND_BAD;
}

static void one_head(const guard_t *g, const char *s, size_t n, tally_t *t) {
    static const wfs_coproc_dets_t zero;
    const char *p = guard_put(g, s, n);
    wfs_coproc_dets_t o;
    ref_t r = ref_head(s, n, 123);

    memset(&o, 0xAB, sizeof o);
    int kind = coproc_parse_dets_head(p, n, 123, &o);
    count(t, kind);
    CHECK_EQ_INT(kind, r.kind);
    CHECK_EQ_INT(o.kind, r.kind);
    if (r.kind == WFS_COPROC_KIND_BAD) {
        CHECK(memcmp(&o, &zero, sizeof o) == 0);
    } else if (r.kind == WFS_COPROC_KIND_ERR) {
        CHECK_STR_EQ(o.reason, r.text);
        CHECK_EQ_INT(o.id, 0);
    } else {
        CHECK_EQ_INT(o.id, r.id);
        CHECK_EQ_INT(o.k, r.k);
    }
}

static void one_det(const guard_t *g, const char *s, size_t n, uint32_t i, int w, int h,
                    tally_t *t) {
    static const wfs_coproc_det_t zero;
    const char *p = guard_put(g, s, n);
    wfs_coproc_det_t o;
    ref_t r = ref_det(s, n, 123, i, w, h);

    memset(&o, 0xAB, sizeof o);
    int kind = coproc_parse_det_line(p, n, 123, i, w, h, &o);
    count(t, kind);
    CHECK_EQ_INT(kind, r.kind);
    CHECK_EQ_INT(o.kind, r.kind);
    if (r.kind == WFS_COPROC_KIND_BAD) {
        CHECK(memcmp(&o, &zero, sizeof o) == 0);
        return;
    }
    CHECK_EQ_INT(o.id, r.id);
    CHECK_EQ_INT(o.index, r.index);
    CHECK_STR_EQ(o.label, r.text);
    CHECK(o.conf == r.conf && signbit(o.conf) == 0 && o.conf >= 0.0 && o.conf <= 1.0);
    CHECK(o.x0 == r.x0 && o.y0 == r.y0 && o.x1 == r.x1 && o.y1 == r.y1);
    CHECK(o.x0 >= 0 && o.x0 < o.x1 && o.x1 <= w && o.y0 >= 0 && o.y0 < o.y1 && o.y1 <= h);
}

static void fuzz_heads(const guard_t *g) {
    tally_t t = {0, 0, 0, 0};
    char buf[512];

    for (int m = 0; m < MUTANTS; m++) {
        size_t n;
        if (rnd(3) == 0) {
            const char *s = HEADS[rnd(sizeof HEADS / sizeof HEADS[0])];
            n = strlen(s);
            memcpy(buf, s, n);
        } else {
            n = structured_head(buf, sizeof buf);
        }
        if (rnd(3)) {
            mutate(buf, &n, sizeof buf);
        }
        one_head(g, buf, n, &t);
    }
    /* the run must reach every kind many times, or it proved nothing */
    CHECK(t.ok > 5000 && t.none > 1000 && t.err > 500 && t.bad > 20000);
    printf("heads: %d DETS, %d NONE, %d ERR, %d BAD\n", t.ok, t.none, t.err, t.bad);
}

static void fuzz_dets(const guard_t *g) {
    static const int DIMS[] = {640, 640, 640, 480, 1, 2, 4096, 4097, 0, -5};
    tally_t t = {0, 0, 0, 0};
    char buf[512];

    for (int m = 0; m < MUTANTS; m++) {
        uint32_t i = rnd(5) ? rnd(4) : rnd(17);
        int w = rnd(10) ? 640 : PICK(DIMS), h = rnd(10) ? 480 : PICK(DIMS);
        size_t n;
        if (rnd(4) == 0) {
            const char *s = DETS_[rnd(sizeof DETS_ / sizeof DETS_[0])];
            n = strlen(s);
            memcpy(buf, s, n);
        } else {
            n = structured_det(buf, sizeof buf, i);
        }
        if (rnd(3) == 0) {
            mutate(buf, &n, sizeof buf);
        }
        one_det(g, buf, n, i, w, h, &t);
    }
    CHECK(t.ok > 5000 && t.bad > 20000);
    printf("det lines: %d accepted, %d BAD\n", t.ok, t.bad);
}

/* The lines of the golden set, cut or damaged at every single byte, one edit at a time. */
static void exhaustive_single_edits(const guard_t *g) {
    static const char BYTES[] = { 0, '\n', '\r', ' ', 'x', '0', '9', '-', '.', 0x7F, (char)0xFF };
    tally_t t = {0, 0, 0, 0};
    char buf[128];

    for (size_t k = 0; k < sizeof DETS_ / sizeof DETS_[0]; k++) {
        size_t len = strlen(DETS_[k]);
        for (size_t pos = 0; pos <= len; pos++) {
            for (size_t b = 0; b <= sizeof BYTES; b++) {
                size_t n = len;
                memcpy(buf, DETS_[k], len);
                if (b == sizeof BYTES) {
                    n = pos;                                    /* cut here */
                } else if (pos < len) {
                    buf[pos] = BYTES[b];                        /* replace this byte */
                } else {
                    continue;
                }
                one_det(g, buf, n, (uint32_t)(k == 1 ? 1 : k == 2 ? 15 : k == 3 ? 3 : 0),
                        640, 480, &t);
            }
        }
    }
    CHECK(t.ok > 100 && t.bad > 1000);
}

int main(void) {
    guard_t g;

    if (guard_open(&g) != 0) {
        fprintf(stderr, "no guard page on this host\n");
        return 1;
    }
    fuzz_heads(&g);
    fuzz_dets(&g);
    exhaustive_single_edits(&g);
    return UT_DONE();
}
