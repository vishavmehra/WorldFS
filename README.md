<div align="center">

<img src="diagrams/01-overview.svg" alt="WorldFS overview: a command such as mv on QNX, the /world filesystem served by wfs-tree, the referee and planner, the 1 kHz control loop and safety monitor, and a simulated arm and bench on the host" width="900">

# WorldFS

### The physical world as a QNX filesystem.

**Every program that works with files now works with the physical world.**

```sh
mv /world/shelf/gear /world/orders/1042/
```

A simulated robot arm picks the gear off the shelf and puts it in that order's tote. When physics or a rule says no, the move is refused with an ordinary file error and a one-sentence reason. Nine QNX 8.0 processes do the work: a resource manager serves `/world`, a referee and planner decide, a 1 kHz control loop and an independent safety monitor move and guard the arm. (In the warehouse scene the gear is on the upper shelf, so the full path is `/world/shelf/upper/gear`.)

[![QNX SDP 8.0](https://img.shields.io/badge/QNX-SDP%208.0-1C1917)](#how-worldfs-uses-qnx) [![Target: QEMU x86_64](https://img.shields.io/badge/target-QEMU%20x86__64-3178C6)](#3-run-it-on-qnx) [![Also builds for aarch64le](https://img.shields.io/badge/also%20builds-aarch64le-3178C6)](#how-worldfs-uses-qnx) [![C11, no third-party libraries on QNX](https://img.shields.io/badge/QNX%20side-C11%2C%20no%20third--party%20libraries-1C1917)](#architecture) [![Host tests: 236 passed](https://img.shields.io/badge/host%20tests-236%20passed-2ea44f)](#build-and-test) [![Arm and scene: simulated](https://img.shields.io/badge/arm%20and%20scene-simulated-B45309)](#honest-status) [![Timing: measured in QEMU only](https://img.shields.io/badge/timing-measured%20in%20QEMU%20only-B45309)](#honest-status) [![Not safety-certified](https://img.shields.io/badge/safety-not%20certified-B45309)](#honest-status) [![QNX Global Hackathon 2026: Robotics & Medical](https://img.shields.io/badge/QNX%20Global%20Hackathon%202026-Robotics%20%26%20Medical-8B5CF6)](#the-problem-and-the-idea) [![License: MIT](https://img.shields.io/badge/license-MIT-2ea44f.svg)](LICENSE)

[**Watch**](#watch) · [**Try it**](#try-it) · [**Evidence**](qnx-evidence.md) · [How it works](#how-it-works-end-to-end) · [How it uses QNX](#how-worldfs-uses-qnx) · [Quick start](#quick-start) · [Build and test](#build-and-test) · [Honest status](#honest-status)

</div>

> **WorldFS is a hackathon entry, not a product.** The arm, the bench and the camera picture are simulated. Timing is measured in QEMU on a laptop, never on hardware. Nothing here is certified for safety. Every number in this page comes from a file under `results/` or from a document that says "measured", and every open problem is listed in [Honest status](#honest-status).

---

## Watch

<table>
  <tr>
    <td width="50%"><b>The film</b> (under 3:00). The first ten seconds are the point: a command is typed, the arm moves, the object lands in the tote. Then a refusal and its reason, the emergency stop, the dashboard, the QNX evidence and the order-packing case.</td>
    <td width="50%"><b>The walkthrough</b> (about 11 minutes). The same system, narrated step by step, including the parts that are not finished yet. The written version is <a href="docs/walkthrough.md">docs/walkthrough.md</a>.</td>
  </tr>
  <tr>
    <td align="center"><b>YouTube:</b> ⟦awaiting: YouTube link⟧</td>
    <td align="center"><b>YouTube:</b> ⟦awaiting: YouTube link⟧</td>
  </tr>
</table>

Both films have English subtitles, and the files with their subtitle tracks are attached to the [GitHub release](https://github.com/vishavmehra/WorldFS/releases) ⟦awaiting: release tag and the film files with subtitles⟧. The arm and the scene in the films are simulated, and the films say so on screen.

## Try it

| | |
|---|---|
| **Hosted view** | <https://worldfs-qnx.web.app>. A one-way, read-only mirror of the dashboard. It cannot send a command to anything (decisions D-101 and D-130 in [`docs/decisions.md`](docs/decisions.md)) |
| **On your laptop, no QNX, no key** | `make start-host` and open <http://127.0.0.1:8765>. [Quick start](#quick-start) |
| **On QNX in QEMU** | `make start` on a machine with the free QNX SDP 8.0. [Run it on QNX](#3-run-it-on-qnx) |
| **The filesystem idea in fifteen minutes** | [`codelab/README.md`](codelab/README.md): a tree laid out like `/world`, served as a network folder and a web API, with `mv` and its refusals. It is offline and does not run on QNX |
| **A judge's walkthrough** | [`docs/walkthrough.md`](docs/walkthrough.md): step by step, the host-only path first, then the QNX path, with what you should see at each step |

### What you can see without QNX and without a key

| What | Command | What it shows |
| --- | --- | --- |
| The logic | `make host-test` | The referee's checks, the planner, the kinematics, the tree and the message formats as C tests. The last line is `host-test: N passed, 0 failed` |
| The simulated world | `make start-host` | A physics simulation of the bench and the arm, the camera image from it, the coprocessor in replay mode, and the dashboard at <http://127.0.0.1:8765>. There is no `/world` without QNX, so the dashboard page says "no connection". The camera picture of the bench and arm is at <http://127.0.0.1:8765/api/frame.jpg> (reload for a new frame) |
| The dashboard at work | `sh tools/start_host.sh start offline` | The same page running its offline scene. Every number on it is generated, not measured, and the page says so |

## At a glance

<table>
  <tr>
    <td align="center" width="25%"><h3>9</h3>QNX processes: <code>wfs-tree</code>, <code>-referee</code>, <code>-plan</code>, <code>-ctrl</code>, <code>-armdrv</code>, <code>-safety</code>, <code>-scene</code>, <code>-eyes</code>, <code>-ask</code></td>
    <td align="center" width="25%"><h3>2</h3>architectures built with <code>qcc</code>: x86_64 and aarch64le, no errors, no warnings (2026-12-10)</td>
    <td align="center" width="25%"><h3>0</h3>third-party libraries on the QNX side; <code>tools/check_includes.sh</code> fails the build on any header off its list</td>
    <td align="center" width="25%"><h3>236</h3>C host tests passed, 0 failed, from a fresh clone of <code>main</code> (e1c2b0d) on 2026-12-10</td>
  </tr>
  <tr>
    <td align="center"><h3>3.06 to 11.36 s</h3>from power-on to the shell prompt over seven boots in QEMU on the laptop</td>
    <td align="center"><h3>226,830</h3>kernel events in a 4.04 s trace of the running stack, in QEMU on the laptop</td>
    <td align="center"><h3>20</h3>diagrams, each in the section it explains</td>
    <td align="center"><h3>0</h3>API keys needed to run anything in this README</td>
  </tr>
</table>

Every number above comes from a file under `results/` or from a document that says "measured". A QEMU number is a QEMU number: it is not a QNX guarantee and not a hard real-time result.

**What makes it different**

| | |
|---|---|
| **The filesystem is the interface.** There is no new API to learn. `ls`, `cat`, `mv`, `echo` and any script or program that already works with files work with the arm. [One `mv`, step by step](#one-mv-step-by-step) | **A refusal is an ordinary error.** Too heavy is `File too large`, no permission is `Permission denied`, and `wfs why` says the reason in a sentence. [Refusals](#when-a-move-is-refused) |
| **The reply waits for the real world.** `mv` does not return until the camera confirms the object arrived. The client is reply-blocked on `wfs-tree` meanwhile, and `ls` keeps working. [How WorldFS uses QNX](#how-worldfs-uses-qnx) | **A safety monitor that is its own process.** `wfs-safety` runs at the highest priority and can stop the arm without asking anyone. [The safety monitor](#the-safety-monitor) |
| **One resource manager per job.** `/world` is served by one process and the arm device `/dev/arm0` by another, so either can be killed and restarted on its own. [Crash isolation](#crash-isolation) | **Honest labels everywhere.** The arm and scene are simulated, timing is measured in QEMU, nothing is certified, and the open problems are listed. [Honest status](#honest-status) |

## Contents

- [The problem and the idea](#the-problem-and-the-idea)
- [How it works, end to end](#how-it-works-end-to-end): [architecture](#architecture), [the `/world` tree](#the-world-tree), [the resource manager](#the-resource-manager), [one `mv`](#one-mv-step-by-step), [refusals](#when-a-move-is-refused), [the referee](#the-referees-checks), [planning and the control loop](#planning-and-the-control-loop), [the arm driver](#the-arm-driver), [the safety monitor](#the-safety-monitor), [priorities](#priorities), [messages](#messages-and-channels), [the scene](#the-scene-in-shared-memory), [perception](#perception), [crash isolation](#crash-isolation), [security](#security), [the network](#the-host-and-the-qemu-network), [boot](#boot), [order packing](#order-packing)
- [How WorldFS uses QNX](#how-worldfs-uses-qnx)
- [Quick start](#quick-start)
- [Try these commands](#try-these-commands)
- [Build and test](#build-and-test)
- [Evidence](#evidence)
- [Honest status](#honest-status)
- [Repository layout](#repository-layout)
- [Credits and licences](#credits-and-licences) · [Licence](#licence)

---

## The problem and the idea

A robot cell is usually a pile of vendor tools and one-off scripts. To ask a simple question ("what is on the shelf?") or give a simple order ("put the gear in order 1042") you need the right tool, the right SDK and the right person. Meanwhile every shell script, spreadsheet export and file manager on the planet already knows how to list, read, move and permission files.

WorldFS makes the workspace a directory tree. Places are directories. Objects are directories inside them. Properties are dot-files. Moving an object is `mv`. The file permissions decide who may. A QNX resource manager serves the tree, a referee decides whether each operation is physically possible and allowed, and a hard real-time controller moves the arm so reality matches the filesystem.

On QNX this is natural: a filesystem is an ordinary user process that answers messages, and it chooses when to reply. That is the whole idea, and it is why the connection to QNX is deep rather than decorative ([How WorldFS uses QNX](#how-worldfs-uses-qnx)).

**Honest by design.** The arm, the bench and the camera picture are simulated. The vision answers in this README's runs are recorded ones (replay mode), so no account, key or network is needed. Timing is measured only in QEMU, on a laptop other jobs were also using. Nothing here is certified for safety.

The rest of this page follows one request from the shell to the arm and back, and puts each diagram where it explains that part.

---

## How it works, end to end

### Architecture

![WorldFS architecture: the host (simulated plant, vision coprocessor, dashboard) and the QNX guest with its nine processes, their messages and the shared scene](diagrams/02-architecture.svg)

*Two halves. The host side (the laptop) runs the simulated world, the vision coprocessor and the dashboard. The QNX side runs nine processes. Requests flow down from `wfs-tree` to the arm, and perception flows up from the camera to the shared scene.*

| Process | Folder | Priority | Role |
| --- | --- | --- | --- |
| `wfs-safety` | [`qnx/safety/`](qnx/safety/) | 62 | Independent stop. Watches the loop's heartbeat and the arm's limits; highest priority |
| `wfs-armdrv` | [`qnx/armdrv/`](qnx/armdrv/) | 60 | Owns the arm. Resource manager for `/dev/arm0`; talks to the simulated plant |
| `wfs-ctrl` | [`qnx/ctrl/`](qnx/ctrl/) | 58 | The 1 kHz control loop. No allocation and no locks after start |
| `wfs-tree` | [`qnx/tree/`](qnx/tree/) | 30 | Serves `/world`. Connect and I/O handlers, move queue |
| `wfs-referee` | [`qnx/referee/`](qnx/referee/) | 28 | Physics and rule checks; the one-sentence reasons |
| `wfs-plan` | [`qnx/plan/`](qnx/plan/) | 25 | Grasp, inverse kinematics, path |
| `wfs-scene` | [`qnx/scene/`](qnx/scene/) | 20 | Single writer of the scene in shared memory; tracker and world model |
| `wfs-eyes` | [`qnx/eyes/`](qnx/eyes/) | 12 | Depth geometry and the client of the vision coprocessor |
| `wfs-ask` | [`qnx/ask/`](qnx/ask/) | 8 | Optional language agent. One more client of plain file operations |

A supervisor ([`qnx/supervisor/`](qnx/supervisor/)) starts and restarts them, and the `wfs` command ([`qnx/tools/wfs`](qnx/tools/wfs)) is a shell helper that does only plain file operations on `/world`.

Four rules shape the design. Pure logic (the referee's checks, the kinematics, the tracker) is plain C with no operating-system calls, so it unit-tests on any machine. Every tunable number lives in [`qnx/common/config.h`](qnx/common/config.h). Every message starts with a type and a version, so a restarted process notices a peer speaking an older layout. Nothing in `qnx/` assumes Linux. Module boundaries and data flow are in [`docs/architecture.md`](docs/architecture.md) and [`docs/flow.md`](docs/flow.md); the rationale is [`docs/design-doc.md`](docs/design-doc.md).

### The `/world` tree

![The /world tree: places, objects, properties and the control files, and what stat and the permission bits mean](diagrams/07-world-tree.svg)

*Places are directories (`/world/shelf/upper`, `/world/orders/1042`). Objects are directories inside them. Properties are dot-files (`.pose`, `.mass`). Permission bits say who may move what.*

The control files under `/world/.wfs/` are `status`, `mode`, `estop`, `why`, `plan`, `rules`, `events`, `log`, `timing` and `version`. They are ordinary files: `cat /world/.wfs/status` and `echo simulate > /world/.wfs/mode` work from any shell. The exact contract of `/world` (every path, property and error) is [`docs/filesystem-spec.md`](docs/filesystem-spec.md).

### The resource manager

![The resource manager: how wfs-tree attaches /world and turns each file operation into a message to its peers](diagrams/06-resource-manager.svg)

*`wfs-tree` is a QNX resource manager. It claims the path `/world`, and a thread pool answers each open, read, stat and rename. A rename becomes a request to move a physical object, and the reply is held back until the world agrees.*

The arm gets a second resource manager, `/dev/arm0`, in another process, so either can be killed and restarted on its own. The QNX calls behind this are rows 1 to 7 of the [table below](#how-worldfs-uses-qnx).

### One `mv`, step by step

![The sequence of one mv: the shell, wfs-tree, the referee, the planner, the controller, the arm driver, the plant, the camera and the reply](diagrams/03-mv-sequence.svg)

*From the shell to the camera's confirmation that releases the caller.*

1. **`mv` sends a rename request** to the process that owns `/world`. That process, `wfs-tree`, is a QNX resource manager; its rename connect handler receives it ([`qnx/tree/connect.c`](qnx/tree/connect.c), `tree_rename()`).
2. **Who is asking?** The handler reads the client's credentials from the message and checks file permissions ([`qnx/tree/acl.c`](qnx/tree/acl.c)).
3. **Is it physically possible and allowed?** `wfs-referee` runs its checks: reach, mass, stability, fragile, container, zone, site rules. A refusal here ends the move with no motion ([`qnx/referee/`](qnx/referee/), sentences in [`qnx/referee/why.c`](qnx/referee/why.c)).
4. **Plan.** `wfs-plan` finds a grasp, solves the inverse kinematics and builds a path ([`qnx/plan/`](qnx/plan/)).
5. **Queue and execute.** One physical move runs at a time. `wfs-ctrl` runs the trajectory in its 1 kHz loop and talks to the arm through `/dev/arm0`, served by `wfs-armdrv`. `wfs-safety` watches the loop's heartbeat and the arm's limits independently ([`qnx/tree/queue.c`](qnx/tree/queue.c), [`qnx/ctrl/loop.c`](qnx/ctrl/loop.c), [`qnx/safety/main.c`](qnx/safety/main.c)).
6. **Verify.** The camera looks at the result and `wfs-scene` updates the shared scene. `wfs-tree` compares the world with what it promised.
7. **Reply.** Only now does the blocked `mv` return, with 0 if the world matches, or an error if it does not.

The detail of every step is [`docs/flow.md`](docs/flow.md) section 5.

### When a move is refused

![The sequence of a refused mv: the request stops at the referee, no message reaches the controller, and the reply carries an errno and a reason](diagrams/04-refusal-sequence.svg)

*The referee says no before anything is planned. The errno comes back, and the arm never moves. Afterwards `wfs why` prints the reason as a sentence.*

| The move leaves after | The shell sees | Did the arm move? |
| --- | --- | --- |
| Permission check | `EACCES` (Permission denied) | No |
| Referee check | The check's errno, for example `EFBIG` (File too large) for a part that is too heavy | No |
| Planner | `ERANGE` or `EHOSTUNREACH` | No |
| Controller busy, queue full | `EAGAIN` | No |
| Emergency stop during the move | `ECANCELED` (Operation canceled) | Stopped |
| Slip or obstacle during the move | `EIO` or `EHOSTUNREACH` | Object set down safely |
| Camera does not confirm the result | `EIO` | Completed, result differs; tree corrected |

### The referee's checks

![The fifteen referee checks: the fixed order, which process runs each one, and the errno each failure returns](diagrams/11-referee-checks.svg)

*`wfs-referee` runs the checks in a fixed order, and the first failure names the errno. The checks are plain C with no operating-system calls, so they are unit-tested on the host.*

The sentences a person reads are in [`qnx/referee/why.c`](qnx/referee/why.c). An optional per-user quota is a sixteenth check. On the host, with rules only, 124 of 124 moves that should succeed were approved and 75 of 75 that should be refused were refused with the documented error. That is not yet run on QNX.

### Planning and the control loop

![The control loop: seven steps of every tick in wfs-ctrl, its mailbox and shared buffers, and the rules that keep it free of anything slow](diagrams/08-control-loop.svg)

*`wfs-plan` turns an approved move into a grasp, an inverse-kinematics solution and a path. `wfs-ctrl` then runs it in a 1 kHz loop woken by a kernel timer pulse: no polling, no sleep loop, no allocation and no locks after start.*

`cat /world/.wfs/timing` shows the loop's lateness. Measured in QEMU on the laptop, the loop did not hold 1 kHz: 841, 434 and 311 ticks per second (idle, load, high-priority load; nominal 1000), one 60 s run each. A bare 1000 us timer pulse test did not hold it either. The laptop, not the loop, decided most of what was reported (BUG-048). Hardware timing is not measured. See [Honest status](#honest-status).

### The arm driver

![The arm driver: wfs-armdrv as the only door to the arm, its two callers, the limit check on every command, the watchdog and the back ends](diagrams/10-arm-driver.svg)

*`wfs-armdrv` is the only door to the arm. It serves `/dev/arm0` as a QNX device resource manager: typed `devctl` commands set targets, read state and stop. Only the controller and the safety monitor may talk to it, and every command passes a limit check.*

The arm in this repository is simulated, so the driver's back end talks to the plant over a socket. A hardware back end would replace only [`qnx/armdrv/sim_backend.c`](qnx/armdrv/sim_backend.c). `wfs-armdrv --loopback` ran in the guest and received messages from `wfs-ctrl` and `wfs-safety` (QEMU).

### The safety monitor

![The safety monitor: the ordered checks of one poll, the stop latch that starts set, and the two ways the arm is braked](diagrams/09-safety-monitor.svg)

*`wfs-safety` is its own process at the highest priority. It watches the control loop's heartbeat and the arm's limits independently, and it can stop the arm without asking anyone.*

The stop latch starts set, so after boot the arm is stopped and the tree is in `observe` mode until an operator releases it (`wfs clear`, then `wfs mode act`). An emergency stop is a file write: `echo 1 > /world/.wfs/estop` during a move stops the motion and the `mv` returns `ECANCELED`.

### Priorities

![The priority ladder: every process's priority from prio.h, with the control loop and the safety monitor above everything else](diagrams/05-priority-ladder.svg)

*One file, [`qnx/common/prio.h`](qnx/common/prio.h), orders all nine processes: safety 62, arm driver 60, control loop 58, tree 30, referee 28, planner 25, scene 20, eyes 12, ask 8.*

The loop and the safety monitor run `SCHED_FIFO` with `mlockall()`, so they outrank perception, planning and AI work on the same machine and take no page faults. In QEMU, `pidin` showed the loop thread at 58, perception at 12, planning at 25, referee at 28 and scene at 20. It showed `wfs-safety` at 58, not 62, and `wfs-armdrv` at 58, not 60 (BUG-050). The diagnosis is channel priority; the change is fixed-priority channels (row 11 of the [table below](#how-worldfs-uses-qnx)), and its effect is not yet re-measured.

### Messages and channels

![IPC and channels: every message and pulse between the processes, the registered names and the shape of the wire format](diagrams/14-ipc-and-channels.svg)

*Every request between the nine processes is a synchronous QNX message over a named channel. There is no broker and no middleware. Heartbeat, emergency stop, "trajectory done" and "verified" are pulses.*

Every message starts with a type and a version ([`qnx/common/ipc.h`](qnx/common/ipc.h)). Measured in QEMU: 10,676 send events and 7,535 reply events in a 4.04 s kernel trace of the running stack.

### The scene in shared memory

![Shared memory: the seven shared-memory blocks, which process writes each one, and who may read it](diagrams/13-scene-shared-memory.svg)

*`wfs-scene` is the single writer of the scene: every object's pose, published once through shared memory with a seqlock. All the other processes read it with no copying, and a reader retries if it caught a write.*

The first field of the block is a version, so a process that restarts can tell a peer speaking an older layout. `cat /world/.wfs/status` shows the scene's age.

### Perception

![The perception pipeline: from a camera frame to a name in the filesystem, with the vision models advising and the geometry deciding](diagrams/12-perception-pipeline.svg)

*The camera frame becomes a name in the filesystem. The vision models advise and the geometry decides: `wfs-eyes` does the depth geometry in plain C, and a coprocessor on the host proposes the names.*

The coprocessor has three modes: replay of recorded answers, a local model, or hosted models. Without it, objects are named `object-<n>` and everything else works. A label is text from a model and is never trusted as a name; it is sanitised before it reaches the tree. Perception results on the host are in [Honest status](#honest-status).

### Crash isolation

![Crash isolation: what each process's death can and cannot touch, the supervisor's restart budget and the processes that are deliberately not restarted](diagrams/19-crash-isolation.svg)

*Each driver and service is its own protected process. A killed helper is started again and the arm stays controlled. The supervisor learns of a death through POSIX `waitpid()`, not a QNX high-availability manager.*

A few processes are deliberately not restarted by the supervisor, and the restart count has a budget. Designed and unit-tested on the host; no kill test has run in the guest yet ⟦awaiting: wfs-eyes restart seen on QEMU⟧.

### Security

![Security: the QNX 8.0 security policy, one type per process, who may open a channel to whom, and the one door to each resource](diagrams/15-security.svg)

*One security type per process. `/world` is attachable by `wfs-tree` only and `/dev/arm0` by `wfs-armdrv` only; the arm's channel accepts `wfs-ctrl` and `wfs-safety` only.*

The policy grammar compiles with the SDK's `secpolcompile`. **It was never loaded into a running kernel**, so nothing is enforced yet ⟦awaiting: security policy active on the QEMU image⟧. The files are in [`qnx/security/`](qnx/security/). The host side binds 127.0.0.1 only, and the hosted page is read-only. The review is [`results/security/review-2026-12-10.md`](results/security/review-2026-12-10.md).

### The host and the QEMU network

![The host and the QEMU network: which program talks over which port between the laptop and the QNX guest, and why one port is forwarded](diagrams/16-host-and-qemu-network.svg)

*The physics of the arm and bench run on the host in a physics simulator, because there is no robot. The camera pictures are rendered by that simulator and sent to the guest over a socket. The dashboard is a web page on the host.*

None of these is required for the QNX processes to start. On Windows with WSL2 the guest reaches the plant at the WSL gateway address ([Run it on QNX](#3-run-it-on-qnx)).

### Boot

![The boot sequence: from power-on to wfs-start and the shell prompt, with the processes brought up in a fixed order so that everything comes up stopped](diagrams/17-boot-sequence.svg)

*`wfs-start` runs at the end of the boot and brings the processes up in a fixed order. Everything comes up stopped. The image is built with `mkqnximage` ([`tools/mkimage.sh`](tools/mkimage.sh)).*

Measured: seven boots to a shell prompt took 3.06 to 11.36 s in QEMU on the laptop ([`results/qnx/qemu_bringup.md`](results/qnx/qemu_bringup.md)).

### Order packing

![The order-packing flow: a spreadsheet export and a few lines of shell become robot work, with the refusals the script can read back](diagrams/18-order-packing-flow.svg)

*A CSV of orders, a shell script ([`qnx/tools/pack.sh`](qnx/tools/pack.sh)) and many `mv` commands. The script reads each refusal back as an ordinary exit status.*

This is who WorldFS is for. **A packing line or a small warehouse**: orders arrive as a CSV and each row becomes an ordinary `mv`. **A lab or a clinic bench**: staff and software that already use folders can ask a machine to fetch a labelled item, with file permissions deciding who may. **A student with a laptop**: the host side runs without QNX, without a GPU and without a key, so the idea can be tried in minutes.

---

## How WorldFS uses QNX

This is the table a judge can walk, row by row. Each row names the QNX mechanism, the file that uses it, what it does for WorldFS, and how to check it yourself. Line numbers are those of this repository at the time of writing; the `grep` in the last column finds the call even when a line moves. Status says honestly what has been seen running, in QEMU on the laptop, and what has only been built. The full table with measurements is [`qnx-evidence.md`](qnx-evidence.md).

| # | QNX mechanism | Where | What it does for WorldFS | How to check it | Status |
| --- | --- | --- | --- | --- | --- |
| 1 | **Resource manager** serving a whole subtree | [`qnx/tree/main.c`](qnx/tree/main.c) line 279, `resmgr_attach()` with `_RESMGR_FLAG_DIR` | Makes `/world` appear. The process answers every file request under it | `grep -n _RESMGR_FLAG_DIR qnx/tree/main.c`. On QNX: `ls /world` and `pidin \| grep wfs-tree` | `wfs-tree` ran in the guest and answered requests under `/world` (QEMU) |
| 2 | **Connect handler for `rename`** | [`qnx/tree/connect.c`](qnx/tree/connect.c) line 282, `tree_rename()`, installed by `tree_connect_init()` | Turns `mv` into a request to move a physical object | `grep -n tree_rename qnx/tree/connect.c`. On QNX: `mv` something under `/world` | A rename reached `wfs-tree` in the guest and was refused. The `mv` that moves an object is ⟦awaiting: QEMU mv run (lane L38)⟧ (BUG-077) |
| 3 | **Deferred reply** with `_RESMGR_NOREPLY` | [`qnx/tree/queue.c`](qnx/tree/queue.c) `tree_move()`; [`qnx/tree/connect.c`](qnx/tree/connect.c) lines 313 and 349 | `mv` returns only after the camera verifies. The client is reply-blocked meanwhile and other threads keep serving `ls` | `grep -n NOREPLY qnx/tree/connect.c`. On QNX: run a move and `pidin` the shell | Built. A blocked reply was not yet observed ⟦awaiting: QEMU mv run (lane L38)⟧ |
| 4 | **Unblock handler** | [`qnx/tree/connect.c`](qnx/tree/connect.c) line 432, `tree_conn_unblock()` (`MsgError(..., EINTR)`) | Ctrl-C during a move is handled on purpose; the move goes on without a reply | `grep -n tree_conn_unblock qnx/tree/*.c` | Built, not yet measured |
| 5 | **Client credentials** in the message | [`qnx/tree/acl.c`](qnx/tree/acl.c) line 99, `acl_check_cred()`; credentials read in [`qnx/tree/main.c`](qnx/tree/main.c) | File permissions decide who may move which object | `grep -n acl_check_cred qnx/tree/*.c` | Built, not yet measured in the guest |
| 6 | **Thread pool** for the resource manager | [`qnx/tree/main.c`](qnx/tree/main.c) lines 347 and 349, `thread_pool_create()`, `thread_pool_start()` | `ls` stays instant while a move is in progress | `grep -n thread_pool qnx/tree/main.c`. On QNX: `pidin -p wfs-tree` shows several threads | Several threads seen in `pidin`; no `ls` during a move yet |
| 7 | **Second resource manager: a device**, with `devctl` | [`qnx/armdrv/main.c`](qnx/armdrv/main.c) `resmgr_attach()` of `/dev/arm0`; [`qnx/armdrv/io.c`](qnx/armdrv/io.c) line 113, `arm_devctl()`; commands in [`qnx/armdrv/arm_dcmd.h`](qnx/armdrv/arm_dcmd.h) | The arm is a device file. Only this process talks to the arm; typed commands set targets, read state and stop | `grep -n devctl qnx/armdrv/io.c`. On QNX: `ls -l /dev/arm0` | `wfs-armdrv --loopback` ran in the guest and received messages from `wfs-ctrl` and `wfs-safety`. The `devctl` commands were not decoded separately |
| 8 | **Timer delivering pulses**: the 1 kHz loop | [`qnx/ctrl/main.c`](qnx/ctrl/main.c) lines 92 and 96, `SIGEV_PULSE_INIT` and `timer_create()`; [`qnx/ctrl/loop.c`](qnx/ctrl/loop.c) line 87, `MsgReceivePulse()` | The control loop wakes every millisecond on a kernel pulse. No polling, no sleep loop | `grep -n "timer_create\|MsgReceivePulse" qnx/ctrl/*.c`. On QNX: `cat /world/.wfs/timing` | Measured in QEMU: the loop did not hold 1 kHz on this laptop (see [Honest status](#honest-status)) |
| 9 | **Fixed-priority scheduling and memory locking** | [`qnx/ctrl/main.c`](qnx/ctrl/main.c) lines 111 and 226, `SCHED_FIFO` and `mlockall()`; [`qnx/safety/main.c`](qnx/safety/main.c) lines 305 and 310; [`qnx/common/srv_glue.h`](qnx/common/srv_glue.h) | The loop and the safety monitor outrank perception, planning and AI work on the same machine, and take no page faults | `grep -n "SCHED_FIFO\|mlockall" qnx/ctrl/main.c qnx/safety/main.c`. On QNX: `pidin` | `pidin` showed the loop thread at 58, perception at 12, planning at 25, referee at 28 and scene at 20, all FIFO. See row 10 for the two that differed |
| 10 | **The priority ladder** | [`qnx/common/prio.h`](qnx/common/prio.h): safety 62, arm driver 60, control loop 58, tree 30, referee 28, planner 25, scene 20, eyes 12, ask 8 | One file orders all nine processes. The safety monitor outranks everything | `cat qnx/common/prio.h`. On QNX: `pidin` | `wfs-safety` showed 58, not 62, and `wfs-armdrv` 58, not 60 (BUG-050). Lane L38's diagnosis is channel priority and its change is row 11; the effect is not yet re-measured |
| 11 | **Fixed-priority channels** (`_NTO_CHF_FIXED_PRIORITY`) | [`qnx/common/fixed_chan.h`](qnx/common/fixed_chan.h) ⟦awaiting: fixed-priority channel helper (lane L38) merged to main⟧ | The control loop, safety monitor and arm driver keep their own priority instead of taking the sender's | `grep -rn FIXED_PRIORITY qnx/` once merged | The change is committed on lane L38 and its effect on `pidin` is ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ |
| 12 | **Synchronous message passing** and named channels | [`qnx/common/ipc.h`](qnx/common/ipc.h) (every message starts with a type and a version); `MsgSend()` in [`qnx/tree/main.c`](qnx/tree/main.c) line 133; `name_attach()` and `name_open()` in [`qnx/tree/main.c`](qnx/tree/main.c) and [`qnx/ctrl/main.c`](qnx/ctrl/main.c) | Every request between the nine processes. No broker and no middleware | `grep -n "MsgSend\|name_open" qnx/tree/main.c` | Measured: 10,676 send events and 7,535 reply events in a 4.04 s kernel trace in QEMU |
| 13 | **Pulses** for notification, with priority inheritance | [`qnx/tree/main.c`](qnx/tree/main.c) line 209, `SIGEV_PULSE_PRIO_INHERIT`; `MsgSendPulse()` in [`qnx/ctrl/loop.c`](qnx/ctrl/loop.c) | Heartbeat, emergency stop, "trajectory done" and "verified" reach a high-priority process without blocking it | `grep -n "PRIO_INHERIT\|MsgSendPulse" qnx/tree/main.c qnx/ctrl/loop.c`; `tools/trace_mv.sh` captures a kernel trace of one `mv` on the target | Pulses in general measured in the trace. Priority inheritance under an urgent request not yet measured |
| 14 | **Shared memory with one writer and a seqlock** | [`qnx/common/seqlock.h`](qnx/common/seqlock.h) line 79, `wfs_seqlock_write_scene()`; [`qnx/scene/main.c`](qnx/scene/main.c) line 75; `shm_open()` and `mmap()` in [`qnx/common/shm_glue.h`](qnx/common/shm_glue.h) | The scene (every object's pose) is published once and read by all processes with no copying. A reader retries if it caught a write | `grep -n wfs_seqlock qnx/common/seqlock.h qnx/scene/main.c`. On QNX: `cat /world/.wfs/status` shows the scene's age | `wfs-tree` printed the scene block's state in `/world/.wfs/status` (QEMU, empty scene) |
| 15 | **Security policy** (`secpol`) | [`qnx/security/worldfs.secpol`](qnx/security/worldfs.secpol), [`worldfs-image.secpol`](qnx/security/worldfs-image.secpol), [`check_policy.sh`](qnx/security/check_policy.sh); [`qnx/security/README.md`](qnx/security/README.md) | One security type per process; `/world` attachable by `wfs-tree` only and `/dev/arm0` by `wfs-armdrv` only; the arm's channel accepts `wfs-ctrl` and `wfs-safety` only | `sh qnx/security/check_policy.sh` (needs the SDK) | The grammar compiles with the SDK's `secpolcompile`. **It was never loaded into a running kernel**, so nothing is enforced yet ⟦awaiting: security policy active on the QEMU image⟧ |
| 16 | **Process isolation, spawn and restart** | [`qnx/supervisor/supervisor.c`](qnx/supervisor/supervisor.c) line 77 `posix_spawn()`, line 150 `waitpid()`, `on_death()` | Each driver and service is its own protected process. A killed helper is started again and the arm stays controlled. The supervisor learns of a death through POSIX `waitpid()`, not a QNX high-availability manager | `grep -n "posix_spawn\|waitpid" qnx/supervisor/supervisor.c`. On QNX: `slay wfs-eyes`, then `pidin` | Not yet measured in the guest ⟦awaiting: wfs-eyes restart seen on QEMU⟧ |
| 17 | **Kernel event trace** | [`tools/trace_mv.sh`](tools/trace_mv.sh), [`tools/trace_summary.py`](tools/trace_summary.py) | Shows the scheduler and the messages during a `mv` | Run `tools/trace_mv.sh` as root in the guest, then `python3 tools/trace_summary.py` on the host | Measured for a `mv` the tree refused: 226,830 events in 4.04 s, a 30.226 ms `mv` window (QEMU). No trace of a move that succeeds yet |
| 18 | **A bootable QNX image** built with `mkqnximage` | [`tools/mkimage.sh`](tools/mkimage.sh), [`tools/wfs-start.sh`](tools/wfs-start.sh), [`tools/wfs.conf`](tools/wfs.conf) | The nine processes, the `wfs` command and the policy files are in the image and start at boot | `grep -n mkqnximage tools/mkimage.sh`; `make start` | Booted to a shell prompt over seven boots in 3.06 to 11.36 s (QEMU on the laptop, [`results/qnx/qemu_bringup.md`](results/qnx/qemu_bringup.md)) |
| 19 | **`qcc` for two architectures** | [`Makefile`](Makefile): `QCC ?= qcc`, `QTARGET ?= gcc_ntox86_64`, `ARCH ?= x86_64`; flags `-Wall -Wextra -Werror` | The same C11 source builds for the QEMU target (x86_64) and the path to a Raspberry Pi 5 (aarch64le) | `make` and `make ARCH=aarch64le` on a machine with the SDP | Built with `qcc` 12.2 for both, no errors, no warnings (2026-12-10) |

**What is not on QNX**, stated plainly. The physics of the arm and bench run on the host in a physics simulator, because there is no robot. The camera pictures are rendered by that simulator and sent over a socket. Naming objects uses a vision model outside QNX, or a cached answer file; without it objects are named `object-<n>` and everything else works. The dashboard is a web page on the host. None of these is required for the QNX processes to start. A hardware back end would replace only `qnx/armdrv/sim_backend.c`.

**What is not used.** No robotics framework and no third-party library on the QNX side: kinematics, planning, control, point-cloud geometry and tracking are our own C in `qnx/`. Everything that is not a QNX or C library call is plain C11.

---

## Quick start

Three steps. The first two need no QNX and no key. The third needs QNX SDP 8.0.

### 1. Set up the host side and run the tests

You need git, Python 3.12, a C compiler (`gcc`) and `make`. On Windows with MSYS2 the make is called `mingw32-make`; use it wherever this says `make`. Python 3.12 is the version everything was run with (the packages are pinned from 3.12.10). If `python` on your machine is another version, make the environment with `py -3.12 -m venv .venv` (Windows) or `python3.12 -m venv .venv`.

```sh
git clone https://github.com/vishavmehra/WorldFS.git && cd WorldFS
python -m venv .venv                                           # the Makefile looks for .venv
.venv/Scripts/python -m pip install -r host/requirements-dev.txt   # Linux and macOS: .venv/bin/python
make models        # fetches the arm model once, pinned to one commit (about 35 MB)
make host-test     # C unit and contract tests; the last line is "host-test: N passed, 0 failed"
make py-test       # Python tests
```

`make help` lists every target. The packages are `mujoco`, `numpy`, `PyYAML`, `Pillow` and `pytest` (about 43 MB to download); [`docs/dependencies.md`](docs/dependencies.md) gives their licences. Nothing in this step reads a key file, an `.env` file or the network after the downloads.

Measured on 2026-12-10 from a fresh clone of `main` (e1c2b0d) on a Windows laptop that other jobs were also using: creating the environment 1 min 14 s, installing the packages 4 min 33 s, `make models` 28 s, `make host-test NPROC=2` 236 passed, 0 failed in 60 min 41 s (on an idle machine with 4 compile jobs the earlier run of 83 tests took 302 s), and the dashboard answered about 50 s after `make start-host`. `make py-test` was not repeated in that run. `make check-clone` repeats these steps from a fresh clone. Nothing here runs on QNX.

### 2. Run the simulated world and the dashboard (no QNX)

```sh
make start-host    # coprocessor, dashboard and simulated arm; dashboard at http://127.0.0.1:8765
                   # stop with Ctrl+C, or from another terminal: sh tools/start_host.sh stop
```

The processes bind 127.0.0.1 only and the coprocessor runs in replay mode, so no account, key or network is involved. Without QNX there is no `/world`, so the dashboard page says "no connection"; the simulated bench is at <http://127.0.0.1:8765/api/frame.jpg>.

### 3. Run it on QNX

Needs a Linux machine, or WSL2 Ubuntu, with QNX SDP 8.0 (free non-commercial licence, installed to `~/qnx800`), QEMU (`qemu-system-x86_64`), and the host side above (the environment and `make models`). Two terminals.

```sh
# terminal 1: the simulated world on this machine
make start-host

# terminal 2: QNX
source ~/qnx800/qnxsdp-env.sh        # your SDP path
make qnx-check                       # optional: says what is missing
make start                           # builds the QNX programs, builds the image, boots it in QEMU
```

`make start` leaves the image in `~/qemu-wfs/wfs-x86_64` and boots it on the terminal; leave QEMU with `ctrl-a x`. The console is a root shell with the prompt `# ` and no login. `wfs-start` runs at the end of the boot and prints one line per process. The programs start with the arm stopped and the tree in `observe` mode, so nothing can move until you release it:

```sh
wfs status                           # health of the processes
wfs mode act                         # allow moves
wfs clear                            # release the stop (an operator does this)
ls -l /world/shelf/upper
mv /world/shelf/upper/gear /world/orders/1042/
wfs why                              # empty when the move worked
```

Without the SDP, `make` says so in four lines and `make host-test` and `make start-host` still work. If QEMU is missing, `tools/run_all.sh` says so. Windows with WSL2: run `make start-host` in Windows and `make start` in WSL; the guest then reaches the plant at the WSL gateway address and the plant must listen there ([`results/qnx/qemu_bringup.md`](results/qnx/qemu_bringup.md) sections 5.2 and 12). `make start ARCH=aarch64le` builds and boots the 64-bit ARM image in QEMU (it needs one more SDP package; `tools/mkimage.sh` names it).

What has been checked: the commands, tool names and paths above match the Makefile, `tools/mkimage.sh`, `tools/run_all.sh` and `tools/wfs-start.sh`, read through on 2026-12-10, and the names after the renaming pass (`tools/start_host.sh` takes `start [offline]` and `stop`). What has not: this block has not been run from a fresh clone, and the first `mv` that moves an object on the merged build is not yet recorded ⟦awaiting: QEMU mv run (lane L38)⟧.

## Try these commands

In the QNX shell, after the steps above. From the files the tree serves; not yet re-run from a fresh clone.

```sh
cat /world/shelf/upper/gear/.pose                    # where is it?
mv /world/shelf/lower/motor /world/orders/1043/      # too heavy: File too large
wfs why                                              # the reason, in a sentence
cat /world/.wfs/timing                               # control-loop lateness
echo simulate > /world/.wfs/mode                     # dry-run everything
tail -f /world/.wfs/events                           # watch the world change
```

Also in the tree, unit-tested on the host and built for QNX with zero warnings, but not yet run in the guest:

| Feature | What it does | Where |
| --- | --- | --- |
| `/whatif` and commit | Stage moves in a copy of the world, see what the referee says, then make `/world` match it | [`qnx/whatif/`](qnx/whatif/), [`qnx/tools/wfs-commit`](qnx/tools/wfs-commit) |
| `/past` | Read-only snapshots of earlier states of the world | [`qnx/whatif/past.c`](qnx/whatif/past.c) |
| Imagination check | After the referee says yes, a physics rollout on the host can still refuse a placement that would topple | [`qnx/imagine/`](qnx/imagine/), [`qnx/tree/queue.c`](qnx/tree/queue.c) |
| Sealed audit log and quotas | Every decision goes into a hash-chained log that `wfs audit` checks; an optional per-user quota is check 16 | [`qnx/tree/audit_seal.c`](qnx/tree/audit_seal.c), [`qnx/tools/wfs_audit_verify.c`](qnx/tools/wfs_audit_verify.c) |
| `.door` and `.power` | Open a door or switch a machine with a file write; the referee refuses to move a door that is still moving | [`qnx/referee/actuate_table.c`](qnx/referee/actuate_table.c), [`qnx/tree/actuate_link.c`](qnx/tree/actuate_link.c) |

Without QNX, [`codelab/README.md`](codelab/README.md) offers the same ideas on a tree served as a network folder.

---

## Build and test

![Build and test: the host tests, the QNX build and image, the target test levels and the guards that run on every commit](diagrams/20-build-and-test.svg)

*The host tests run first and need no QNX. The QNX programs then build with `qcc` for two architectures, the image is built, and the target tests run in QEMU in lock step with the plant. Guards run on every commit.*

### Run every layer

| Layer | Command | What it covers | Last result |
|---|---|---|---|
| C unit and contract tests | `make host-test` | The referee's checks, the planner, the kinematics, the tree and the message formats. Contract tests in `tests/contracts/` are protected | **236 passed, 0 failed**, fresh clone of `main` (e1c2b0d), 2026-12-10 ⟦awaiting: host-test line from the tagged commit⟧ |
| Python tests | `make py-test` | The simulated world, the coprocessor and the dashboard bridge | Not repeated in the fresh-clone run; earlier runs are in `results/host/` |
| Include check | `sh tools/check_includes.sh` | No header outside an allowed list is included anywhere in `qnx/` (this is what keeps the QNX side free of third-party libraries) | Part of the test suite |
| Both QNX builds | `make` and `make ARCH=aarch64le` (needs the SDP) | Every QNX program builds with `qcc`, `-Wall -Wextra -Werror` | Built clean, no errors, no warnings, 2026-12-10 |
| Policy grammar | `sh qnx/security/check_policy.sh` (needs the SDK) | Both policy files compile; the compiler is shown to fail on an undeclared type | Compiles. Not loaded into a running kernel |
| Fresh clone | `make check-clone` | The host-side steps above, from a fresh clone | Recorded in [`results/judge-run/README-run-2026-12-10.md`](results/judge-run/README-run-2026-12-10.md) |
| Full test plan in QEMU | `make test` | The target tests, in lock step with the plant | Not yet recorded |

Run Make with `NPROC=2` on a machine that is also doing other work: the first fresh-clone run took an hour on a shared laptop.

### Test it yourself: a judge's checklist

Each line is a claim from this page and the quickest way to check it.

- [ ] **The QNX side has no third-party library.** `sh tools/check_includes.sh` exits 0, and `grep -rn "#include <" qnx/` shows only C library, POSIX and QNX headers.
- [ ] **The QNX mechanisms are where the table says.** Run the `grep` in each row of [How WorldFS uses QNX](#how-worldfs-uses-qnx).
- [ ] **Refusals are ordinary errors.** In the QNX shell, `mv /world/shelf/lower/motor /world/orders/1043/` prints `File too large`, and `wfs why` gives a sentence. Nothing moved.
- [ ] **Nothing moves without permission to act.** Right after boot, a `mv` is refused until `wfs mode act` and `wfs clear`.
- [ ] **The emergency stop stops.** `echo 1 > /world/.wfs/estop` during a move: motion stops and the `mv` returns `Operation canceled`.
- [ ] **The numbers are honest.** Open [`results/timing/README.md`](results/timing/README.md): every figure says "measured in QEMU on the laptop", and the loop did not hold 1 kHz there.
- [ ] **The host side needs no network and no key.** While `make start-host` runs, check the listening sockets (`netstat -an`): the processes bind 127.0.0.1 only.

The longer, step-by-step version, with what you should see at each step, is [`docs/walkthrough.md`](docs/walkthrough.md).

## Evidence

| What | Where |
| --- | --- |
| Every QNX mechanism, with file, function and what was measured | [`qnx-evidence.md`](qnx-evidence.md) |
| Boot into QEMU, seven boots, console transcript | [`results/qnx/qemu_bringup.md`](results/qnx/qemu_bringup.md) |
| Control-loop timing in QEMU, with raw snapshots and the diagnosis | [`results/timing/README.md`](results/timing/README.md), [`results/timing/diagnosis.md`](results/timing/diagnosis.md) |
| Kernel event trace of a `mv` | [`results/trace/README.md`](results/trace/README.md), capture with [`tools/trace_mv.sh`](tools/trace_mv.sh) |
| Host tests and the fresh-clone run | [`results/host/summary.md`](results/host/summary.md), [`results/judge-run/README-run-2026-12-10.md`](results/judge-run/README-run-2026-12-10.md) |
| Perception and move-set results on the host | [`results/tests/README.md`](results/tests/README.md) |
| Security review | [`results/security/review-2026-12-10.md`](results/security/review-2026-12-10.md) |
| Every decision, with its reason | [`docs/decisions.md`](docs/decisions.md) |

## Honest status

Only real runs count as verified. Dates are 2026-12-10 unless stated. The arm and scene are simulated and nothing here is certified for safety.

| Claim | Evidence | Gaps |
|---|---|---|
| The QNX programs build for two architectures | `qcc` 12.2, x86_64 and aarch64le, no errors, no warnings | The aarch64le image boots in QEMU only if the extra SDP package is installed; not run on a Raspberry Pi |
| The x86_64 image boots in QEMU and starts the processes | Seven boots, shell prompt after 3.06 to 11.36 s ([`results/qnx/qemu_bringup.md`](results/qnx/qemu_bringup.md)); eight processes started, `wfs-ask` is optional | Times are QEMU on a shared laptop, not a QNX guarantee |
| `wfs-tree` serves `/world` and answers a rename | A rename reached `wfs-tree` in the guest and was refused (kernel trace, [`qnx-evidence.md`](qnx-evidence.md)) | **The initial `mv` on QNX, the one meant to move an object, was refused** (BUG-077, `EHOSTUNREACH`). Planner fixes are in; the rerun is ⟦awaiting: QEMU mv run (lane L38)⟧ |
| The control loop runs on a timer pulse at a fixed priority | `results/timing/README.md`: 841, 434 and 311 ticks per second (idle, load, high-priority load; nominal 1000), in QEMU on the laptop, one 60 s run each | **It did not hold 1 kHz there, and neither did a bare 1000 us timer pulse test** (362 to 549 per second). A spin test with nothing else running lost the CPU for more than 1 ms 2,191 times in 30 s. The laptop, not the loop, decided most of what was reported (BUG-048). Hardware timing is not measured |
| Priorities match [`prio.h`](qnx/common/prio.h) | `pidin` showed the loop at 58, perception at 12, planning at 25, referee at 28, scene at 20 | `wfs-safety` showed 58, not 62; `wfs-armdrv` 58, not 60 (BUG-050). The fixed-priority channel change is on lane L38 ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ |
| The security policy | The grammar compiles | Never loaded into a running kernel; nothing is enforced yet ⟦awaiting: security policy active on the QEMU image⟧ |
| Killing a helper leaves the arm controlled | Designed and unit-tested on the host | No kill test in the guest ⟦awaiting: wfs-eyes restart seen on QEMU⟧ |
| Perception finds and names the objects | On the host, geometry stage only: 68.1% of 404 objects in 50 scenes detected; no object on a shelf was found (0 of 72) ([`results/tests/README.md`](results/tests/README.md)) | Not run on QNX. The depth image has no sensor noise |
| The referee follows the documented rules | On the host, rules only: 124 of 124 should-succeed approved, 75 of 75 should-refuse refused with the documented error | Not run on QNX. Duration and joint motion not covered |

### Known limits

- **Simulated.** One simulated arm, one camera, separate rigid objects. No physical robot. The hardware interface (the 7-joint model against a 5-joint kit) is an open question for the user (BUG-074).
- **Timing.** QEMU on a laptop. No real-time claim of any kind.
- **A full tote.** The beat where a move is refused because the tote is full (`ENOSPC`) was lost after the tote was resized (BUG-073).
- **Vision.** The answers in these runs are recorded ones (replay mode). Live hosted models are an option with a key; none is needed or used here.
- **Not certified.** The non-commercial SDP is used. No safety claim is made.
- **AI-assisted development.** This project was built with AI coding assistants under the author's direction and review.

## Repository layout

| Path | Contents |
| --- | --- |
| `qnx/` | C11 QNX processes, built with `qcc`: `tree`, `referee`, `plan`, `ctrl`, `armdrv`, `safety`, `scene`, `eyes`, `ask`, plus `supervisor`, `security`, `common` and `tools` |
| `host/plant/` | Simulated world (Python, MuJoCo) |
| `host/coproc/` | Vision coprocessor (Python): replay, local or hosted |
| `host/dashboard/` | Dashboard (HTML, CSS, JavaScript; no framework, no build step) |
| [`diagrams/`](diagrams/) | The twenty diagrams in this README, as editable draw.io sources with SVG exports |
| `codelab/` | A fifteen-minute walk-through that needs no QNX |
| `data/` | Scenes, rules, class properties, the order list |
| `tests/` | Host and QNX test plans |
| `tools/` | Build, image, run, trace and check scripts |
| `results/` | Everything measured, with the raw files |
| `docs/` | Design, technical, filesystem-contract, testing, performance and constraint documents |

Full layout: [`docs/technical-doc.md`](docs/technical-doc.md). The invariants the code must keep are in [`docs/constraints.md`](docs/constraints.md).

## Credits and licences

Physics: MuJoCo (Apache-2.0). The arm model is fetched by `make models` from a public collection of MuJoCo models (Apache-2.0). The dashboard's typefaces carry their own licences in `host/dashboard/fonts/`. The complete list, with each licence, is [`docs/dependencies.md`](docs/dependencies.md).

## Licence

MIT License. See [`LICENSE`](LICENSE).
