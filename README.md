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

## Run it

> Planned, not yet verified. Do not rely on this block until it has been run on a clean clone.

```sh
# Requirements: QNX SDP 8.0 (free non-commercial licence), QEMU, Python 3.10+
git clone [LINK: repo] && cd worldfs
source ~/qnx800/qnxsdp-env.sh        # your SDP path
make demo                            # builds, boots QNX in QEMU, starts the plant
# then, in the QNX shell:
ls -l /world/shelf
mv /world/shelf/gear /world/orders/1042/
```

[MEASURED: clean-clone run result, with date and commit]

---

## Try these commands

> Planned. Each line needs a run result before it is claimed to work.

```sh
cat /world/shelf/gear/.pos                 # where is it?
mv /world/bench/motor /world/shelf/top/    # too heavy: File too large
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

Full evidence: `qnx-evidence.md` (TODO: create).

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
| Referee checks passing unit tests | TODO: count from `make test-host` | `results/summary.md` |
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

See `NOTICE` for the project notice.

---

## Licence

Apache License 2.0. See `LICENSE`.
