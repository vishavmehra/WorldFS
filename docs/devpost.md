# WorldFS — Devpost Story

| Field | Value |
| --- | --- |
| Document | `docs/devpost.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft written 2026-12-11 by lane L47 (Sonnet), to be reviewed by Opus. Text is ready to paste field by field. Every `awaiting` marker is a fact that depends on a run or a link that does not exist yet; each is replaced or removed before pasting |
| Authority | `docs/competition-rules.md` section 16d (field map) and `docs/submission.md` section 12 (claims audit) win over this file |
| Related | `README.md`, `docs/video-script.md`, `docs/walkthrough.md`, `qnx-evidence.md`, `docs/models.md` |

How to use it: paste each block under "The fields" into the field of the same name on the Devpost form. Section "Checks before pasting" lists what to confirm first. The form's exact field names and character limits must be checked on the day (**VERIFY**).

---

# 1. The fields

## 1.1 Project name

```text
WorldFS
```

## 1.2 Tagline (one line, 39 characters)

```text
The physical world as a QNX filesystem.
```

The north star, for the first line of the story if the form allows a second line:

```text
Every program that works with files now works with the physical world.
```

## 1.3 Summary (198 characters)

```text
WorldFS serves a robot workspace as a QNX filesystem: type mv and a simulated arm moves the part, or the command fails with an ordinary error. Nine QNX 8.0 processes, a 1 kHz loop, a safety monitor.
```

## 1.4 Category

```text
Robotics & Medical
```

## 1.5 Links

| Field | Value |
| --- | --- |
| Repository (public, MIT) | https://github.com/vishavmehra/WorldFS |
| Video | ⟦awaiting: YouTube link⟧ |
| Try it | https://worldfs-qnx.web.app ⟦awaiting: hosted read-only page live⟧ (a one-way, read-only mirror of the dashboard; it cannot send a command) |
| Evidence | `qnx-evidence.md` in the repository |

---

# 2. About the project

Markdown, ready to paste. Trim from the bottom if the form limits length; the order is the order of importance.

````markdown
## Inspiration

Every business already runs on files: order exports, pick lists, permissions,
logs. Every shell script, every file manager and every program already knows
how to list, read, move and permission a file. A robot cell, by contrast, is
usually a pile of vendor tools and one-off programs.

So we asked a slightly absurd question: what if the physical world were a
filesystem?

QNX is the operating system where that question has a clean answer. On QNX a
filesystem is an ordinary user process that answers messages for a path, and it
chooses when to reply. We wrote one whose files are physical objects.

Every program that works with files now works with the physical world.

## What it does

WorldFS makes a robot workspace appear at `/world` on QNX 8.0.

- `ls /world/shelf/upper` lists what is on the shelf.
- `cat /world/shelf/upper/gear/.pose` prints where the gear is.
- `mv /world/shelf/upper/gear /world/orders/1042/` makes a simulated arm pick
  the gear off the shelf and put it in order 1042's tote. The command returns
  only after the camera confirms the gear is there; until then the shell is
  simply blocked, as it would be on a slow disk, and `ls` keeps working for
  everyone else.
- If physics or a rule says no, the command fails with an error any program
  already understands: `File too large` for a part that is too heavy,
  `Permission denied` when it is not yours to move. `wfs why` then gives the
  reason in one sentence. A refused request never moves the arm.
- `echo 1 > /world/.wfs/estop` stops the arm, and the `mv` that was waiting
  returns `Operation canceled`.

Because it is a real filesystem, ordinary tools work on it unmodified. A shell
script (`qnx/tools/pack.sh`) reads an order list (`order,part` per line) and
issues one `mv` per row. A dashboard on the host shows the scene read-only. An
optional language-agent client, `wfs-ask`, turns a sentence into shell commands
and is held to the same permissions and physics as anyone else.

## How we built it

Nine QNX processes, written in C11 against QNX SDP 8.0 and built with `qcc` for
x86_64 and aarch64le. They run in QEMU x86_64. There is no robotics framework
and no third-party library on the QNX side; `tools/check_includes.sh` fails the
build on any header outside an allowed list. The QNX mechanisms, file by file:

- **A resource manager serves `/world`.** `qnx/tree/main.c` calls
  `resmgr_attach()` with `_RESMGR_FLAG_DIR`, so the process `wfs-tree` owns the
  whole subtree and answers every file request under it. Directory listing,
  `stat` and property reads are built from live scene data in `qnx/tree/io.c`.
- **`mv` is a rename handler.** `qnx/tree/connect.c` `tree_rename()` receives
  the request, reads the caller's credentials from the message and checks
  permissions (`qnx/tree/acl.c`), asks the referee, and queues a physical job
  (`qnx/tree/queue.c`). The handler returns `_RESMGR_NOREPLY`: the reply is
  held until the camera verifies the result. An unblock handler
  (`tree_conn_unblock()`, `MsgError(EINTR)`) deals with Ctrl-C during a move,
  and a thread pool keeps other requests flowing.
- **The arm is a second resource manager.** `qnx/armdrv/` attaches `/dev/arm0`
  and gives it typed `devctl` commands. It is the only process that talks to the
  arm, so it can be killed and restarted like any other process.
- **A 1 kHz control loop on a timer pulse.** `qnx/ctrl/main.c` creates a
  `timer_create()` timer with a `SIGEV_PULSE_INIT` event; `qnx/ctrl/loop.c`
  wakes in `MsgReceivePulse()`. The loop thread runs `SCHED_FIFO` at priority 58
  after `mlockall()`, with no allocation and no locks after start.
- **A safety monitor at the highest priority.** `wfs-safety`
  (`qnx/safety/main.c`, priority 62) has its own timer pulse, watches the loop's
  heartbeat and the arm's limits, and can stop the arm without asking anyone.
- **A priority ladder in one file.** `qnx/common/prio.h` orders all nine
  processes: safety 62, arm driver 60, control loop 58, tree 30, referee 28,
  planner 25, scene 20, eyes 12, ask 8. The control loop, safety monitor and
  arm driver attach on `_NTO_CHF_FIXED_PRIORITY` channels so each keeps its own
  priority instead of the sender's ⟦awaiting: fixed-priority channel helper (lane L38) merged to main⟧
  ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧.
- **Message passing, pulses and shared memory.** Every request between the nine
  processes is a QNX message (`qnx/common/ipc.h`; each starts with a type and a
  version). Heartbeat, stop and "done" are pulses. The scene is published once,
  by one writer, into shared memory under a seqlock
  (`qnx/common/seqlock.h` `wfs_seqlock_write_scene()`, `qnx/scene/main.c`) and
  read by every process without copying.
- **A security policy.** `qnx/security/worldfs.secpol` gives each process its
  own type and lets only `wfs-tree` attach `/world`, only `wfs-armdrv` attach
  `/dev/arm0`, and only `wfs-ctrl` and `wfs-safety` connect to the arm's
  channel. The grammar compiles with the SDK's `secpolcompile`; it has not been
  loaded into a running kernel yet ⟦awaiting: security policy active on the QEMU image⟧.
- **Process isolation and restart.** `qnx/supervisor/supervisor.c` starts the
  helpers with `posix_spawn()` and restarts them on `waitpid()`
  ⟦awaiting: wfs-eyes restart seen on QEMU⟧.
- **A bootable image.** `tools/mkimage.sh` builds the QEMU image with
  `mkqnximage`, and `tools/wfs-start.sh` starts the processes at boot.

Outside QNX there are three things, and none is needed for the QNX processes to
start: the arm and bench are simulated in MuJoCo on the host and reached over a
network link that stands in for motor electronics; camera pictures come from
that simulation; and a vision model, used only to name objects, runs on the host
(the runs described here use recorded answers, so no key and no GPU are needed).
The dashboard is a plain HTML page.

**AI-assisted development.** This project was built with AI coding assistants
(Claude models through Claude Code) under our direction. The assistants planned,
wrote and reviewed code. We set the design and approved every merge; a second,
stronger model reviewed every change to the control loop, the safety monitor,
the arm driver and the rename handler before we did; and the tests are run by
us. Which model did which part is recorded in `docs/models.md`.

## Challenges we ran into

- **Our initial `mv` on QNX was refused.** The planner answered "no
  collision-free path within 0.30 s" (`EHOSTUNREACH`) because the gear on the
  shelf had not been perceived from the recorded labels. Planner and perception
  fixes have landed; the run that shows the move on QEMU is
  ⟦awaiting: QEMU mv run (lane L38)⟧. It is BUG-077 in `docs/bugs.md`.
- **QEMU is not a real-time machine.** The control loop handled 841 ticks per
  second when idle, 434 under load and 311 under high-priority load (nominal
  1000), in QEMU on a shared laptop. A bare 1000 microsecond timer pulse with
  none of our code did the same (362 to 549 per second). We reported it as it is
  (`results/timing/README.md`) instead of tuning a number until it looked
  good. Timing on hardware is not measured.
- **Priorities did not match the ladder.** `pidin` in the guest showed the
  safety monitor at 58, not 62 (BUG-050). Our diagnosis is that a server's
  channel takes the sender's priority; the fix is on its own lane and not yet
  re-measured.
- **Deciding what each file operation means physically.** Copying or creating
  matter is refused (`EPERM`). `rm -r` is deliberately not a way to discard
  objects: a typo must never bin a shelf one object at a time. Discarding is
  `mv <object> /world/bin/`.
- **Replying only after the world has changed**, while the filesystem stays
  responsive for everyone else.

## Accomplishments that we're proud of

All figures are from files under `results/` and are QEMU or host numbers, not
QNX guarantees.

- Nine processes build with `qcc` for x86_64 and aarch64le with no errors and no
  warnings (2026-12-10), with `-Wall -Wextra -Werror`.
- The x86_64 image boots in QEMU to a shell prompt in 3.06 to 11.36 seconds over
  seven boots, and `wfs-start` brings the processes up.
- A kernel trace of the running stack: 226,830 events in 4.04 seconds, with a
  30.226 millisecond window around a `mv` the tree refused.
- 236 C host tests passed, 0 failed, from a fresh clone of `main` on
  2026-12-10, and a host-side run that followed the README step by step and fixed
  the places where it was wrong.
- On the host: 124 of 124 moves that should succeed were approved and 75 of 75
  that should be refused were refused with the documented error.
- No third-party library on the QNX side, checked by a script that fails the
  build.

## What we learned

That an operating system's oldest abstraction is also a very good robot API, and
that the hard part is not motion but honesty: say "done" only when a camera
agrees, and say what was measured and where. The same discipline applies to the
write-up. Our own timing run in QEMU did not hold 1 kHz, and the useful thing to
do with that was to publish it and explain why.

## What's next

- Show the move on QNX three times in a row, and the kill test: kill a helper
  mid-move and watch the arm stay controlled.
- Load the security policy into a running kernel and show what it refuses.
- Restore the hardware watchdog limits that were relaxed for QEMU, and run on a
  real arm (the joint count of the target kit is an open question, BUG-074).
- Loose parts in bins, several arms sharing one tree, and a published codelab on
  writing a resource manager whose files are physical things.

## Honest scope

The arm and the scene are simulated. Timing was measured in QEMU on a laptop,
and the control loop did not hold 1 kHz there. Nothing here is certified for
safety, and the non-commercial QNX SDP 8.0 is used. WorldFS handles separate,
rigid objects on a bench. We have not interviewed customers.
````

---

# 3. Built with

Comma-separated, as Devpost expects. Tool names are fine in this text; they must not appear in the video.

```text
qnx, qnx-sdp-8, c, qemu, resource-manager, message-passing, shared-memory, real-time, python, mujoco, html, css, javascript, robotics, computer-vision, vision-language-model, shell, claude-code
```

Add a provider name only if it was used in the final build, and after checking its licence in `docs/dependencies.md` ⟦awaiting: provider names confirmed against docs/dependencies.md⟧.

---

# 4. Image gallery

No logos, no third-party marks. Use the repository's own diagrams and a dashboard capture.

| Order | File | Why |
| --- | --- | --- |
| 1 | `diagrams/01-overview.svg` | The idea on one page |
| 2 | `diagrams/03-mv-sequence.svg` | What `mv` does |
| 3 | `diagrams/05-priority-ladder.svg` | The priority ladder |
| 4 | `diagrams/06-resource-manager.svg` | The resource manager |
| 5 | `diagrams/14-ipc-and-channels.svg` | Messages and channels |
| 6 | `diagrams/18-order-packing-flow.svg` | The business case |
| 7 | A capture of the dashboard ⟦awaiting: dashboard connected to the QEMU /world⟧ | The scene, read-only |

⟦awaiting: the 20 diagrams in `diagrams/` (lane L48)⟧

---

# 5. Checks before pasting

Run these on the final text (`docs/submission.md` section 12).

| # | Check | State |
| --- | --- | --- |
| 1 | Every number is in a `results/` file or in `qnx-evidence.md` where it says "measured" | Written from those files; re-check after the merge |
| 2 | Every timing number says QEMU on a laptop | Yes |
| 3 | "Simulated" is in the first screen and in the last section | Yes |
| 4 | No "certified" as a claim, no "production-ready", no "safe for" | Yes ("not certified" only) |
| 5 | No "first", "only" as a claim of priority | "Only" appears in access rules (which process may attach), not as a claim of being first |
| 6 | No market size, price or saving; no unattributed cost figure | Yes |
| 7 | AI assistance is disclosed | Yes, in "How we built it" |
| 8 | No third-party trademark in the gallery | Yes, diagrams and a dashboard capture only |
| 9 | Every QNX mechanism named is in `qnx-evidence.md` with a file that exists | Yes; line numbers are in the README table |
| 10 | The text and the video agree | Check against `docs/video-script.md` on the day |
| 11 | No `awaiting` marker is left | **Open until Opus fills them** (list below) |

Markers in this file: YouTube link; hosted read-only page live; fixed-priority channel helper (lane L38) merged to main; pidin priorities on the QEMU image (BUG-050); security policy active on the QEMU image; wfs-eyes restart seen on QEMU; QEMU mv run (lane L38); provider names confirmed against docs/dependencies.md; dashboard connected to the QEMU /world; the 20 diagrams (lane L48). Find them with `grep -n "awaiting" docs/devpost.md`.
