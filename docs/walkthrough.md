# WorldFS — Judge Walkthrough

| Field | Value |
| --- | --- |
| Document | This file. Lane L33 renames it to `docs/walkthrough.md`; the README already links that name. Git carries the edits across the rename |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Rewritten 2026-12-11 by lane L47 (Sonnet), to be reviewed by Opus. It replaces the earlier video plan: the film and the narrated tour are now `docs/video-script.md`, and the earlier text of this file is in git history. Part A was run on a fresh clone on 2026-12-10 (`results/judge-run/README-run-2026-12-10.md`). Part B has been read against the Makefile and `tools/` but **not run from a fresh clone**; steps that need a result nobody has recorded carry an `awaiting` marker |
| Owner / authority | The user. The official hackathon rules win over this file |
| Related | `README.md`, `qnx-evidence.md`, `docs/flow.md`, `docs/filesystem-spec.md`, `docs/bugs.md`, `docs/video-script.md` |

---

# 0. How to use this

Two paths, in this order.

| Path | Needs | Takes | Shows |
| --- | --- | --- | --- |
| **A. Host only** | git, Python 3.12, `gcc`, `make`. No QNX, no key, no GPU | Set-up about 6 minutes of work plus the C test run (see A3); the steps after that, 15 minutes | The logic, the simulated world, the dashboard, the filesystem idea |
| **B. On QNX** | A Linux machine or WSL2, QNX SDP 8.0 (free non-commercial licence), QEMU, and path A's environment | About 30 minutes | The real `/world`, the processes, the move, the refusals, the evidence |

Each step has four parts: **Do**, **You should see**, **What it shows**, and **Checked**, which says honestly whether the step has been run and where. A QEMU number is a QEMU number: measured on a laptop, not a QNX guarantee and not a hard real-time result. The arm, the bench and the camera picture are simulated. Nothing here is certified.

If a step does not give what the page says, that is a finding; `docs/bugs.md` lists what is already known (section 4 below).

---

# 1. Path A: the host side (no QNX, no key)

### A1. Get the code and the environment

**Do**

```sh
git clone https://github.com/vishavmehra/WorldFS.git && cd WorldFS
py -3.12 -m venv .venv            # Linux and macOS: python3.12 -m venv .venv
.venv/Scripts/python -m pip install -r host/requirements-dev.txt   # Linux and macOS: .venv/bin/python
```

**You should see.** Five packages installed (`mujoco`, `numpy`, `PyYAML`, `Pillow`, `pytest`, about 43 MB). On Windows with MSYS2 the make is called `mingw32-make`; use it wherever this says `make`.

**What it shows.** The host side has five Python packages and nothing else; `docs/dependencies.md` gives their licences.

**Checked.** Run 2026-12-10 on a fresh clone of `main` (e1c2b0d): the environment took 1 min 14 s and the packages 4 min 33 s, on a laptop other jobs were also using. Python 3.12 is the version everything was run with.

### A2. Fetch the arm model

**Do**

```sh
make models
```

**You should see.** One line saying the arm model was fetched into `host/plant/models/` (about 35 MB, pinned to one commit).

**What it shows.** The only network step in path A. After it, nothing reads the network or a key file.

**Checked.** Run 2026-12-10: 28 s.

### A3. Run the C tests

**Do**

```sh
make host-test            # on a busy machine: make host-test NPROC=2
```

**You should see.** Many test lines, and a last line `host-test: N passed, 0 failed`.

**What it shows.** The referee's checks, the planner, the kinematics, the tree and the message formats are plain C with no operating-system calls, so they are tested on any machine. Contract tests in `tests/contracts/` are protected: nobody may delete, skip or weaken one.

**Checked.** Run 2026-12-10 from a fresh clone: `host-test: 236 passed, 0 failed` in 60 min 41 s with two compile jobs on a laptop that was busy with other work (an earlier run of 83 tests took 302 s on an idle machine with four). ⟦awaiting: host-test line from the tagged commit⟧

### A4. Run the Python tests (optional)

**Do**

```sh
make py-test
```

**You should see.** pytest passes.

**Checked.** Not repeated in full in the fresh-clone run. The codelab tests alone (`tests/py/test_codelab.py`) gave `3 passed in 83.15s` there. Earlier full runs are in `results/host/`.

