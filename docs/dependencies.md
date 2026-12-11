# WorldFS — Dependencies

| Field | Value |
| --- | --- |
| Document | `docs/dependencies.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Nothing is installed yet. Versions marked "pin on install" are filled the day they are installed. Licences marked VERIFY must be read on the project's own page |
| Owner / authority | The user approves every new dependency |
| Edit policy | A dependency is added here, with the user's approval, **before** it is installed. Remove rows for things no longer used |
| Related | `constraints.md` (zero third-party libraries on QNX), `assets.md`, `models.md`, `env.template.md`, `decisions.md` (D-14, D-21, D-25, D-26), `checklist.md` section A6 |

---

# 0. Purpose

## 0.1 Why this document exists

Dependencies are where a one-week project quietly fails:

- An agent adds a library to save an hour; it does not build for QNX; a day is lost.
- A licence turns out to forbid redistribution; the repository must be public.
- A judge runs `make start`; an unpinned package has changed; it breaks.
- The claim "no robotics framework, no third-party library on the QNX side" is made in the video, and one stray include makes it false.

This file lists everything WorldFS depends on, why, under what licence, and what would replace it.

## 0.2 The policy in one table

| Side | Policy |
| --- | --- |
| QNX side (`qnx/`) | **Zero third-party libraries.** Only what ships in QNX SDP 8.0: the C library, the maths library, the resource-manager and dispatch libraries, sockets |
| Host side (`host/`, `tests/`) | As few as possible; each listed here; each pinned; each with a permissive licence |
| Dashboard | No framework, no bundler, no package manager. At most one small vendored file, with its licence |
| Models and services | Optional. The project runs without any of them, in replay mode |
| AI coding tools | Not dependencies of the product. Listed for disclosure only |

## 0.3 The rule for adding one

1. Is it for the QNX side? **Then no.** Write it ourselves or do without.
2. Can the standard library do it in under 50 lines? Then do that.
3. Is the licence permissive (Apache-2.0, MIT, BSD, similar)?
4. Is it maintained and pinnable?
5. Does `make start` still work without network after the first install?
6. The user approves. A row is added here. Then it is installed.

---

# 1. The whole list at a glance

| # | Dependency | Side | Needed for | Required? | Licence |
| --- | --- | --- | --- | --- | --- |
| DEP-01 | QNX SDP 8.0 (QNX Everywhere) | QNX | Everything on QNX | Yes | QNX non-commercial licence |
| DEP-02 | QEMU | Host | Running QNX | Yes | GPL-2.0 (a tool we run; not linked or redistributed) |
| DEP-03 | GNU make | Host | Building | Yes | GPL (tool) |
| DEP-04 | Python 3.10 or newer | Host | Plant, bridge, tests | Yes | PSF licence |
| DEP-05 | MuJoCo (Python package) | Host | Physics and rendering | Yes | Apache-2.0 |
| DEP-06 | NumPy | Host | Arrays | Yes | BSD-3-Clause |
| DEP-07 | PyYAML | Host | Scene and test files | Yes | MIT |
| DEP-08 | Pillow | Host | Writing PNG frames | Yes | HPND (permissive). VERIFY |
| DEP-09 | pytest | Host | Host-side tests | Dev only | MIT |
| DEP-10 | Arm model from a public model collection | Host asset | The arm | Yes | Apache-2.0 (MuJoCo Menagerie; D-128 corrects the earlier VERIFY). See `assets.md` AS-001 |
| DEP-11 | A vision-language model, local or hosted | Coprocessor | Naming objects | Optional (replay works without) | Per model; see `models.md` |
| DEP-12 | A language model, hosted or local | Coprocessor | The agent | Optional | Per model |
| DEP-13 | An HTTP client for hosted models (`requests` or the standard library) | Host | Calling hosted models | Optional | Apache-2.0 if `requests`; prefer the standard library |
| DEP-14 | A local model runtime | Host | Local mode | Optional | Per runtime; VERIFY |
| DEP-15 | A Mermaid renderer | Dev | Diagram export | Dev only | MIT. VERIFY |
| DEP-16 | A screen recorder and a video editor | Dev | The video | Dev only | Any free tool with no watermark |
| DEP-17 | Git | Dev | Version control | Yes | GPL-2.0 (tool) |
| DEP-18 | A C compiler on the host (for host-built unit tests) | Dev | Unit tests off-target | Dev only | Tool |
| DEP-19 | An NFS or similar client on the host | Host | The file-manager scene | Optional | Part of the host OS |
| DEP-20 | Node.js 20 or newer, runtime only: built-in modules, no npm packages | Host, `host/cloud/` only | The cloud mirror writer (D-101) | Optional | MIT. VERIFY. Approved by user directive 2026-12-09 |
| DEP-21 | Firebase JavaScript SDK 13.4.0, loaded from Google's gstatic CDN, pinned | The hosted dashboard page only, never the local dashboard | Sign-in and reading the mirror in the browser (D-101) | Optional | Apache-2.0. VERIFY. Approved by user directive 2026-12-09 |
| DEP-22 | ffmpeg (external executable, not a Python package) | Host, `host/camera/` only | Real-camera source only (D-104). `host/camera/sources.py` runs it as a subprocess to read a DirectShow webcam as an MJPEG pipe and to list device names | Optional. The folder and url sources, and everything else, run without it | The installed build is Gyan "full" 9.0.2, configured with `--enable-gpl --enable-version3`, so GPL-3.0 (VERIFY on the build's page; build details reported by L19). A tool we run, not linked or redistributed. Approved by the user's yes to the camera segment |
| DEP-24 | Blender 5.2 (headless, a tool run, not linked or shipped) | Host, only for generating the procedural meshes and renders | Headless asset generation (`host/plant/assets/`, `host/plant/assets/blender/`). Scripts run from the command line | Optional. The repository's OBJ files are committed, so the simulator runs without it | GPL-3.0 (VERIFY on the install). Installed at `C:/Program Files/Blender Foundation/Blender 5.2` |
| DEP-25 | Google Chrome 158.0.8127.109 (headless, for screenshots; a tool run) | Host, only for the browser checks | Screenshots and console checks of the dashboard | Optional | Chrome is proprietary; the headless run is a tool, not shipped (VERIFY) |
| DEP-26 | firebase-tools 15.36.0 (npm global, a CLI) | Host, `host/cloud/` deploy and emulator steps only | Firebase emulator and project commands for the cloud mirror (L18). Nothing is deployed by this row | Optional. Needs the user's yes before any cloud write | MIT (VERIFY) |
| DEP-23 | Java 21 or newer (a runtime, not a package) | Host, `tests/cloud/emu/` only | The Firestore emulator rehearsals of the cloud mirror (L18). Point `WFS_EMU_JAVA` at the `java` binary if the one on PATH is older | Optional. The plant, the coprocessor and `make start` run without it | Depends on the distribution installed: VERIFY. Not installed by this change |
| DEP-27 | CMake 4.5.1 | Dev (WSL) | Build of the MuJoCo port in `ports/mujoco-qnx/` | Dev only | BSD-3-Clause. VERIFY |
| DEP-28 | MuJoCo 4.1.0 C++ source, pinned tag, for QNX | Dev (WSL), built into the guest | The arm model on QNX (`ports/`, never `qnx/`; D-138) | Dev only for the build; the guest runs it | Apache-2.0. VERIFY on the pinned tag |
| DEP-29 | libccd | Dev (WSL), part of the MuJoCo build | Collision detection in MuJoCo | Dev only | BSD-3-Clause. VERIFY |
| DEP-30 | lodepng | Dev (WSL), part of the MuJoCo build | PNG output in the port | Dev only | zlib licence. VERIFY |
| DEP-31 | MarchingCubeCpp | Dev (WSL), part of the MuJoCo build | Mesh tools in the port | Dev only | Public domain or MIT (the log says PD/MIT). VERIFY |
| DEP-32 | miniz | Dev (WSL), part of the MuJoCo build | ZIP and PNG helpers in the port | Dev only | MIT. VERIFY |
| DEP-33 | qhull | Dev (WSL), part of the MuJoCo build | Convex hulls in the port | Dev only | Qhull licence. VERIFY |
| DEP-34 | tinyobjloader | Dev (WSL), part of the MuJoCo build | OBJ loading in the port | Dev only | MIT. VERIFY |
| DEP-35 | tinyxml2 | Dev (WSL), part of the MuJoCo build | MJCF XML parsing in the port | Dev only | zlib licence. VERIFY |
| DEP-36 | qemu-system-arm (QEMU 8.2.2, machine `virt`) | Host (WSL Ubuntu-24.04) | The aarch64le guest | Optional | GPL-2.0 (a tool we run; not linked or redistributed) |
| DEP-37 | QNX SDP components used beyond the base: `slog2` (logging), `io-sock`, `devs-vtnet_mmio` (aarch64 RAM image, D-139) | QNX | Logging on the real-time processes; the aarch64 guest network | Yes, for the QNX build | QNX non-commercial licence (inside DEP-01). Not third-party |
| DEP-38 | QNX target BSP for QEMU `virt` (`com.qnx.qnx800.target.qemuvirt`, 137 KB) | QNX | The aarch64le guest | Optional | QNX licence (inside DEP-01). The Raspberry Pi 5 BSP (25.5 MB) is not installed |

"Tool" licences (GPL for QEMU, make, git) do not affect our code's licence: we run them; we do not link or ship them.

---

# 2. QNX side

## 2.1 What we use from the SDP

| Component | Used for | Headers (VERIFY names in SDP 8.0) |
| --- | --- | --- |
| C library | Everything | `<stdlib.h>`, `<string.h>`, `<stdio.h>`, `<errno.h>`, … |
| Maths library | Kinematics, geometry | `<math.h>` |
| Message passing | All inter-process calls | `<sys/neutrino.h>` |
| Dispatch and resource-manager library | `/world`, `/dev/arm0` | `<sys/dispatch.h>`, `<sys/iofunc.h>`, `<sys/resmgr.h>` |
| Timers and clocks | The 1 kHz loop | `<time.h>`, `<sys/neutrino.h>` |
| Shared memory | The scene block | `<sys/mman.h>`, `<fcntl.h>` |
| Threads | Thread pools; the loop thread | `<pthread.h>` |
| Sockets | Bridge to the plant; coprocessor client | `<sys/socket.h>`, `<netinet/in.h>` |
| Process management | Supervision and restart | `<spawn.h>`, `<sys/wait.h>`, `<sys/procmgr.h>` |
| Scheduling | Priorities | `<sched.h>` |
| Device control | The command codes of the arm driver's `devctl` | `<devctl.h>` (already on the include allowlist, 788a68e) |
| Polling | `eyes` sockwait: waiting on a socket with a timeout (L8 draft) | `<sys/poll.h>`: POSIX `poll()`. Approved by the coordinator; L9 adds it to the allowlist |
| Tracing (if used) | Kernel event trace | `<sys/trace.h>` |
| Security policy tools (if used) | Restricting attach and connect | Build-time tools in the SDP |

## 2.2 What we deliberately write ourselves

| Would normally be a library | Ours | Roughly |
| --- | --- | --- |
| Linear algebra for 7-joint kinematics | Fixed-size 3×3, 4×4, 6×7 routines | 300 lines |
| Inverse kinematics | Damped least squares | 200 lines |
| Collision checks | Capsules and boxes | 300 lines |
| Path planning | Straight line, then a simple sampling planner | 300 lines |
| Trajectory timing | Trapezoidal or cubic profiles | 150 lines |
| Point-cloud processing | Plane fit, voxel grid, clustering, primitive fit | 600 lines |
| Tracking | Nearest-neighbour with a small filter | 250 lines |
| JSON for the coprocessor protocol | A tiny reader for a fixed schema | 150 lines |
| HTTP | Not on QNX. The coprocessor protocol is line-based over a socket to a host process, which does any HTTP | — |
| Logging | Fixed-size ring and append-only text | 100 lines |
| Configuration parsing | A line-based `key value` reader | 80 lines |

**Why this is a feature, not a burden:** the claim "no third-party code on the QNX side" is one a judge can verify by listing `qnx/`.

## 2.3 What is forbidden on the QNX side

| Forbidden | Even though | Because |
| --- | --- | --- |
| Robot middleware or motion-planning frameworks | They exist and work | The claim; build risk; size |
| A linear-algebra library | It would be faster to write against | Build risk; the sizes are tiny and fixed |
| A point-cloud or vision library | Same | Same |
| A JSON, HTTP or TLS library | Convenient | Not needed; keeps the network surface tiny |
| C++ and its standard library | Familiar | C11 only (`constraints.md`) |
| Anything fetched at build time | — | A judge's build must not need the network beyond the SDP |
| Code pasted from another project | "It is only one function" | Licence and provenance; if truly needed, the user decides and it is recorded here with its licence |

---

# 3. Host side

## 3.1 Python environment

```
# host/requirements.txt — pinned 2026-12-08 from pip freeze on Python 3.12.10
mujoco==4.1.0
numpy==2.5.5
PyYAML==6.0.4
Pillow==13.0.0
```

```
# host/requirements-dev.txt
-r requirements.txt
pytest==9.2.0
```

| Rule | Detail |
| --- | --- |
| Virtual environment | `python -m venv .venv`; never the system Python |
| Pinning | Exact versions (`==`), written the day of install from `pip freeze`, limited to what we import |
| Hashes | Optional; nice to have |
| No compiled extensions of our own | Pure Python on the host |
| Python version | 3.10 or newer. Used: 3.12.10 (the shared `.venv` in the main folder) |

## 3.2 Per-dependency notes

### DEP-05 MuJoCo

| Item | Note |
| --- | --- |
| Why this one | Free, open, accurate contact physics, built-in offscreen colour and depth rendering, good arm models available |
| Used for | Stepping physics at 1 kHz; rendering the camera; ground truth for tests |
| Risk | Offscreen rendering on Windows needs a working graphics context (U-14, experiment C) |
| Fallback | Run the plant on native Ubuntu; or compute depth from geometry without rendering |
| Not used on | The QNX side. QNX never links it or knows it exists |
| In the video | Not named; "a physics simulation" |

### DEP-06 NumPy

Arrays for frames and test maths. No alternative needed.

### DEP-07 PyYAML

Reads scene and move-set files. Use the safe loader only. Could be replaced by JSON if a dependency must go.

### DEP-08 Pillow

Writes PNG frames for replay and screenshots. Could be replaced by the simulator's own image writing or a 30-line PNG writer using `zlib` from the standard library.

### DEP-13 HTTP client

Prefer `urllib.request` from the standard library: one fewer dependency. Use `requests` only if streaming or retries become painful, and then pin it.

Note (D-98): the standard library was chosen for both hosted providers: the Gemini API for vision and the Claude Messages API for language. No HTTP package is added.

### DEP-20 Node.js (cloud mirror writer only)

| Item | Note |
| --- | --- |
| Why this one | The cloud mirror (D-101) is user-directed, and its writer is a small host program in `host/cloud/` |
| Rule | Built-in modules only. No npm package, no `node_modules`, no `package.json` dependency list. A package needs its own row here first |
| Used for | Copying `/world` state one way to Firestore (no Storage bucket, D-112). It never reads anything back into the tree |
| Not used on | QNX, the plant, the coprocessor, or the local dashboard. `make start` does not need it |
| Version | 20 or newer. Record the exact version in section 10 on the day it is first run |
| Fallback | The Python standard library can do the same job if Node is unavailable |

### DEP-21 Firebase JavaScript SDK (hosted dashboard only)

| Item | Note |
| --- | --- |
| Why this one | Sign-in and the read-only view of the mirror in the hosted page (D-101) |
| Where | One `import` from the gstatic CDN in the hosted page. Never in `host/dashboard/`: the local dashboard stays plain HTML, CSS and JavaScript |
| Pin | Version 13.4.0. The import URL in `host/cloud/web/cloud.js` on lane/L18 names it exactly (`https://www.gstatic.com/firebasejs/13.4.0/`). Change it on purpose, and record the change in section 10 |
| Network | The hosted page needs the network by design. The local dashboard and `make start` do not |
| Conflict | constraints.md section 2 says "No framework or build step for the dashboard". The user must amend that row (D-101) |
| Risk | A CDN script runs with the page's rights. Keep the hosted page display-only, and put no secret in it. The Firebase web configuration is public by design; access is enforced by sign-in and security rules |

