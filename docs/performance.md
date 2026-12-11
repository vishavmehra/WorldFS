# WorldFS — Performance

| Field | Value |
| --- | --- |
| Document | `docs/performance.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. **Nothing has been measured.** Every number here is a target or an estimate, and is labelled so |
| Owner / authority | The user. Targets change only with the user's agreement |
| Edit policy | Add measurements to section 12 as they are made. Never replace a target with a measurement silently; keep both |
| Related | `config-thresholds.md`, `testing.md`, `technical-doc.md`, `architecture.md`, `qnx-evidence.md`, `handover.md` (U-04, U-05) |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS makes one performance claim that matters to judges and one that matters to users.

- **To judges:** a 1 kHz control loop keeps its timing on QNX while vision and AI work run beside it.
- **To users:** `ls` is instant, and `mv` takes as long as the arm takes, not longer.

Both are easy to say and easy to get wrong. Without this file:

- Nobody knows what "fast enough" means, so nobody knows when to stop optimising.
- A number from one run under easy conditions ends up in the video.
- Slow work creeps into the control loop one harmless line at a time.

## 0.2 The honest frame

| Fact | Consequence |
| --- | --- |
| QNX runs inside QEMU on a Windows laptop | Timing depends on the host. An emulator can stall the whole guest. No number here is a hard real-time guarantee |
| The arm is simulated | The plant's speed is the host's speed |
| We measure, we do not prove | Every published number states its conditions |

The claim we can honestly make: **"measured lateness in QEMU on this host, under this load, over this many samples"**. The claim we cannot make: "hard real-time", "guaranteed", "worst case".

## 0.3 Where the numbers live

| Kind | Home |
| --- | --- |
| Tunable limits (periods, timeouts, budgets) | `config-thresholds.md` and `qnx/common/config.h` |
| Targets and how to measure them | This file |
| Measurements | `results/timing.csv`, summarised in section 12 here |
| How tests run | `testing.md` |

---

# 1. The budgets at a glance

All targets. None measured.

| # | Quantity | Target | Hard limit | Measured by |
| --- | --- | --- | --- | --- |
| P-1 | Control loop period | 1,000 µs | — | Timer |
| P-2 | Loop lateness, median | Under 20 µs | — | `timing.csv` |
| P-3 | Loop lateness, 99.9th percentile | Under 100 µs | 200 µs | `timing.csv` |
| P-4 | Loop lateness, worst over 10 min under load | Under 200 µs | 1,000 µs (an overrun) | `timing.csv` |
| P-5 | Loop overruns over 10 min under load | 0 | 0 for the video claim | `timing.csv` |
| P-6 | Loop body execution time | Under 100 µs | 300 µs | In-loop stamp |
| P-7 | `stat` on an object | Under 200 µs | 2 ms | Bench tool |
| P-8 | `ls` of a place with 10 objects | Under 2 ms | 20 ms | Bench tool |
| P-9 | `cat` of a property | Under 300 µs | 3 ms | Bench tool |
| P-10 | Referee decision | Under 50 ms | 100 ms (timeout) | Event log |
| P-11 | Plan for one move | Under 500 ms typical | 2,000 ms (budget) | Event log |
| P-12 | Whole move, shelf to tote | 6 to 10 s | 20 s | Event log |
| P-13 | Verification after release | Under 500 ms | 1,500 ms (timeout) | Event log |
| P-14 | Stop: request to zero commanded motion | Under 5 ms | 10 ms | Kill test |
| P-15 | Scene age in steady state | Under 100 ms | 2,000 ms (refusal) | `status` |
| P-16 | Perception time per frame | Under 50 ms | 66 ms (frame interval) | `wfs-eyes` log |
| P-17 | Restart of a killed helper | Under 2 s | 5 s | Kill test |
| P-18 | Boot to mounted `/world` | Under 15 s | 60 s | Stopwatch |
| P-19 | Memory, all nine processes | Under 64 MB | 256 MB | `pidin` |
| P-20 | CPU share of the loop thread | Under 15% of one core | 40% | `top` / `hogs` |

---

# 2. The control loop

## 2.1 What the loop does each tick

| Step | Work | Expected cost |
| --- | --- | --- |
| 1 | Wake on the timer pulse | — |
| 2 | Stamp the time; compute lateness; store in the ring | Under 1 µs |
| 3 | Read joint state from the driver | One message round trip |
| 4 | Sample the trajectory at this tick | A few multiplications |
| 5 | Compute the command (gains times errors, plus feed-forward) | 7 joints; tens of nanoseconds each |
| 6 | Send the command to the driver | One message round trip |
| 7 | Send the heartbeat pulse to safety | A pulse; non-blocking |
| 8 | Wait for the next tick | — |

## 2.2 What the loop never does

From `constraints.md` and checked by the `c_rt_forbidden_calls` contract test:

| Forbidden in the loop | Why |
| --- | --- |
| Memory allocation | Unbounded time |
| File or console output | Blocks on another process |
| Locks that a lower-priority thread can hold | Priority inversion |
| Any call to perception, planning, or the tree | They are slow and may be dead |
| Loops whose length depends on the scene | Unbounded |
| Floating-point library calls with data-dependent time, where avoidable | Predictability |
| Page faults | Memory is locked and pre-touched at start |

## 2.3 Setup that makes the loop behave

| Measure | QNX mechanism | VERIFY |
| --- | --- | --- |
| Fixed priority above everything except safety and the driver | Scheduling parameters on the thread | Exact priority numbers; see section 8 |
| First-in-first-out scheduling for the loop thread | Scheduling policy | — |
| Timer delivering a pulse each period | A timer created with a pulse event | Timer resolution under QEMU: U-04 |
| Clock period set fine enough | `ClockPeriod()` | Default tick in SDP 8.0; whether changing it is allowed and useful in QEMU |
| Memory locked | `mlockall` | Flags available |
| Stack pre-touched; ring buffer pre-allocated | Plain C | — |
| Pinned to one core | Run mask | Whether pinning helps or hurts in QEMU |

Every "VERIFY" becomes a `// VERIFY IN QNX 8.0:` comment at the call site until checked.

