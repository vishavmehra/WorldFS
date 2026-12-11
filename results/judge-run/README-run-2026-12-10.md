# Judge run: following the README from a fresh clone, 2026-12-10

Note: script, target and file names in this record are the names after the 2026-12-11 wording pass; the measured results are as captured.

Measured on the host (a Windows laptop that other jobs were also using), not on QNX. Replay mode only:
no key, no `.env`, no live model call. QEMU was not booted in this run; the QNX steps were checked by
reading the Makefile and `tools/`, and by running the commands that fail without the SDP.

Clone: `git clone` of the local main checkout at e1c2b0d (1142 files, 14.9 s), into an empty folder.
Python: `py -3.12` (the `python` on this machine's PATH is 3.14.6; the README now says to use 3.12).

## Steps

| # | Step (the README's own command) | What happened (shortest decisive line) | Result |
| --- | --- | --- | --- |
| 1 | `git clone <repo> && cd WorldFS` | README line was `git clone [LINK: repo] && cd worldfs`: an unfilled slot, and a folder name that is wrong on Linux | FAIL, fixed in README.md |
| 2 | `python -m venv .venv` | `py -3.12 -m venv .venv` took 1 min 14 s. Plain `python` is 3.14 here and the README did not say what to do | PASS, README now names `py -3.12` |
| 3 | `.venv/Scripts/python -m pip install -r host/requirements-dev.txt` | 43.3 MB in 11 files (largest 12.7 MB), 4 min 33 s; installed mujoco 4.1.0, numpy 2.5.5, PyYAML 6.0.4, Pillow 13.0.0, pytest 9.2.0 | PASS |
| 4 | `make models` | `models: fetched franka_emika_panda into host/plant/models/menagerie (36M), commit 526cc49...` in 28 s | PASS |
| 5 | `make host-test` (run as `NPROC=2`) | `host-test: 236 passed, 0 failed`, 60 min 41 s (laptop busy with other jobs; the README's earlier 302 s was an idle machine) | PASS |
| 6 | `make py-test` | Not run in full (machine overloaded; the full suite was not allowed). Ran `tests/py/test_codelab.py` in the clone: `3 passed in 83.15s` | NOT RUN (subset PASS) |
| 7 | `make start-host` | Four processes started; `GET /api/state` answered 200 at t+50 s (loaded machine). `connected:false`, `frame.available:true`. `GET /api/frame.jpg` returned a 54 KB JPEG of the simulated bench and arm | PASS |
| 8 | Open http://127.0.0.1:8765 | The page cannot be seen here (the browser tools did not connect). From `host/dashboard/app.js`: with no `/world` it shows "no connection" and hides the camera. README said "disconnected" and "shows the camera image" | FAIL (wording), fixed: README now names `/api/frame.jpg` |
| 9 | `sh tools/start_host.sh stop` | `start-host: stopped` after 20.9 s; port 8765 closed (`api/state` gives 000); no python left from the clone; pidfile removed | PASS |
| 10 | `sh tools/start_host.sh start offline` (the old README option; the dashboard's offline scene) | `offline:true`, answered in 10 s. The start message still said "shows disconnected" | FAIL (message), fixed: the option got its own message |
| 11 | `make` with no SDP | `process_begin: CreateProcess(NULL, qcc -Vgcc_ntox86_64 ... ) failed. make (e=2): The system cannot find the file specified.` | FAIL, fixed: `check-sdp` |
| 12 | `make` with no SDP, after the fix | `make: 'qcc', the compiler of QNX SDP 8.0, is not on PATH, so the QNX programs cannot be built here.` and three more lines (install, host side still works, `make help`) | PASS |
| 13 | `make image`, `make start` with no SDP | `mkimage: mkqnximage not found and /c/Users/ASUS/qnx800/qnxsdp-env.sh is missing: install QNX SDP 8.0` | PASS (already clear) |
| 14 | `make run` with no image | `run_all: no x86_64 image in .../wfs-x86_64/output. Build it first: sh tools/mkimage.sh --arch x86_64` | PASS (already clear) |
| 15 | `make qnx-check` | `MISSING QNX_HOST ... MISSING qcc ... PASS /dev/kvm (Ubuntu-24.04) ... PASS qemu in Ubuntu-24.04` | PASS (clear; read only) |
| 16 | `make help` | There was no `help` target | FAIL, fixed: added |
| 17 | README "Run it" block: `make start # builds, boots QNX in QEMU, starts the plant` | `make start` is `image run`; nothing in it starts the plant (`tools/mkimage.sh`, `tools/run_all.sh`). A judge would boot QNX with nothing to talk to | FAIL, fixed: two terminals, `make start-host` first |
| 18 | README QNX commands: `mv /world/shelf/upper/gear ...` | The programs start with the arm stopped and the tree in `observe` (`tools/wfs-start.sh` header), so the first `mv` would be refused; the block did not say how to release them | FAIL, fixed: `wfs mode act` and `wfs clear` (both are in `qnx/tools/wfs`) |
| 19 | README "Try these": `mv /world/bench/motor /world/shelf/lower/` | The motor is at `/world/shelf/lower/motor` in `docs/walkthrough.md` 1.2 and 10.3. Same wrong paths in `docs/submission.md` 5.1 and 5.2 (`.pos`, `shelf/top`) | FAIL, fixed in README.md and docs/submission.md |
| 20 | README header: "nothing has run on QNX yet", `TODO`, `[MEASURED: ...]`, "Planned, not yet verified" | Out of date (QNX programs build and boot) and unfinished-looking | FAIL, fixed: README rewritten from `docs/handover.md` and `results/qnx/qemu_bringup.md` |
| 21 | QNX commands against the Makefile and `tools/` (by reading) | `make start` = `image run`; `make image` runs `tools/mkimage.sh --arch $(ARCH)` (builds with `make -k all QCC=qcc QTARGET=...`, sources `~/qnx800/qnxsdp-env.sh` itself, image in `~/qemu-wfs/wfs-x86_64`); `make run` runs `tools/run_all.sh` (needs `qemu-system-x86_64`, says so if missing, forwards UDP 47002 to the guest); `wfs-start` runs at the end of boot; `wfs status/mode/clear/why`, `/world/.wfs/timing|mode|events|why` exist. All agree with the README | PASS (not run) |

## Keys and files read (step 3 of the brief)

All Python processes of the run (coprocessor, dashboard, plant, rollout service, render process) ran
with an audit hook that logged every file open, socket bind, socket connect and process spawn. The hook
sits outside the clone (`sitecustomize.py` on `PYTHONPATH`).

| Question | Answer |
| --- | --- |
| Any open of `~/.omnicult`, `~/.worldfs`, an `.env` file, or a path containing key, secret, credential or token | None. 1010 events from 5 processes; the only opens outside the clone, the venv and the Python install were `nul` and `data\warehouse_scene.xml` (relative, inside the clone) |
| Any socket connect beyond this machine | None. Binds: 127.0.0.1 ports 47001, 47003, 47004, 47006, 8765. Connects: 12 to 127.0.0.1:47003 |
| Process spawns | Three `cmd /c ver` (Python's own platform probe) |
| Static check | `grep` of `host/`, `tools/`, `Makefile`: key files and `GEMINI` appear only in `host/coproc/hosted.py` (hosted mode, never started here), `host/camera/eval_detect.py` (`--live`, an option) and `host/common/env.py` (nothing imports it). `tests/contracts/walkthrough_offline_check.py` also checks that `tools/start_host.sh` names no hosted mode, key or `.env` |
| Limit | C code (MuJoCo reading the scene and meshes) raises no audit event; those files are inside the repository |

Finding: none.

## Can a judge with no key and no QNX licence see the system work?

Yes, on the host, in three ways, none needing a key: `make host-test` (the logic: 236 passed, 0 failed);
`make start-host` (the simulated bench and arm, rendered by the plant: `/api/frame.jpg`; the dashboard page
itself says "no connection" because there is no `/world`); and `codelab/README.md` (an offline tree served as
a folder and a web API, with `mv` and its refusals; `tests/py/test_codelab.py` runs it: 3 passed).
No arm moves during `make start-host`: nothing on the host sends the plant a command (the plant's own tests
in `make py-test` do drive it, but that shows as test output, not as a picture).

## What a judge with the free QNX licence must do

On Linux (or WSL2 Ubuntu), with QEMU installed: the host set-up of the README; then `make start-host` in one
terminal; in another `source ~/qnx800/qnxsdp-env.sh` and `make start` (about 200 MB image in
`~/qemu-wfs/wfs-x86_64`); at the QNX `# ` prompt `wfs mode act`, `wfs clear`, then the `mv`.
Not confirmed: that a fresh native Linux machine reaches the plant through QEMU's 10.0.2.2 (the scripts and
`results/qnx/qemu_bringup.md` say it does; it was measured only under WSL2), and the first `mv` on the merged
build (BUG-077, lane L38's run).

## Build and host-test of the changed tree

QNX build of this worktree (WSL Ubuntu-24.04, qcc from `~/qnx800`, with the `check-sdp` guard in the Makefile;
the guard passes when `qcc` is on PATH):

```
make exit=0 arch=x86_64
errors: 0  warnings: 0
make exit=0 arch=aarch64le
errors: 0  warnings: 0
```

Both produced wfs, wfs-armdrv, wfs-ask, wfs-audit, wfs-ctrl, wfs-eyes, wfs-lint, wfs-plan, wfs-referee,
wfs-rules-lint, wfs-safety, wfs-scene, wfs-supervisor and wfs-tree. Built, not run on a target.

Host, in the worktree with the changes (`mingw32-make host-test NPROC=2`, 44 min 24 s, laptop busy with
other jobs): `host-test: 236 passed, 0 failed`. Python tests for the files changed:
`tests/py/test_start_host_smoke.py` `1 passed in 46.81s` (after the last edit of `tools/start_host.sh`).
The full Python suite was not run.

## Needed in files this lane may not edit

| File | Finding |
| --- | --- |
| `host/dashboard/app.js`, `bridge.py` (lane L44) | With no `/world` the page hides the camera and shows only "no connection"; the picture is reachable only at `/api/frame.jpg`. A judge with no QNX would see more if the page showed the camera while the tree is missing. The offline scene prints `OFFLINE` on the page and `--offline` on the command line; the files are `dash_offline.py` and `host/dashboard/offline/` |
| `tools/offline_world.sh` | A stand-in tree for interface tests; the name says offline |
| `qnx-evidence.md` | The README links it as the evidence page. Its status line says "Template ... Every file:line cell says pending". It must be filled or the README link removed before submission |
| `tools/mkimage.sh`, `tools/run_all.sh`, `tools/wfs-start.sh` (lane L38) | No change needed for the README. Under WSL2 the plant must listen on the WSL gateway address (`--bind`), but `make start-host` binds 127.0.0.1 only: a judge on WSL2 needs the manual `--bind` step. Comments in `wfs-start.sh` still say "draft branch" and "VERIFY" |
| `CLAUDE.md` section 8.1 | Says `make` builds all QNX processes and `make start` makes "Image, plant, coprocessor (replay), dashboard"; `make start` does not start the plant |
