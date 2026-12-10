# WorldFS

**Target:** QNX SDP 8.0, target QEMU x86_64, toolchain `qcc`.
**Language:** C11 for the QNX processes. Python 3.10+ for the host-side simulator and vision coprocessor.

WorldFS makes a physical space appear as a directory tree on QNX 8.0, so every program that works with files can work with the physical world. `mv /world/shelf/upper/gear /world/orders/1042/` asks a simulated arm to pick the gear off the shelf and put it in that order's tote, and the move is refused with an ordinary error when physics or a rule says no.

Entry for the QNX Global Hackathon 2026, category Robotics & Medical.

Status, 2026-12-10: the QNX programs build with `qcc` for x86_64 and aarch64le, and the x86_64 image boots in QEMU on the development laptop. The end-to-end `mv` on QNX is not yet confirmed from a fresh copy of the repository; `docs/handover.md` and `docs/bugs.md` (BUG-077) hold the current state. Everything on the host side runs without QNX and without any key.

---

## What it is

WorldFS is a set of QNX resource managers, a control loop, a safety monitor and a referee that decide whether a file operation is physically possible. A simulated seven-joint arm carries it out. A camera and vision models name the objects; in the run described here the vision answers are recorded ones (replay mode), so no account, key or network is needed.

Design and rationale: `docs/design-doc.md`. Module boundaries and data flow: `docs/architecture.md` and `docs/flow.md`.

---

## What you can see without QNX and without a key

| What | Command | What it shows |
| --- | --- | --- |
| The logic | `make host-test` | The referee's checks, the planner, the kinematics, the tree and the message formats as C tests. The last line is `host-test: N passed, 0 failed` |
| The simulated world | `make demo-host` | A physics simulation of the bench and the arm, the camera image from it, the coprocessor in replay mode, and the dashboard at http://127.0.0.1:8765. There is no `/world` without QNX, so the dashboard page says "no connection". The camera picture of the simulated bench and arm is at http://127.0.0.1:8765/api/frame.jpg (reload for a new frame) |
| The dashboard at work | `sh tools/demo_host.sh start scripted` | The same page playing its scripted scene. Every number on it is scripted, not measured, and the page says so |
| The filesystem idea | `codelab/README.md` | About fifteen minutes: a tree laid out like `/world` served as a network folder and a web API, with `mv` and its refusals. Scripted, not QNX |

What needs QNX: the real `/world`, the 1 kHz control loop and the safety monitor. See "Run it on QNX" below.

---

## Run on a laptop (no QNX)

The host side needs no QNX: the C unit tests, the Python tests, and the simulated arm with its dashboard. You need git, Python 3.12, a C compiler (`gcc`) and `make`. On Windows with MSYS2 the make is called `mingw32-make`; use it wherever this says `make`. Python 3.12 is the version everything was run with (the packages are pinned from 3.12.10). If `python` on your machine is another version, make the environment with `py -3.12 -m venv .venv` (Windows) or `python3.12 -m venv .venv`.

```sh
git clone https://github.com/vishavmehra/WorldFS.git && cd WorldFS
python -m venv .venv                                           # the Makefile looks for .venv
.venv/Scripts/python -m pip install -r host/requirements-dev.txt   # Linux and macOS: .venv/bin/python
make models        # fetches the arm model once, pinned to one commit (about 35 MB)
make host-test     # C unit and contract tests; the last line is "host-test: N passed, 0 failed"
make py-test       # Python tests
make demo-host     # coprocessor, dashboard and simulated arm; dashboard at http://127.0.0.1:8765
                   # stop with Ctrl+C, or from another terminal: sh tools/demo_host.sh stop
```

`make help` lists every target. The packages are `mujoco`, `numpy`, `PyYAML`, `Pillow` and `pytest` (about 43 MB to download); `docs/dependencies.md` gives their licences. Nothing in this section reads a key file, an `.env` file or the network after the downloads: the processes bind 127.0.0.1 only and the coprocessor runs in replay mode.

Without QNX there is no `/world`, so the dashboard page says "no connection"; the simulated bench is at http://127.0.0.1:8765/api/frame.jpg.

Measured on 2026-12-10 from a fresh clone of `main` (e1c2b0d) on a Windows laptop that other jobs were also using: creating the environment 1 min 14 s, installing the packages 4 min 33 s, `make models` 28 s, `make host-test NPROC=2` 236 passed, 0 failed in 60 min 41 s (on an idle machine with 4 compile jobs the earlier run of 83 tests took 302 s), and the dashboard answered about 50 s after `make demo-host`. `make py-test` was not repeated in that run. `make check-clone` repeats these steps from a fresh clone. Nothing here runs on QNX.

---

## Run it on QNX

Needs a Linux machine, or WSL2 Ubuntu, with QNX SDP 8.0 (free non-commercial licence, installed to `~/qnx800`), QEMU (`qemu-system-x86_64`), and the host side above (the environment and `make models`). Two terminals.

```sh
# terminal 1: the simulated world on this machine
make demo-host

# terminal 2: QNX
source ~/qnx800/qnxsdp-env.sh        # your SDP path
make qnx-check                       # optional: says what is missing
make demo                            # builds the QNX programs, builds the image, boots it in QEMU
```

