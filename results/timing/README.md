# Loop timing, measured in QEMU on the laptop

**Every number on this page was measured in QEMU on the laptop, KVM on.** It is not a QNX guarantee, not a hard real-time result and not a certification claim. QEMU shares the laptop's CPUs with everything else running on it, and the measurements below show that the laptop, not the loop, decides most of what is reported.

## Headline

* **idle**: wfs-ctrl ran 841 ticks per second, not 1000; 50539 of its 50539 ticks counted as overruns; its own work per tick had a median of 132 us and a worst of 43082 us.
* **load**: wfs-ctrl ran 434 ticks per second, not 1000; 26413 of its 26413 ticks counted as overruns; its own work per tick had a median of 40 us and a worst of 25496 us.
* **hiload**: wfs-ctrl ran 311 ticks per second, not 1000; 18747 of its 18747 ticks counted as overruns; its own work per tick had a median of 38 us and a worst of 24517 us.
* A bare 1000 us timer pulse, with no wfs-ctrl, was delivered at (pulses per s): idle 362, load 506, hiload 549.
* A spin test with no WorldFS process running (nothing but the QNX kernel and system services) lost the CPU 2191 times in 30 s for more than 1 ms, for up to 12.5 ms at a time (49% of the time inside jumps over 5 us). The same kind of test in plain WSL on the same machine is in `diagnosis.md`.
* The loop's worst lateness grew by 89.6 s while the wall-clock time its ticks did not cover was 89.6 s; in each of the 5 segments of the run the two agree to within 2.1 ms (section 1, second table). The lateness `wfs-ctrl` reports is the running total of pulses that never arrived, not the delay of any one wake-up.
* So the guest does not get a steady CPU on this laptop, a pulse timer loses ticks inside the stalls, and `wfs-ctrl` (which counts pulses and measures lateness from its start) adds every lost tick to the lateness of every later tick. Its lateness, its histogram and `/world/.wfs/timing` therefore report the laptop's accumulated scheduling gaps. The 32-bit ring and the status file are at their limit about 35 s after the stack starts (section 4). They are not a measurement of the loop's own jitter. The loop's own work time (it does not accumulate) and the pulse gaps are the usable figures.

## What was run

`wfs-armdrv --loopback`, `wfs-safety` and `wfs-ctrl` on the QNX 8.0 x86_64 evidence image (`tools/evidence/build_image.sh`; kernel `procnto-smp-instr`), started by `tools/evidence/guest/ev_timing.sh` (run from this repository's copy, at priority 55). Nothing else ran in the guest in the idle phase: no `wfs-tree`, no scene, no plant. The loop is `qnx/ctrl/loop.c`: a periodic timer pulse every 1000 us, SCHED_FIFO priority 58. Its lateness is the time the loop woke minus (start time + (tick number + 1) x period) (`docs/performance.md` 2.4); `tick` counts the pulses it has handled.

The three phases are the difference of snapshots of the loop's own record (`tools/evidence/timing_dump.c` reads the shared-memory block `/wfs_timing`; the loop is never stopped or reset in between). Percentiles are nearest-rank like `qnx/ctrl/timing.c`. Idle: nothing else. Load: two busy loops, a file-listing loop and an arm-device read loop, all at priority 10. Hiload: two busy loops at priority 50 (below the loop's 58).

## 1. wfs-ctrl, three phases

| Phase | Ticks | Seconds | Ticks per s | Loop work, median | Loop work, worst | Lateness, median | Lateness, worst (run-wide, at the end of the phase) | Overruns (late > 1 ms) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| idle | 50539 | 60.1 | 840.7 | 132 us | 43082 us | >= 4294967 (record limit) us | 11114009 us | 50539 of 50539 |
| load | 26413 | 60.9 | 434.0 | 40 us | 25496 us | >= 4294967 (record limit) us | 45558923 us | 26413 of 26413 |
| hiload | 18747 | 60.3 | 310.8 | 38 us | 24517 us | >= 4294967 (record limit) us | 89875196 us | 18747 of 18747 |

Lateness is in whole microseconds. 'record limit' is 4,294,967 us, the most the loop's 32-bit nanosecond ring (and the `/world/.wfs/timing` file, which clamps to 32 bits) can hold: the true median was larger. The histogram's top bucket is 2000 us and every tick of every phase fell in it, so the histogram says only 'at least 2000 us'. The worst column is the loop's own 64-bit worst lateness (`late_max_ns`), which is never reset, so it is the worst since the loop started, read at the end of each phase. 'Loop work' is the time from the wake-up to the end of that tick's work, which does not accumulate.

