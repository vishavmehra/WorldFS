/* tools/qnx_smoke.c -- smoke test for a QNX guest. Not part of the product.
 *
 * Build:  qcc -Vgcc_ntox86_64 -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 \
 *             -o qnx_smoke tools/qnx_smoke.c -lsocket
 *         (-Vgcc_ntoaarch64le for the other architecture; tools/mkimage.sh does both)
 * Both flags are needed, verified with SDP 8.0 qcc: plain -std=c11 hides clock_gettime and
 * CLOCK_MONOTONIC, and the socket calls live in libsocket, not libc.
 * Run in the guest:
 *   qnx_smoke                 print the system name, machine and the monotonic clock
 *   qnx_smoke HOST PORT       also open a TCP connection to HOST:PORT and report how long it took
 *
 * Exit status: 0 all good, 1 the connection failed, 2 usage error.
 * Only POSIX calls, so it builds on the host too (used to check this file before qcc runs).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

/* A connect() to a silent address can block for over a minute; the smoke test must not. */
#define SMOKE_CONNECT_TIMEOUT_S 5

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static int tcp_probe(const char *host, int port) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
        fprintf(stderr, "qnx_smoke: %s is not a dotted IPv4 address\n", host);
        return 2;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        perror("fcntl");
        close(fd);
        return 1;
    }
    double t0 = now_s();
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = {SMOKE_CONNECT_TIMEOUT_S, 0};
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc == 0) {
            printf("tcp %s:%d TIMEOUT after %d s\n", host, port, SMOKE_CONNECT_TIMEOUT_S);
            close(fd);
            return 1;
        }
        int err = 0;
        socklen_t len = sizeof err;
        if (rc < 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0) err = errno;
        rc = err ? -1 : 0;
        errno = err;
    }
    double dt_ms = (now_s() - t0) * 1e3;
    if (rc < 0) {
        printf("tcp %s:%d FAILED: %s (%.1f ms)\n", host, port, strerror(errno), dt_ms);
        close(fd);
        return 1;
    }
    printf("tcp %s:%d CONNECTED in %.1f ms\n", host, port, dt_ms);
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 1 && argc != 3) {
        fprintf(stderr, "usage: qnx_smoke [HOST PORT]\n");
        return 2;
    }
    struct utsname u;
    if (uname(&u) != 0) {
        perror("uname");
        return 1;
    }
    printf("hello from %s %s %s, machine %s\n", u.sysname, u.release, u.nodename, u.machine);
    printf("monotonic clock %.3f s\n", now_s());
    if (argc == 3) return tcp_probe(argv[1], atoi(argv[2]));
    return 0;
}
