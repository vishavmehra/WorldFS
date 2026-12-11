#!/usr/bin/env python3
"""The same spin test as tick_probe.c "stall", for the Linux host QEMU runs on (WSL2 here).

  stall_host.py [seconds]      default 10; prints one STALL line with the fields tick_probe prints

It spins on time.perf_counter_ns() and counts the jumps. The guest's stalls (tick_probe stall) can
then be put next to what a plain Linux process on the same host sees at the same time: a guest that
stalls far more has lost its CPU to something the host decided about the QEMU threads, not to
anything in WorldFS. Python is slower per loop than C (a few hundred ns), so the 5 us count is
a little high here; the 1 ms and 4 ms counts are not affected. Standard library only.
"""
import sys
import time

secs = int(sys.argv[1]) if len(sys.argv) > 1 else 10
now_ns = time.perf_counter_ns
t0 = prev = now_ns()
end = t0 + secs * 1_000_000_000
gt5 = gt50 = gt500 = gt1k = gt4k = worst = stalled = 0
while True:
    now = now_ns()
    d = now - prev
    prev = now
    if d > 5_000:
        gt5 += 1
        if d < 100_000_000:
            stalled += d
        if d > 50_000:
            gt50 += 1
            if d > 500_000:
                gt500 += 1
                if d > 1_000_000:
                    gt1k += 1
                    if d > 4_000_000:
                        gt4k += 1
    if d > worst:
        worst = d
    if now >= end:
        break
print("STALL seconds=%.3f jumps_gt5us=%d gt50us=%d gt500us=%d gt1ms=%d gt4ms=%d worst_us=%.1f "
      "stalled_share_pct=%.3f" % ((prev - t0) / 1e9, gt5, gt50, gt500, gt1k, gt4k, worst / 1e3,
                                  100.0 * stalled / (prev - t0)))