## 2.4 Lateness, defined

**Lateness** = the time the loop actually woke, minus the time it should have woken (start time + tick number × period).

- Measured with the monotonic clock at the top of each tick.
- Stored as an unsigned 32-bit number of nanoseconds in a ring buffer of 65,536 entries.
- An **overrun** is a tick whose lateness exceeds one period.
- Drift does not accumulate because the expected time is computed from the start, not from the previous wake.

## 2.5 What we report

For each run: sample count, median, 99th and 99.9th percentile, worst, overruns, plus conditions: host CPU, QEMU cores, virtualisation on or off, load description, duration, commit.

---

# 3. Loads for timing tests

A timing number without a load description is meaningless. Three standard loads:

| Load | What runs beside the loop | Purpose |
| --- | --- | --- |
| L0 idle | Nothing else | The floor |
| L1 normal | Perception at 15 fps; the tree serving `ls -lR /world` once a second | Ordinary use |
| L2 hostile | L1, plus two busy-loop processes at normal priority, plus a script doing `stat` in a tight loop, plus the coprocessor client flooding requests | The claim in the video |
| L3 host stress (optional) | L2, plus a CPU-heavy task on the Windows host | Shows the emulator's limit honestly |

The video number is from **L2**, ten minutes. If L3 is shown, it is labelled as the emulator being starved by the host, not as QNX failing.

---

# 4. The filesystem path

## 4.1 What happens on `ls -l /world/shelf`

| Step | Cost driver |
| --- | --- |
| The tool opens the directory | One message to `wfs-tree` |
| Reads directory entries | One or two messages; entries built from the scene snapshot |
| `stat` each entry | One message each |
| Total for 5 objects | About 8 messages |

## 4.2 Rules that keep it fast