### DEP-22 ffmpeg (optional camera source only)

| Item | Note |
| --- | --- |
| Why this one | It captures from a webcam and writes JPEG, which is all the observe-only camera segment needs (D-104). `host/camera/sources.py` runs it as a subprocess to read a DirectShow webcam as an MJPEG pipe and to list device names |
| Rule | An external program on the user's PATH, started by `host/camera/` only when the real camera is chosen. Not linked, not shipped, not required |
| Not needed by | The plant, replay mode, the tests, or `make start` |
| Licence | The installed build is Gyan "full" 9.0.2, configured with `--enable-gpl --enable-version3`, so GPL-3.0 (VERIFY: read it on the build's page and record it in section 10; the build details are from L19). We run it as a separate program and never link or ship it. VERIFY that this keeps its licence out of this repository (Apache-2.0) |
| Privacy | Frames show a real desk. In hosted mode they go to a cloud model (D-104) |
| Fallback | Recorded frames from an earlier run, or another capture tool that writes JPEG |


### DEP-23 Java (optional, cloud emulator rehearsals only)

| Item | Note |
| --- | --- |
| Why this one | The Firestore emulator is a Java program. L18's rehearsals of the mirror and the hosted page run against it instead of the real database (D-101) |
| Rule | Version 21 or newer; the harness refuses an older one. `WFS_EMU_JAVA` names the `java` binary; `WFS_EMU_JAR` names the emulator jar if it is not in the harness's default cache folder (`tests/cloud/emu/harness.mjs` on lane/L18) |
| Not used on | QNX, the plant, the coprocessor or the local dashboard. `make start` and `make test-host` do not need it. Whether other files in `tests/cloud/` need it was not checked |
| Licence | Depends on the distribution of Java and on the emulator jar: VERIFY both before anyone installs them. Nothing is installed or shipped by this change |
| Fallback | Skip the rehearsals in `tests/cloud/emu/`. No other row in this file uses Java |

---

# 4. Models and services

Detail and selection are in `models.md`. From a dependency point of view:

| Item | Policy |
| --- | --- |
| Are any required? | No. Replay mode uses committed caches |
| Where are they called from? | Only the host-side coprocessor. The QNX side speaks a small line protocol to it |
| Keys | In `.env` on the host, or read by reference from a local file at run time and never copied (D-103). Never in the repository, never on the QNX image (`env.template.md`) |
| Free tiers | Limits change. Check the provider's page on the day; do not design around a remembered quota |
| Model licences | Each model's licence is read and recorded in `models.md` before its output is cached and committed |
| In the video | No model or provider is named or shown |
| If a provider is down on recording day | Replay |

## 4.1 Local runtime (DEP-14)

Only if local mode is used. The laptop's graphics card has 6 GB of memory, which limits model size (`models.md`). The runtime is a host tool; it is not redistributed. Record its name, version and licence here when chosen:

| Runtime | Version | Licence | Model | Model licence | Date |
| --- | --- | --- | --- | --- | --- |
| | | | | | |

---

# 5. Build and development tools

| Tool | Version policy | Notes |
| --- | --- | --- |
| QNX SDP 8.0 | The current 8.0 release at install; record the exact build | Installed through the vendor's software centre with a free non-commercial licence. The licence is per person; a judge needs their own |
| `qcc` | From the SDP | Target `x86_64`; `aarch64le` build kept working if cheap |
| `mkqnximage` | From the SDP | Builds the QEMU image. VERIFY options for adding our binaries and users |
| QEMU | A recent release; record the version | Hardware virtualisation on if available (U-05). On Windows this may mean running under a Linux subsystem; decide on day one |
| GNU make | Any 4.x | |
| Git | Any recent | |
| Host C compiler | Any C11 compiler | Only for unit tests of pure-C modules off-target |
| Mermaid renderer | Any | Dev only |

## 5.1 The development host

| Item | Value |
| --- | --- |
| Machine | The user's Windows laptop |
| Options for the SDP host | Windows directly, a Linux subsystem, or native Ubuntu. VERIFY which hosts SDP 8.0 supports and which gives working QEMU acceleration |
| Decision | Made on day one from experiments B and C; recorded in `decisions.md` |

---

# 6. AI coding tools

These are not dependencies of WorldFS: nothing in the built product needs them. They are listed because the submission discloses AI assistance.

| Tool | Role | Leaves anything in the repository? |
| --- | --- | --- |
| A coding agent using three model tiers (see `CLAUDE.md` section 5.1) | Planning, implementation, review | Code it wrote, reviewed by a different tier; `CLAUDE.md`; these docs |
| The skills and servers listed as installed in `CLAUDE.md` section 7 | Design, diagrams, memory, browser checks, token saving | Nothing required at run time |

**Rule:** no tool may add a runtime dependency as a side effect (a generated config, a telemetry snippet, a package). If one does, remove it.

---

# 7. Licence compatibility

Our licence is MIT (D-126; this replaces D-25).

| Dependency licence | Can we depend on it? | Can we vendor it? |
| --- | --- | --- |
| Apache-2.0, MIT, BSD, ISC, PSF, HPND | Yes | Yes, with notice |
| LGPL | As a separately installed host package, yes | Avoid |
| GPL | As a tool we run (QEMU, make, git), yes | No |
| AGPL | No | No |
| "Research only", "non-commercial" (other than the QNX SDP itself) | No for anything shipped or cached into the repository | No |
| No licence stated | No | No |

The QNX SDP is used under its own non-commercial terms; nothing from it is redistributed in our repository. **VERIFY** that the built image or binaries are not committed if the licence forbids redistribution; commit sources and build scripts only.

## 7.1 `NOTICE` and credits

- `LICENSE`: MIT text.
- `NOTICE`: our name and year; a list of vendored third-party items, each with its licence.
- README "Credits": the simulator, the arm model's source, any model used for labels. Text only.

---

# 8. Reproducibility

| Goal | How |
| --- | --- |
| A judge can build | README lists the SDP version, how to source its environment, and `make start` |
| A judge can run without keys | Replay is the default mode |
| A judge can run without a GPU | Replay; the plant renders on CPU if needed. VERIFY software rendering works |
| Same results on rerun | Fixed seeds; lock-step plant in tests (D-28) |
| No network at run time | After `pip install` and the arm model fetch, nothing is downloaded |
| Versions known | `make versions` prints SDP build, QEMU, Python, package versions, commit |

## 8.1 `make versions`

Prints, and writes to `results/versions.txt`:

```
commit        <hash>
qnx sdp       <build>          (VERIFY IN QNX 8.0: how to query)
qcc           <version>
qemu          <version>
python        <version>
mujoco        <version>
numpy         <version>
host os       <name and version>
host cpu      <model>, <cores>
kvm/accel     <on|off>
```

---

# 9. Supply-chain hygiene

| Practice | Detail |
| --- | --- |
| Install only from the official package index and the vendor's own sites | No mirrors, no random archives |
| Check the package name twice | Typosquatting is real |
| Pin | Section 3.1 |
| No install scripts piped from the network into a shell | Download, read, then run |
| No new dependency on the last two days | 2026-12-14 and 12-15 are freeze days |
| Secrets never in dependencies' config files that get committed | `env.template.md` |
| The pre-commit hook scans for keys | `constraints.md` |

---

# 10. Dependency log

Add a row whenever something is installed, upgraded or removed.

| Date | Dependency | Version | Action | Approved by | Why | Licence checked |
| --- | --- | --- | --- | --- | --- | --- |
| 2026-12-09 | Node.js (DEP-20) | not yet recorded | Approved; not installed by this change | The user, by directive 2026-12-09 | Cloud mirror writer (D-101) | Not yet |
| 2026-12-09 | Firebase JavaScript SDK (DEP-21) | 13.4.0 (pinned in the L18 hosted page) | Approved; not added by this change | The user, by directive 2026-12-09 | Hosted dashboard sign-in and read (D-101) | Not yet |
| 2026-12-09 | ffmpeg (DEP-22) | Gyan "full" 9.0.2 (reported by L19) | Approved; not installed by this change | The user, by the yes to the camera segment (D-104) | Optional real-camera source | Not yet |
| 2026-12-09 | Java (DEP-23) | not yet recorded | Not installed or approved by this change; L18's emulator rehearsals need 21 or newer | Needs the user's yes before installation | Optional Firestore emulator rehearsals (L18) | Not yet |
| 2026-12-09 | Node.js (DEP-20) | v24.18.1 (read on the machine) | Recorded; not changed by this note | The user, by directive 2026-12-09 | Cloud mirror writer | VERIFY |
| 2026-12-09 | Java on PATH (DEP-23) | openjdk 17.0.21 (read on the machine) | Recorded. Below the 21 that DEP-23 needs; a 21 binary is needed for `WFS_EMU_JAVA`, not verified | The user | Emulator rehearsals | Not checked |
| 2026-12-09 | Blender (DEP-24) | 5.2 | Recorded | Not recorded in the brief | Headless asset scripts | VERIFY |
| 2026-12-09 | Google Chrome (DEP-25) | 158.0.8127.109 | Recorded | Not recorded in the brief | Headless screenshots | VERIFY |
| 2026-12-09 | firebase-tools (DEP-26) | 15.36.0 | Recorded (global npm install) | Not recorded in the brief | Emulator and project commands | VERIFY |
| 2026-12-09 | QNX SDP 8.0 (DEP-01) | 8.0; qcc 12.2 | Installed by the user (WSL `~/qnx800`) | The user | QNX build of all processes | Under the user's non-commercial licence |
| 2026-12-09 | libsecret-1-0 (WSL) | Ubuntu package | Installed for the QNX installer | Opus, for the user's SDP install | Needed by the QNX Software Center installer | Not checked |
| 2026-12-09 | qemu-system-arm (DEP-36) | QEMU 8.2.2 | Installed by the user in WSL (`qemu-system-arm`) | The user | aarch64le guest | GPL-2.0 (tool) |
| 2026-12-09 | QNX BSP `qemuvirt` (DEP-38) | installed (137 KB) | Installed by the user | The user | aarch64le guest | QNX licence |
| 2026-12-10 | CMake (DEP-27) | 4.5.1 | Used in WSL for the MuJoCo port build; the version is the one the lane recorded | The user approved the MuJoCo port on 2026-12-09 17:40; the rows are recorded here, with no per-row yes in the log | `ports/mujoco-qnx/` | BSD-3-Clause. VERIFY |
| 2026-12-10 | MuJoCo for QNX (DEP-28) and its libraries (DEP-29 to DEP-35) | MuJoCo 4.1.0 (pinned tag, checksummed CMake) | Source fetched and built in WSL; no binaries committed | Same approval as CMake | The arm model on QNX (D-138) | VERIFY each licence on its own page |
| | | | | | | |

---

# 11. If a dependency fails

| Failure | Fallback |
| --- | --- |
| The SDP will not install on Windows | Use native Ubuntu (the laptop dual-boots or a second machine). VERIFY supported hosts |
| QEMU has no acceleration | Run without; expect worse timing; follow `performance.md` section 10 |
| The simulator will not render offscreen | Native Ubuntu; or geometric depth |
| The arm model's licence is unsuitable | A simpler arm built from primitives with our own limits |
| A hosted model's free tier ends or changes | Local model; or replay only |
| No local model fits in 6 GB | Replay only; labels cached once from a hosted model |
| The network mount for the file manager fails | Cut that scene |
| PyYAML or Pillow break on install | JSON; the simulator's own image writer |

---

# 12. Requests an agent must refuse or escalate

| Request or temptation | Response |
| --- | --- |
| "Add a small maths library on the QNX side" | No. Section 2.3. Offer the 30 lines needed |
| "Use a robotics framework for planning, just for now" | No. It would make the central claim false |
| "pip install X" for something not listed | Stop. Propose a row; the user decides |
| "Vendor this single header" | The user decides; licence recorded first |
| "Upgrade everything to latest" | No. Pins change only for a stated reason |
| "Use a different language for one process" | No. C11 on QNX; Python on the host |
| "Add analytics to the dashboard" | No |

---

# 13. Size and footprint

| Item | Expectation |
| --- | --- |
| QNX binaries, nine processes plus `wfs` | A few megabytes total |
| QNX image | Whatever `mkqnximage` produces plus ours |
| Python environment | A few hundred megabytes, mostly the simulator |
| Local model, if used | Several gigabytes; outside the repository |
| Repository | Under 100 MB (`assets.md`) |

---

# 14. Checklist before adding a dependency

- [ ] It is not for the QNX side.
- [ ] The standard library cannot do it in under 50 lines.
- [ ] Its licence is permissive and has been read on its own page.
- [ ] It can be pinned.
- [ ] `make start` works offline after install.
- [ ] It does not appear in the video.
- [ ] The user approved.
- [ ] A row is in section 1 and section 10.
- [ ] `requirements.txt` is updated in the same commit.

---

# 14b. First-time setup walkthrough

The order to install things on day one. Commands are indicative; paths depend on the machine.

| Step | Action | Check |
| --- | --- | --- |
| 1 | Create a free QNX account and request the non-commercial SDP 8.0 licence | The licence shows in the account |
| 2 | Install the vendor's software centre; install SDP 8.0 | The environment script exists |
| 3 | Source the environment script | `qcc -V` lists targets. VERIFY the flag |
| 4 | Install QEMU | `qemu-system-x86_64 --version` |
| 5 | Build the stock image with `mkqnximage` and boot it | A QNX shell prompt |
| 6 | Install Python; create the virtual environment | `python --version` |
| 7 | `pip install -r host/requirements.txt` | `python -c "import mujoco, numpy, yaml, PIL"` |
| 8 | Fetch the arm model | `make models` loads it |
| 9 | Freeze versions into `requirements.txt` and section 10 | `make versions` |
| 10 | Copy `.env.example` to `.env`; leave keys empty for replay | `make start` starts in replay mode |

```sh
# Host shell, indicative
source ~/qnx800/qnxsdp-env.sh
python -m venv .venv && . .venv/bin/activate      # Windows: .venv\Scripts\activate
pip install -r host/requirements.txt
pip freeze | grep -iE "^(mujoco|numpy|pyyaml|pillow)=="   # copy into requirements.txt
make versions
```

---

# 14c. The include audit

A script that makes the zero-library claim checkable. It runs in the pre-commit hook and in `make test`.

```sh
#!/bin/sh
# tools/check_includes.sh — fail if qnx/ includes anything not allowed.
# Allowed: our own headers ("..."), and system headers on the list below.
ALLOWED='^(assert|ctype|errno|fcntl|float|inttypes|limits|math|pthread|sched|signal|spawn|stdarg|stdatomic|stdbool|stddef|stdint|stdio|stdlib|string|time|unistd|dirent|arpa/inet|netinet/in|netinet/tcp|sys/dispatch|sys/iofunc|sys/iomsg|sys/mman|sys/neutrino|sys/netmgr|sys/procmgr|sys/resmgr|sys/siginfo|sys/socket|sys/stat|sys/syspage|sys/trace|sys/types|sys/wait)\.h$'
bad=$(grep -rhoE '#include[[:space:]]*<[^>]+>' qnx/ \
      | sed -E 's/#include[[:space:]]*<([^>]+)>/\1/' \
      | sort -u | grep -vE "$ALLOWED")
if [ -n "$bad" ]; then
  echo "Headers not on the allowed list:"; echo "$bad"
  echo "If one ships with QNX SDP 8.0, add it to the list in this script and to docs/dependencies.md 2.1."
  exit 1
fi
```

The list of allowed headers is a starting guess; **VERIFY** each against the SDP and extend it deliberately. Adding a header to the list is a reviewed change.

---

# 14d. Build file sketch

How dependencies meet the build. A sketch; the real `Makefile` follows `technical-doc.md`.

```make
# Makefile (top level) — sketch
QCC      ?= qcc
QTARGET  ?= gcc_ntox86_64          # VERIFY IN QNX 8.0: target name
CFLAGS   := -V$(QTARGET) -std=c11 -Wall -Wextra -Werror -O2 -g -Iqnx/common
LDLIBS   := -lm                    # plus resource-manager libs. VERIFY names

PROCS := tree referee plan ctrl armdrv safety scene eyes ask
BINS  := $(addprefix build/wfs-,$(PROCS)) build/wfs

all: $(BINS)

build/wfs-%: $(wildcard qnx/%/*.c) $(wildcard qnx/common/*.c)
	@mkdir -p build
	$(QCC) $(CFLAGS) -o $@ $^ $(LDLIBS)

image: all
	tools/mkimage.sh               # wraps mkqnximage; adds our binaries and users

start: image
	tools/run_all.sh              # boots QEMU, starts the plant, replay mode

test: all
	tools/check_includes.sh
	tools/run_tests.sh

versions:
	tools/versions.sh | tee results/versions.txt

.PHONY: all image start test versions
```

No step downloads anything. No step needs a key.

---

# 14e. Worked example: a tempting dependency

**Situation.** Day three. Plane fitting in `wfs-eyes` needs the smallest eigenvector of a 3×3 symmetric matrix. Sonnet proposes adding a small linear-algebra library.

1. **Side?** QNX. The policy says no.
2. **How much code is the alternative?** A closed-form or Jacobi solver for a 3×3 symmetric matrix is about 60 lines, well understood.
3. **Risk of writing it?** Low: it can be unit-tested on the host against NumPy with a thousand random matrices.
4. **Decision.** Write it in `qnx/common/mat3.c`. Add `tests/unit/test_mat3.c` and a host comparison script.
5. **Record.** Nothing in this file changes, which is the point.

**The general lesson:** on the QNX side the matrices are tiny and fixed-size. A library's value is generality we do not need.

---

# 15. Instructions for AI agents

- Never add an `#include` under `qnx/` for a header that does not ship in QNX SDP 8.0 or live in our own tree.
- Never run a package install for something not listed in section 1. Propose it first.
- When you install a listed package, record the exact version in section 3.1 and section 10.
- If a QNX header or function you expected is missing, do not substitute a Linux one. Add a `// VERIFY IN QNX 8.0:` marker, check the documentation, and report.
- Do not commit anything from the SDP, a built image, a model weight file, or a virtual environment.
- Dependency bookkeeping is Haiku work. Choosing or replacing a dependency is an Opus plan and a user decision.
- If a licence is unclear, treat it as "no" until the user says otherwise.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `constraints.md` | The zero-library rule and the C11 rule |
| `assets.md` | Licences of models and media |
| `models.md` | Which AI models, their licences and limits |
| `env.template.md` | Keys and settings the optional services need |
| `decisions.md` | D-14, D-21, D-25, D-26 |
| `technical-doc.md` | Where each SDP facility is used |
| `performance.md` | QEMU and host settings that affect timing |
| `competition-rules.md` | Licence and disclosure rules |
