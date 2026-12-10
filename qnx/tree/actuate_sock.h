/* qnx/tree/actuate_sock.h -- the UDP socket under wfs-tree's link to the plant: the seam between
 * actuate_net.c (what to say and when) and the operating system (glue; P1-6, P1-7).
 *
 * The datagram socket is connected to the plant, so send() and recv() speak to that one address
 * and nobody else's datagram is read. It never blocks except in act_sock_recv()'s own wait, and
 * that wait is bounded by the timeout the caller gives. This header holds no OS type: a host
 * test (test_tree_actuate_net.c) defines the four functions itself, a scripted plant behind them,
 * in place of actuate_sock.c.
 *
 * On a system without these calls (the Windows host build) actuate_sock.c answers ENOSYS to
 * everything, so the pure files and their tests build everywhere.
 */
#ifndef WFS_ACTUATE_SOCK_H
#define WFS_ACTUATE_SOCK_H

#include <stddef.h>
#include <stdint.h>

/* A non-blocking UDP socket connected to the dotted-quad address ip, port. Returns the descriptor
 * (0 or more) or minus an errno (EINVAL for an address that is not dotted-quad). */
int  act_sock_open(const char *ip, uint16_t port);

void act_sock_close(int fd);

/* One datagram out. 0 or an errno. */
int  act_sock_send(int fd, const void *buf, size_t n);

/* One datagram in, into buf (a longer one is cut to cap bytes; the caller's length check refuses
 * it). timeout_ms 0 reads only what is already queued; above 0 waits up to that long for one.
 * 0 and *n set, EAGAIN (none came), EINTR (a signal; ask again) or another errno. */
int  act_sock_recv(int fd, void *buf, size_t cap, int timeout_ms, size_t *n);

#endif /* WFS_ACTUATE_SOCK_H */