### A5. Start the simulated world and the dashboard

**Do**

```sh
make start-host           # stop with Ctrl+C, or from another terminal: sh tools/start_host.sh stop
```

then, from another terminal:

```sh
curl http://127.0.0.1:8765/api/state
curl -o bench.jpg http://127.0.0.1:8765/api/frame.jpg
```

**You should see.** The simulated world, the vision coprocessor (replay mode) and the dashboard start. `/api/state` answers 200 with `connected` false (there is no `/world` without QNX) and a camera frame available. `bench.jpg` is a JPEG of the simulated bench and arm; open it. Reload `/api/frame.jpg` for a new frame.

**What it shows.** The simulated plant: a physics simulation of a 7-joint arm and a bench with a shelf, three order totes and the parts. The camera image comes from the simulation. Everything binds 127.0.0.1 only.

**Checked.** Run 2026-12-10: the dashboard answered about 50 s after the start on a loaded laptop, `connected` was false and a frame was available, and `frame.jpg` returned a 54 KB JPEG of the bench and arm.

### A6. Open the dashboard

**Do.** Open <http://127.0.0.1:8765>.

**You should see.** A page that says "no connection": the dashboard reads `/world`, and without QNX there is none.

**What it shows.** The dashboard is read-only, and it says so instead of showing numbers it does not have.

**Checked.** By reading `host/dashboard/app.js`, **not by looking at the page**: the browser tools did not connect in the 2026-12-10 run.

### A7. See the dashboard at work, offline

**Do**

```sh
sh tools/start_host.sh stop
sh tools/start_host.sh start offline
```

**You should see.** The same page running its offline scene. Every number on it is generated, not measured, and the page says so.

**What it shows.** What the dashboard looks like with a world behind it, without claiming that world is QNX.

**Checked.** The earlier form of this option (the same mode under its old name) answered in 10 s on 2026-12-10. The renamed command has not been run.

### A8. Stop it

**Do**

```sh
sh tools/start_host.sh stop
```

**You should see.** The script says it stopped; port 8765 closes and no Python process from the clone is left.

**Checked.** Run 2026-12-10 under the old script name: stopped in 20.9 s, port closed, pidfile removed.

### A9. The filesystem idea in fifteen minutes

**Do.** Follow `codelab/README.md`.

**You should see.** A tree laid out like `/world` served as a network folder and a web API; `mv` moves an item and is refused with an ordinary error when the rules say no.

**What it shows.** The idea, with no QNX. It is not WorldFS on QNX.

**Checked.** The codelab tests passed (A4).

### A10. What happens without the SDP

**Do**

```sh
make
make help
```

**You should see.** `make` says in four lines that `qcc`, the compiler of QNX SDP 8.0, is not on PATH, so the QNX programs cannot be built here, and that the host side still works. `make help` lists every target.

**What it shows.** The host-only path never needs QNX, and a missing SDP is explained instead of failing with a cryptic error.

**Checked.** Run 2026-12-10.

### A11. No third-party library on the QNX side

**Do**

```sh
sh tools/check_includes.sh
echo $?
```

