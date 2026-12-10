/* qnx/armdrv/sim_backend.c -- UDP link to the plant. UNVERIFIED DRAFT. */
#include "sim_backend.h"

#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

uint64_t sim_backend_now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0: clock_gettime(CLOCK_MONOTONIC) is the monotonic clock (U-05 resolution)
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* Sequence lock, one writer (the receive thread), any number of readers. The copy races with
 * the writer by design and is discarded when the sequence changed. */
static void slot_store(sim_backend_t *b, const wfs_arm_state_t *s) {
    unsigned q = atomic_load_explicit(&b->seq, memory_order_relaxed);
    atomic_store_explicit(&b->seq, q + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    memcpy(&b->state, s, sizeof *s);
    atomic_store_explicit(&b->seq, q + 2, memory_order_release);
}

static void slot_load(sim_backend_t *b, wfs_arm_state_t *out) {
    for (;;) {
        unsigned q1 = atomic_load_explicit(&b->seq, memory_order_acquire);
        if (q1 & 1u) continue;
        memcpy(out, &b->state, sizeof *out);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&b->seq, memory_order_relaxed) == q1) return;
    }
}

static void *rx_thread(void *arg) {
    sim_backend_t *b = arg;
    wfs_arm_state_t s;
    while (atomic_load(&b->run)) {
        // VERIFY IN QNX 8.0: recv() on a UDP socket blocks one thread only; length is exact
        ssize_t n = recv(b->fd, &s, sizeof s, 0);
        if (n != (ssize_t)sizeof s || !wfs_hdr_ok(&s.hdr, WFS_MSG_ARM_STATE)) continue;
        slot_store(b, &s);
        atomic_store(&b->t_rx_ns, sim_backend_now_ns());
    }
    return NULL;
}

int sim_backend_open(sim_backend_t *b, const char *plant_ip, uint16_t cmd_port,
                     uint16_t state_port) {
    memset(b, 0, sizeof *b);
    // VERIFY IN QNX 8.0: socket(AF_INET, SOCK_DGRAM) is served by io-sock and is running early
    b->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (b->fd < 0) return -1;

    struct sockaddr_in local;
    memset(&local, 0, sizeof local);
    local.sin_family = AF_INET;
    local.sin_port = htons(state_port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    // VERIFY IN QNX 8.0: bind() of a fixed UDP port by a non-root process (policy rule needed?)
    if (bind(b->fd, (struct sockaddr *)&local, sizeof local) != 0) goto fail;

    b->plant.sin_family = AF_INET;
    b->plant.sin_port = htons(cmd_port);
    if (inet_pton(AF_INET, plant_ip, &b->plant.sin_addr) != 1) goto fail;

    atomic_store(&b->run, 1);
    // VERIFY IN QNX 8.0: the new thread inherits the creator's FIFO priority (inheritsched default)
    if (pthread_create(&b->rx, NULL, rx_thread, b) != 0) goto fail;
    return 0;
fail:
    close(b->fd);
    b->fd = -1;
    return -1;
}

int sim_backend_open_loopback(sim_backend_t *b) {
    memset(b, 0, sizeof *b);
    b->fd = -1;
    b->loopback = 1;
    wfs_arm_state_t s;
    memset(&s, 0, sizeof s);
    wfs_hdr_init(&s.hdr, WFS_MSG_ARM_STATE, 0);
    for (int i = 0; i < WFS_ARM_NJOINTS; i++) {
        s.q[i] = 0.5 * (WFS_ARM_Q_MIN[i] + WFS_ARM_Q_MAX[i]);
    }
    s.grip_m = WFS_ARM_GRIP_MAX_M;
    slot_store(b, &s);
    atomic_store(&b->t_rx_ns, sim_backend_now_ns());
    return 0;
}

static void loopback_apply(sim_backend_t *b, const wfs_arm_cmd_t *cmd) {
    wfs_arm_state_t s;
    slot_load(b, &s);
    s.tick = cmd->tick;
    if (cmd->mode == WFS_ARM_MODE_POSITION) {
        memcpy(s.q, cmd->val, sizeof s.q);
    }
    s.grip_m = cmd->grip_target_m;
    slot_store(b, &s);
    atomic_store(&b->t_rx_ns, sim_backend_now_ns());
}

int sim_backend_send_cmd(sim_backend_t *b, const wfs_arm_cmd_t *cmd) {
    if (b->loopback) {
        loopback_apply(b, cmd);
        return 0;
    }
    // VERIFY IN QNX 8.0: sendto() on UDP never blocks when the socket buffer has room
    ssize_t n = sendto(b->fd, cmd, sizeof *cmd, 0, (const struct sockaddr *)&b->plant,
                       sizeof b->plant);
    return n == (ssize_t)sizeof *cmd ? 0 : -1;
}

int sim_backend_latest(sim_backend_t *b, wfs_arm_state_t *out, uint32_t *age_ms) {
    uint64_t t = atomic_load(&b->t_rx_ns);
    if (t == 0) return -1;
    slot_load(b, out);
    uint64_t now = sim_backend_now_ns();
    *age_ms = now > t ? (uint32_t)((now - t) / 1000000ULL) : 0;
    return 0;
}

void sim_backend_close(sim_backend_t *b) {
    if (b->loopback) return;
    atomic_store(&b->run, 0);
    // VERIFY IN QNX 8.0: shutdown()/close() wake a thread blocked in recv() on this socket
    shutdown(b->fd, SHUT_RDWR);
    close(b->fd);
    pthread_join(b->rx, NULL);
}
