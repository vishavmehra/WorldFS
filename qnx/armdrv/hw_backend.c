/* qnx/armdrv/hw_backend.c -- serial servo back end of wfs-armdrv (P1-13). UNVERIFIED DRAFT.
 * See hw_backend.h. Thin glue: the logic is in hw_bus.c, hw_cal.c and hw_proto.c. */
/* So that clock_gettime, read, write, the timer calls and the QNX pulse macros (SIGEV_PULSE_INIT
 * is under __EXT_QNX in sys/siginfo.h, which -std=c11 alone switches off) are declared; set before
 * any include.
 * This file is under the real-time-file contract (tests/contracts/c_rt_forbidden_calls.sh): no
 * stdio, no allocation, no waiting call but a receive on the thread's own channel.
 * The Makefile may already pass -D_QNX_SOURCE, so it is set here only when it is not. */
#ifndef _QNX_SOURCE
#define _QNX_SOURCE
#endif
#include "hw_backend.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/poll.h>
#include <sys/siginfo.h>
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

/* The bus clock: a one-shot timer whose expiry is a pulse on the thread's own channel. The thread
 * arms it for the next cycle start (absolute time, so a cycle that ran long does not stretch the
 * period and a start-up that ran long does not leave a queue of old pulses) and receives that one
 * pulse. Nothing else sends to this channel, so the thread is woken by the timer and by nothing
 * else; hw_backend_close relies on that: the thread sees run == 0 within one period. */
enum { PULSE_TICK = _PULSE_CODE_MINAVAIL };

static int bus_clock_open(hw_backend_t *b) {
    struct sigevent ev;
    b->chid = -1;
    b->coid = -1;
    // VERIFY IN QNX 8.0: ChannelCreate(unsigned flags) returns the chid, or -1 with errno set
    b->chid = ChannelCreate(0);
    if (b->chid < 0) return -1;
    // VERIFY IN QNX 8.0: ConnectAttach(nd, pid, chid, index, flags) with nd 0 and pid 0 is this
    // process; _NTO_SIDE_CHANNEL keeps the connection id clear of the file descriptors
    b->coid = ConnectAttach(0, 0, b->chid, _NTO_SIDE_CHANNEL, 0);
    if (b->coid < 0) goto fail_channel;
    memset(&ev, 0, sizeof ev);
    // VERIFY IN QNX 8.0: SIGEV_PULSE_INIT(event, coid, priority, code, value); a priority of
    // SIGEV_PULSE_PRIO_INHERIT (-1) gives the pulse the priority of the thread that made the timer
    SIGEV_PULSE_INIT(&ev, b->coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_TICK, 0);
    // VERIFY IN QNX 8.0: timer_create(CLOCK_MONOTONIC, &event, &timer) with a SIGEV_PULSE event
    if (timer_create(CLOCK_MONOTONIC, &ev, &b->timer) != 0) goto fail_connection;
    return 0;
fail_connection:
    ConnectDetach(b->coid);
fail_channel:
    ChannelDestroy(b->chid);
    b->chid = -1;
    b->coid = -1;
    return -1;
}

static void bus_clock_close(hw_backend_t *b) {
    timer_delete(b->timer);
    ConnectDetach(b->coid);
    ChannelDestroy(b->chid);
    b->chid = -1;
    b->coid = -1;
}

/* Wait for the pulse of the timer armed for t_ns on CLOCK_MONOTONIC. 0 when it came, -1 when the
 * clock failed. */
static int wait_until(hw_backend_t *b, uint64_t t_ns) {
    struct itimerspec its;
    struct _pulse pulse;
    memset(&its, 0, sizeof its);
    its.it_value.tv_sec = (time_t)(t_ns / 1000000000ULL);
    its.it_value.tv_nsec = (long)(t_ns % 1000000000ULL);
    // VERIFY IN QNX 8.0: timer_settime(timer, TIMER_ABSTIME, &spec, NULL) on a CLOCK_MONOTONIC
    // timer takes an absolute time, and a time already past expires at once
    if (timer_settime(b->timer, TIMER_ABSTIME, &its, NULL) != 0) return -1;
    for (;;) {
        // VERIFY IN QNX 8.0: MsgReceivePulse(chid, &pulse, size, NULL) blocks for the next pulse and
        // returns 0 for a pulse (an rcvid above 0 would be a message), -1 with errno on an error
        int rcvid = MsgReceivePulse(b->chid, &pulse, sizeof pulse, NULL);
        if (rcvid < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (rcvid == 0 && pulse.code == PULSE_TICK) return 0;
    }
}

/* The back-off after a dead link: WFS_HW_RESTART_MS of bus periods, counted as timer pulses. 0
 * when it is over, -1 when the thread is to stop or the clock failed. */
static int back_off(hw_backend_t *b) {
    const uint64_t period_ns = (uint64_t)WFS_HW_BUS_PERIOD_US * 1000ULL;
    const unsigned ticks = (unsigned)(((uint64_t)WFS_HW_RESTART_MS * 1000ULL +
                                       WFS_HW_BUS_PERIOD_US - 1u) / WFS_HW_BUS_PERIOD_US);
    for (unsigned i = 0; i < ticks; i++) {
        if (!atomic_load(&b->run)) return -1;
        if (wait_until(b, hw_backend_now_ns() + period_ns) != 0) return -1;
    }
    return 0;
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
            if (down && !redo && back_off(b) != 0) break;
            if (hw_bus_start(&b->bus) == HW_OK) seen = atomic_load(&b->seq_cmd);
            atomic_store(&b->bus_state, b->bus.state);
            continue;
        }
        take_new_command(b, &seen);
        wfs_arm_state_t st;
        if (hw_bus_cycle(&b->bus, &st) == HW_OK) publish(b, &st);
        atomic_store(&b->bus_state, b->bus.state);
        if (wait_until(b, t0 + (uint64_t)WFS_HW_BUS_PERIOD_US * 1000ULL) != 0) break;
    }
    /* Still asked to run, so the loop ended on a clock failure, not on hw_backend_close: say the
     * bus is dead, so that send_cmd refuses and the controller sees the state age. Torque stays on
     * and the servos hold their last goal. */
    if (atomic_load(&b->run)) atomic_store(&b->bus_state, HW_BUS_DEAD);
    return NULL;
}

