/* qnx/eyes/coproc_client.c -- socket I/O to the coprocessor for LABEL, nothing else.
 *
 * Lines are built and read by lane L4's coproc_proto (pure). This file connects, sends the bytes
 * it is given and returns the bytes of one reply line, bounded by a deadline
 * (WFS_COPROC_TIMEOUT_MS) and a size (the reply is untrusted text from another machine). The
 * bound comes from io.c (non-blocking socket plus a poll() with a deadline), not from
 * TimerTimeout(). Pure: the sockets are behind sockio.h. wfs-ask links this file too.
 */
#include "eyes.h"
#include "sockio.h"

int eyes_coproc_connect(const char *host, uint16_t port) {
    return eyes_tcp_connect(host, port,
                            eyes_now_ns() + (uint64_t)WFS_EYES_CONNECT_TIMEOUT_MS * 1000000ULL);
}

int eyes_coproc_roundtrip(int fd, const void *req, size_t req_len, char *reply, size_t cap) {
    uint64_t deadline = eyes_now_ns() + (uint64_t)WFS_COPROC_TIMEOUT_MS * 1000000ULL;
    if (eyes_tcp_send_all(fd, req, req_len, deadline) != 0) return -1;
    return eyes_tcp_read_line(fd, reply, cap, deadline);
}
