/* qnx/eyes/sockio.h -- bounded TCP I/O for wfs-eyes and wfs-ask: the seam between pure and glue.
 *
 * Every call takes a DEADLINE (CLOCK_MONOTONIC nanoseconds, from eyes_now_ns()) and gives up
 * when it passes. The sockets are non-blocking; the only place that waits is io.c.
 * Why not TimerTimeout(): the 8.0 TimerTimeout page lists the calls it covers and connect(),
 * recv() and send() are not among them (VERIFY-LIST, topic timertimeout). poll() with a timeout
 * is documented for sockets, including "a socket that connects asynchronously indicates that it's
 * ready for writing" (poll page, SDP 8.0).
 *
 * This header holds no OS type, so the pure files (intake.c, detect.c, coproc_client.c,
 * labeler.c, pipeline.c, sockline.c, ask/request.c) include it and compile on the host. The
 * functions below are the glue: io.c implements them on the target, and a host test links a
 * scripted stand-in (tests/unit/eyes_sock_script.h) in its place.
 */
#ifndef WFS_EYES_SOCKIO_H
#define WFS_EYES_SOCKIO_H

#include <stddef.h>
#include <stdint.h>

/* CONFIG-REQUEST: tunable, longest wait for a connection to be made. */
#ifndef WFS_EYES_CONNECT_TIMEOUT_MS
#define WFS_EYES_CONNECT_TIMEOUT_MS   3000
#endif
/* CONFIG-REQUEST: tunable, longest a camera frame may take from its first byte to its last, and
 * the longest the stream may be silent before the connection is dropped and made again. */
#ifndef WFS_EYES_FRAME_TIMEOUT_MS
#define WFS_EYES_FRAME_TIMEOUT_MS     10000
#endif

/* io.c: CLOCK_MONOTONIC in nanoseconds, the time base of every deadline and of the scene. */
uint64_t eyes_now_ns(void);

/* io.c: connects to a dotted-quad address. Returns a non-blocking fd, or -1. */
int eyes_tcp_connect(const char *host, uint16_t port, uint64_t deadline_ns);

/* io.c: closes a socket this file made. */
void eyes_tcp_close(int fd);

/* io.c: 0 when all n bytes were moved; -1 on a close, an error or the deadline. */
int eyes_tcp_send_all(int fd, const void *p, size_t n, uint64_t deadline_ns);
int eyes_tcp_recv_all(int fd, void *p, size_t n, uint64_t deadline_ns);

/* sockline.c (pure): reads one line, one byte at a time so nothing after the line end is
 * consumed. Returns the length without the "\n" (a trailing "\r" is left in: the parsers refuse
 * it), or -1: the deadline, a close, an error, or a line longer than cap. */
int eyes_tcp_read_line(int fd, char *buf, size_t cap, uint64_t deadline_ns);

#endif /* WFS_EYES_SOCKIO_H */