| Rule | Why |
| --- | --- |
| Reads are served from a snapshot of the scene taken with the sequence-lock read | No waiting on perception |
| No read ever messages the referee, planner or arm | They may be slow |
| Property text is formatted on demand into a small stack buffer | No allocation |
| A thread pool serves requests | A blocked `mv` does not block `ls` |
| The held `mv` reply parks the request; it does not hold a thread | Thread pool is not exhausted by queued moves |

## 4.3 The bench tool

`tests/bench/fsbench.c`, built for QNX, measures P-7 to P-9: runs each operation 10,000 times, reports median and 99th percentile. Run under L1.

---

# 5. The move path

A timeline for one ordinary move. Estimates, to be replaced by measurements.

| Phase | Starts | Typical | Budget | Limit source |
| --- | --- | --- | --- | --- |
| Request received by tree | 0 | — | — | — |
| Permission check | +0 | Under 100 µs | — | — |
| Referee | +0.1 ms | 5 to 30 ms | 50 ms | `WFS_REFEREE_BUDGET_MS` |
| Plan | +30 ms | 100 to 500 ms | 2,000 ms | `WFS_PLAN_BUDGET_MS` |
| Approach | +0.5 s | 1.5 s | — | Speed limits |
| Grasp | +2.0 s | 0.5 s | — | Settle time |
| Lift and transit | +2.5 s | 3.0 s | — | Loaded speed fraction |
| Place and release | +5.5 s | 1.0 s | — | — |
| Retreat | +6.5 s | 1.0 s | — | — |
| Verify | +7.5 s | 100 to 400 ms | 1,500 ms | `WFS_VERIFY_TIMEOUT_MS` |
| Reply | About 8 s | — | — | — |

**Where time can be saved if 8 s feels slow in the video:** raise `WFS_TRAJ_SPEED_FRAC` and `WFS_LOADED_SPEED_FRAC` within the arm's limits. **Where it must not be saved:** verification, and the referee.

---

# 6. Perception

| Stage | Per frame, target | Scales with |
| --- | --- | --- |
| Receive frame from the plant | 2 ms | Frame size |
| Depth to points | 3 ms | Pixels (307,200) |
| Mask the arm | 1 ms | Points |
| Plane fit | 8 ms | Iterations × sampled points |
| Voxel downsample | 3 ms | Points |
| Cluster | 10 ms | Points off the plane |
| Fit primitives | 5 ms | Clusters |
| Track and relations | 1 ms | Objects |
| Publish to shared memory | Under 0.1 ms | Objects |
| **Total** | **About 33 ms** | |

If the total exceeds the frame interval, the process drops frames; it never queues them. Scene age then rises, and the staleness rule protects correctness.

**Cheap ways to speed up, in order:** process every second pixel; reduce plane-fit iterations; lower the frame rate to 10. Each is a constant in `config.h`.

The coprocessor (naming) is never in this path. A slow or dead coprocessor leaves objects named `object-<n>`; it does not slow perception.

---

# 7. Planning

| Stage | Target | Budget |
| --- | --- | --- |
| Grasp candidates | 5 ms | — |
| Inverse kinematics, per pose | Under 2 ms | 200 iterations |
| Straight-line path check | 10 ms | — |
| Sampling planner, when the straight path fails | 50 to 300 ms | `WFS_RRT_BUDGET_MS` |
| Smoothing | 20 ms | 50 iterations |
| Time parameterisation | 5 ms | — |
| **Total, common case** | **Under 100 ms** | 2,000 ms |

On budget exhaustion the planner returns "no path" (the user sees "No route to host"); it never returns a partial plan.

---

# 8. Priorities

The whole real-time argument rests on this table. Numbers are a proposal; **VERIFY** the usable range and defaults in QNX 8.0 (decision recorded in `decisions.md`).

