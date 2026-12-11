/* qnx/tree/actuate_sock.c -- the UDP socket under wfs-tree's link to the plant (glue: it calls
 * the socket library). See actuate_sock.h. Built for QNX, and for Linux so the link can be tried
 * against the host plant; anywhere else every call answers ENOSYS.
 *
 * Needs libsocket on QNX 8.0 (qcc ... -lsocket): socket(), connect(), send(), recv() and
 * inet_pton() are not in libc there. The Makefile line is LIBS_tree := -lsocket.
 */
#include "actuate_sock.h"

#include <errno.h>
#include <string.h>

#if defined(__QNX__) || defined(__linux__)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

int act_sock_open(const char *ip, uint16_t port) {
    struct sockaddr_in peer;
    memset(&peer, 0, sizeof peer);
    peer.sin_family = AF_INET;
    peer.sin_port = htons(port);
    if (ip == NULL || inet_pton(AF_INET, ip, &peer.sin_addr) != 1) {
        return -EINVAL;
    }
    // VERIFY IN QNX 8.0: socket(AF_INET, SOCK_DGRAM) is served by io-sock and is running early
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -errno;
    }
    // VERIFY IN QNX 8.0: connect() on a datagram socket fixes the peer; send() and recv() then
    // speak to it alone and no other sender's datagram is read
    if (connect(fd, (struct sockaddr *)&peer, sizeof peer) != 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    // VERIFY IN QNX 8.0: fcntl(F_SETFL, O_NONBLOCK) on a socket makes recv() return EAGAIN
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) != 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    return fd;
}

void act_sock_close(int fd) {
    if (fd >= 0) {
        close(fd);
    }
}

int act_sock_send(int fd, const void *buf, size_t n) {
    ssize_t r;
    do {
        // VERIFY IN QNX 8.0: send() on a connected UDP socket never blocks when the buffer has room
        r = send(fd, buf, n, 0);
    } while (r < 0 && errno == EINTR);
    if (r < 0) {
        return errno;
    }
    return (size_t)r == n ? 0 : EIO;
}

int act_sock_recv(int fd, void *buf, size_t cap, int timeout_ms, size_t *n) {
    if (timeout_ms > 0) {
        struct pollfd p;
        p.fd = fd;
        p.events = POLLIN;
        p.revents = 0;
        // VERIFY IN QNX 8.0 (docs: poll() on a socket, as wfs-eyes does): returns 0 on the timeout
        int r = poll(&p, 1, timeout_ms);
        if (r < 0) {
            return errno;
        }
        if (r == 0) {
            return EAGAIN;
        }
    }
    ssize_t r = recv(fd, buf, cap, 0);
    if (r < 0) {
        return errno;                       /* EAGAIN when nothing is queued: the socket is non-blocking */
    }
    *n = (size_t)r;
    return 0;
}

#else /* no socket library: every call says so */

int act_sock_open(const char *ip, uint16_t port) {
    (void)ip; (void)port;
    return -ENOSYS;
}

void act_sock_close(int fd) {
    (void)fd;
}

int act_sock_send(int fd, const void *buf, size_t n) {
    (void)fd; (void)buf; (void)n;
    return ENOSYS;
}

int act_sock_recv(int fd, void *buf, size_t cap, int timeout_ms, size_t *n) {
    (void)fd; (void)buf; (void)cap; (void)timeout_ms; (void)n;
    return ENOSYS;
}

#endif
