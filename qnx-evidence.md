# WorldFS — QNX Evidence

| Field | Value |
| --- | --- |
| Document | `qnx-evidence.md` (repository root, linked from the README's first screen) |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | **Filled 2026-12-10 from the code on lane/L43 (base e9d6440) and from today's runs in QEMU on the laptop.** Section 1 has an Evidence column: each of its 22 rows says what was measured and where the file is, or says `not yet measured`, or says `awaiting L38 run` (the `mv` that moves an object in the guest). Sections 2.2, 3 (line counts) and 7 hold the numbers. The diagram in section 4 and the text of sections 12e and 12d are still the earlier plan. Every number is from QEMU on the laptop, KVM on; none is a QNX guarantee |
| Owner / authority | The user. Opus reviews this file before submission |
| Edit policy | Keep in sync with the code. A row is filled in the same commit that adds the code it points to. Line numbers are refreshed on the tagged commit |
| Related | `docs/competition-rules.md` (the organisers' warning), `docs/technical-doc.md`, `docs/architecture.md`, `docs/performance.md`, `docs/submission.md` section 8, `docs/checklist.md` section F |

---

# 0. Purpose

## 0.1 Why this file exists

The hackathon's organisers warn that a submission must show a **clear connection to QNX**, and that reviewers should be able to see where in the code QNX is actually used. Projects that merely compile on QNX, or mention it, risk being judged as not using the platform.

WorldFS depends on QNX deeply, but a judge has fifteen minutes. This file does the pointing for them: **every QNX-specific mechanism, the file and function where it is used, why it is needed, and how to see it working.**

It also keeps us honest. A mechanism we talk about in the video must have a row here that points at real code. No row, no claim.

## 0.2 For a judge in a hurry

| If you have | Read |
| --- | --- |
| 1 minute | Section 1 (the table) |
| 5 minutes | Section 1, then open the three files marked ★ |
| 15 minutes | Run section 6 ("See it yourself") |

## 0.3 Build facts

| Item | Value |
| --- | --- |
| QNX version | QNX SDP 8.0 (QNX Everywhere, non-commercial licence) |
| Target | QEMU x86_64, image built with `mkqnximage` |
| Toolchain | `qcc` from SDP 8.0; GNU make |
| Language on QNX | C11. No third-party libraries |
| Processes on QNX | Nine, plus a small helper command |
| What is not on QNX | The physics simulation of the arm, and the AI models used to name objects. Both are outside, reached over a socket, and both can be absent |

## 0.4 How to read a row

`path/file.c:LINE function()` points at the tagged commit `submission-v1`. "Pending" means not yet written (no row is pending now). "If done" marks a mechanism planned as P0 but at risk; such rows are deleted, not left pending, if the feature is cut.

---

# 1. The evidence table

| # | QNX mechanism | Where (file:line, function) | What it does in WorldFS | Why QNX is needed for it | Evidence (measured 2026-12-10, QEMU on the laptop, KVM on) |
| --- | --- | --- | --- | --- | --- |
| E-01 ★ | **Resource manager** attaching a directory tree | `qnx/tree/main.c:259` `attach_world()`; the `resmgr_attach()` call with `_RESMGR_FLAG_DIR` is at `qnx/tree/main.c:279` | Makes `/world` appear; our process answers every file request under it | On QNX a filesystem is an ordinary user process. That is the whole idea | **Measured.** `wfs-tree` was running in the guest and a `mv` on a path under `/world` was answered by it; `/world/.wfs/timing` and `/world/.wfs/status` were read with `cat`. `results/trace/raw/pidin_all.txt`, `results/trace/raw/trace_mv_out.txt`, `results/timing/raw/wfs_timing_file_1.txt` |
| E-02 ★ | **Connect handler for `rename`** | `qnx/tree/connect.c:282` `tree_rename()`, registered at `qnx/tree/connect.c:449` | Turns `mv` into a request to physically move an object | We intercept a standard file operation at the message level | **Awaiting L38 run** for a `mv` that moves an object. So far: a rename of a view (`/world/by-class`) reached `wfs-tree` (4 messages from `mv` to `wfs-tree` in the trace) and was refused with a read-only-file-system error; that is a refusal, not a move. `results/trace/README.md`, `results/trace/summary.txt` |
| E-03 ★ | **Deferred reply** (the client stays blocked until the world changes) | `qnx/tree/queue.c:485` `tree_move()`: the handler thread waits in `await_turn()` (`queue.c:430`, `pthread_cond_wait` at `queue.c:436`) and in the exec wait (`queue.c:274`) before the handler returns; `qnx/tree/connect.c:313` and `:349` pass `_RESMGR_NOREPLY` up when the client was interrupted | `mv` returns only after the camera verifies; the client is reply-blocked meanwhile, and other pool threads (E-06) keep serving `ls` | Send/receive/reply keeps a client blocked until the server answers, with no polling | **Awaiting L38 run.** A refused `mv` is answered at once, so no blocked reply was observed |
| E-04 | **Directory and `stat` handlers** from live data | `qnx/tree/io.c:115` `read_dir()`, `qnx/tree/io.c:221` `tree_stat()`, `qnx/tree/io.c:87` `read_file()` | `ls -l` shows objects; size is mass in grams; time is last moved | Standard tools work unmodified because we speak the real protocol | **Awaiting L38 run** for `ls -l` of objects (no object exists in this guest). Property files that do not need objects were read: `.wfs/timing`, `.wfs/status`, `.wfs/mode`, `.wfs/why`, `.wfs/version`. `results/trace/raw/wfs_status.txt`, `results/trace/raw/wfs_why.txt` |
| E-05 | **Permission checks with client credentials** | `qnx/tree/acl.c:99` `acl_check_cred()`, `qnx/tree/acl.c:121` `acl_check_move()`; credentials from `qnx/tree/main.c:158` `tree_cred_from_ctp()` (`ConnectClientInfo` at `main.c:162`), used in `connect.c:127`, `:287`, `:324` | File permissions decide who may move which object | The resource-manager library gives us the caller's identity for each message | **Not yet measured** in the guest |
| E-06 | **Thread pool for the resource manager** | `qnx/tree/main.c:347` `thread_pool_create()`, `main.c:349` `thread_pool_start()` (in `main()`, `main.c:283`) | `ls` stays instant while moves are in progress | Built-in pattern for multi-threaded servers | **Not yet measured** (`wfs-tree` showed several threads in `pidin`, `results/trace/raw/pidin_all.txt`; no `ls` during a move) |
| E-07 | **Unblock handling** | `qnx/tree/connect.c:432` `tree_conn_unblock()`, registered at `connect.c:454`; `qnx/tree/queue.c:104` `tree_move_unblock()` | A user pressing Ctrl-C during `mv` is handled deliberately | QNX tells the server when a blocked client wants out | **Not yet measured** |
| E-08 | **Second resource manager: a device** | `qnx/armdrv/main.c:122` `resmgr_attach()` of `WFS_ARM_DEV_PATH` | The arm is a device file; only this process talks to the hardware | The driver is a normal process and can be restarted like one | **Measured.** `wfs-armdrv --loopback` (no plant) ran in the guest and received 6,102 messages from `wfs-ctrl` and 3,866 from `wfs-safety` in a 4.04 s kernel trace. `results/trace/summary_whole_trace.txt`, `results/timing/raw/pidin_armdrv.txt` |
| E-09 | **Custom device commands** (`devctl`) | `qnx/armdrv/io.c:112` `arm_devctl()`; commands in `qnx/armdrv/arm_dcmd.h` | Typed commands to the arm (set targets, read state, stop) | The standard way to give a device a typed interface | **Not yet measured.** The messages counted for E-08 were not decoded as `devctl` commands |
| E-10 ★ | **Periodic timer delivering pulses** | `qnx/ctrl/main.c:86` `start_timer()` (`timer_create` `main.c:96`, `timer_settime` `main.c:102`); `qnx/ctrl/loop.c:70` `loop_thread()` (`MsgReceivePulse` `loop.c:87`) | The 1 kHz control loop | Precise periodic wake-ups delivered as kernel events | **Measured.** The loop handled 841, 434 and 311 ticks per second (idle, load, high-priority load; nominal 1000) in three 60 s runs; a bare 1000 us timer pulse arrived at 362 to 549 per second; a spin test with nothing else running lost the CPU for more than 1 ms 2,191 times in 30 s. Section 2.2. `results/timing/README.md` |
| E-11 | **Fixed-priority FIFO scheduling** | `qnx/ctrl/main.c:105` `start_loop_thread()` (`SCHED_FIFO` at `WFS_PRIO_CTRL`, `main.c:111`); `qnx/safety/main.c:303` `pthread_setschedparam()`; values in `qnx/common/prio.h` | The loop outranks perception, planning and AI work on the same machine | Priority-based pre-emptive scheduling is the platform's core promise | **Measured.** `pidin` in the guest: the loop thread 58 FIFO; `wfs-eyes` 12, `wfs-plan` 25, `wfs-referee` 28, `wfs-scene` 20 (all FIFO). **`wfs-safety` and `wfs-armdrv` showed 58, not the 62 and 60 of `prio.h`; cause not looked into.** `results/trace/raw/pidin_all.txt`, `results/timing/README.md` (priorities table) |
| E-12 | **Synchronous message passing** between processes | `qnx/common/ipc.h`; `MsgSend` in `qnx/tree/main.c:133` `tree_send()`; servers find each other with `name_attach` / `name_open` (`qnx/ctrl/main.c:76`, `:193`) | Every request between the nine processes | The native way processes talk; no broker, no middleware | **Measured.** 10,676 `SND_MESSAGE` events and 7,535 `REPLY_MESSAGE` events in the 4.04 s kernel trace of the running stack. `results/trace/event_counts.txt` |
| E-13 | **Priority inheritance across messages** | Shown by trace; the pulses from `wfs-tree` are created with `SIGEV_PULSE_PRIO_INHERIT` (`qnx/tree/main.c:209`) | An urgent request raises the priority of the server working on it | The kernel does this for us; we rely on it for stop requests | **Not yet measured.** No urgent request was made while the trace ran |
| E-14 | **Pulses** for non-blocking notification | `qnx/ctrl/loop.c:29` `notify()` (`MsgSendPulse` `loop.c:33`); `qnx/safety/main.c:286` (timer pulse `WFS_SAFETY_PULSE_POLL`); `qnx/tree/main.c:209` | Heartbeat, emergency stop, "trajectory done", "verified" | A high-priority process can notify without ever blocking on a lower one | **Measured** for pulses in general: 7,225 `SND_PULSE_EXE` (the same count as the kernel's 7,225 `TIMER` events) and 10,555 `REC_PULSE` events in the 4.04 s trace. The heartbeat, stop and done pulses were not decoded separately. `results/trace/event_counts.txt` |
| E-15 | **Shared memory** with one writer | `qnx/common/shm.h`; `qnx/scene/main.c:64` `publish()` (`wfs_seqlock_write_scene`, `qnx/common/seqlock.h`); the block is created at `qnx/scene/main.c:279`; `qnx/common/shm_glue.h:28` `wfs_shm_map()` (`shm_open` at `:30`) | The scene: every object's position, for all readers, with no copying | Standard shared-memory objects between isolated processes | **Measured**, with an empty scene: `wfs-tree` printed the scene block's state in `/world/.wfs/status` (`scene 0 objects, 25.39 s old`). `results/trace/raw/wfs_status.txt` |
| E-16 | **Process isolation and restart** | `qnx/supervisor/supervisor.c:71` `start()` (`posix_spawn` at `:77`), `:112` `on_death()`, `:139` `main()` | Any helper can be killed and comes back; the arm stays controlled | Each driver and service is its own protected process | **Not yet measured.** The supervisor was not run in the guest; no kill test (`results/kill.csv` does not exist) |
| E-17 | **Process death notification** | `qnx/supervisor/supervisor.c:150` `waitpid(-1, ...)`. The supervisor learns of a death through the POSIX `waitpid()`, not a QNX kernel event; the earlier wording of this row said otherwise | The supervisor learns at once that a process died | `waitpid()` is portable; QNX provides it | **Not yet measured** |
| E-18 | **Memory locking** for the loop | `qnx/ctrl/main.c:226` `mlockall()` (in `main()`, `main.c:217`); `qnx/safety/main.c:310` | No page faults in the 1 kHz loop | — | **Not yet measured.** Both processes started, so `mlockall` returned success, but no fault count was taken |
| E-19 | **Cycle counter and monotonic clock** | `qnx/ctrl/loop.c:92` `ClockCycles()` (the loop's time base), `qnx/ctrl/main.c:96` `timer_create(CLOCK_MONOTONIC, ...)`, `qnx/common/shm_glue.h:55` `clock_gettime(CLOCK_MONOTONIC, ...)`. There is no `qnx/common/time.h` | Lateness measurement; event stamps | — | **Measured.** In the guest the cycle counter and `CLOCK_MONOTONIC` stayed within 14 us of each other over 187 s; `clock_getres` reports 1,000,000 ns. `results/timing/README.md` (clock check), `results/timing/raw/probe_idle.txt` |
| E-20 | **Security policy** restricting attach and connect (if done) | `qnx/security/worldfs.secpol`, `qnx/security/worldfs-image.secpol`, `qnx/security/check_policy.sh` | Only the driver may attach `/dev/arm0`; only the controller and safety monitor may open it | OS-enforced, not by convention | **Not yet measured.** The policy files exist; no run in the guest enforced them |
| E-21 | **Kernel event trace** | `results/trace/`; capture `tools/trace_mv.sh`; reader `tools/trace_summary.py`; runner `tools/evidence/run_trace.sh` | Shows the scheduler's behaviour during a move and a stop | Built-in system-wide tracing | **Measured, for a refused `mv` only.** `procnto-smp-instr`, `tracelogger` and `traceprinter` of SDP 8.0 work; 226,830 events in 4.04 s; the `mv` window is 30.226 ms. It does not show the loop pre-empting perception, a move, or a stop. `results/trace/README.md` |
| E-22 | **Image build** with our processes and users | `tools/mkimage.sh:175` and `:207` (`mkqnximage`); the evidence image: `tools/evidence/build_image.sh` | A bootable QNX image that starts WorldFS | `mkqnximage` | **Measured.** The image booted to a shell prompt in 2.9 s (that run) and `wfs-start` started eight processes (`armdrv safety ctrl scene eyes referee plan tree`; `wfs-ask` is optional). `results/trace/raw/console.txt`, `results/trace/raw/wfs-start.txt` |

Line numbers are those of lane/L43 at its base e9d6440 and are refreshed on the tagged commit. Counts of this table (22 rows): **10 measured, 3 awaiting L38 run, 9 not yet measured**. Several cited calls still carry a `// VERIFY IN QNX 8.0:` marker in the source; the marker, not this table, says whether the call has been checked against the documentation.

---

# 2. The three things to look at first

## 2.1 ★ E-01 to E-03: a filesystem whose reply waits for the real world

**Claim.** `mv /world/shelf/gear /world/orders/1042/` is an ordinary `rename` request. Our resource manager receives it, checks it, starts a physical job, and **does not reply** until the camera confirms the object arrived. The shell is simply blocked, as it would be on a slow disk.

**Where.** `qnx/tree/connect.c:282` `tree_rename()` → `qnx/tree/queue.c:485` `tree_move()`. The code differs from the sketch below: the handler thread waits inside `tree_move()` until the move is verified, and the client stays reply-blocked meanwhile; there is no `job_park()` / `job_complete()`.

**Evidence.** Awaiting L38 run. A `mv` that moves an object has not run in the guest; the traced `mv` was a refusal (`results/trace/README.md`).

**The shape of the code** (a sketch of the first plan, kept for the idea; the real code is at the location above and differs as stated):

```c
/* connect.c — the rename connect handler */
int wfs_rename(resmgr_context_t *ctp, io_rename_t *msg, /* … */)
{
    /* 1. who is asking, and may they?           → perm.c          */
    /* 2. is it physically possible?             → message to wfs-referee */
    /* 3. accept: remember who to answer later                    */
    job_park(ctp->rcvid, src, dst);
    return _RESMGR_NOREPLY;        /* VERIFY IN QNX 8.0: exact constant */
}

/* queue.c — much later, on the "verified" pulse from the scene keeper */
void job_complete(job_t *j, int err)
{
    MsgError(j->rcvid, err);       /* err == EOK → mv returns 0.  VERIFY form */
}
```

**Why only QNX.** The request is a message. The server chooses when to reply. No kernel module, no user-space filesystem bridge, no polling client.

**See it.** Section 6, steps 3 and 4.

## 2.2 ★ E-10, E-11: a 1 kHz loop beside vision and AI

**Claim.** The control loop runs every millisecond at a fixed high priority. Perception, planning, the filesystem and the AI client run at lower priorities on the same machine and do not disturb it.

**Where.** `qnx/ctrl/main.c:86` `start_timer()` and `qnx/ctrl/loop.c:70` `loop_thread()`; priorities in `qnx/common/prio.h` and `docs/performance.md` section 8.

**Evidence.** `results/timing/README.md` (numbers, `timing.csv`, the plot `lateness.png`, raw snapshots). Measured 2026-12-10 in QEMU on the laptop, KVM on, 2 cores: `wfs-ctrl`, `wfs-safety` and `wfs-armdrv --loopback` only (no `wfs-tree`, no scene, no plant), 60 s each of idle, load (two busy loops, a file-listing loop and an arm-device read loop at priority 10) and load at priority 50, one run each, on a laptop that other builds and QEMUs were using.

| Measure | Value | Conditions |
| --- | --- | --- |
| Median lateness | At or above 4,294,967 us in all three runs: the loop's 32-bit record was full. The histogram says only "2000 us or more" | QEMU on the laptop, KVM on; 60 s per run, not the 10 min asked for |
| 99.9th percentile | Same | Same |
| Worst | 11,114,009 us (idle), 45,558,923 us (load), 89,875,196 us (priority-50 load): the loop's own 64-bit worst since it started, never reset | Same |
| Overruns | 50,539 of 50,539 ticks (idle), 26,413 of 26,413 (load), 18,747 of 18,747 (priority-50 load) | Same |

**What these numbers are.** They are not the loop's jitter. `wfs-ctrl` measures lateness from its own start, so a 1 ms pulse it never receives delays every later tick for good. Between the snapshots of the run, the growth of its worst lateness equals the wall time its ticks did not cover, to within 2.1 ms in every segment (89.6 s against 89.6 s in all). The loop handled 841, 434 and 311 ticks per second (idle, load, priority-50 load; nominal 1000). A bare 1000 us timer pulse with no `wfs-ctrl` arrived at 362, 506 and 549 per second, and a spin test with nothing else running lost the CPU for more than 1 ms 2,191 times in 30 s (up to 12.5 ms at a time): the guest does not get a steady CPU on this laptop. The figures that do not accumulate: the loop's own work per tick had a median of 132, 40 and 38 us and a worst of 43,082, 25,496 and 24,517 us. Treating the lateness as an unchanging jitter distribution, or any of this as a statement about QNX or a board, would be wrong; a quiet host or real hardware is needed. How the lateness is anchored in `qnx/ctrl/loop.c` is a decision for its owner (a protected file; not changed here).

**Stated plainly.** These are measurements in an emulator on a laptop, not a hard real-time guarantee. The mechanism is what we are showing; hardware numbers are future work.

**See it.** Section 6, step 6; the whole run is `sh tools/evidence/run_timing.sh`, then `python3 tools/evidence/timing_report.py results/timing/raw`.

## 2.3 ★ E-16: kill a process, keep the arm

**Claim.** Each of the nine processes is isolated. Kill the perception process mid-move: the arm stays under control, writes to the world are refused as soon as the scene is stale, the process restarts, and every object keeps its name.

**Where.** `qnx/supervisor/supervisor.c:71` `start()`, `:112` `on_death()`; the staleness rule is in `qnx/referee/checks.c`.

**Evidence.** Not yet measured: `results/kill.csv` does not exist, and the supervisor was not run in the guest.

**See it.** Section 6, step 7.

---

# 3. Process by process

Which QNX facilities each process uses. A judge can open any one.

| Process | Source | Role | QNX facilities used |
| --- | --- | --- | --- |
| `wfs-tree` | `qnx/tree/` | Serves `/world` | Resource manager (directory), connect and I/O handlers, thread pool, deferred reply, unblock, client credentials, messages to referee and planner, pulses in, shared memory (read) |
| `wfs-referee` | `qnx/referee/` | Allows or refuses a move | Message server, shared memory (read) |
| `wfs-plan` | `qnx/plan/` | Makes trajectories | Message server, shared memory (read) |
| `wfs-ctrl` | `qnx/ctrl/` | 1 kHz loop | Timer, pulses, FIFO scheduling, memory locking, device I/O to `/dev/arm0`, heartbeat pulse out |
| `wfs-armdrv` | `qnx/armdrv/` | Owns the arm | Resource manager (device), `devctl`, sockets to the plant, high priority |
| `wfs-safety` | `qnx/safety/` | Independent stop | Pulses in, timer, device I/O to `/dev/arm0`, highest priority, shared memory (read) |
| `wfs-scene` | `qnx/scene/` | Single writer of the scene | Shared memory (create, write), message server, pulses out |
| `wfs-eyes` | `qnx/eyes/` | Perception | Sockets (camera, coprocessor), messages to scene keeper, low priority |
| `wfs-ask` | `qnx/ask/` | AI agent client | Sockets; then plain file operations on `/world` like any program |
| supervisor | `qnx/supervisor/` | Starts and restarts | Process spawn, `waitpid` |
| `wfs` | `qnx/wfs/` | Helper command | Plain file operations only |

Lines of C (`.c` and `.h`, counted with `cat qnx/<dir>/*.c qnx/<dir>/*.h \| wc -l`) at lane/L43's base e9d6440; refreshed on the tagged commit. `qnx/whatif` (1,541) and `qnx/imagine` (495) are not in the table:

| Process | C lines | Process | C lines |
| --- | --- | --- | --- |
| `wfs-tree` | 9,758 | `wfs-safety` | 904 |
| `wfs-referee` | 4,280 | `wfs-scene` | 3,218 |
| `wfs-plan` | 4,973 | `wfs-eyes` | 7,000 |
| `wfs-ctrl` | 1,155 | `wfs-ask` | 823 |
| `wfs-armdrv` | 2,468 | common (2,325), supervisor (197), tools (330) | 2,852 |

---

# 4. The message map

Who sends what to whom. All are QNX messages or pulses; structures are in `qnx/common/ipc.h`.

```mermaid
flowchart LR
    SH[shell / any program] -- "file requests" --> T[wfs-tree]
    T -- "MSG_CHECK_REQ" --> R[wfs-referee]
    T -- "MSG_PLAN_REQ" --> P[wfs-plan]
    T -- "MSG_TRAJ_START" --> C[wfs-ctrl]
    C -- "devctl 1 kHz" --> D[wfs-armdrv]
    C -. "PULSE_HEARTBEAT" .-> S[wfs-safety]
    S -- "devctl STOP" --> D
    C -. "PULSE_TRAJ_DONE" .-> T
    E[wfs-eyes] -- "MSG_OBS" --> K[wfs-scene]
    K -. "PULSE_VERIFIED" .-> T
    K == "shared memory" ==> T
    K == "shared memory" ==> R
    K == "shared memory" ==> P
    K == "shared memory" ==> S
    A[wfs-ask] -- "file requests" --> T
    D <-- "UDP" --> PL[(plant: simulated arm)]
    E <-- "TCP" --> PL
```

Solid arrows are blocking messages; dotted are pulses; double lines are shared memory. Nothing at high priority ever sends a blocking message to something at lower priority.

| Message / pulse | From → to | Defined at | Handled at |
| --- | --- | --- | --- |
| `WFS_MSG_JUDGE_REQ` (the diagram's `MSG_CHECK_REQ`) | tree → referee | `qnx/common/ipc.h:32` | `qnx/referee/main.c:142` |
| `WFS_MSG_PLAN_REQ` | tree → planner | `qnx/common/ipc.h:33` | `qnx/plan/main.c:203` |
| `WFS_MSG_EXEC_REQ` (the diagram's `MSG_TRAJ_START`) | tree → controller | `qnx/common/ipc.h:34` | `qnx/ctrl/main.c:206` |
| `WFS_MSG_VERIFY_REQ` | tree → scene keeper | `qnx/common/ipc.h:35` | `qnx/scene/main.c:115` `on_verify()` |
| `WFS_PULSE_FRAME` (replaces the diagram's `MSG_OBS`: eyes send a pulse, the frame data is read from shared memory) | eyes → scene keeper | `qnx/common/ipc.h:48` | `qnx/scene/main.c:184` |
| `WFS_PULSE_TICK` | timer → controller | `qnx/common/ipc.h:46` | `qnx/ctrl/loop.c:88` |
| `WFS_PULSE_HEARTBEAT` | controller → safety | `qnx/common/ipc.h:47` | `qnx/safety/main.c:229` |
| `WFS_PULSE_EXEC_DONE` (the diagram's `PULSE_TRAJ_DONE`) | controller → tree | `qnx/common/ipc.h:49` | `qnx/tree/main.c:328`, `qnx/tree/queue.c:86` `tree_on_exec_done()` |
| `PULSE_VERIFIED` | — | The code has no such pulse: the tree asks the scene keeper with `WFS_MSG_VERIFY_REQ` above | — |
| `WFS_MSG_ESTOP` (the diagram's `PULSE_ESTOP`; a message, not a pulse) | tree → safety | `qnx/common/ipc.h:37` | `qnx/safety/main.c:239` |
| `WFS_ARM_DCMD_*` | controller, safety → driver | `qnx/armdrv/arm_dcmd.h` | `qnx/armdrv/io.c:112` `arm_devctl()` |

---

# 5. What is not QNX, stated plainly

| Part | Where it runs | Why | Does QNX depend on it? |
| --- | --- | --- | --- |
| Physics of the arm and bench | Host, a physics simulator | We have no robot | No. The driver talks to it as it would to motor electronics; a hardware back end would replace only `qnx/armdrv/backend_sim.c` |
| Camera images | Rendered by the simulator, sent over a socket | Same | Perception on QNX does the geometry itself |
| Naming objects | A vision-language model outside QNX, or a cached answer file | Large models do not run on the target | No. Without it objects are named `object-<n>`; everything else works |
| The AI agent's language model | Outside QNX, or cached | Same | No. The agent is one optional client |
| The dashboard | A web page on the host | Display only | No |

**On the QNX side there is no robotics framework and no third-party library.** Kinematics, planning, control, point-cloud geometry and tracking are our own C in `qnx/`. `tools/check_includes.sh` enforces this in the test suite.

---

# 6. See it yourself

Ten steps, about fifteen minutes. Requires QNX SDP 8.0 with a (free) licence, QEMU and Python. No API key, no GPU.

| # | Do | Expect | Shows |
| --- | --- | --- | --- |
| 1 | `source <sdp>/qnxsdp-env.sh && make start` | A QNX shell prompt; a simulator window with an arm and a bench | It builds with `qcc` and boots on QNX 8.0 |
| 2 | `pidin \| grep wfs-` | Nine processes | E-12, E-16 |
| 3 | `ls -l /world/shelf` | Objects, with mass as size | E-01, E-04 |
| 4 | `mv /world/shelf/gear /world/orders/1042/` | The prompt waits about 8 s while the arm moves the gear; then returns; `ls /world/orders/1042` shows `gear` | E-02, E-03 |
| 5 | `mv /world/bench/motor /world/shelf/top/` then `cat /world/.wfs/why` | "File too large"; a one-sentence reason; nothing moved | The referee; errno mapping |
| 6 | `cat /world/.wfs/timing` | Loop lateness statistics | E-10, E-11, E-19 |
| 7 | Start a move, then `slay wfs-eyes` (VERIFY command) | The arm stays controlled; new writes are refused as stale; the process returns; names are unchanged | E-16, E-17 |
| 8 | `echo 1 > /world/.wfs/estop` during a move | Motion stops at once; `mv` returns "Operation canceled" | E-14 |
| 9 | `su vishav -c "mv /world/shelf/solvent /world/orders/1042/"` (VERIFY form) | "Permission denied" | E-05 |
| 10 | `pidin -p wfs-tree` during a move (VERIFY options) | The shell reply-blocked on `wfs-tree` | E-03 |

Each step is also a test in `tests/`; `make test` runs them all and writes `results/`.

---

# 7. Results

Filled from `results/` on 2026-12-10. Every QEMU figure is from QEMU on the laptop, KVM on, not a QNX guarantee. A row says `awaiting L38 run` when it needs the `mv` that moves an object in the guest, and `not yet measured` when there is no result.

| Claim | Result | Conditions | File |
| --- | --- | --- | --- |
| Loop lateness under load | **Measured, and not a jitter figure.** The loop handled 434 ticks per second (nominal 1000); lateness median at the 4,294,967 us limit of the record; worst 45,558,923 us. The lateness is the sum of pulses the loop never received (section 2.2) | QEMU on the laptop, KVM on; two busy loops, a file-listing loop and an arm-device read loop at priority 10; 60 s, one run; not the 10 min asked for | `results/timing/README.md`, `results/timing/timing.csv` |
| Loop overruns | **Measured.** 26,413 of 26,413 ticks under load; 50,539 of 50,539 idle; 18,747 of 18,747 with priority-50 load | Same | Same |
| Moves ending with the tree matching ground truth | **Awaiting L38 run** (needs a move in the guest and the plant) | — | — |
| Refused requests that caused motion | **Awaiting L38 run** (target 0; needs the plant) | — | — |
| Kill tests with no unsafe motion | **Not yet measured** | — | `results/kill.csv` does not exist |
| Time for writes to be refused after perception dies | **Not yet measured** | — | — |
| Restart time | **Not yet measured** | — | — |
| Objects detected and positioned | **Measured on the host, geometry stage only; two targets missed.** Detection 68.1% of 404 objects in 50 scenes (target 98%); false objects 2.8% (target under 2%); position error median 0.13 mm, 95th percentile 5.0 mm; shape 99.3%. Every object on a shelf was missed (0 of 72). Name, mass and parent: not run. The depth image has no sensor noise | Host (Windows), not QNX, not QEMU; the simulator's depth image through the repository's `frame_find_objects()` | `results/tests/README.md`, `results/tests/scenes.csv`, `results/tests/scenes_summary.json` |
| Move set against the documented rules | **Measured on the host, rules only.** 124 of 124 should-succeed entries approved, 75 of 75 should-refuse entries refused with the documented error, 10 of 10 reach and path entries passed on to `wfs-plan`; 2,516 checks, 0 failed (209 entries; the document lists 200). Duration and joint motion: not run | Host, not QNX, not QEMU; no process, no plant | `results/tests/README.md`, `results/tests/moveset_raw.txt` |
| Cycle counter against `CLOCK_MONOTONIC` | **Measured.** The two stayed within 14 us of each other over 187 s | QEMU on the laptop, KVM on; read inside the guest | `results/timing/README.md` (clock check) |
| Kernel trace of a `mv` | **Measured, for a `mv` the tree refuses.** 226,830 events in 4.04 s; the `mv` window is 30.226 ms; 4 messages from `mv` to `wfs-tree`. No trace of a move that succeeds | QEMU on the laptop, KVM on; `procnto-smp-instr`; eight WorldFS processes, `wfs-armdrv --loopback`, no plant | `results/trace/README.md`, `results/trace/summary.txt` |


---

# 8. Why this could not simply be built elsewhere

A fair question, answered without claims about systems we have not tested.

| Need | On QNX | Elsewhere, in general |
| --- | --- | --- |
| A user process that serves a directory tree and decides when to reply | A resource manager: the normal way to write a driver or filesystem | Possible through a user-space filesystem layer, with a kernel round trip and its own threading model |
| A 1 kHz loop that slow work on the same machine cannot delay | Fixed-priority pre-emptive scheduling is the default behaviour | Usually a real-time patch or a separate controller |
| Every driver and service as a restartable process | The architecture | Drivers commonly live in the kernel |
| An urgent request overtaking queued work | Priority inheritance over message passing | Application-level work |
| One mechanism for file access, device access and inter-process calls | Messages | Separate mechanisms |

WorldFS is what you get when you take "everything is a message to a process" seriously and point it at a robot.

---

# 9. Honest limits

| Limit | Detail |
| --- | --- |
| Simulated arm and scene | No physical robot |
| Emulator timing | Measured in QEMU on a laptop; not a hard real-time result |
| Not safety-certified | Uses the non-commercial SDP; no safety claim is made |
| One arm, one camera, separate rigid objects | Scope |
| Mechanisms marked "if done" | Present only if their rows remain in section 1 |

---

# 10. Maintaining this file

## 10.1 When a row is filled

In the commit that adds the code:

1. Replace "pending" with `path:line function()`.
2. Check the function really does what the row says.
3. If the mechanism's QNX call was marked `// VERIFY IN QNX 8.0:`, the marker must be resolved first.

## 10.2 Before tagging the submission

```sh
# tools/evidence_check.sh — sketch
# 1. no "pending" left
grep -n "pending" qnx-evidence.md && { echo "pending rows remain"; exit 1; }
# 2. every cited file exists and the cited line is inside it
grep -oE 'qnx/[a-z_/]+\.[ch]:[0-9]+' qnx-evidence.md | sort -u | while IFS=: read -r f n; do
    [ -f "$f" ] || { echo "missing file: $f"; exit 1; }
    [ "$(wc -l < "$f")" -ge "$n" ] || { echo "line out of range: $f:$n"; exit 1; }
done
# 3. no unresolved VERIFY markers in cited files
grep -oE 'qnx/[a-z_/]+\.[ch]' qnx-evidence.md | sort -u | xargs grep -n "VERIFY IN QNX 8.0" \
    && echo "warning: unresolved VERIFY markers in evidence files"
```

Then Opus reviews the file against the code once (`docs/checklist.md` section F).

## 10.3 Rules

| Rule | Why |
| --- | --- |
| A row with no real code is deleted before submission | No claim without evidence |
| Line numbers refer to the tag `submission-v1` | They drift on `main` |
| Results are copied from `results/`, with conditions | No number from memory |
| Nothing here says "certified", "guaranteed", "hard real-time" | Not true |
| The video names only mechanisms that have a row | Consistency |

---

# 11. Row template

For a mechanism not yet listed:

```markdown
| E-NN | **<QNX mechanism>** | `qnx/<proc>/<file>.c:<line>` `<function>()` | <what it does in WorldFS, one line> | <why this needs QNX, one line> |
```

And, if it deserves a closer look, a short block like section 2.1: claim, where, why, see it.

---

# 12. Status of this file

| Section | State on 2026-12-10 |
| --- | --- |
| 1 Evidence table | 22 rows, each with a location and an Evidence cell: 10 measured, 3 awaiting L38 run, 9 not yet measured |
| 2 Three things | 2.2 has measured numbers; 2.1 and 2.3 point at real code, with no measured result yet; the 2.1 sketch is the first plan |
| 3 Process table | Filled, line counts at e9d6440 |
| 4 Message map | Table filled with the real names and locations; the diagram above it is still the first plan (see the table's names) |
| 6 See it yourself | Drafted; every command to be run and corrected on the real system |
| 7 Results | 11 rows: 6 measured, 2 awaiting L38 run, 3 not yet measured |

Day-by-day, rows become real as milestones are reached (`docs/roadmap.md`):

| Milestone | Rows expected to be filled |
| --- | --- |
| MS-1 | E-01, E-04, E-08, E-09, E-10, E-11, E-19, E-22 |
| MS-2 | E-12, E-18 |
| MS-3 | E-15 |
| MS-4 | E-02, E-03, E-06, E-07, E-14 |
| MS-5 | E-05, E-16, E-17, E-13 (by trace or by argument) |
| MS-6 | E-20, E-21 if done; section 7 results |

---

# 12b. Row-by-row: how each is verified, and what is still unchecked

For every row: the quickest way a reader can confirm it, the test that covers it, and the QNX facts we have not yet confirmed against the SDP 8.0 documentation. Unchecked facts are resolved before the row is filled.

| # | Confirm by | Test | Unchecked QNX facts (2026-12-08) |
| --- | --- | --- | --- |
| E-01 | `ls /world` works; `pidin` shows `wfs-tree` | `AT-B1` | Attach call and flags for a directory tree; which handler tables are required |
| E-02 | `mv` an object; the audit log records a rename | `AT-B3` | That plain `mv` sends exactly one rename (unknown U-01); the handler's signature and where the old path arrives |
| E-03 | During a move, the shell is reply-blocked on `wfs-tree` | `c_verify_before_ok`, `c_reply_once` | The "no reply now" return value; the call used to reply later with an error or success |
| E-04 | `ls -l`, `stat`, `cat` on properties | `AT-B2`, `AT-B4` | Directory-entry structure and how to signal end of directory |
| E-05 | Step 9 of section 6 | `c_perm_creds`, `AT-N1` | How client user and group IDs are obtained per message |
| E-06 | `ls` returns at once while a move runs | `AT-B5` | Thread-pool set-up for a resource manager in 8.0 |
| E-07 | Ctrl-C during `mv` returns the prompt; the log records the policy outcome | `AT-B6` | Unblock handler registration and semantics |
| E-08 | `ls -l /dev/arm0` | `AT-B8` | Attach flags for a single device node |
| E-09 | The loop moves the arm | `c_driver_limits` | `devctl` command encoding macros |
| E-10 | `cat /world/.wfs/timing` | `AT-B9`, `AT-R2` | Timer creation with a pulse event: works (the loop ran on it). Resolution in QEMU (U-04): `clock_getres` reports 1,000,000 ns; a 1000 us period was accepted (`results/timing/raw/probe_idle.txt`) |
| E-11 | `pidin` shows priorities | `AT-R2` | Usable priority range for a non-root process; how to set policy per thread |
| E-12 | Any move | All | Name lookup between processes (how a client finds a server's channel) |
| E-13 | A trace during an urgent request | `AT-R3` if done | Whether inheritance is on by default for our channels |
| E-14 | Step 8 of section 6 | `c_estop_latch` | Pulse code ranges reserved by the system |
| E-15 | Kill a reader; the writer and other readers are unaffected | `AT-B11` | Shared-memory object naming and permissions |
| E-16 | Step 7 of section 6 | `AT-N5`, `results/kill.csv` | Spawn call; how the supervisor restarts with the same arguments |
| E-17 | Restart happens within the target time | Same | How death notification is delivered |
| E-18 | No overruns at start-up | `AT-R2` | Flags and required abilities for locking memory |
| E-19 | Timestamps are monotonic in the event log | Unit test | Resolved: the loop uses `ClockCycles()`; `CLOCK_MONOTONIC` resolution 1,000,000 ns in QEMU (`results/timing/`) |
| E-20 | A rogue test process cannot open `/dev/arm0` | `c_single_door` | Whether security policies are available and enforceable in the free SDP and the stock image |
| E-21 | A trace file exists and shows the loop pre-empting perception | `AT-R3` | Tracing is available: `procnto-smp-instr`, `tracelogger` and `traceprinter` 1.02 of SDP 8.0 worked (`results/trace/`) |
| E-22 | The image boots to a running WorldFS | `make start` | `mkqnximage` options for extra files, users and start-up scripts |

This table is the honest centre of the file today: it says exactly what we still have to learn. It is deleted from the published version once every cell in the last column is resolved, or kept with the resolutions if they are interesting.

---

# 12c. Features to evidence

Which product features rest on which rows, so a judge who liked something in the video can find its code.

| In the video | Feature | Evidence rows |
| --- | --- | --- |
| `ls` shows the shelf | B1, B4 | E-01, E-04, E-15 |
| `cat` shows a position | B2 | E-04, E-15 |
| `mv` moves the gear | B3 | E-02, E-03, E-12, E-10 |
| "File too large" | B7 | E-02, E-12 |
| "Permission denied" | N1 | E-05 |
| The order script | W1 | E-01 to E-04 (it is only a script) |
| The file manager | H-group | E-01 to E-04 (it is only a file manager) |
| The agent | A-group | E-05 (it runs as an ordinary user) |
| The crash | N5 | E-16, E-17, E-15 |
| The stop | N5 | E-14, E-08 |
| The timing numbers | R2 | E-10, E-11, E-18, E-19 |

---

# 12d. Questions a judge might ask about QNX use

| Question | Answer | Row |
| --- | --- | --- |
| "Is this just a program that runs on QNX?" | No. Two resource managers, deferred replies, pulses, a timer-driven loop, shared memory, supervised isolated processes | E-01 to E-17 |
| "Would it work the same if QNX were swapped out?" | The tree could be imitated elsewhere. The combination on one machine (loop timing, isolation, priority behaviour, a filesystem as a plain process) is what QNX gives directly | Section 8 |
| "Is the real-time claim real?" | It is a measured distribution in an emulator, stated as such | Section 2.2, 7 |
| "Did you use the resource-manager library properly, or imitate a filesystem with a script?" | Unmodified `ls`, `stat`, `cat`, `mv` and a graphical file manager work against it | Section 6 |
| "Where does the AI run?" | Outside QNX. It only names things and writes shell commands | Section 5 |
| "What is yours and what is a library?" | Everything in `qnx/` is ours; the include check proves it | Section 5 |
| "What would you need for real hardware?" | One new driver back end | Section 5 |

---

# 12e. A move, message by message

The same eight seconds as the video's central scene, as QNX sees them. Times are illustrative until measured.

| t | Who | QNX event | State afterwards |
| --- | --- | --- | --- |
| 0.000 s | shell (`mv`) | Sends a rename request for `/world/shelf/gear` → `/world/orders/1042/gear` | Shell is send-blocked, then reply-blocked on `wfs-tree` |
| 0.000 | `wfs-tree` | A pool thread receives it; reads the caller's credentials; checks permissions | — |
| 0.001 | `wfs-tree` → `wfs-referee` | Blocking message `MSG_CHECK_REQ` | Tree thread reply-blocked on the referee |
| 0.020 | `wfs-referee` | Reads the scene from shared memory; runs its checks; replies "ok" | — |
| 0.021 | `wfs-tree` → `wfs-plan` | Blocking message `MSG_PLAN_REQ` | — |
| 0.300 | `wfs-plan` | Replies with a trajectory | — |
| 0.301 | `wfs-tree` | Parks the job with the shell's receive ID; sends `MSG_TRAJ_START` to the controller; **returns its thread to the pool without replying to the shell** | Shell still reply-blocked. Tree free to serve `ls` |
| 0.301 – 7.5 | `wfs-ctrl` | Every 1 ms: timer pulse → read state → compute → `devctl` to `/dev/arm0` → heartbeat pulse to safety | Arm moves |
| throughout | `wfs-eyes` → `wfs-scene` | `MSG_OBS` at 15 Hz; the scene keeper writes shared memory | Gear's state: `held` |
| 7.5 | `wfs-ctrl` → `wfs-tree` | `PULSE_TRAJ_DONE` (non-blocking) | Job state: verifying |
| 7.8 | `wfs-scene` → `wfs-tree` | `PULSE_VERIFIED`: the gear is seen inside tote 1042 | — |
| 7.8 | `wfs-tree` | Replies to the parked receive ID with success | Shell unblocks; `mv` exits 0 |

At no point did a high-priority thread wait on a lower one: the controller only ever sends *up* (to the driver) or sends pulses. The shell waited the whole time on a single reply, which is exactly what a blocking file operation is.

If any process in the "who" column dies mid-table, section 2.3 describes what happens instead.

---

# 12f. Glossary for this file

| Term | Meaning here |
| --- | --- |
| Resource manager | A user process that registers a path and answers file requests for it |
| Send / receive / reply | The three steps of a QNX message exchange; the sender stays blocked until the reply |
| Reply-blocked | A sender whose message has been received and who is waiting for the answer |
| Receive ID | The handle a server uses to reply to a particular message later |
| Pulse | A tiny non-blocking message |
| `devctl` | A typed command sent to a device |
| Lateness | How late a loop cycle started compared with when it should have |
| Plant | The simulated arm and bench, outside QNX |

The full glossary is `docs/glossary.md`.

---

# 13. Instructions for AI agents

- Never replace "pending" with a location you have not opened and checked on the current commit.
- Never invent a line number, a function name or a result.
- When you add or move code that a row cites, update the row in the same commit.
- If a mechanism is cut, delete its row, and remove the matching sentence from `docs/submission.md` section 8 and from the narration in `docs/walkthrough.md`.
- Code sketches in section 2 are replaced by short real excerpts (under 15 lines each) once the code exists, or removed.
- Do not strengthen any wording in sections 8 and 9.
- Filling rows is Haiku work once the code exists; the pre-submission review of this file is Opus work.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `README.md` | Links here from its first screen |
| `docs/architecture.md` | The processes and their connections in detail |
| `docs/technical-doc.md` | Structures, messages, algorithms |
| `docs/filesystem-spec.md` | Exactly what each file operation does |
| `docs/performance.md` | Priorities and how timing is measured |
| `docs/testing.md` | The tests behind section 6 |
| `docs/competition-rules.md` | The organisers' warning this file answers |
| `docs/submission.md` | The bonus-prize text built from section 1 |
