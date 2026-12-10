/* qnx/safety/rtlog.h -- the one way wfs-ctrl, wfs-safety and wfs-armdrv write a message after
 * they have started: the QNX system logger, slog2 (read it with `slog2info`).
 *
 * Why not stderr: a write to the console can block on a slow terminal, and the stop path and the
 * 1 kHz loop must never wait for one (invariant I-6; c_rt_forbidden_calls). slog2 writes into a
 * shared buffer. The buffer set is registered with SLOG2_LIMIT_RETRIES, so a write that cannot
 * get the buffer gives up with EBUSY after WFS_RTLOG_RETRIES tries instead of looping, and with
 * SLOG2_QUIET, so a failed write never falls back to stderr.
 *
 * Use: slog2f(buf, 0, SLOG2_WARNING, "text %d", n) with the handle rtlog_open() returned. A NULL
 * handle (the logger is not running) makes slog2f fail with EFAULT and nothing else, so a caller
 * needs no check. Never call it from the 1 kHz loop itself: it counts errors and the other
 * thread reports them.
 *
 * Link with -lslog2 (Makefile LIBS_<process>).
 *
 * QNX 8.0 headers (built with qcc, not run): slog2_register sys/slog2.h:349, slog2f :202,
 * slog2_buffer_set_config_t :121-133, slog2_buffer_config_t :107-113, SLOG2_LIMIT_RETRIES :88,
 * SLOG2_QUIET :91, SLOG2_MAX_BUFFERS :35, severities SLOG2_CRITICAL :42 .. SLOG2_INFO :46.
 * [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/s/slog2_register.html
 * and .../slog2f.html: slog2f with a NULL buffer and no default returns -1, errno EFAULT;
 * "Use the -l slog2 option to qcc"; SLOG2_LIMIT_RETRIES makes a write fail with EBUSY.]
 * VERIFY IN QNX 8.0: slogger2 runs in the boot image and libslog2.so.1 is in it (the image
 * builder must add it); without them rtlog_open() returns NULL and nothing is logged.
 */
#ifndef WFS_RTLOG_H
#define WFS_RTLOG_H

#include <string.h>
#include <sys/slog2.h>

#ifndef WFS_RTLOG_PAGES
#define WFS_RTLOG_PAGES    4    /* CONFIG-REQUEST: move to config.h. 4 KB pages of one buffer */
#endif
#ifndef WFS_RTLOG_RETRIES
#define WFS_RTLOG_RETRIES  8    /* CONFIG-REQUEST: move to config.h. tries to get the buffer */
#endif

/* Register one buffer set named after the process. Start-up only. NULL on failure. */
static inline slog2_buffer_t rtlog_open(const char *process_name) {
    slog2_buffer_set_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.num_buffers = 1;
    cfg.buffer_set_name = process_name;
    cfg.verbosity_level = SLOG2_INFO;          /* everything the processes say is INFO or above */
    cfg.buffer_config[0].buffer_name = "log";
    cfg.buffer_config[0].num_pages = WFS_RTLOG_PAGES;
    cfg.max_retries = WFS_RTLOG_RETRIES;
    slog2_buffer_t handle[SLOG2_MAX_BUFFERS] = { NULL };
    if (slog2_register(&cfg, handle, SLOG2_LIMIT_RETRIES | SLOG2_QUIET) != 0) return NULL;
    return handle[0];
}

#endif /* WFS_RTLOG_H */
