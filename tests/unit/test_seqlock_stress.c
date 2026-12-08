// SOURCES:
/* tests/unit/test_seqlock_stress.c -- one writer, several readers, zero torn snapshots allowed.
 *
 * The writer publishes a scene in which EVERY field is derived from one counter c. A snapshot
 * that mixes two counters is therefore detectable as a torn copy. Readers take snapshots until
 * a count or a time limit is reached. The writer is the only thread that writes the block. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "seqlock.h"
#include "ut.h"

#define N_READERS         3
#define SNAPS_PER_READER  100000L
#define TIME_LIMIT_S      2.0

static wfs_scene_t g_shared;
static atomic_int  g_stop;

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

/* Fills every field that matters from c. */
static void scene_fill(wfs_scene_t *s, uint64_t c) {
    s->version = WFS_SCENE_VERSION;
    s->t_frame_ns = c;
    s->n_objects = WFS_MAX_OBJECTS;
    s->n_places = WFS_MAX_PLACES;
    for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
        wfs_object_t *o = &s->objects[i];
        o->id = (uint32_t)(c * 7u + i);
        o->t_seen_ns = c;
        o->t_moved_ns = c + i;
        o->pose.p[0] = (double)c;
        o->pose.p[1] = (double)(c + i) * 0.5;
        o->pos_var = (double)c * 1e-9;
        o->mass_kg = (double)c + (double)i;
        memset(o->name, 'a' + (int)(c % 26), WFS_NAME_LEN - 1);
        o->name[WFS_NAME_LEN - 1] = '\0';
    }
    for (uint32_t i = 0; i < WFS_MAX_PLACES; i++) {
        wfs_place_t *p = &s->places[i];
        p->id = (uint32_t)(c * 3u + i);
        p->t_changed_ns = c;
        p->load_limit_kg = (double)c;
    }
}

/* Returns 1 if every field comes from the same counter. */
static int scene_consistent(const wfs_scene_t *s) {
    uint64_t c = s->t_frame_ns;
    if (s->version != WFS_SCENE_VERSION || (s->seq & 1u) ||
        s->n_objects != WFS_MAX_OBJECTS || s->n_places != WFS_MAX_PLACES) {
        return 0;
    }
    for (uint32_t i = 0; i < WFS_MAX_OBJECTS; i++) {
        const wfs_object_t *o = &s->objects[i];
        if (o->id != (uint32_t)(c * 7u + i) || o->t_seen_ns != c || o->t_moved_ns != c + i ||
            o->pose.p[0] != (double)c || o->pose.p[1] != (double)(c + i) * 0.5 ||
            o->pos_var != (double)c * 1e-9 || o->mass_kg != (double)c + (double)i ||
            o->name[0] != 'a' + (int)(c % 26) || o->name[WFS_NAME_LEN - 2] != o->name[0]) {
            return 0;
        }
    }
    for (uint32_t i = 0; i < WFS_MAX_PLACES; i++) {
        const wfs_place_t *p = &s->places[i];
        if (p->id != (uint32_t)(c * 3u + i) || p->t_changed_ns != c ||
            p->load_limit_kg != (double)c) {
            return 0;
        }
    }
    return 1;
}

static void *writer_main(void *arg) {
    static wfs_scene_t w;   /* private build buffer */
    uint64_t c = 1;
    (void)arg;
    while (!atomic_load(&g_stop)) {
        scene_fill(&w, c++);
        wfs_seqlock_write_scene(&g_shared, &w);
        /* A real writer publishes per camera frame, not back to back. Without a pause the
         * block is odd for most of the time and readers starve (they give up, they never tear).
         * The pause keeps the writer busy but leaves the readers room for a 22 KB copy. */
        for (volatile int i = 0; i < 20000; i++) {
        }
    }
    return (void *)(uintptr_t)c;
}

typedef struct { long ok, torn, gave_up; } reader_result_t;

static void *reader_main(void *arg) {
    reader_result_t *r = arg;
    static _Thread_local wfs_scene_t snap;
    double t_end = now_s() + TIME_LIMIT_S;
    while (r->ok < SNAPS_PER_READER && now_s() < t_end) {
        if (wfs_seqlock_read_scene(&g_shared, &snap) != 0) {
            r->gave_up++;
        } else if (scene_consistent(&snap)) {
            r->ok++;
        } else {
            r->torn++;
        }
    }
    return NULL;
}

/* The checker itself must be able to see a tear, or "zero torn" proves nothing. */
static void test_checker_detects_tear(void) {
    static wfs_scene_t a;
    scene_fill(&a, 41);
    CHECK(scene_consistent(&a));
    a.objects[17].t_seen_ns = 42;                       /* one field from the next frame */
    CHECK(!scene_consistent(&a));
    scene_fill(&a, 41);
    a.places[3].load_limit_kg = 40.0;
    CHECK(!scene_consistent(&a));
    scene_fill(&a, 41);
    a.objects[WFS_MAX_OBJECTS - 1].name[WFS_NAME_LEN - 2] = 'Z';
    CHECK(!scene_consistent(&a));
}

int main(void) {
    pthread_t wt, rt[N_READERS];
    reader_result_t res[N_READERS];
    void *wret = NULL;
    long ok = 0, torn = 0, gave_up = 0;

    test_checker_detects_tear();

    memset(res, 0, sizeof res);
    scene_fill(&g_shared, 0);   /* readers may start before the first publish */
    g_shared.seq = 0;
    CHECK(pthread_create(&wt, NULL, writer_main, NULL) == 0);
    for (int i = 0; i < N_READERS; i++) {
        CHECK(pthread_create(&rt[i], NULL, reader_main, &res[i]) == 0);
    }
    for (int i = 0; i < N_READERS; i++) {
        pthread_join(rt[i], NULL);
    }
    atomic_store(&g_stop, 1);
    pthread_join(wt, &wret);

    for (int i = 0; i < N_READERS; i++) {
        ok += res[i].ok;
        torn += res[i].torn;
        gave_up += res[i].gave_up;
        CHECK(res[i].ok > 1000);        /* the test really exercised the readers */
    }
    printf("seqlock stress: %ld consistent, %ld torn, %ld gave up; writer published %llu frames\n",
           ok, torn, gave_up, (unsigned long long)(uintptr_t)wret);
    CHECK_EQ_INT(torn, 0);
    /* gave_up is reported, not asserted: a writer preempted between begin and end makes a
     * reader hit the retry bound on a loaded machine. That is a refusal, never a torn copy. */
    CHECK((uintptr_t)wret > 1000);
    return UT_DONE();
}
