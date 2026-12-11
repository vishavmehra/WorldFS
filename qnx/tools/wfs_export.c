/* qnx/tools/wfs_export.c -- wfs-export: a read-only window on /world, for the dashboard.
 *
 * The dashboard bridge runs on the host. /world lives in the QNX guest. This program is the one
 * small thing that joins them: it listens on a TCP port, and every connection gets one snapshot of
 * what any user may already read with `cat` and `ls` (the .wfs files and the tree), then the
 * connection is closed. It never reads from the peer, so there is nothing to inject into, and it
 * never writes to /world: every open below is O_RDONLY. Nothing on this page can command the arm.
 *
 *   wfs-export [-p PORT] [-w WORLD] [-t TARGET]
 *       default port 8766, default world /world. TARGET is one word (qemu, board) that the image
 *       builder passes: the guest cannot tell QEMU from a board, the one who built the image can.
 *
 * Wire format, version 1 (docs/dashboard-link.md has the same text). Plain bytes, no escaping:
 * every section is length-prefixed, so a file's own text can never look like a section header.
 *
 *   WFSX 1\n
 *   <name> <length>\n<length bytes>\n          one per section, in this order:
 *       system   the guest's own uname line, then "target <word>"
 *       clock    the guest's wall time, HH:MM:SS (local, as the tree stamps its events)
 *       status   /world/.wfs/status        timing   /world/.wfs/timing
 *       why      /world/.wfs/why           events   the newest EXPORT_EVENT_KEEP lines of .wfs/events
 *       tree     one row per place or object: kind TAB state TAB mass TAB path NL
 *                kind is p (place) or o (object); an object is a directory holding .class or .mass
 *   <name> -1\n                                 a section whose file could not be read
 *   end\n
 *
 * The snapshot is rebuilt at most every EXPORT_CACHE_MS, so ten clients cost one walk of /world.
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -D_POSIX_C_SOURCE=200809L ... qnx/tools/wfs_export.c
 * -lsocket (tools/mkimage.sh does it). The snapshot code includes no QNX header and builds on the
 * host: tests/unit/test_tools_export.c includes this file with WFS_EXPORT_NO_MAIN.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifndef WFS_EXPORT_NO_MAIN
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#endif

/* CONFIG-REQUEST: move to config.h. Where the exporter listens (all of these are about one
 * snapshot of /world, none is a control-loop number). */
#define WFS_EXPORT_PORT        8766       /* TCP port inside the guest */
#define EXPORT_CACHE_MS        250        /* one rebuild per this long, whoever asks */
#define EXPORT_SEND_TIMEOUT_S  2          /* a peer that does not read is dropped after this */
#define EXPORT_FILE_MAX        8192       /* .wfs/status, timing, why: the bridge reads 8 KiB too */
#define EXPORT_EVENT_KEEP      20         /* lines of .wfs/events kept between snapshots */
#define EXPORT_EVENT_LINE      200        /* a longer line is cut */
#define EXPORT_NODES_MAX       300        /* rows in the tree section (the bridge's MAX_NODES) */
#define EXPORT_DEPTH_MAX       4          /* levels below /world */
#define EXPORT_NAMES_MAX       128        /* entries read from one directory */
#define EXPORT_NAME_MAX        96         /* a longer name is skipped, not cut: it could not be opened */
#define EXPORT_SNAP_MAX        (160u * 1024u)

typedef struct {
    int fd;                                              /* .wfs/events, kept open between snapshots */
    char ring[EXPORT_EVENT_KEEP][EXPORT_EVENT_LINE + 1];
    int head, count;
    char part[EXPORT_EVENT_LINE + 1];                    /* a line still being written */
    size_t part_len;
} export_events_t;

typedef struct {
    char buf[EXPORT_SNAP_MAX];
    size_t len;
    int rows;                                            /* tree rows written so far */
} export_snap_t;

/* ---- reading ----------------------------------------------------------------------------- */

/* A small file into buf (NUL-terminated); the length, or -1 when it cannot be opened. O_NONBLOCK so
 * a stream that never ends cannot hold the exporter: it gives what is there and stops. */
static long export_read_file(const char *path, char *buf, size_t cap) {
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    size_t n = 0;
    if (fd < 0) {
        return -1;
    }
    while (n + 1 < cap) {
        ssize_t r = read(fd, buf + n, cap - 1 - n);
        if (r <= 0) {
            break;
        }
        n += (size_t)r;
    }
    close(fd);
    buf[n] = '\0';
    return (long)n;
}

static void export_ring_add(export_events_t *ev, const char *line) {
    if (line[0] == '\0') {
        return;
    }
    snprintf(ev->ring[ev->head], sizeof ev->ring[ev->head], "%s", line);
    ev->head = (ev->head + 1) % EXPORT_EVENT_KEEP;
    if (ev->count < EXPORT_EVENT_KEEP) {
        ev->count++;
    }
}

/* Reads what the events stream has now and adds each whole line to the ring. The stream is opened
 * once and kept, so lines that arrive between snapshots are not lost; it is reopened after an error. */