| Process / thread | Priority (proposed) | Policy | Why |
| --- | --- | --- | --- |
| `wfs-safety` monitor | 60 | FIFO | Must always be able to stop |
| `wfs-armdrv` | 55 | FIFO | Carries the loop's commands and the stop |
| `wfs-ctrl` loop thread | 50 | FIFO | The 1 kHz loop |
| `wfs-ctrl` other threads | 20 | Round-robin | Trajectory hand-over |
| `wfs-tree` | 15, raised by inheritance | Round-robin | Serves clients; inherits a caller's priority |
| `wfs-referee` | 15 | Round-robin | Bounded work |
| `wfs-plan` | 12 | Round-robin | Slow, bounded by budget |
| `wfs-scene` | 12 | Round-robin | Publishes the scene |
| `wfs-eyes` | 10 | Round-robin | Heavy, may drop frames |
| `wfs-ask` | 8 | Round-robin | Least important |
| Shells and user tools | 10 (default) | — | — |

**Rule:** nothing at priority 50 or above ever waits for anything below 50. The loop sends to the driver (55) and pulses safety (60); both are above it.

**Priority inheritance:** when a client at priority N sends to `wfs-tree`, the receiving thread runs at N for that request. An operator's urgent `wfs stop`, run at a raised priority, is therefore handled ahead of queued ordinary requests. This is shown in the trace, if tracing is done.

---

# 9. Measuring

## 9.1 Tools

| Tool | Measures | Notes |
| --- | --- | --- |
| The loop's own ring buffer | Lateness | Read through `/world/.wfs/timing` |
| `tests/bench/fsbench` | Filesystem operation times | On QNX |
| The event log | Per-phase durations of each move | Monotonic stamps |
| `pidin`, `top`, `hogs` | Memory and CPU per process | **VERIFY** which are in the image |
| Kernel event tracing (`tracelogger`, viewed on the host) | Scheduling order, message flow | P0 if time allows; **VERIFY** availability under the free licence |
| The kill script | Restart and refusal times | `tests/kill.sh` |

## 9.2 Method rules

| # | Rule |
| --- | --- |
| 1 | State the load (L0 to L3), duration, host, cores, virtualisation, commit |
| 2 | At least 10 minutes for any published loop number (600,000 samples) |
| 3 | Three runs; report the worst of the three for the worst-case figure |
| 4 | Do not measure while recording the screen; the recorder is host load |
| 5 | Do not discard a run because it is bad; record why it was bad |
| 6 | Timing output is written after the run, not during |
| 7 | The measurement code is in the repository |

## 9.3 Reading results

| Observation | Likely cause | Action |
| --- | --- | --- |
| Median fine, rare huge spikes (milliseconds) | The host descheduled the emulator | Close host programs; enable hardware virtualisation; report honestly as L3 |
| Lateness grows steadily | Period computed from the previous wake | Compute from the start time |
| Spikes line up with camera frames | Shared resource between loop and perception | Find the shared lock or message |
| Spikes line up with `ls` | The tree is reaching into the loop or driver | It must not |
| Everything late by a constant | Timer resolution is coarser than the period | U-04; change the clock period or accept a lower rate |
| Overruns only at start | Page faults | Lock and pre-touch memory |

---

# 10. If the timing target is missed

Decided in order; each step is a smaller claim, still true.

| Step | Change | Claim becomes |
| --- | --- | --- |
| 1 | Enable hardware virtualisation; pin QEMU cores; close host programs | Same |
| 2 | Run QEMU on native Ubuntu instead of Windows | Same, different host |
| 3 | Lower the loop to 500 Hz | "A 500 Hz loop" |
| 4 | Report the distribution and say the outliers are emulator stalls, with the L0 and L3 comparison as evidence | "Median X µs; outliers attributed to the emulator" |
| 5 | Drop the number; keep the mechanism | "A fixed-priority loop on a QNX timer; timing on hardware is future work" |

Never: pick the best of many runs; shorten the run until it looks clean; hide the load.

---

# 11. Performance anti-patterns

