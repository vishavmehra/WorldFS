/* qnx/armdrv/silence.h -- when a silent monitor is the driver's own stall (pure, PROTECTED).
 *
 * wfs-armdrv brakes when it has heard no keep-alive from wfs-safety for WFS_SAFE_DRV_SILENCE_MS
 * (armdrv_watchdog_tick, io.c). If the driver's own watchdog tick came half that window late or
 * more, the driver was not running (or the whole machine was not), and the keep-alives that
 * wfs-safety sent in that time were waiting in the driver's queue, not missing: braking on that
 * would be the stall's doing, not the monitor's. In QEMU on the laptop this braked the arm every
 * few seconds with the host at full load (measured 2026-12-10), and the brake had no latch in
 * wfs-safety to clear it again.
 *
 * So the stall (the gap less one tick period) comes out of the silence. Only the time the driver
 * ran counts, so a monitor that really is dead is still braked for, after a window of running
 * time, however often the stalls come. Time is passed in; no clock, no OS call.
 */
#ifndef WFS_ARMDRV_SILENCE_H
#define WFS_ARMDRV_SILENCE_H

#include <stdint.h>

#include "config.h"

/* The last-keep-alive time to use for the check at now_ns (the caller stores it back). last_tick_ns
 * is when the previous check ran (0 = none yet) and last_ping_ns the last keep-alive (0 = none
 * heard: the monitor is not enforced yet, so 0 stays 0). The check runs every window / 4. */
static inline uint64_t armdrv_silence_base(uint64_t now_ns, uint64_t last_tick_ns,
                                           uint64_t last_ping_ns) {
    if (last_ping_ns == 0 || last_tick_ns == 0 || now_ns <= last_tick_ns ||
        now_ns <= last_ping_ns) {
        return last_ping_ns;
    }
    uint64_t window = (uint64_t)WFS_SAFE_DRV_SILENCE_MS * 1000000ULL;
    uint64_t gap = now_ns - last_tick_ns;
    if (gap < window / 2ULL) return last_ping_ns;
    uint64_t credit = gap - window / 4ULL;             /* the tick that was due is not a stall */
    uint64_t room = now_ns - last_ping_ns;
    return last_ping_ns + (credit < room ? credit : room);
}

#endif /* WFS_ARMDRV_SILENCE_H */