/* ---- the interface of sim_backend.h ---------------------------------------------------- */

/* The reason texts of hw_backend_open are put together here and handed to the caller: this file
 * prints nothing. A NULL why, or a size of 0, drops the text. */
static int say(char *why, size_t why_sz, int err, const char *a, const char *b) {
    hw_sb_t s;
    hw_sb_init(&s, why, why_sz);
    hw_sb_add(&s, a);
    hw_sb_add(&s, b);
    return err;
}

static int load_cal(hw_cal_set_t *cal, const char *path, char *why, size_t why_sz) {
    char text[WFS_HW_CAL_MAX_BYTES], inner[96];
    long n = conf_read_file(path, text, sizeof text);
    if (n < 0) return say(why, why_sz, HW_E_IO, "cannot read the calibration file ", path);
    int r = hw_cal_load(cal, text, (size_t)n, inner, sizeof inner);
    if (r != HW_OK) {
        hw_sb_t s;
        hw_sb_init(&s, why, why_sz);
        hw_sb_add(&s, "calibration ");
        hw_sb_add(&s, path);
        hw_sb_add(&s, ": ");
        hw_sb_add(&s, inner);
        return r;
    }
    return HW_OK;
}

static int start_bus(hw_backend_t *b, char *why, size_t why_sz) {
    hw_io_t io = { &b->fd, io_write, io_read, io_now, io_drain };
    hw_bus_init(&b->bus, &io, &b->cal);
    int r = hw_bus_start(&b->bus);
    if (r != HW_OK) {
        hw_sb_t s;
        hw_sb_init(&s, why, why_sz);
        hw_sb_add(&s, "servo bus: ");
        hw_sb_add(&s, hw_err_name(r));
        hw_sb_add(&s, " (channel ");
        hw_sb_add_int(&s, (long)b->bus.bad_ch);
        hw_sb_add(&s, ")");
        return r;
    }
    wfs_arm_state_t st;
    r = hw_bus_cycle(&b->bus, &st);
    if (r != HW_OK) return say(why, why_sz, r, "servo bus: no state after start-up", NULL);
    publish(b, &st);
    atomic_store(&b->bus_state, b->bus.state);
    return HW_OK;
}

int hw_backend_open(hw_backend_t *b, const char *tty_path, const char *cal_path, char *why,
                    size_t why_sz) {
    int r;
    memset(b, 0, sizeof *b);
    b->fd = -1;
    b->chid = -1;
    b->coid = -1;
    if (why != NULL && why_sz > 0) why[0] = '\0';
    if ((r = load_cal(&b->cal, cal_path, why, why_sz)) != HW_OK) return r;
    // VERIFY IN QNX 8.0: open() of the serial device node (for example /dev/ser1) with these flags
    b->fd = open(tty_path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (b->fd < 0) return say(why, why_sz, HW_E_IO, "cannot open the serial port ", tty_path);
    if ((r = start_bus(b, why, why_sz)) != HW_OK) goto fail_port;
    if (bus_clock_open(b) != 0) {
        r = say(why, why_sz, HW_E_STATE, "cannot make the bus timer and its channel", NULL);
        goto fail_port;
    }
    atomic_store(&b->run, 1);
    // VERIFY IN QNX 8.0: the new thread inherits the creator's FIFO priority (inheritsched default)
    if (pthread_create(&b->th, NULL, bus_thread, b) != 0) {
        r = say(why, why_sz, HW_E_STATE, "cannot start the bus thread", NULL);
        goto fail_clock;
    }
    return HW_OK;
fail_clock:
    bus_clock_close(b);
fail_port:
    close(b->fd);
    b->fd = -1;
    return r;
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
    pthread_join(b->th, NULL);       /* the thread sees run == 0 at its next timer pulse */
    bus_clock_close(b);
    close(b->fd);
    b->fd = -1;
}