`make demo` leaves the image in `~/qemu-wfs/wfs-x86_64` and boots it on the terminal; leave QEMU with `ctrl-a x`. The console is a root shell with the prompt `# ` and no login. `wfs-start` runs at the end of the boot and prints one line per process. The programs start with the arm stopped and the tree in `observe` mode, so nothing can move until you release it:

```sh
wfs status                           # health of the processes
wfs mode act                         # allow moves
wfs clear                            # release the stop (an operator does this)
ls -l /world/shelf/upper
mv /world/shelf/upper/gear /world/orders/1042/
wfs why                              # empty when the move worked
```

Without the SDP, `make` says so in four lines and `make host-test` and `make demo-host` still work. If QEMU is missing, `tools/run_demo.sh` says so. Windows with WSL2: run `make demo-host` in Windows and `make demo` in WSL; the guest then reaches the plant at the WSL gateway address and the plant must listen there (`results/qnx/qemu_bringup.md` sections 5.2 and 12). `make demo ARCH=aarch64le` builds and boots the 64-bit ARM image in QEMU (it needs one more SDP package; `tools/mkimage.sh` names it).

What has been checked: the commands, tool names and paths above match the Makefile, `tools/mkimage.sh`, `tools/run_demo.sh` and `tools/wfs-start.sh`, read through on 2026-12-10. What has not: this block has not been run from a fresh clone, and the first `mv` on the merged build is not yet recorded (see "Status").

---

## Try these commands

In the QNX shell, after the steps above. From the plan in `docs/demo.md` section 10.3 and the files the tree serves; not yet re-run from a fresh clone.

```sh
cat /world/shelf/upper/gear/.pose                    # where is it?
mv /world/shelf/lower/motor /world/orders/1043/      # too heavy: File too large
wfs why                                              # the reason, in a sentence
cat /world/.wfs/timing                               # control-loop lateness
echo simulate > /world/.wfs/mode                     # dry-run everything
tail -f /world/.wfs/events                           # watch the world change
```

---

## How QNX is used

| Mechanism | Where | Status |
| --- | --- | --- |
| Resource manager (`/world` tree) | `qnx/tree/` | Builds for x86_64 and aarch64le; boots in QEMU |
| Resource manager (`/dev/arm0`) | `qnx/armdrv/` | Builds for x86_64 and aarch64le; boots in QEMU |
| Timer-driven 1 kHz control loop | `qnx/ctrl/` | Builds; period not yet recorded here |
| Highest-priority safety monitor | `qnx/safety/` | Builds for x86_64 and aarch64le |
| Message passing between processes | `qnx/common/ipc.h` | Used by all programs; builds |
| Process priorities | `qnx/common/prio.h` | Used by all programs; builds |

Full evidence, file by file: `qnx-evidence.md`. Boot timing so far (QEMU on the laptop, not a QNX guarantee): the shell prompt appeared 3.06 s to 11.36 s after power-on over seven boots (`results/qnx/qemu_bringup.md`).

---

## Architecture

Module boundaries and data flow are in `docs/architecture.md` and `docs/flow.md`. The exact contract of `/world` is `docs/filesystem-spec.md`.

---

## Results

| Measure | Value | Source |
| --- | --- | --- |
| Host tests (C), fresh clone of `main` e1c2b0d, 2026-12-10, host | 236 passed, 0 failed | `make host-test` |
| Control loop period (p50 / p99) | not yet recorded on QNX | `results/qnx/` when recorded |
| `mv` end-to-end latency | not yet recorded on QNX | `results/qnx/` when recorded |
| Full `make test` in QEMU | not yet recorded | `results/qnx/` when recorded |

Every number above comes from a run, and a QEMU number is a QEMU number, not a QNX guarantee. Target values belong in `docs/config-thresholds.md`, not here.

---

## What is simulated, what is real

- **Simulated:** the seven-joint arm, the physics of the scene, the objects, and the camera feed in replay mode.
- **Real:** the QNX processes, the message passing, the filesystem interface, and the control and safety logic that runs on QNX.
- **Not measured:** real-hardware timing. Timing is measured only in QEMU.
- **Not certified:** nothing here is certified for safety.

---

## Repository layout

| Path | Contents |
| --- | --- |
| `qnx/` | C11 QNX processes, built with `qcc` |
| `host/plant/` | Simulated world (Python) |
| `host/coproc/` | Vision coprocessor (Python) |
| `host/dashboard/` | Dashboard (HTML, CSS, JavaScript) |
| `codelab/` | A fifteen-minute walk-through that needs no QNX |
| `data/` | Scenes, rules, class properties |
| `tests/` | Host and QNX test plans |
| `docs/` | Design, technical, constraint and handover documents |

Full layout: `docs/technical-doc.md`.

---

## Credits and licences

Physics: MuJoCo (Apache-2.0). The arm model is fetched by `make models` from a public collection of MuJoCo models (Apache-2.0). The dashboard's typefaces carry their own licences in `host/dashboard/fonts/`. The complete list, with each licence, is `docs/dependencies.md`.

---

## Licence

MIT License. See `LICENSE`.
