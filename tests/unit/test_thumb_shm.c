// SOURCES:
/* tests/unit/test_thumb_shm.c -- the thumbnail block: slots, versions, and one writer against
 * several readers with zero torn pictures allowed (the same method as test_seqlock_stress.c).
 * The picture of object id at write number g is made of bytes that depend only on (id, g, k), so a
 * copy that mixes two writes cannot match its own generation. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../qnx/eyes/thumb_shm.h"
#include "ut.h"

#define N_READERS   3
#define N_IDS       5
#define TIME_LIMIT_S 1.5

static wfs_thumb_block_t g_block;   /* 525,832 bytes: static, never a stack */
static atomic_int g_stop;

static uint8_t byte_of(uint32_t id, uint32_t g, size_t k) {
    return (uint8_t)(id * 131u + g * 31u + (uint32_t)k * 7u);
}

static size_t len_of(uint32_t id, uint32_t g) {
    return 1u + (id * 977u + g * 613u) % WFS_THUMB_MAX_BYTES;
}

static void make(uint8_t *buf, uint32_t id, uint32_t g) {
    size_t n = len_of(id, g);
    for (size_t k = 0; k < n; k++) buf[k] = byte_of(id, g, k);
}

static int matches(const uint8_t *buf, size_t n, uint32_t id, uint32_t g) {
    if (n != len_of(id, g)) return 0;
    for (size_t k = 0; k < n; k++) if (buf[k] != byte_of(id, g, k)) return 0;
    return 1;
}

static void test_layout(void) {
    CHECK_EQ_INT(sizeof(wfs_thumb_slot_t), 8216);
    CHECK_EQ_INT(sizeof(wfs_thumb_block_t), 525832);
    CHECK_EQ_INT(offsetof(wfs_thumb_slot_t, jpeg), 24);
    CHECK_EQ_INT(offsetof(wfs_thumb_block_t, slot), 8);
    CHECK_EQ_INT(offsetof(wfs_thumb_block_t, version), 0);
}

static void test_basic(void) {
    static uint8_t a[WFS_THUMB_MAX_BYTES], r[WFS_THUMB_MAX_BYTES];
    size_t len = 0;
    uint32_t gen = 0, gen2 = 0;
    thumb_shm_init(&g_block);
    CHECK_EQ_INT(g_block.version, WFS_THUMB_VERSION);
    CHECK_EQ_INT(g_block.n_slots, WFS_MAX_OBJECTS);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, r, sizeof r, &len, &gen), THUMB_SHM_NONE);
    make(a, 7, 1);
    int slot = thumb_shm_put(&g_block, 7, a, len_of(7, 1), 111);
    CHECK_EQ_INT(slot, 0);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, r, sizeof r, &len, &gen), THUMB_SHM_OK);
    CHECK_EQ_INT(len, len_of(7, 1));
    CHECK(memcmp(a, r, len) == 0);
    CHECK_EQ_INT(gen, 1);
    CHECK_EQ_INT(g_block.slot[0].t_ns, 111);
    CHECK_EQ_INT(g_block.slot[0].seq & 1u, 0);   /* the lock is released */
    /* a second write to the same object: same slot, generation 2, new bytes */
    make(a, 7, 2);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 7, a, len_of(7, 2), 222), 0);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, r, sizeof r, &len, &gen2), THUMB_SHM_OK);
    CHECK_EQ_INT(gen2, 2);
    CHECK(memcmp(a, r, len) == 0 && len == len_of(7, 2));
    /* another object goes to the next free slot and the first is untouched */
    make(a, 9, 1);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 9, a, len_of(9, 1), 333), 1);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, r, sizeof r, &len, NULL), THUMB_SHM_OK);
    CHECK_EQ_INT(len, len_of(7, 2));
    CHECK_EQ_INT(thumb_shm_get(&g_block, 9, r, sizeof r, NULL, NULL), THUMB_SHM_OK);
    /* a buffer that is too small is reported, with the true length, and not overrun */
    uint8_t small[16];
    memset(small, 0x5A, sizeof small);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, small, 8, &len, NULL), THUMB_SHM_CAP);
    CHECK_EQ_INT(len, len_of(7, 2));
    CHECK(small[8] == 0x5A && small[15] == 0x5A);
    /* a dropped object has no picture, its slot is free again, and its generation moved on */
    CHECK_EQ_INT(thumb_shm_drop(&g_block, 7), 1);
    CHECK_EQ_INT(thumb_shm_drop(&g_block, 7), 0);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 7, r, sizeof r, &len, NULL), THUMB_SHM_NONE);
    uint32_t g_before = g_block.slot[0].generation;
    make(a, 11, 1);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 11, a, len_of(11, 1), 444), 0);   /* the freed slot */
    CHECK(g_block.slot[0].generation > g_before);
}