static void export_events_poll(export_events_t *ev, const char *path) {
    char chunk[1024];
    if (ev->fd < 0) {
        ev->fd = open(path, O_RDONLY | O_NONBLOCK);
        ev->part_len = 0;
        if (ev->fd < 0) {
            return;
        }
    }
    for (int rounds = 0; rounds < 64; rounds++) {
        ssize_t r = read(ev->fd, chunk, sizeof chunk);
        if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            close(ev->fd);
            ev->fd = -1;
            return;
        }
        if (r <= 0) {
            return;
        }
        for (ssize_t i = 0; i < r; i++) {
            if (chunk[i] == '\n') {
                ev->part[ev->part_len] = '\0';
                export_ring_add(ev, ev->part);
                ev->part_len = 0;
            } else if (ev->part_len < EXPORT_EVENT_LINE) {
                ev->part[ev->part_len++] = chunk[i];
            }
        }
    }
}

/* ---- the snapshot ------------------------------------------------------------------------- */

static void snap_put(export_snap_t *s, const char *p, size_t n) {
    if (s->len + n > EXPORT_SNAP_MAX) {
        n = EXPORT_SNAP_MAX - s->len;                    /* never past the buffer; the reader sees "end" missing */
    }
    memcpy(s->buf + s->len, p, n);
    s->len += n;
}

static void snap_section(export_snap_t *s, const char *name, const char *data, long n) {
    char head[48];
    int h = snprintf(head, sizeof head, "%s %ld\n", name, n);
    snap_put(s, head, (size_t)h);
    if (n >= 0) {
        snap_put(s, data, (size_t)n);
        snap_put(s, "\n", 1);
    }
}

static void snap_events(export_snap_t *s, const export_events_t *ev) {
    static char text[EXPORT_EVENT_KEEP * (EXPORT_EVENT_LINE + 1) + 1];
    size_t n = 0;
    int first = (ev->head - ev->count + EXPORT_EVENT_KEEP) % EXPORT_EVENT_KEEP;
    for (int i = 0; i < ev->count; i++) {
        const char *line = ev->ring[(first + i) % EXPORT_EVENT_KEEP];
        n += (size_t)snprintf(text + n, sizeof text - n, "%s\n", line);
    }
    snap_section(s, "events", text, (long)n);
}

/* A name the walk may put in a row: no control character (a row is one line, fields are tab
 * separated) and no dot (control files and hidden entries are not part of the tree). */
static int name_ok(const char *name) {
    size_t n = strlen(name);
    if (n == 0 || n >= EXPORT_NAME_MAX || name[0] == '.') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f) {
            return 0;
        }
    }
    return 1;
}

static int is_dir(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int cmp_names(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* First line of a property file, trailing blanks dropped; "" when it cannot be read. */
static void prop_line(const char *dir, const char *prop, char *out, size_t cap) {
    char path[512], text[64];
    long n;
    out[0] = '\0';
    snprintf(path, sizeof path, "%s/%s", dir, prop);
    n = export_read_file(path, text, sizeof text);
    if (n <= 0) {
        return;
    }
    text[strcspn(text, "\r\n")] = '\0';
    for (size_t i = strlen(text); i > 0 && (text[i - 1] == ' ' || text[i - 1] == '\t'); i--) {
        text[i - 1] = '\0';
    }
    for (char *c = text; *c != '\0'; c++) {
        if ((unsigned char)*c < 0x20) {
            *c = ' ';                                    /* a tab would end the field early */
        }
    }
    snprintf(out, cap, "%s", text);
}

static void tree_walk(export_snap_t *s, const char *dir, const char *rel, int depth) {
    static char names[EXPORT_DEPTH_MAX][EXPORT_NAMES_MAX][EXPORT_NAME_MAX];
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (d == NULL) {
        return;
    }
    while (n < EXPORT_NAMES_MAX && (e = readdir(d)) != NULL) {
        if (name_ok(e->d_name)) {                        /* shorter than EXPORT_NAME_MAX: name_ok said so */
            memcpy(names[depth][n++], e->d_name, strlen(e->d_name) + 1);
        }
    }
    closedir(d);
    qsort(names[depth], (size_t)n, EXPORT_NAME_MAX, cmp_names);
    for (int i = 0; i < n && s->rows < EXPORT_NODES_MAX; i++) {
        char path[512], r[512], probe[560], state[64], mass[64], row[700];
        snprintf(path, sizeof path, "%s/%s", dir, names[depth][i]);
        if (!is_dir(path) || (depth == 0 && (strcmp(names[depth][i], "by-class") == 0 ||
                                             strcmp(names[depth][i], "by-color") == 0))) {
            continue;
        }
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] != '\0' ? "/" : "", names[depth][i]);
        snprintf(probe, sizeof probe, "%s/.class", path);
        int object = exists(probe);
        snprintf(probe, sizeof probe, "%s/.mass", path);
        object = object || exists(probe);
        state[0] = mass[0] = '\0';
        if (object) {
            prop_line(path, ".state", state, sizeof state);
            prop_line(path, ".mass", mass, sizeof mass);
        }
        int len = snprintf(row, sizeof row, "%c\t%s\t%s\t%s\n", object ? 'o' : 'p', state, mass, r);
        snap_put(s, row, (size_t)len);
        s->rows++;
        if (!object && depth + 1 < EXPORT_DEPTH_MAX) {
            tree_walk(s, path, r, depth + 1);
        }
    }
}

