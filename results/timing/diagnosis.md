# Timer and CPU-stall diagnosis (QEMU on the laptop, KVM on) -- 2026-12-10

Where: the QNX 8.0 x86_64 guest in QEMU 8.2.2 (`--enable-kvm --cpu host -smp 2 -m 1G`) started
from the evidence image (instrumented kernel `procnto-smp-instr`), on the developer laptop's
WSL2 Ubuntu 24.04, 16 CPUs visible, **shared with other build lanes' QEMUs and tests** (load average
3 to 6 during these runs). Nothing here is a QNX guarantee. These are measurements of this laptop
setup; they show why the loop numbers from this setup cannot be read as the QNX kernel's timing.

Tools: `tools/evidence/tick_probe.c` (runs in the guest at priority 58, the loop's priority) and
`tools/evidence/stall_host.py` (runs in WSL on the same machine). Each prints one line per test.

## 1. Timer pulses: what rate a 1 ms periodic timer really delivers in the guest

The guest says its tick is 1 ms: `ClockPeriod` 1,000,000 ns, `clock_getres` 1,000,000 ns, cycle
counter 2,513,278,387 Hz. The probe does what `wfs-ctrl` does (CLOCK_MONOTONIC timer, pulse event,
`MsgReceivePulse`) and counts pulses for 3 s per requested period. Raw output:

```
INFO cycles_per_sec=2513278387 clock_getres_ns=1000000 clockperiod_rc=0 clockperiod_nsec=1000000 fract=0
TICK period_req_us=5000 pulses=577 seconds=3.003 rate_hz=191.8 mean_us=5214.0 min_us=397.0 p50_us=5002.7 p99_us=13682.5 max_us=24624.3
TICK period_req_us=2000 pulses=1446 seconds=3.000 rate_hz=481.6 mean_us=2076.2 min_us=268.7 p50_us=2001.3 p99_us=4033.7 max_us=15879.7
TICK period_req_us=1500 pulses=1898 seconds=3.001 rate_hz=632.1 mean_us=1582.0 min_us=1.8 p50_us=1853.2 p99_us=4012.5 max_us=16891.2
TICK period_req_us=1000 pulses=2614 seconds=3.001 rate_hz=870.8 mean_us=1148.4 min_us=0.3 p50_us=1006.4 p99_us=4469.5 max_us=16463.1
TICK period_req_us=500 pulses=2778 seconds=3.001 rate_hz=925.4 mean_us=1080.7 min_us=11.4 p50_us=1004.9 p99_us=2596.1 max_us=14490.1
TICK period_req_us=250 pulses=2726 seconds=3.000 rate_hz=908.3 mean_us=1100.9 min_us=1.3 p50_us=1005.3 p99_us=3221.0 max_us=17016.3
SLEEP period_req_us=2000 pulses=1500 seconds=2.996 rate_hz=500.3 mean_us=1998.7 min_us=0.3 p50_us=2000.4 p99_us=4983.8 max_us=17078.3
SLEEP period_req_us=1000 pulses=2999 seconds=2.998 rate_hz=1000.0 mean_us=1000.0 min_us=0.3 p50_us=45.5 p99_us=2379.5 max_us=18318.8
SLEEP period_req_us=500 pulses=5998 seconds=2.999 rate_hz=1999.5 mean_us=500.1 min_us=0.3 p50_us=29.4 p99_us=1408.9 max_us=19601.7
```

Reading: with `wfs-armdrv --loopback` and `wfs-safety` also running (`wfs-ctrl` stopped), a
1000 us pulse timer delivered 870.8 pulses per second, not 1000. The absolute-time `clock_nanosleep`
schedule keeps 1000.0 per second only because it catches up after a late wake (median gap 45.5 us:
bursts), which a pulse timer does not do. A 20 s run of the 1000 us pulse timer, same setup:

```
TICK period_req_us=1000 pulses=18054 seconds=20.000 rate_hz=902.6 mean_us=1107.9 min_us=1.0 p50_us=1007.9 p99_us=2959.2 max_us=14747.8
TICKGAPS period_req_us=1000 lt1100=15056 lt1500=1391 lt2000=855 lt3000=580 lt5000=146 lt10000=21 ge10000=4
```

Median gap 1.008 ms; 83% of gaps are within 10% of the period; the rest are lost ticks of 1 to 15 ms.

## 2. Is it the guest's CPU time being taken away? A spin test with no timers

`tick_probe stall` spins on the cycle counter and counts every jump over 5 us. Guest with
`wfs-armdrv`, `wfs-safety` running, spinning for 10 s at priority 58:

```
STALL seconds=10.002 jumps_gt5us=6411 gt50us=1861 gt500us=690 gt1ms=683 gt4ms=678 worst_us=17053.8 stalled_share_pct=66.461
```

The same test after `wfs-armdrv` and `wfs-safety` were stopped, so **no WorldFS process ran**:

```
STALL seconds=10.000 jumps_gt5us=12577 gt50us=4814 gt500us=1028 gt1ms=671 gt4ms=404 worst_us=13478.7 stalled_share_pct=51.435
```

A pulse-timer run in that state: `TICK period_req_us=1000 pulses=9474 seconds=10.001 rate_hz=947.2
mean_us=1055.7 p50_us=1003.9 p99_us=2398.8 max_us=9811.4`.

## 3. The same spin test on the host, outside QEMU

`python3 tools/evidence/stall_host.py 10`, run twice in WSL2 Ubuntu while the guest was stopped
(other lanes' processes still running, loadavg 2.9 to 3.1):

```
STALL seconds=10.007 jumps_gt5us=8647 gt50us=2039 gt500us=668 gt1ms=659 gt4ms=658 worst_us=24046.2 stalled_share_pct=63.074
STALL seconds=10.000 jumps_gt5us=14475 gt50us=4327 gt500us=1104 gt1ms=791 gt4ms=381 worst_us=12007.2 stalled_share_pct=49.933
```

(Python loops are slower than C, so the 5 us count is a little high; the 1 ms and 4 ms counts are
not affected.)

## What this shows, and what it does not

- A plain process in WSL2 sees 660 to 790 jumps over 1 ms in 10 s, up to 24 ms long. The QNX guest
  sees the same pattern (671 to 683 jumps over 1 ms in 10 s, up to 17 ms) with or without any
  WorldFS process running. So the CPU time is being taken away **below** the guest, by the WSL2
  virtual machine or the Windows host, and QEMU inherits it. Not found: which of the two does it,
  or why (power plan, other lanes' work, Hyper-V scheduling). That needs a quiet machine.
- A 1 kHz pulse timer in this setup therefore delivers about 870 to 950 pulses per second.
  The ticks that fall inside a stall are lost, not replayed.
- Consequence for `wfs-ctrl`: it counts pulses and measures lateness against `start + (tick+1)
  x period`. Every lost pulse adds a full period to the measured lateness for the rest of the run.
  In an earlier run of the same image (raw snapshots not archived; the final run, with raw files,
  is `results/timing/` when it exists) the loop ran about 673 ticks per second and the measured
  lateness grew by about 0.33 s per second, so the 32-bit lateness ring and the histogram overflow
  after about 13 s. A histogram or `.wfs/timing` percentile from this setup would report the
  laptop's scheduling gaps, accumulated, and not the loop's own jitter.
- The loop's own work per tick (work time, which does not accumulate) is not affected by this.
  It is reported separately in the final result.