static void test_bad_arguments(void) {
    static uint8_t a[WFS_THUMB_MAX_BYTES + 8], r[WFS_THUMB_MAX_BYTES];
    thumb_shm_init(&g_block);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 0, a, 10, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 3, a, 0, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 3, NULL, 10, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 3, a, WFS_THUMB_MAX_BYTES + 1, 1), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_put(&g_block, 3, a, WFS_THUMB_MAX_BYTES, 1), 0);   /* the limit itself */
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, r, sizeof r, NULL, NULL), THUMB_SHM_OK);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 0, r, sizeof r, NULL, NULL), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, NULL, sizeof r, NULL, NULL), THUMB_SHM_ARG);
    CHECK_EQ_INT(thumb_shm_get(NULL, 3, r, sizeof r, NULL, NULL), THUMB_SHM_ARG);
    /* another version, or another slot count: the slots are not read */
    g_block.version = WFS_THUMB_VERSION + 1;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, r, sizeof r, NULL, NULL), THUMB_SHM_VERSION);
    g_block.version = WFS_THUMB_VERSION;
    g_block.n_slots = WFS_MAX_OBJECTS - 1;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, r, sizeof r, NULL, NULL), THUMB_SHM_VERSION);
    g_block.n_slots = WFS_MAX_OBJECTS;
    /* a slot that a writer died inside (seq stuck odd) is TORN, not a hang, and not NONE */
    g_block.slot[0].seq |= 1u;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, r, sizeof r, NULL, NULL), THUMB_SHM_TORN);
    g_block.slot[0].seq &= ~1u;
    CHECK_EQ_INT(thumb_shm_get(&g_block, 3, r, sizeof r, NULL, NULL), THUMB_SHM_OK);
}

/* All slots full: a new object takes the slot of the oldest picture and nothing else moves. */
static void test_eviction(void) {
    static uint8_t a[64], r[64];
    thumb_shm_init(&g_block);
    memset(a, 1, sizeof a);
    for (uint32_t id = 1; id <= WFS_MAX_OBJECTS; id++) {
        CHECK_EQ_INT(thumb_shm_put(&g_block, id, a, sizeof a, 1000 + id), (int)id - 1);
    }
    g_block.slot[17].t_ns = 5;   /* the oldest picture is in slot 17 (object 18) */
    CHECK_EQ_INT(thumb_shm_put(&g_block, 500, a, sizeof a, 9000), 17);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 18, r, sizeof r, NULL, NULL), THUMB_SHM_NONE);
    CHECK_EQ_INT(thumb_shm_get(&g_block, 500, r, sizeof r, NULL, NULL), THUMB_SHM_OK);
    for (uint32_t id = 1; id <= WFS_MAX_OBJECTS; id++) {
        if (id != 18) {
            CHECK_EQ_INT(thumb_shm_get(&g_block, id, r, sizeof r, NULL, NULL), THUMB_SHM_OK);
        }
    }
}

typedef struct {
    long reads, torn, bad, none;
} tally_t;

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static void *writer(void *arg) {
    static uint8_t buf[WFS_THUMB_MAX_BYTES];
    (void)arg;
    for (uint32_t n = 0; !atomic_load(&g_stop); n++) {
        uint32_t id = 1u + n % N_IDS;
        /* the slot's generation after this put is what a reader will see; the writer is alone,
         * so it is the slot's previous generation plus one */
        int slot = thumb_shm_pick(&g_block, id);
        uint32_t next = g_block.slot[slot].generation + 1u;
        make(buf, id, next);
        thumb_shm_put(&g_block, id, buf, len_of(id, next), n);
    }
    return NULL;
}

static void *reader(void *arg) {
    static __thread uint8_t buf[WFS_THUMB_MAX_BYTES];
    tally_t *t = arg;
    for (uint32_t n = 0; !atomic_load(&g_stop); n++) {
        uint32_t id = 1u + n % N_IDS, gen = 0;
        size_t len = 0;
        int r = thumb_shm_get(&g_block, id, buf, sizeof buf, &len, &gen);
        if (r == THUMB_SHM_OK) {
            t->reads++;
            if (!matches(buf, len, id, gen)) t->bad++;
        } else if (r == THUMB_SHM_TORN) {
            t->torn++;
        } else if (r == THUMB_SHM_NONE) {
            t->none++;
        } else {
            t->bad++;
        }
    }
    return NULL;
}

static void test_stress(void) {
    pthread_t w, rd[N_READERS];
    tally_t t[N_READERS];
    thumb_shm_init(&g_block);
    atomic_store(&g_stop, 0);
    memset(t, 0, sizeof t);
    pthread_create(&w, NULL, writer, NULL);
    for (int i = 0; i < N_READERS; i++) pthread_create(&rd[i], NULL, reader, &t[i]);
    double t0 = now_s();
    while (now_s() - t0 < TIME_LIMIT_S) {
        struct timespec ts = { 0, 10 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    atomic_store(&g_stop, 1);
    pthread_join(w, NULL);
    long reads = 0, bad = 0, torn = 0;
    for (int i = 0; i < N_READERS; i++) {
        pthread_join(rd[i], NULL);
        reads += t[i].reads;
        bad += t[i].bad;
        torn += t[i].torn;
    }
    printf("thumb_shm stress: %ld good reads, %ld bad, %ld gave up\n", reads, bad, torn);
    CHECK(reads > 1000);
    CHECK_EQ_INT(bad, 0);
}

int main(void) {
    test_layout();
    test_basic();
    test_bad_arguments();
    test_eviction();
    test_stress();
    return UT_DONE();
}
