// SOURCES:
/* tests/unit/test_seqlock_gate.c -- the version gate beyond the contract: stuck writers, a NULL
 * log flag, big time stamps, and a writer that flips the version while a reader runs. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "seqlock.h"
#include "ut.h"

#define MS(x) ((uint64_t)(x) * 1000000ull)

static wfs_scene_t g_shm, g_dst;

static void publish(uint32_t version, uint64_t frame_ns) {
    static wfs_scene_t w;
    memset(&w, 0, sizeof w);
    w.version = version;
    w.t_frame_ns = frame_ns;
    w.n_objects = 1;
    w.objects[0].pose.p[0] = (double)frame_ns;
    wfs_seqlock_write_scene(&g_shm, &w);
}

static void test_stuck_writer_is_torn_not_version(void) {
    wfs_scene_gate_t g;
    int log_now = -1;
    wfs_seqlock_init_gate(&g);
    memset(&g_shm, 0, sizeof g_shm);
    publish(WFS_SCENE_VERSION, 1);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(0), &log_now), 0);
    CHECK_EQ_INT(g.healthy, 1);

    wfs_seqlock_write_begin(&g_shm.seq);          /* writer dies mid-write: seq odd for ever */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(10), &log_now),
                 WFS_SEQLOCK_ETORN);
    CHECK_EQ_INT(log_now, 0);
    CHECK_EQ_INT(g.healthy, 1);                   /* unchanged: a torn read says nothing */
    CHECK_EQ_INT(g.logged, 0);
    wfs_seqlock_write_end(&g_shm.seq);

    /* The same during a logged episode: healthy and logged stay as they were. */
    g_shm.version = WFS_SCENE_VERSION + 3;
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(20), &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(log_now, 1);
    g_shm.version = WFS_SCENE_VERSION;
    wfs_seqlock_write_begin(&g_shm.seq);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(20) + MS(WFS_SCENE_RETRY_MS),
                                          &log_now), WFS_SEQLOCK_ETORN);
    CHECK_EQ_INT(g.healthy, 0);
    CHECK_EQ_INT(g.logged, 1);
    wfs_seqlock_write_end(&g_shm.seq);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(20) + MS(WFS_SCENE_RETRY_MS),
                                          &log_now), 0);
    CHECK_EQ_INT(g.healthy, 1);
    CHECK_EQ_INT(g.logged, 0);
}

static void test_null_log_flag(void) {
    wfs_scene_gate_t g;
    wfs_seqlock_init_gate(&g);
    memset(&g_shm, 0, sizeof g_shm);               /* version 0 */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(0), NULL), WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(g.logged, 1);                     /* the episode is still recorded */
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(1), NULL), WFS_SEQLOCK_EVERSION);
    publish(WFS_SCENE_VERSION, 5);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, MS(5000), NULL), 0);
}

static void test_next_try_for_large_time(void) {
    wfs_scene_gate_t g;
    int log_now;
    uint64_t now = 1000000000000000000ull;         /* 1e18 ns, about 31 years of uptime */
    wfs_seqlock_init_gate(&g);
    memset(&g_shm, 0, sizeof g_shm);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, now, &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK(g.next_try_ns == now + (uint64_t)WFS_SCENE_RETRY_MS * 1000000ull);
    CHECK(g.next_try_ns == 1000000001000000000ull);   /* retry 1 s later, with the default */
    /* One ns early: refused without a look (the block is fixed, yet still not read). */
    publish(WFS_SCENE_VERSION, 9);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, g.next_try_ns - 1, &log_now),
                 WFS_SEQLOCK_EVERSION);
    CHECK_EQ_INT(wfs_seqlock_read_checked(&g, &g_shm, &g_dst, g.next_try_ns, &log_now), 0);
}

/* A writer alternates good and bad versions; a reader must never get 0 with a bad version, nor
 * a snapshot that mixes two frames. The gate is not time-blocked here (time jumps 2 s a call). */
static atomic_int g_stop;

static void *flipper(void *arg) {
    uint64_t c = 1;
    (void)arg;
    while (!atomic_load(&g_stop)) {
        publish((c & 1u) ? WFS_SCENE_VERSION : WFS_SCENE_VERSION + 1, c);
        c++;
        for (volatile int i = 0; i < 2000; i++) {
        }
    }
    return NULL;
}

static void test_version_flipping_writer(void) {
    pthread_t t;
    wfs_scene_gate_t g;
    static wfs_scene_t snap;
    long ok = 0, bad_ver = 0, torn = 0, wrong = 0, calls = 0;
    uint64_t now = 0;
    struct timespec t0, t1;

    wfs_seqlock_init_gate(&g);
    publish(WFS_SCENE_VERSION, 1);
    atomic_store(&g_stop, 0);
    CHECK(pthread_create(&t, NULL, flipper, NULL) == 0);
    timespec_get(&t0, TIME_UTC);
    do {
        int r = wfs_seqlock_read_checked(&g, &g_shm, &snap, now += MS(2000), NULL);
        calls++;
        if (r == 0) {
            ok++;
            if (snap.version != WFS_SCENE_VERSION ||
                snap.objects[0].pose.p[0] != (double)snap.t_frame_ns) {
                wrong++;
            }
        } else if (r == WFS_SEQLOCK_EVERSION) {
            bad_ver++;
        } else {
            torn++;
        }
        timespec_get(&t1, TIME_UTC);
    } while (calls < 200000 && (t1.tv_sec - t0.tv_sec) < 1);
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    printf("seqlock gate flip: %ld calls, %ld ok, %ld wrong version, %ld torn\n",
           calls, ok, bad_ver, torn);
    CHECK_EQ_INT(wrong, 0);
    CHECK(ok > 0);
    CHECK_EQ_INT(ok + bad_ver + torn, calls);
}

int main(void) {
    test_stuck_writer_is_torn_not_version();
    test_null_log_flag();
    test_next_try_for_large_time();
    test_version_flipping_writer();
    return UT_DONE();
}
