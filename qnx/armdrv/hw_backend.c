/* qnx/armdrv/hw_backend.c -- serial servo back end of wfs-armdrv (P1-13). UNVERIFIED DRAFT.
 * See hw_backend.h. Thin glue: the logic is in hw_bus.c, hw_cal.c and hw_proto.c. */
/* So that clock_gettime, read, write and nanosleep are declared under -std=c11; set before any
 * include. The same line is in qnx/tools/cookbook/any_language.c. */
#define _POSIX_C_SOURCE 200809L
#include "hw_backend.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/poll.h>
#include <time.h>
#include <unistd.h>

#include "conf.h"

uint64_t hw_backend_now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0: clock_gettime(CLOCK_MONOTONIC) is the monotonic clock (U-05 resolution)
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* ---- sequence-locked slots, the pattern of sim_backend.c: one writer, any readers --------- */

static void slot_store(atomic_uint *seq, void *dst, const void *src, size_t n) {
    unsigned q = atomic_load_explicit(seq, memory_order_relaxed);
    atomic_store_explicit(seq, q + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    memcpy(dst, src, n);
    atomic_store_explicit(seq, q + 2, memory_order_release);
}

/* Returns the sequence number the copy belongs to. */
static unsigned slot_load(atomic_uint *seq, const void *src, void *out, size_t n) {
    for (;;) {
        unsigned q1 = atomic_load_explicit(seq, memory_order_acquire);
        if (q1 & 1u) continue;
        memcpy(out, src, n);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(seq, memory_order_relaxed) == q1) return q1;
    }
}

/* ---- hw_io_t over a file descriptor ---------------------------------------------------- */

static int io_write(void *ctx, const uint8_t *buf, size_t n) {
    int fd = *(int *)ctx;
    size_t done = 0;
    for (int spins = 0; done < n && spins < 50; spins++) {
        // VERIFY IN QNX 8.0: write() on a non-blocking serial fd takes what the output queue has
        // room for and returns EAGAIN when it is full
        ssize_t w = write(fd, buf + done, n - done);
        if (w > 0) {
            done += (size_t)w;
        } else if (w < 0 && (errno == EAGAIN || errno == EINTR)) {
            struct pollfd p = { fd, POLLOUT, 0 };
            if (poll(&p, 1, 1) < 0 && errno != EINTR) return -1;
        } else {
            return -1;
        }
    }
    return done == n ? (int)n : -1;
}

static int io_read(void *ctx, uint8_t *buf, size_t cap, uint32_t timeout_us) {
    int fd = *(int *)ctx;
    struct pollfd p = { fd, POLLIN, 0 };
    // VERIFY IN QNX 8.0: poll() on a serial fd reports POLLIN when a byte has arrived, and its
    // timeout is in milliseconds (so a reply timeout is rounded up to a whole millisecond)
    int pr = poll(&p, 1, (int)((timeout_us + 999u) / 1000u));
    if (pr < 0) return errno == EINTR ? 0 : -1;
    if (pr == 0) return 0;
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
    // VERIFY IN QNX 8.0: read() on a non-blocking serial fd returns the bytes that are there
    ssize_t n = read(fd, buf, cap);
    if (n < 0) return (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    return (int)n;
}

static uint64_t io_now(void *ctx) {
    (void)ctx;
    return hw_backend_now_ns();
}

static void io_drain(void *ctx) {
    int fd = *(int *)ctx;
    uint8_t junk[64];
    for (int i = 0; i < 32; i++) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 0) <= 0 || !(p.revents & POLLIN)) return;
        if (read(fd, junk, sizeof junk) <= 0) return;
    }
}

/* ---- the bus thread -------------------------------------------------------------------- */

static void sleep_until(uint64_t t_ns) {
    uint64_t now = hw_backend_now_ns();
    if (t_ns <= now) return;
    uint64_t d = t_ns - now;
    struct timespec ts = { (time_t)(d / 1000000000ULL), (long)(d % 1000000000ULL) };
    // VERIFY IN QNX 8.0: nanosleep() returns early on a signal, which only shortens the wait
    nanosleep(&ts, NULL);
}

static void publish(hw_backend_t *b, const wfs_arm_state_t *st) {
    slot_store(&b->seq_state, &b->state, st, sizeof *st);
    atomic_store(&b->t_rx_ns, hw_backend_now_ns());
}

static void take_new_command(hw_backend_t *b, unsigned *seen) {
    wfs_arm_cmd_t c;
    if (atomic_load_explicit(&b->seq_cmd, memory_order_acquire) == *seen) return;
    unsigned q = slot_load(&b->seq_cmd, &b->cmd, &c, sizeof c);
    *seen = q;
    (void)hw_bus_set_goal(&b->bus, &c);       /* a refusal is counted in b->bus.st.refused */
}

