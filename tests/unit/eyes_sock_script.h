/* tests/unit/eyes_sock_script.h -- a scripted socket and a controllable clock for the wfs-eyes and
 * wfs-ask tests (host only).
 *
 * The pure files of wfs-eyes reach the network only through qnx/eyes/sockio.h. On the target
 * io.c implements it; a test includes THIS header in its one translation unit, which defines the
 * same functions over a byte script: what the peer sends (in), what we sent (out), and a clock
 * that moves by step_ns on every call. qnx/eyes/sockline.c is linked as it is (it is pure).
 * Nothing here can block: a read past the end of the script fails at once, the same result the
 * real recv_all gives at the deadline. */
#ifndef WFS_TEST_EYES_SOCK_SCRIPT_H
#define WFS_TEST_EYES_SOCK_SCRIPT_H

#include <stdint.h>
#include <string.h>

#include "../../qnx/eyes/sockio.h"

#define SCRIPT_OUT_MAX  (1u << 19)

typedef struct {
    const uint8_t *in;              /* what the peer sends */
    size_t         in_len, in_pos;
    uint8_t        out[SCRIPT_OUT_MAX];   /* what was sent to the peer */
    size_t         out_len;
    int            connect_fd;      /* eyes_tcp_connect returns this; -1 refuses */
    int            connects, closes, last_closed;
    int            send_fails;      /* 1: every send fails */
    uint64_t       now_ns, step_ns;
    uint64_t       connect_deadline_ns, last_deadline_ns;
} script_net_t;

static script_net_t g_net;

static inline void script_net_reset(void) {
    memset(&g_net, 0, sizeof g_net);
    g_net.connect_fd = 7;
    g_net.now_ns = 1000000000ULL;
    g_net.step_ns = 0;
}

/* The next bytes the peer sends. The script is not copied: it must outlive the call. */
static inline void script_net_script(const void *bytes, size_t n) {
    g_net.in = bytes;
    g_net.in_len = n;
    g_net.in_pos = 0;
    g_net.out_len = 0;
}

uint64_t eyes_now_ns(void) {
    uint64_t t = g_net.now_ns;
    g_net.now_ns += g_net.step_ns;
    return t;
}

int eyes_tcp_connect(const char *host, uint16_t port, uint64_t deadline_ns) {
    (void)host;
    (void)port;
    g_net.connects++;
    g_net.connect_deadline_ns = deadline_ns;
    return g_net.connect_fd;
}

void eyes_tcp_close(int fd) {
    g_net.closes++;
    g_net.last_closed = fd;
}

int eyes_tcp_send_all(int fd, const void *p, size_t n, uint64_t deadline_ns) {
    (void)fd;
    g_net.last_deadline_ns = deadline_ns;
    if (g_net.send_fails || g_net.out_len + n > sizeof g_net.out) return -1;
    memcpy(g_net.out + g_net.out_len, p, n);
    g_net.out_len += n;
    return 0;
}

int eyes_tcp_recv_all(int fd, void *p, size_t n, uint64_t deadline_ns) {
    (void)fd;
    g_net.last_deadline_ns = deadline_ns;
    if (g_net.in == NULL || n > g_net.in_len - g_net.in_pos) {
        if (g_net.in != NULL) g_net.in_pos = g_net.in_len;     /* the peer went away mid-way */
        return -1;
    }
    memcpy(p, g_net.in + g_net.in_pos, n);
    g_net.in_pos += n;
    return 0;
}

#endif /* WFS_TEST_EYES_SOCK_SCRIPT_H */
