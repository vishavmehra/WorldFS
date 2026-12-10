/* qnx/eyes/sockline.c -- one line from a socket, bounded (pure: it only calls eyes_tcp_recv_all). */
#include "sockio.h"

int eyes_tcp_read_line(int fd, char *buf, size_t cap, uint64_t deadline_ns) {
    size_t n = 0;
    while (n < cap) {
        char c;
        if (eyes_tcp_recv_all(fd, &c, 1, deadline_ns) != 0) return -1;
        if (c == '\n') return (int)n;
        buf[n++] = c;
    }
    return -1;                                       /* longer than the buffer */
}
