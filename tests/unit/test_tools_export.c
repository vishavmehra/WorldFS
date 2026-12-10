// SOURCES:
/* tests/unit/test_tools_export.c -- wfs-export, the read-only window on /world (qnx/tools/wfs_export.c).
 *
 * The snapshot code is plain POSIX file reading, so the test builds a small /world as ordinary
 * directories under build/host/export_world/ and calls export_build() as main does. The expected
 * snapshot below is the literal that tests/py/test_dashboard_qnx.py feeds the bridge's parser: the
 * two tests are tied together by that text, so a change to the wire format fails both.
 * The shims are for the host compiler only (MinGW has no lstat, O_NONBLOCK or localtime_r). */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#define MKDIR(p) _mkdir(p)
#define lstat stat
#define O_NONBLOCK _O_BINARY
#define localtime_r(t, r) (localtime_s((r), (t)) == 0 ? (r) : NULL)
#else
#define MKDIR(p) mkdir((p), 0777)
#endif

#define WFS_EXPORT_NO_MAIN
#include "../../qnx/tools/wfs_export.c"
#include "ut.h"

#define W "build/host/export_world"

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static void append(const char *path, const char *text) {
    FILE *f = fopen(path, "ab");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static void object(const char *dir, const char *cls, const char *mass, const char *state) {
    char p[160];
    MKDIR(dir);
    snprintf(p, sizeof p, "%s/.class", dir);
    put(p, cls);
    snprintf(p, sizeof p, "%s/.mass", dir);
    put(p, mass);
    snprintf(p, sizeof p, "%s/.state", dir);
    put(p, state);
}

static void make_world(void) {
    MKDIR("build/host");
    MKDIR(W);
    MKDIR(W "/.wfs");
    put(W "/.wfs/status", "WorldFS 0.1.0   mode: act   stop: clear\nqueue   0 waiting\nlast    none\n");
    put(W "/.wfs/timing", "period_us 1000\nmax_us 41\n");
    put(W "/.wfs/why", "");
    put(W "/.wfs/events", "10:41:01 appear shelf/gear\n10:41:07 moved shelf/gear -> orders/1042\n");
    MKDIR(W "/.hidden");                                 /* a dot entry is not part of the tree */
    MKDIR(W "/by-class");                                /* a view, not a place */
    MKDIR(W "/shelf");
    object(W "/shelf/gear", "gear\n", "0.310 kg (estimated)\n", "visible\n");
    object(W "/shelf/vial", "vial\n", "0.018\tkg\n", "moving\n");   /* a tab inside must not end a field */
    MKDIR(W "/orders");
    MKDIR(W "/orders/1042");
    object(W "/orders/1042/bearing", "bearing\n", "0.142 kg\n", "visible\n");
    MKDIR(W "/bench");
}

/* What the fixture must produce, with the clock section cut out (it is the time of the test run). */
static const char *const EXPECT_BODY =
    "status 71\nWorldFS 0.1.0   mode: act   stop: clear\nqueue   0 waiting\nlast    none\n\n"
    "timing 25\nperiod_us 1000\nmax_us 41\n\n"
    "why 0\n\n"
    "events 68\n10:41:01 appear shelf/gear\n10:41:07 moved shelf/gear -> orders/1042\n\n"
    "tree 0000000157\np\t\t\tbench\n"
    "p\t\t\torders\n"
    "p\t\t\torders/1042\n"
    "o\tvisible\t0.142 kg\torders/1042/bearing\n"
    "p\t\t\tshelf\n"
    "o\tvisible\t0.310 kg (estimated)\tshelf/gear\n"
    "o\tmoving\t0.018 kg\tshelf/vial\n\n"
    "end\n";

static export_snap_t SNAP;
static export_events_t EV = { .fd = -1 };

/* The text after the clock section, which is "clock 8\nHH:MM:SS\n" (or "clock 0" if no clock). */
static const char *after_clock(const char *snap) {
    const char *c = strstr(snap, "clock ");
    c = c ? strchr(c, '\n') : NULL;                      /* end of "clock 8" */
    c = c ? strchr(c + 1, '\n') : NULL;                  /* end of the time */
    return c ? c + 1 : "";
}

int main(void) {
    make_world();
    export_build(&SNAP, &EV, W, "QNX worldfs 8.0.0 2026/10/30 x86pc x86_64\ntarget qemu");
    SNAP.buf[SNAP.len] = '\0';
    CHECK(strncmp(SNAP.buf, "WFSX 1\nsystem 53\nQNX worldfs 8.0.0 2026/10/30 x86pc x86_64\ntarget qemu\nclock 8\n", 79) == 0);
    CHECK_EQ_INT((int)strlen(SNAP.buf), (int)SNAP.len);
    const char *body = after_clock(SNAP.buf);
    CHECK_EQ_INT((int)strlen(body), (int)strlen(EXPECT_BODY));
    CHECK_STR_EQ(body, EXPECT_BODY);
    CHECK_EQ_INT(SNAP.rows, 7);

    /* No system line (uname failed): the section is absent, and the rest is unchanged. */
    export_build(&SNAP, &EV, W, "");
    SNAP.buf[SNAP.len] = '\0';
    CHECK(strncmp(SNAP.buf, "WFSX 1\nsystem -1\nclock 8\n", 25) == 0);
    CHECK_STR_EQ(after_clock(SNAP.buf), EXPECT_BODY);

    /* Events that arrive between snapshots are kept; only the newest EXPORT_EVENT_KEEP stay. */
    append(W "/.wfs/events", "10:41:09 stop set by lead\n");
    export_build(&SNAP, &EV, W, "");
    SNAP.buf[SNAP.len] = '\0';
    CHECK(strstr(SNAP.buf, "10:41:09 stop set by lead\n") != NULL);
    CHECK(strstr(SNAP.buf, "10:41:01 appear shelf/gear\n") != NULL);
    for (int i = 0; i < 25; i++) {
        char line[64];
        snprintf(line, sizeof line, "11:00:%02d tick %d\n", i, i);
        append(W "/.wfs/events", line);
    }
    export_build(&SNAP, &EV, W, "");
    SNAP.buf[SNAP.len] = '\0';
    CHECK(strstr(SNAP.buf, "10:41:01 appear") == NULL);
    CHECK(strstr(SNAP.buf, "11:00:24 tick 24\n") != NULL);
    CHECK(strstr(SNAP.buf, "11:00:05 tick 5\n") != NULL);
    CHECK(strstr(SNAP.buf, "11:00:04 tick 4\n") == NULL);

    /* A file that cannot be read is "-1", and the snapshot still ends properly. */
    {
        export_snap_t *s = &SNAP;
        static export_events_t none = { .fd = -1 };
        export_build(s, &none, W "/nowhere", "");
        s->buf[s->len] = '\0';
        CHECK(strstr(s->buf, "status -1\ntiming -1\nwhy -1\nevents 0\n\ntree 0000000000\n\nend\n") != NULL);
    }

    /* Names the walk refuses: a dot, a control character, nothing, a name too long to open. */
    CHECK(name_ok("gear"));
    CHECK(name_ok("pr\xc3\xa9\x63ision-608zz"));
    CHECK(!name_ok(".wfs"));
    CHECK(!name_ok(""));
    CHECK(!name_ok("a\tb"));
    CHECK(!name_ok("a\nb"));
    CHECK(!name_ok("a\x01" "b"));
    {
        char longname[200];
        memset(longname, 'x', sizeof longname);
        longname[EXPORT_NAME_MAX] = '\0';
        CHECK(!name_ok(longname));
        longname[EXPORT_NAME_MAX - 1] = '\0';
        CHECK(name_ok(longname));
    }
    return UT_DONE();
}