static void *bus_thread(void *arg) {
    hw_backend_t *b = arg;
    unsigned seen = atomic_load(&b->seq_cmd);
    while (atomic_load(&b->run)) {
        uint64_t t0 = hw_backend_now_ns();
        int redo = atomic_exchange(&b->want_restart, 0);
        int down = b->bus.state == HW_BUS_DEAD || b->bus.state == HW_BUS_NEW;
        if (redo || down) {
            if (down && !redo) {
                struct timespec ts = { 0, (long)WFS_HW_RESTART_MS * 1000000L };
                nanosleep(&ts, NULL);
            }
            if (hw_bus_start(&b->bus) == HW_OK) seen = atomic_load(&b->seq_cmd);
            atomic_store(&b->bus_state, b->bus.state);
            continue;
        }
        take_new_command(b, &seen);
        wfs_arm_state_t st;
        if (hw_bus_cycle(&b->bus, &st) == HW_OK) publish(b, &st);
        atomic_store(&b->bus_state, b->bus.state);
        sleep_until(t0 + (uint64_t)WFS_HW_BUS_PERIOD_US * 1000ULL);
    }
    return NULL;
}

/* ---- the interface of sim_backend.h ---------------------------------------------------- */

static int load_cal(hw_cal_set_t *cal, const char *path) {
    char text[WFS_HW_CAL_MAX_BYTES], why[96];
    long n = conf_read_file(path, text, sizeof text);
    if (n < 0) {
        fprintf(stderr, "wfs-armdrv: cannot read the calibration file %s\n", path);
        return -1;
    }
    if (hw_cal_load(cal, text, (size_t)n, why, sizeof why) != HW_OK) {
        fprintf(stderr, "wfs-armdrv: calibration %s: %s\n", path, why);
        return -1;
    }
    return 0;
}

static int start_bus(hw_backend_t *b) {
    hw_io_t io = { &b->fd, io_write, io_read, io_now, io_drain };
    hw_bus_init(&b->bus, &io, &b->cal);
    int r = hw_bus_start(&b->bus);
    if (r != HW_OK) {
        fprintf(stderr, "wfs-armdrv: servo bus: %s (channel %d)\n", hw_err_name(r), b->bus.bad_ch);
        return -1;
    }
    wfs_arm_state_t st;
    if (hw_bus_cycle(&b->bus, &st) != HW_OK) {
        fprintf(stderr, "wfs-armdrv: servo bus: no state after start-up\n");
        return -1;
    }
    publish(b, &st);
    atomic_store(&b->bus_state, b->bus.state);
    return 0;
}

int hw_backend_open(hw_backend_t *b, const char *tty_path, const char *cal_path) {
    memset(b, 0, sizeof *b);
    b->fd = -1;
    if (load_cal(&b->cal, cal_path) != 0) return -1;
    // VERIFY IN QNX 8.0: open() of the serial device node (for example /dev/ser1) with these flags
    b->fd = open(tty_path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (b->fd < 0) {
        fprintf(stderr, "wfs-armdrv: cannot open the serial port %s\n", tty_path);
        return -1;
    }
    if (start_bus(b) != 0) goto fail;
    atomic_store(&b->run, 1);
    // VERIFY IN QNX 8.0: the new thread inherits the creator's FIFO priority (inheritsched default)
    if (pthread_create(&b->th, NULL, bus_thread, b) != 0) goto fail;
    return 0;
fail:
    close(b->fd);
    b->fd = -1;
    return -1;
}

int hw_backend_send_cmd(hw_backend_t *b, const wfs_arm_cmd_t *cmd) {
    int32_t raw[HW_NCH];
    uint16_t torque;
    if (atomic_load(&b->bus_state) != HW_BUS_READY) return -1;
    if (hw_cal_cmd_to_raw(&b->cal, cmd, raw, &torque) != HW_OK) return -1;   /* nothing is sent */
    slot_store(&b->seq_cmd, &b->cmd, cmd, sizeof *cmd);
    return 0;
}

int hw_backend_latest(hw_backend_t *b, wfs_arm_state_t *out, uint32_t *age_ms) {
    uint64_t t = atomic_load(&b->t_rx_ns);
    if (t == 0) return -1;
    slot_load(&b->seq_state, &b->state, out, sizeof *out);
    uint64_t now = hw_backend_now_ns();
    *age_ms = now > t ? (uint32_t)((now - t) / 1000000ULL) : 0;
    return 0;
}

void hw_backend_restart(hw_backend_t *b) {
    atomic_store(&b->want_restart, 1);
}

void hw_backend_close(hw_backend_t *b) {
    if (b->fd < 0) return;
    atomic_store(&b->run, 0);
    pthread_join(b->th, NULL);       /* the thread wakes within one poll timeout */
    close(b->fd);
    b->fd = -1;
}
