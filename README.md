# WorldFS

**Target:** QNX SDP 8.0, target QEMU x86_64, toolchain `qcc`.
**Language:** C11 for the QNX processes. Python 3.10+ for the host-side simulator and vision coprocessor.

Status: under construction. Host-side logic and unit tests only; nothing has run on QNX yet.

WorldFS makes a physical space appear as a directory tree on QNX 8.0. Every program that works with files can work with the physical world.

TODO: one-line entry summary for the Robotics & Medical category.

---

## Demo

TODO: short animated clip of `mv` moving an object, with the arm (`assets.md`).

---

## What it is

WorldFS is a set of QNX resource managers, a control loop, a safety monitor and a referee that decide whether a file operation is physically possible. A simulated seven-joint arm carries it out. A camera and vision models name the objects.

TODO: confirm the three-sentence description against `docs/design-doc.md`.

---

## Run on a laptop (no QNX)

The host side needs no QNX: the C unit tests, the Python tests, and the simulated arm with its dashboard. You need git, Python 3.12 (the versions are pinned from 3.12.10), a C compiler (`gcc`) and `make`. On Windows with MSYS2 the make is called `mingw32-make`; use it wherever this says `make`.

```sh
git clone [LINK: repo] && cd worldfs
python -m venv .venv                                           # the Makefile looks for .venv
.venv/Scripts/python -m pip install -r host/requirements-dev.txt   # Linux and macOS: .venv/bin/python
make models        # fetches the arm model once, pinned to one commit (about 35 MB)
make host-test     # C unit and contract tests; the last line is "host-test: N passed, 0 failed"
make py-test       # Python tests
make demo-host     # coprocessor, dashboard and simulated arm; dashboard at http://127.0.0.1:8765
                   # stop with Ctrl+C, or from another terminal: sh tools/demo_host.sh stop
```

Without QNX there is no `/world`, so the dashboard shows "disconnected".

Measured on 2026-12-09 from a clean clone of `main` (c4b5db0) on a Windows laptop, with the virtual environment already made: `make models` 27 s, `make host-test` 302 s (4 compile jobs; 789 s one at a time, `NPROC=1`), `make py-test` 391 s, and the dashboard answered 19 s after `make demo-host`. `make check-clone` repeats this from a fresh clone. Creating the venv and installing the packages was not measured. Nothing here runs on QNX.

---

## Run it

> Planned, not yet verified. Do not rely on this block until it has been run on a clean clone.

```sh
# Requirements: QNX SDP 8.0 (free non-commercial licence), QEMU, Python 3.10+
git clone [LINK: repo] && cd worldfs
source ~/qnx800/qnxsdp-env.sh        # your SDP path
make demo                            # builds, boots QNX in QEMU, starts the plant
# then, in the QNX shell:
ls -l /world/shelf
mv /world/shelf/upper/gear /world/orders/1042/
```

[MEASURED: clean-clone run result, with date and commit]

---

## Try these commands

> Planned. Each line needs a run result before it is claimed to work.

```sh
cat /world/shelf/upper/gear/.pose                 # where is it?
mv /world/bench/motor /world/shelf/lower/    # too heavy: File too large
cat /world/.wfs/why                        # the reason, in a sentence
echo simulate > /world/.wfs/mode           # dry-run everything
tail -f /world/.wfs/events                 # watch the world change
```

TODO: confirm each command against `docs/demo.md` cookbook.

---

## How QNX is used

| Mechanism | Where | Status |
| --- | --- | --- |
| Resource manager (`/world` tree) | `qnx/tree/` | TODO: build on SDP 8.0 |
| Resource manager (`/dev/arm0`) | `qnx/armdrv/` | TODO: build on SDP 8.0 |
| Timer-driven 1 kHz control loop | `qnx/ctrl/` | TODO: measure period in QEMU |
| Highest-priority safety monitor | `qnx/safety/` | TODO: build on SDP 8.0 |
| Message passing between processes | `qnx/common/ipc.h` | TODO: verify on SDP 8.0 |
| Process priorities | `qnx/common/prio.h` | TODO: verify on SDP 8.0 |

Full evidence: `qnx-evidence.md` (a template: a row is filled as its code lands).

---

## Architecture

TODO: insert the architecture diagram (`architecture.md`).

Module boundaries and data flow are in `docs/architecture.md` and `docs/flow.md`.

---

## Results

| Measure | Value | Source |
| --- | --- | --- |
| Control loop period (p50 / p99) | [MEASURED: loop period in QEMU] | `results/summary.md` |
| `mv` end-to-end latency | [MEASURED: mv round trip] | `results/summary.md` |
| Referee checks passing unit tests | TODO: count from `make test-host` | `results/host/summary.md` |
| Full `make test` in QEMU | [MEASURED: pass/fail count] | `results/summary.md` |

Every number above must come from a run. Target values belong in `docs/config-thresholds.md`, not here.

---

## What is simulated, what is real

- **Simulated:** the seven-joint arm, the physics of the scene, the objects, and the camera feed in replay mode.
- **Real:** the QNX processes, the message passing, the filesystem interface, and the control and safety logic that runs on QNX.
- **Not measured:** real-hardware timing. Timing is measured only in QEMU.
- **Not certified:** nothing here is certified for safety.

TODO: confirm wording against section 3 "Honest scope" of `docs/design-doc.md`.

---

## Repository layout

| Path | Contents |
| --- | --- |
| `qnx/` | C11 QNX processes, built with `qcc` |
| `host/plant/` | Simulated world (Python) |
| `host/coproc/` | Vision coprocessor (Python) |
| `host/dashboard/` | Dashboard (HTML, CSS, JavaScript) |
| `data/` | Demo scene, rules, class properties |
| `tests/` | Host and QNX test plans |
| `docs/` | Design, technical, constraint and handover documents |

Full layout: `docs/technical-doc.md`.

---

## Credits and licences

TODO: list credits (simulator, arm model source, any vision model used for labels), each with its licence. Source: `docs/dependencies.md`.


---

## Licence

MIT License. See `LICENSE`.