/* The tree section: a length is not known until the walk is done, so the rows are written after a
 * reserved header and the header is filled in once the length is. */
static void snap_tree(export_snap_t *s, const char *root) {
    size_t at = s->len, body;
    char head[48];
    int h;
    snap_put(s, "tree 0000000000\n", 16);
    body = s->len;
    s->rows = 0;
    tree_walk(s, root, "", 0);
    h = snprintf(head, sizeof head, "tree %010zu\n", s->len - body);
    memcpy(s->buf + at, head, (size_t)h);
    snap_put(s, "\n", 1);
}

/* One snapshot of root into s. The clock and the system line are the guest's. */
static void export_build(export_snap_t *s, export_events_t *ev, const char *root,
                         const char *system) {
    static char file[EXPORT_FILE_MAX + 1];
    char path[512], hms[16] = "";
    time_t now = time(NULL);
    struct tm lt;
    s->len = 0;
    snap_put(s, "WFSX 1\n", 7);
    snap_section(s, "system", system, system[0] != '\0' ? (long)strlen(system) : -1L);
    if (localtime_r(&now, &lt) != NULL) {
        strftime(hms, sizeof hms, "%H:%M:%S", &lt);
    }
    snap_section(s, "clock", hms, (long)strlen(hms));
    static const char *const files[] = { "status", "timing", "why" };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(path, sizeof path, "%s/.wfs/%s", root, files[i]);
        snap_section(s, files[i], file, export_read_file(path, file, sizeof file));
    }
    snprintf(path, sizeof path, "%s/.wfs/events", root);
    export_events_poll(ev, path);
    snap_events(s, ev);
    snap_tree(s, root);
    snap_put(s, "end\n", 4);
}

#ifndef WFS_EXPORT_NO_MAIN
/* ---- the socket --------------------------------------------------------------------------- */

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* poll() before each send: a peer that does not read is dropped after EXPORT_SEND_TIMEOUT_S and the
 * exporter goes on to the next one (SO_SNDTIMEO would need struct timeval, which is sys/time.h). */
static void send_all(int fd, const char *p, size_t n) {
    while (n > 0) {
        struct pollfd pf = { fd, POLLOUT, 0 };
        ssize_t w;
        if (poll(&pf, 1, EXPORT_SEND_TIMEOUT_S * 1000) <= 0) {
            return;
        }
        w = send(fd, p, n, 0);
        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            return;                                      /* a peer that went away or would not read */
        }
        p += w;
        n -= (size_t)w;
    }
}

static int listen_on(int port) {
    struct sockaddr_in a;
    int one = 1, fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv) {
    static export_snap_t snap;
    static export_events_t ev = { .fd = -1 };
    const char *world = "/world", *target = "unspecified";
    char system[400] = "";
    struct utsname u;
    int port = WFS_EXPORT_PORT;
    long long built = -1;
    int srv;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "-p") == 0) {
            port = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "-w") == 0) {
            world = argv[i + 1];
        } else if (strcmp(argv[i], "-t") == 0 && strlen(argv[i + 1]) <= 16 &&
                   strspn(argv[i + 1], "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(argv[i + 1])) {
            target = argv[i + 1];
        } else {
            fprintf(stderr, "usage: wfs-export [-p PORT] [-w WORLD] [-t TARGET]\n");
            return 3;
        }
    }
    if (port < 1 || port > 65535) {
        fprintf(stderr, "wfs-export: port must be 1 to 65535\n");
        return 3;
    }
    if (uname(&u) == 0) {
        snprintf(system, sizeof system, "%.63s %.63s %.63s %.63s %.63s\ntarget %s", u.sysname, u.nodename,
                 u.release, u.version, u.machine, target);
    }
    signal(SIGPIPE, SIG_IGN);
    srv = listen_on(port);
    if (srv < 0) {
        fprintf(stderr, "wfs-export: cannot listen on port %d: %s\n", port, strerror(errno));
        return 1;
    }
    fprintf(stderr, "wfs-export: read-only view of %s on port %d\n", world, port);
    for (;;) {
        int c = accept(srv, NULL, NULL);
        if (c < 0) {
            if (errno != EINTR && errno != ECONNABORTED) {
                sleep(1);                                /* out of descriptors or memory: do not spin */
            }
            continue;
        }
        if (built < 0 || now_ms() - built >= EXPORT_CACHE_MS) {
            export_build(&snap, &ev, world, system);
            built = now_ms();
        }
        send_all(c, snap.buf, snap.len);
        close(c);
    }
}
#endif