| Do not | Because |
| --- | --- |
| Optimise before measuring | The slow part is rarely the guessed part |
| Cache scene data in the tree beyond one request | Stale answers |
| Put a "quick" log line in the loop | It is not quick when the console blocks |
| Poll where a pulse or blocking receive will do | Burns CPU at the wrong priority |
| Raise a helper's priority to "fix" a delay | It moves the problem into the loop |
| Add threads to hide a blocking call | Find the blocking call |
| Grow a buffer at run time | Allocation in a hot path |
| Compare against other systems in public text | We have not tested them |

---

# 12. Measurements

Empty until measured. Add rows; never delete.

| Date | Commit | Measure | Load | Duration | Median | 99.9% | Worst | Overruns | Host / cores / virt. | Note |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | | | | |

| Date | Commit | Operation | Median | 99% | Load | Note |
| --- | --- | --- | --- | --- | --- | --- |
| | | | | | | |

| Date | Commit | Move | Referee ms | Plan ms | Motion s | Verify ms | Total s |
| --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | |

---

# 13. Capacity limits

Fixed sizes, so memory is known at start.

| Limit | Value | Source | When exceeded |
| --- | --- | --- | --- |
| Objects in the scene | 64 | `shm.h` | Extra clusters ignored; counted in `status` |
| Places | 16 | `shm.h` | Configuration error at start |
| Queued moves | 32 | `WFS_QUEUE_MAX` | "Device or resource busy" |
| Parked requests | 128 | `WFS_PARKED_MAX` | Same |
| Trajectory length | 20 s at 1 kHz | Buffer | Plan refused |
| Event ring | 1,024 | `WFS_EVENT_RING` | Oldest dropped |
| Timing ring | 65,536 | `WFS_CTRL_TIMING_RING` | Oldest overwritten |
| Name length | 32 | `WFS_LABEL_MAX` | Truncated |

---

# 14. The host side

Not part of the claim, but it can spoil a walkthrough.

| Item | Target | If slow |
| --- | --- | --- |
| Plant step at 1 kHz physics | Real time or faster | Reduce render size or rate; rendering, not physics, is the cost |
| Render colour and depth at 640×480 | 15 fps | Lower to 10 fps |
| Bridge latency plant ↔ QEMU | Under 1 ms on loopback | Check it is loopback, not a virtual network with delay |
| Coprocessor local model | Not time-critical | Use replay |
| Dashboard | 15 fps | Lower |
| Screen recording | No dropped frames | Record at 30 fps; close everything else |

The laptop has six cores at best shared between the emulator, the plant, the renderer, and a recorder. **Give QEMU two cores and leave the rest.** Decide by measurement on day one.

---

# 14b. Reference sketches

Sketches to plan from, not finished code. Every QNX call must be checked against the SDP 8.0 documentation.

## The loop's shape

```c
/* qnx/ctrl/loop.c — PROTECTED. Sketch only. */
static uint32_t late_ns[WFS_CTRL_TIMING_RING];   /* pre-allocated */

static void *loop_thread(void *arg)
{
    loop_ctx_t *c = arg;
    struct _pulse pulse;
    uint64_t t0 = now_ns();                      /* monotonic */
    uint64_t tick = 0;

    for (;;) {
        /* VERIFY IN QNX 8.0: receive form for a timer pulse on our channel */
        MsgReceivePulse(c->chid, &pulse, sizeof pulse, NULL);

        uint64_t now  = now_ns();
        uint64_t due  = t0 + tick * (WFS_CTRL_PERIOD_US * 1000ULL);
        uint64_t late = (now > due) ? (now - due) : 0;
        late_ns[tick % WFS_CTRL_TIMING_RING] = (uint32_t)(late > UINT32_MAX ? UINT32_MAX : late);
        if (late > WFS_CTRL_OVERRUN_US * 1000ULL) c->overruns++;

        arm_state_t s;
        arm_read(c->arm_coid, &s);               /* one bounded message */

        arm_cmd_t u;
        traj_sample(&c->traj, tick, &u);         /* O(1), no allocation */
        control_law(&s, &u, &u);                 /* 7 joints, fixed work */

        arm_write(c->arm_coid, &u);              /* one bounded message */
        MsgSendPulse(c->safety_coid, -1, PULSE_HEARTBEAT, (int)tick);

        tick++;
    }
    return NULL;
}
```