**You should see.** No output and exit status 0. Any header outside the allowed list (the C library, POSIX and QNX's own headers) makes it list the offender and fail.

**What it shows.** The claim "no third-party library on the QNX side" is enforced by a script, and the script is part of the test suite.

**Checked.** Run 2026-12-11 on this branch: exit 0.

---

# 2. Path B: on QNX in QEMU

Needs a Linux machine or WSL2 Ubuntu with QNX SDP 8.0 (free non-commercial licence, installed to `~/qnx800`), QEMU (`qemu-system-x86_64`), and path A's environment with `make models` done. Two terminals. The programs start with the arm **stopped** and the tree in `observe` mode, so nothing can move until step B7.

### B1. Check the machine

**Do**

```sh
source ~/qnx800/qnxsdp-env.sh        # your SDP path
make qnx-check
```

**You should see.** One line per requirement: `PASS` or `MISSING` for `QNX_HOST`, `qcc`, `/dev/kvm` and QEMU. It only reads; it changes nothing.

**Checked.** Run 2026-12-10 on a machine without the SDP: the `MISSING` lines and the `PASS` lines for KVM and QEMU appeared as described.

### B2. Start the simulated world (terminal 1)

**Do**

```sh
make start-host
```

**You should see.** The same as A5. Leave it running: QNX will connect to it.

**Checked.** Windows with WSL2: run this in Windows and B3 in WSL; the guest then reaches the plant at the WSL gateway address and the plant must listen there (`results/qnx/qemu_bringup.md` sections 5.2 and 12).

### B3. Build and boot QNX (terminal 2)

**Do**

```sh
make start
```

**You should see.** The nine QNX programs build with `qcc` (`-Wall -Wextra -Werror`, no warnings), the image is built with `mkqnximage` into `~/qemu-wfs/wfs-x86_64`, and QEMU boots it on this terminal. Leave QEMU with `ctrl-a x`. `make start ARCH=aarch64le` builds and boots the 64-bit ARM image instead (it needs one more SDP package; `tools/mkimage.sh` names it).

**What it shows.** Both architectures build from the same C11 source with `qcc`.

**Checked.** The builds ran clean for x86_64 and aarch64le on 2026-12-10. The image booted in QEMU on the laptop seven times (`results/qnx/qemu_bringup.md`). `make start` as one command from a fresh clone has **not** been run; the file names after the renaming pass (`tools/start_host.sh` takes `start [offline]` and `stop`) are as the scripts have them.

### B4. The boot

**You should see.** A root shell with the prompt `# ` and no login, 3.06 to 11.36 s after power-on (seven boots, QEMU on the laptop). `wfs-start` runs at the end of the boot and prints one line per process.

**Checked.** The prompt times are measured. In the 2026-12-10 evidence image `wfs-start` started eight processes (`armdrv safety ctrl scene eyes referee plan tree`); `wfs-ask` is optional. ⟦awaiting: all nine processes up on the merged build⟧

### B5. The processes and their priorities

**Do**

```sh
pidin | grep wfs-
wfs status
```

**You should see.** The WorldFS processes, and a health summary from `wfs status`. The priorities in `qnx/common/prio.h` are safety 62, arm driver 60, control loop 58, tree 30, referee 28, planner 25, scene 20, eyes 12, ask 8.

**What it shows.** Priority-based, pre-emptive scheduling, with the safety monitor outranking everything.

**Checked.** `pidin` in the guest showed the loop thread at 58, perception at 12, planning at 25, referee at 28 and scene at 20, all FIFO. **It also showed `wfs-safety` at 58, not 62, and `wfs-armdrv` at 58, not 60** (BUG-050). Lane L38 attaches those channels with fixed priority; the effect is ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧.

### B6. Look at the world

**Do**

```sh
ls /world
ls -l /world/shelf/upper
cat /world/shelf/upper/gear/.pose
cat /world/.wfs/status
```

**You should see.** Places are directories (`shelf`, `orders`, `bin`, `inbox`, `bench`); objects are directories inside them with their mass in grams as the size; `.pose` is a dot-file property; `.wfs/status` shows the processes and the age of the scene.

**What it shows.** A resource manager (`wfs-tree`, `qnx/tree/main.c` with `_RESMGR_FLAG_DIR`) serving live data, and a seqlock-protected shared scene that `wfs-scene` writes and everyone else reads.

**Checked.** `wfs-tree` ran in the guest and `.wfs/status`, `.wfs/timing`, `.wfs/mode`, `.wfs/why` and `.wfs/version` were read with `cat` (scene empty, 25.39 s old). Objects in the listing need the plant and the scene running ⟦awaiting: all nine processes up on the merged build⟧.

### B7. Release the arm

**Do**

```sh
wfs mode act        # allow moves
wfs clear           # release the stop; an operator does this
wfs status
```

**You should see.** The mode is `act` and the arm is no longer stopped. Before this step, a `mv` is refused.

**What it shows.** Nothing moves by accident: the boot state is "observe, stopped".

**Checked.** By reading `tools/wfs-start.sh` and `qnx/tools/wfs`; not yet recorded in the guest.

### B8. The move

**Do**

```sh
mv /world/shelf/upper/gear /world/orders/1042/
wfs why                              # empty when the move worked
ls /world/orders/1042
```

**You should see.** The prompt **waits** while the simulated arm picks the gear off the shelf and sets it in the tote, then `mv` returns with no error. The dashboard shows the arm moving. `ls` of the tote shows `gear`; `wfs why` prints nothing.

**What it shows.** `mv` is a rename request. `wfs-tree` (`qnx/tree/connect.c`, `tree_rename()`) checks permissions, the referee checks the physics and the rules, the planner plans, the 1 kHz loop in `wfs-ctrl` runs the trajectory through `/dev/arm0`, and the reply is held (`_RESMGR_NOREPLY`) until the camera verifies the result. While it waits, `pidin` in another shell shows the first shell reply-blocked on `wfs-tree`, and `ls` still answers.

**Checked.** **Not yet.** A rename reached `wfs-tree` in the guest and was refused (a rename of a view); the first `mv` meant to move an object was refused with `EHOSTUNREACH` (BUG-077: "no collision-free path within 0.30 s", the shelf gear not perceived from the recorded labels). Planner fixes have landed. ⟦awaiting: QEMU mv run (lane L38)⟧

### B9. A refusal

**Do**

```sh
mv /world/shelf/lower/motor /world/orders/1043/
wfs why
ls /world/shelf/lower
```

**You should see.** `mv` fails at once with `File too large` (the motor is over the payload) and `wfs why` says why in a sentence. The motor is still on the shelf and the arm did not move.

**What it shows.** A refusal is an ordinary errno, and a refused request never moves the arm. The table of where each refusal leaves the sequence is `docs/flow.md` section 5.1: `EACCES` at the permission check, the check's errno at the referee, `ERANGE` or `EHOSTUNREACH` at the planner, `EAGAIN` when the queue is full, `ECANCELED` after an emergency stop.

**Checked.** The referee's rules were checked on the host: 124 of 124 moves that should succeed were approved and 75 of 75 that should be refused were refused with the documented error (`results/tests/README.md`; host only, no process, no plant). On QNX ⟦awaiting: QEMU mv run (lane L38)⟧.

**A full tote.** Moving a second gear into tote 1042, which starts nearly full, should fail with `No space left on device`. ⟦awaiting: full-tote refusal beat (BUG-073)⟧ — the beat was lost after the tote was resized.

### B10. The control loop's timing, honestly

**Do**

```sh
cat /world/.wfs/timing
```

**You should see.** Lateness statistics for the control loop. In QEMU on the laptop the numbers are **large**: they report the laptop's scheduling gaps, not the loop's own jitter.

**What it shows.** The loop is a timer pulse (`qnx/ctrl/main.c`, `timer_create()` with `SIGEV_PULSE_INIT`; `qnx/ctrl/loop.c`, `MsgReceivePulse()`) at `SCHED_FIFO` 58. We publish what we measured instead of a number that looks good.

**Checked.** Measured 2026-12-10 in QEMU on the laptop, KVM on, one 60 s run each (`results/timing/README.md`): the loop handled 841 ticks per second idle, 434 under load and 311 under high-priority load (nominal 1000), and a bare 1000 microsecond timer pulse with none of our code did the same (362 to 549 per second). **It did not hold 1 kHz.** The lateness `wfs-ctrl` reports is the running total of pulses that never arrived (BUG-048). Hardware timing is not measured. ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧

### B11. The emergency stop

**Do.** Start a move, then in a second shell:

```sh
echo 1 > /world/.wfs/estop
```

**You should see.** Motion stops at once and the waiting `mv` returns `Operation canceled`. `wfs clear` releases the stop again.

**What it shows.** The safety monitor (`qnx/safety/main.c`, priority 62, its own timer pulse) acts without asking anyone, and a pulse reaches it without blocking the sender.

**Checked.** Not yet recorded in the guest. ⟦awaiting: QEMU mv run (lane L38)⟧

### B12. Permissions

**Do.** As a non-root user that is not in the owning group, try to move the solvent:

```sh
mv /world/shelf/lower/solvent /world/orders/1042/
```

**You should see.** `Permission denied`; the arm did not move.

**What it shows.** The caller's credentials come in the message and file permissions decide who may move which object (`qnx/tree/acl.c`, `acl_check_cred()`).

**Checked.** Not yet. The console is a root shell with no login, so a non-root user has to exist on the image first. ⟦awaiting: a non-root user on the QEMU image⟧

### B13. Kill a helper

**Do.** Start a move, then kill the vision process:

```sh
slay wfs-eyes
pidin | grep wfs-
```

**You should see.** The arm stays controlled; the supervisor starts `wfs-eyes` again; names are unchanged.

**What it shows.** Each service is its own protected process (`qnx/supervisor/supervisor.c`: `posix_spawn()` and `waitpid()`, not a QNX high-availability manager).

**Checked.** Not yet. The supervisor has not been run in the guest and there is no kill test. ⟦awaiting: wfs-eyes restart seen on QEMU⟧ The `slay` form is itself unverified (VERIFY IN QNX 8.0).

### B14. Order packing, the business case

**Do**

```sh
sh /path/to/pack.sh /path/to/orders.csv      # qnx/tools/pack.sh and data/orders.csv in the repository
```

**You should see.** One line per row of the order list, for example `1043 gear: packed shelf/upper/gear`, and `not packed, <error>: <reason>` for a refused row. Each line is one `mv`.

**What it shows.** An order list becomes a packed tote with a shell script; any program that can call `mv` can drive the arm, and the arm can say no.

**Checked.** The script is about 50 lines and was read, not run in the guest. ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧

### B14b. Ask in plain English

```sh
wfs ask "pack order 1044"
```

**You should see.** After `wfs ask "pack order 1044"`, the language helper turns the sentence into `mv` commands over the real `/world` listing, prints them, and runs them only after you confirm; the arm then packs the order. A request that names something not in the listing is answered `CANNOT` with the reason.

**What it shows.** A language model never moves the arm: it only writes `mv` lines, and the same resource manager, referee and safety monitor judge them like any other `mv`.

**Checked.** On the laptop (2026-12-11), the hosted language model turned "put the gear in order 1042" into `mv /world/shelf/upper/gear /world/orders/1042/` in 2.5 s (`results/ai/hosted-smoke-2026-12-10.md`). The recorded answer for "pack order 1044" is in `host/coproc/golden/`. ⟦awaiting: QEMU mv run (lane L38)⟧

### B15. A kernel trace of a `mv`

**Do.** As root in the guest, `tools/trace_mv.sh`; then on the host `python3 tools/trace_summary.py <name>.txt`.

**You should see.** Which process ran when, and who sent what to whom.

**What it shows.** Synchronous message passing, pulses and the scheduler, from the kernel's own tracer.

**Checked.** Run in the guest for a `mv` the tree refused: 226,830 events in 4.04 s, a 30.226 ms `mv` window, 4 messages from `mv` to `wfs-tree` (`results/trace/README.md`). No trace of a move that succeeds yet.

### B16. The dashboard on the QNX world

**Do.** With B2 and B3 running, reload <http://127.0.0.1:8765>.

**You should see.** The connection indicator changes from "no connection" to connected, and the scene follows `/world`.

**Checked.** Not yet. ⟦awaiting: dashboard connected to the QEMU /world⟧

### B17. Leave

`ctrl-a x` leaves QEMU. In terminal 1, `sh tools/start_host.sh stop`.

---

# 3. Where each claim is checked

| Claim in the README | Step | Evidence file |
| --- | --- | --- |
| The QNX side has no third-party library | A11 | `tools/check_includes.sh` |
| It builds for x86_64 and aarch64le | B3 | The `qcc` build on 2026-12-10 |
| It boots in QEMU | B4 | `results/qnx/qemu_bringup.md` |
| `/world` is a resource manager | B6 | `qnx-evidence.md` rows 1 to 6 |
| `mv` moves an object and the reply waits | B8 | ⟦awaiting: QEMU mv run (lane L38)⟧ |
| A refusal is an ordinary error | B9 | `results/tests/README.md` (host); QNX ⟦awaiting: QEMU mv run (lane L38)⟧ |
| The control loop runs on a timer pulse | B10 | `results/timing/README.md` (it did not hold 1 kHz) |
| The safety monitor stops the arm | B11 | Not yet recorded |
| Helpers are isolated and restart | B13 | Not yet recorded |
| Every QNX mechanism, with file and function | all of path B | `qnx-evidence.md` and the table in `README.md` |

---

# 4. If a step differs from this page

| Symptom | What it probably is |
| --- | --- |
| `mv` fails with `Host is unreachable` (`EHOSTUNREACH`) and `wfs why` says no collision-free path | BUG-077. Planner fixes have landed; the QEMU rerun is not yet recorded |
| `pidin` shows safety and arm driver at 58 | BUG-050, known. The fixed-priority channel change is on lane L38 |
| `/world/.wfs/timing` shows lateness of seconds | BUG-048 and `results/timing/README.md`: the figure is the laptop's accumulated scheduling gaps, not the loop's own jitter |
| The shell prompt takes more than 12 s | QEMU on a shared laptop; the seven recorded boots took 3.06 to 11.36 s. Check KVM with `make qnx-check` |
| The dashboard says "no connection" while QNX is running | The guest cannot reach the plant. On WSL2 the plant must listen at the WSL gateway address (`results/qnx/qemu_bringup.md` sections 5.2 and 12) |
| The tote-full beat gives a different error | BUG-073 |
| The arm model has 7 joints and the target kit has 5 | BUG-074, an open question for the user |
| Everything else | `docs/bugs.md` lists every bug, open or closed |

---

# 5. The bench

A parts-kitting bench at a small manufacturer: stock on a shelf and one tote per customer order. Names are generic on purpose and no object carries a logo.

| Item | Path | Why it is there |
| --- | --- | --- |
| Gears (`gear`, `gear.2`, `gear.3` and more), bracket, sensor box | `/world/shelf/upper/` | Ordinary stock for orders |
| Oil bottle, glass vial | `/world/shelf/lower/` | Stock; the vial is fragile and moves slowly |
| Solvent bottle | `/world/shelf/lower/solvent` | Owned by group `supervisor`; gives `Permission denied` to others |
| Motor, 3.1 kg | `/world/shelf/lower/motor` | Over the payload; gives `File too large` |
| Ball bearing | `/world/bench/ball-bearing` | Nothing stacks on a sphere |
| Three totes | `/world/orders/1042`, `1043`, `1044` | One per order. 1042 starts nearly full |
| Inbox tray, bin | `/world/inbox`, `/world/bin` | Arrivals; where `wfs rm` and `mv <object> /world/bin/` send things |
| The apple | `/world/bench/apple` | Someone's lunch; on no pick list |

The places are defined in `data/worldfs.places`; the exact contract of every path, property and error is `docs/filesystem-spec.md`.

---

# 6. Questions a judge may ask, with honest answers

| Question | Answer |
| --- | --- |
| Is the robot real? | No. A simulated arm in a physics engine. The QNX side talks to a driver at `/dev/arm0`; a hardware back end would replace only `qnx/armdrv/sim_backend.c`. Real hardware is the next step |
| Do the vision models run on QNX? | The large models run off-target as a coprocessor, or from recorded answers (replay mode, used throughout this page). Geometry, tracking and everything the control depends on run on QNX |
| Are the deadlines guaranteed? | No. We report what we measured in QEMU on a laptop, and the loop did not hold 1 kHz there (B10). Hardware is not measured |
| What stops a script from doing something dangerous? | Permissions, rules and physics, collision-free planning, driver limits and an independent monitor. It is not certified, and the security policy has not been loaded into a running kernel |
| Has this been done before? | Devices as files is old; Plan 9 did it decades ago. We make no claim of being first, and our search was brief |
| Why QNX and not Linux with a user-space filesystem layer? | On QNX a user process owns part of the path tree natively, the reply is a message the server may hold, priorities decide who runs, and each part is its own process. `qnx-evidence.md` section 8 compares, without claims about systems we did not test |
| What does it not handle? | Cloth, liquids, transparent objects, dense clutter |
| How was it built? | By one developer with AI coding assistants under a written routing policy; `docs/models.md` records which model did what |

---

# 7. Markers in this file

An `awaiting` marker marks a fact that depends on a run or a link that does not exist yet: host-test line on the tagged commit; all nine processes up; pidin priorities (BUG-050); QEMU mv run (lane L38); full-tote (BUG-073); measured timing (BUG-048); non-root user; wfs-eyes restart; orders.csv and pack.sh on the image; dashboard connected to the QEMU /world.
