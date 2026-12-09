/* qnx/eyes/io.c -- the sockets and the clock of wfs-eyes (glue). Linked into wfs-ask as well.
 *
 * The pattern for every operation: try it on the non-blocking socket; on EAGAIN wait until the
 * deadline with poll() and try again. Nothing here depends on TimerTimeout() or SO_RCVTIMEO.
 * The pure files see only sockio.h: they never include a socket header (c_pure_files).
 *
 * Docs, SDP 8.0 poll page (https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/poll.html):
 *   #include <sys/poll.h>;  int poll(struct pollfd *fds, nfds_t nfds, int timeout);
 *   timeout is in milliseconds, 0 returns at once, -1 blocks; returns >0 selected, 0 timed out,
 *   -1 with errno (EINTR: "A signal was caught during poll()").
 *   "A file descriptor for a socket that connects asynchronously indicates that it's ready for
 *   writing"; "If the remote end of a socket is closed, poll() indicates both POLLIN and POLLHUP".
 *   "Not all managers support POLLPRI, POLLWRBAND, POLLERR, and POLLHUP." -> the socket manager
 *   is not named, so POLLERR/POLLHUP are only hints here: a ready result of any kind ends the
 *   wait and the next recv()/send() reports the real state.
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <unistd.h>

#include "sockio.h"

uint64_t eyes_now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clock_gettime.html): clock_gettime(CLOCK_MONOTONIC) on QNX 8.0
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* Waits until fd may be read (for_write 0) or written (1), or until deadline_ns. 0: try the
 * operation now (it may still say EAGAIN: a hint, not a promise); -1: the deadline passed. */
static int sock_wait(int fd, int for_write, uint64_t deadline_ns) {
    for (;;) {
        uint64_t now = eyes_now_ns();
        if (now >= deadline_ns) return -1;
        uint64_t left_ms = (deadline_ns - now + 999999ULL) / 1000000ULL;
        if (left_ms > 60000ULL) left_ms = 60000ULL;     /* an int of milliseconds, kept small */
        struct pollfd p = { fd, (short)(for_write ? POLLOUT : POLLIN), 0 };
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/poll.html): poll() on a TCP socket from the io-sock stack wakes when data can be read, or the connect finishes (POLLOUT)
        int r = poll(&p, 1, (int)left_ms);
        if (r > 0) return 0;
        if (r == 0) continue;                           /* timed out: the deadline check decides */
        if (errno == EINTR) continue;
        return 0;                                       /* odd error: let the real call report it */
    }
}

static int would_block(int e) {
    return e == EAGAIN || e == EWOULDBLOCK;
}

static int make_nonblocking(int fd) {
    // QNX 8.0 headers: F_GETFL fcntl.h:129; F_SETFL fcntl.h:130; O_NONBLOCK fcntl.h:78 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/f/fcntl.html] fcntl(fd, F_GETFL) and F_SETFL with O_NONBLOCK (the page lists O_NONBLOCK as a status flag and says nothing of its effect on a socket: the recv/send/connect markers below ask that)
    int fl = fcntl(fd, F_GETFL);
    if (fl == -1) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* The result of a connect() that was left running: 0 connected, -1 it failed. */
static int connect_result(int fd) {
    int err = 0;
    socklen_t len = sizeof err;
    // VERIFY IN QNX 8.0: getsockopt(SO_ERROR) after the socket became writable reports the result
    // of a non-blocking connect() (the 8.0 getsockopt page returned 404; POSIX and the 7.0 page
    // document SO_ERROR)
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) return -1;
    return err == 0 ? 0 : -1;
}

void eyes_tcp_close(int fd) {
    if (fd >= 0) close(fd);
}

int eyes_tcp_connect(const char *host, uint16_t port, uint64_t deadline_ns) {
    // VERIFY IN QNX 8.0: socket(AF_INET, SOCK_STREAM, 0) with the io-sock stack running
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    // QNX 8.0 headers: inet_pton arpa/inet.h:139 (built with qcc, not run). inet_pton() exists in libsocket on SDP 8.0
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1 || make_nonblocking(fd) != 0) {
        close(fd);
        return -1;
    }
    // VERIFY IN QNX 8.0: connect() to the host through the QEMU user-mode network (10.0.2.2)
    // returns -1 with EINPROGRESS on a non-blocking socket, then poll() for POLLOUT says it ended
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) return fd;
    if (errno != EINPROGRESS && errno != EINTR) { close(fd); return -1; }
    if (sock_wait(fd, 1, deadline_ns) != 0) { close(fd); return -1; }
    if (connect_result(fd) != 0) { close(fd); return -1; }
    return fd;
}

int eyes_tcp_send_all(int fd, const void *buf, size_t n, uint64_t deadline_ns) {
    const char *p = buf;
    while (n > 0) {
        // QNX 8.0 headers: MSG_NOSIGNAL sys/socket.h:547 (built with qcc, not run). send() with MSG_NOSIGNAL (no SIGPIPE when the peer is gone) exists
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w > 0) { p += w; n -= (size_t)w; continue; }
        if (w == -1 && errno == EINTR) continue;
        if (w == -1 && would_block(errno)) {
            if (sock_wait(fd, 1, deadline_ns) != 0) return -1;
            continue;
        }
        return -1;
    }
    return 0;
}

int eyes_tcp_recv_all(int fd, void *buf, size_t n, uint64_t deadline_ns) {
    uint8_t *p = buf;
    while (n > 0) {
        // VERIFY IN QNX 8.0: recv() returns 0 on an orderly close, -1 with EAGAIN when no data
        ssize_t r = recv(fd, p, n, 0);
        if (r > 0) { p += r; n -= (size_t)r; continue; }
        if (r == -1 && errno == EINTR) continue;
        if (r == -1 && would_block(errno)) {
            if (sock_wait(fd, 0, deadline_ns) != 0) return -1;
            continue;
        }
        return -1;                                   /* closed (0) or an error */
    }
    return 0;
}