Notes: no `printf`, no `malloc`, no lock shared with a slower thread; the trajectory is swapped in by pointer exchange between ticks.

## The filesystem bench

```c
/* tests/bench/fsbench.c — sketch */
static uint64_t bench_stat(const char *path, int n, uint64_t *out_ns)
{
    struct stat st;
    for (int i = 0; i < n; i++) {
        uint64_t a = now_ns();
        if (stat(path, &st) != 0) return 0;
        out_ns[i] = now_ns() - a;
    }
    return n;
}
/* main: run stat, opendir+readdir, open+read+close; sort; print median and p99 */
```

## Summarising a timing run on the host

```python
# tests/timing_summary.py — sketch
import numpy as np, sys, csv
late_us = np.loadtxt(sys.argv[1]) / 1000.0          # one lateness per line, ns
row = dict(samples=late_us.size,
           median_us=float(np.median(late_us)),
           p99_us=float(np.percentile(late_us, 99)),
           p999_us=float(np.percentile(late_us, 99.9)),
           max_us=float(late_us.max()),
           overruns=int((late_us > 1000.0).sum()))
csv.DictWriter(sys.stdout, row.keys()).writerow(row)
```

## The hostile load (L2)

```sh
# tests/load_l2.sh — run on QNX, sketch
( while :; do ls -lR /world > /dev/null; done ) &
( while :; do stat /world/shelf/gear > /dev/null; done ) &
( while :; do :; done ) &          # busy loop, normal priority
( while :; do :; done ) &
sleep 600
kill %1 %2 %3 %4
cat /world/.wfs/timing
```

---

# 14c. Worked example: reading a bad run

**Result.** L2, ten minutes: median 18 µs, 99.9th percentile 74 µs, worst 6,300 µs, overruns 3.

**Step 1: is it the loop or the emulator?** Look at L0 on the same day. If L0 also shows a few multi-millisecond spikes, the cause is outside QNX: the host paused the emulator.

**Step 2: check the pattern.** Three isolated spikes in 600,000 samples, not aligned with frames or `ls`, points to the host.

**Step 3: check the host.** Was a recorder, a browser or an update running? Was hardware virtualisation on?

**Step 4: rerun with the host quiet.** Record both runs. Do not delete the first.

**Step 5: what to say.** If the quiet run is clean: report it, with conditions, and note in the README that host activity can stall the emulator. If spikes persist: follow section 10, step 4, and say "median 18 µs; three samples above 1 ms in ten minutes, which also appear at idle and which we attribute to the emulator being descheduled by the host".

That sentence is weaker than "zero overruns" and much stronger than a number nobody can reproduce.

---

# 15. Performance work by model

| Task | Model |
| --- | --- |
| Run a benchmark and paste the table | Haiku |
| Write the bench tool or the kill script | Sonnet |
| Find why the loop is late | Sonnet first; Opus after two failed attempts, with the trace |
| Decide to lower a target or change a priority | Opus proposes; the user decides |
| Review any change to `loop.c` | Opus |

---

# 16. Instructions for AI agents

- Do not state a performance number in code comments, docs or public text unless it is in section 12 with its conditions.
- Do not change a priority, the loop period or a budget without a plan the user has approved.
- Do not add work to the loop body. If something seems to need it, stop and ask.
- When asked to "make it faster", measure first and report where the time goes before changing anything.
- A timing test that fails is a result. Report it; do not rerun until it passes.
- Keep targets and measurements separate. A missed target stays visible.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `config-thresholds.md` | Every constant named here |
| `testing.md` | How timing and kill tests run |
| `technical-doc.md` | The loop and message design |
| `architecture.md` | Which process is which |
| `constraints.md` | The loop's forbidden list |
| `qnx-evidence.md` | Where the timer, priorities and pulses are in the code |
| `handover.md` | U-04 and U-05, the day-one timing questions |
| `walkthrough.md` | Scene 8, where the numbers are spoken |