* **idle**: L0: nothing else running in the guest.
* **load**: L2-like: two busy loops, a file-listing loop and an arm-device read loop, all at normal priority 10.
* **hiload**: two busy loops at priority 50 (below the loop's 58).

Check: the percentiles that the C code in the guest computed for the whole run so far, in each snapshot (snap0, snap1, snap2, snap2b, snap3, snap_end), equal the same arithmetic done on the host from the raw histogram.

Check: for each phase the ring's per-tick values, bucketed, equal the histogram difference.

Where the lateness comes from. The loop measures lateness from its own start: tick n is due at start + (n + 1) x 1 ms. A pulse the loop never receives therefore delays every later tick by 1 ms for good. Between consecutive snapshots (the loop was never reset):

| From | To | Wall time | Ticks x 1 ms | Wall time not covered by ticks | Growth of the worst lateness | Difference |
| --- | --- | --- | --- | --- | --- | --- |
| snap0 | snap1 | 60.115 s | 50.539 s | 9.576 s | 9.574 s | -1.5 ms |
| snap1 | snap2 | 60.856 s | 26.413 s | 34.443 s | 34.445 s | +2.1 ms |
| snap2 | snap2b | 3.966 s | 1.224 s | 2.742 s | 2.742 s | -0.4 ms |
| snap2b | snap3 | 60.322 s | 18.747 s | 41.575 s | 41.574 s | -0.5 ms |
| snap3 | snap_end | 1.795 s | 0.516 s | 1.279 s | 1.280 s | +0.5 ms |

The last column is the growth of the worst lateness minus the uncovered wall time; it is zero to within a few ms in every segment. So the seconds of lateness are the sum, from the start, of pulses the loop never received (the wall clock produced more than it counted); they are not seconds of delay in any one wake-up. The single gaps between pulses, measured separately in section 2, were at most 248 ms.

Clock check. `qnx/ctrl/loop.c` takes its time from the cycle counter (`ClockCycles()`), its timer runs on CLOCK_MONOTONIC. `timing_dump` reads both back to back in every snapshot; the difference between the two readings is a constant left by the boot, and what matters is whether it moves:

| Snapshot | CLOCK_MONOTONIC | Cycle counter minus CLOCK_MONOTONIC | Change since the first snapshot |
| --- | --- | --- | --- |
| snap0 | 29.278 s | 6.075161 s | +0.0 us after 0.0 s |
| snap1 | 89.393 s | 6.075175 s | +13.9 us after 60.1 s |
| snap2 | 150.248 s | 6.075158 s | -3.4 us after 121.0 s |
| snap2b | 154.215 s | 6.075160 s | -1.7 us after 124.9 s |
| snap3 | 214.537 s | 6.075159 s | -2.1 us after 185.3 s |
| snap_end | 216.332 s | 6.075159 s | -2.7 us after 187.1 s |

So the two clocks agreed to within 14 us over 187 s in this guest (the cycle counter is the loop's time base; both are read inside the guest, so this says nothing about whether the guest's clock follows the host's wall clock).

## 2. The timer pulse alone (tools/evidence/tick_probe.c, wfs-ctrl stopped)

`tick_probe` does what `wfs-ctrl` does (a CLOCK_MONOTONIC timer with a pulse event every 1000 us, `MsgReceivePulse`, SCHED_FIFO 58) and writes down when each pulse arrived. A gap is the time between two pulses; 1000 us is correct.

| Condition | Pulses | Seconds | Pulses per s | Gap median | Gap p99 | Gap worst | Gaps under 1.1 ms | Gaps 1.1 to 3 ms | Gaps 3 to 10 ms | Gaps 10 ms or more |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| idle | 21729 | 60.0 | 362.1 | 1038 us | 15745 us | 88854 us | 12528 | 5451 | 1654 | 2095 |
| load | 30350 | 60.0 | 505.8 | 1027 us | 11722 us | 247606 us | 19125 | 8171 | 1674 | 1379 |
| hiload | 32952 | 60.0 | 549.2 | 1019 us | 11498 us | 33147 us | 22313 | 7720 | 1709 | 1209 |

* **idle**: wfs-safety and wfs-armdrv running, nothing else.
* **load**: the same, with the L2-like load at priority 10.
* **hiload**: the same, with two busy loops at priority 50.

## 3. CPU stalls with no timer in use

`tick_probe stall` spins on the cycle counter for 30 s with `wfs-safety`, `wfs-armdrv` and `wfs-ctrl` stopped and counts every jump over 5 us:

```
INFO cycles_per_sec=2339684738 clock_getres_ns=1000000 clockperiod_rc=0 clockperiod_nsec=1000000 fract=0
STALL seconds=30.002 jumps_gt5us=37062 gt50us=13983 gt500us=3068 gt1ms=2191 gt4ms=1128 worst_us=12526.4 stalled_share_pct=48.748
DONE
```

A jump over 1 ms is the guest not running at all. See `diagnosis.md` for the same test in a plain WSL process.

## 4. What `/world/.wfs/timing` and `/world/.wfs/status` say

The whole stack (nine processes, `wfs-armdrv --loopback`) started with `wfs-start`; the file read twice, as the guest printed it:

```
--- t+5s
period_us 1000
samples 9642
median_us 918941
p99_us 1751895
p999_us 1804127
max_us 1823801
overruns 9642
--- status
WorldFS 0.1.0   mode: observe   stop: set
arm     loop 1000 Hz  worst late 1843589 us  overruns 9655
scene   0 objects, 445.35 s old
queue   0 waiting
last    none
```

```
--- t+35s
period_us 1000
samples 33862
median_us 3117936
p99_us 4294967
p999_us 4294967
max_us 4294967
overruns 33862
--- status
WorldFS 0.1.0   mode: observe   stop: set
arm     loop 1000 Hz  worst late 4294967 us  overruns 33871
scene   0 objects, 475.48 s old
queue   0 waiting
last    none
```

That file is rendered by `wfs-tree` from the same record as section 1, so it shows the same saturation.

## Conditions

| Item | Value |
| --- | --- |
| Where | QEMU emulator version 8.2.2 (Debian 1:8.2.2+ds-0ubuntu1.20) on a laptop, inside WSL2 on Windows 11 |
| Host CPU | Intel(R) Core(TM) i7-10875H CPU @ 2.30GHz |
| KVM | on (QEMU command line in `raw/qemu_cmdline.txt`) |
| Cores given to the guest | 2 |
| Source measured | qnx/ unchanged from e9d6440, the base of lane/L43; image built by tools/evidence/build_image.sh |
| Measured | 2026-12-10T14:57:20+00:00 |
| Host load while it ran | WSL load average (1 min) 4.19 to 5.90, mean 5.25 over 93 samples; 1 to 2 QEMU processes on the machine (ours included) |
| Host load, other | `raw/host_env.txt` and `host_load.txt`: other lanes' builds and QEMUs were running on the same machine, so this is **not** a quiet-host measurement |

## Files

| File | What it holds |
| --- | --- |
| `diagnosis.md` | the first timer and stall measurements, with the same test in a plain WSL process |
| `timing.csv` | the columns of `docs/testing.md` 18b, one row per wfs-ctrl phase |
| `timing_phases.csv` | the same with p99, ticks, seconds, worst, loop work time |
| `timing_pulse.csv` | the pulse probe, one row per condition, and the stall test |
| `hist_<phase>.csv` | the raw histogram of the phase: lateness bucket and tick count |
| `ring_<phase>.csv.gz` | every tick of the phase, as `late_ns,work_ns`, from the ring |
| `lateness.png` | tail curves and the ring over time (Pillow picture) |
| `raw/` | what the guest sent unchanged: `snap*.txt` (the three largest gzip-compressed, the commit hook refuses 1 MB files), `probe_*.txt`, the console transcript, `pidin` lists, host record |

## Priorities as `pidin` showed them in the guest

| Process | Thread | Priority and policy (`f` = FIFO, `r` = round robin) |
| --- | --- | --- |
| wfs-ctrl | 1 | 55r |
| wfs-ctrl | 2 | 58f |
| wfs-safety | 1 | 58f |
| wfs-armdrv | 1 | 58f |

The loop thread of `wfs-ctrl` is at 58 FIFO as `qnx/common/prio.h` says. `wfs-safety` and `wfs-armdrv` show 58 as well, where `prio.h` has 62 and 60. Why was not looked into (the calls that set the priority return success in the source); it means the safety monitor and the driver did not outrank the loop in this guest. Read from `raw/pidin_*.txt`.

## Limits, stated plainly

* A phase of 60, 61, 60 s is far short of the 600,000 ticks (10 minutes) `docs/testing.md` 9 asks for a published figure. These are trial-length numbers.

* One run each. `docs/performance.md` 9.2 asks for three runs and the worst of them.

* The rates in section 1 and section 2 were measured minutes apart on a shared host and are not comparable one to one. The shorter runs in `diagnosis.md` (3 s, 20 s and a run with nothing else going) delivered 871 to 947 pulses per s, against 362 to 549 here. The spread is itself the finding: the delivered rate followed what else the laptop was doing.

* The load is not the full L2 of `docs/performance.md` 3: there is no perception, no `wfs-tree` and no coprocessor client in this guest during the phases.

* The host was shared with other work (other lanes' QEMUs and builds), so every figure says as much about the laptop as about QNX. A quiet machine, or a QNX board, is needed before the loop's own jitter can be stated.

* The lateness the loop records is anchored to its start; with lost pulses it accumulates. That is a property of `qnx/ctrl/loop.c` worth a decision (a protected file; not changed here).

