# WorldFS — Architecture

| Field | Value |
| --- | --- |
| Document | `docs/architecture.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Design only; nothing built |
| Owner / authority | The user. `technical-doc.md` holds the detail; this file holds the map and the rules about what may depend on what |
| Edit policy | Keep in sync. A change to a boundary here needs a decision record |
| Related | `technical-doc.md`, `flow.md`, `constraints.md`, `filesystem-spec.md`, `performance.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS is nine processes on QNX plus three programs on a laptop. Code is written by different AI models in different sessions. Without a map and firm rules about boundaries:

- A helper function quietly makes the control loop depend on the vision code.
- Two processes each believe they own the same data.
- A new feature is bolted onto whichever process the agent happened to have open.
- Nobody can say which process a judge should look at for a given claim.

## 0.2 How to use it

- Before touching more than one module, read sections 3, 4 and 6.
- Before adding a feature, read section 11 (extension points) to find where it belongs.
- If you find yourself wanting to break a rule in section 6, stop: it is an architecture decision, not a coding one.

---

# 1. Architectural principles

| # | Principle | Meaning | Why |
| --- | --- | --- | --- |
| P1 | One process, one job | Each `wfs-*` process has a single responsibility stated in one sentence | A crash, a restart or a review concerns one thing |
| P2 | Fast never waits for slow | Nothing in the control path blocks on anything with a lower priority or an unbounded time | The real-time claim |
| P3 | One writer per piece of state | Every piece of data has exactly one process that may change it | No locks, no disagreement |
| P4 | Messages across, functions within | Processes talk by QNX messages and pulses. Inside a process, plain function calls | The OS enforces the boundary |
| P5 | Pure logic is separable | Algorithms live in files with no OS calls | They test on the host in milliseconds |
| P6 | Layers do not trust the layer above | The driver checks limits even though the planner already did | A bug in one layer must not reach the motors |
| P7 | The hardware is behind a device | The QNX side sees `/dev/arm0` and a frame stream, never the simulator | Swapping simulation for hardware changes one back end |
| P8 | Fail visible, fail safe | A dead part shows as stale or unhealthy; the arm holds or stops | No silent wrong behaviour |
| P9 | QNX mechanisms first | Where QNX provides the mechanism, use it | The judging criteria; less code of our own |
| P10 | Works with no network | The product runs in replay mode with nothing reachable | Judges; robustness |

---

# 2. Stack

| Layer | Technology | Runs where | Ships to a customer? |
| --- | --- | --- | --- |
| Operating system | QNX SDP 8.0 | QEMU x86_64 (walkthrough); aarch64 possible | Yes (commercial licence needed) |
| WorldFS processes | C11, `qcc`, QNX libraries only | QNX | Yes |
| Filesystem interface | QNX resource manager framework | QNX | Yes |
| Inter-process calls | QNX messages, pulses, shared memory | QNX | Yes |
| Supervision | QNX High Availability Manager | QNX | Yes |
| Privilege control | QNX security policy | QNX | Yes |
| Helper | POSIX shell script | QNX | Yes |
| Simulated world | Python, MuJoCo | Laptop host | No. Replaced by a real arm and camera |
| Vision coprocessor | Python; open-weights detector or hosted API | Laptop host (or any GPU box) | Yes, as an optional companion |
| Dashboard | HTML, CSS, JavaScript, no framework | Any browser | Optional |
| Build | GNU make, QNX recursive makefiles, `mkqnximage` | Laptop host | No |
| Tests | Shell, Python, C | Host and QNX | No |

---

# 3. Component map

```mermaid
flowchart LR
    subgraph USER[Any program on QNX]
        SH[shell / script / file manager / wfs-ask]
    end

    subgraph QNX[QNX 8.0 target]
        TREE[wfs-tree<br/>serves /world]
        REF[wfs-referee<br/>physics and rules]
        PLAN[wfs-plan<br/>grasp, path, timing]
        CTRL[wfs-ctrl<br/>1 kHz loop]
        DRV[wfs-armdrv<br/>serves /dev/arm0]
        SAFE[wfs-safety<br/>limits, heartbeat, stop]
        SCENE[wfs-scene<br/>tracker, world model]
        EYES[wfs-eyes<br/>depth geometry]
        SHM[(shared scene<br/>block)]
        HAM[QNX HAM]
    end

    subgraph HOST[Laptop host]
        PLANT[MuJoCo plant<br/>arm, objects, camera]
        COP[Vision coprocessor]
        DASH[Dashboard]
    end

    SH -- file operations --> TREE
    TREE -- judge --> REF
    TREE -- plan --> PLAN
    TREE -- execute --> CTRL
    CTRL -- read/write --> DRV
    CTRL -. heartbeat pulse .-> SAFE
    SAFE -- brake --> DRV
    DRV <-- UDP 1 kHz --> PLANT
    PLANT -- frames TCP --> EYES
    EYES <-- HTTP --> COP
    EYES -- clusters --> SCENE
    SCENE -- writes --> SHM
    SHM -. read .-> TREE
    SHM -. read .-> REF
    SHM -. read .-> PLAN
    SHM -. read .-> SAFE
    HAM -. restarts .-> EYES
    HAM -. restarts .-> SCENE
    HAM -. restarts .-> PLAN
    TREE -- read-only TCP --> DASH
```

Reading the map:

- **Left to right** is a request becoming motion.
- **Right to left along the bottom** is perception becoming the tree.
- The **shared scene block** is the only shared data. One writer, many readers.
- `wfs-safety` sits beside the control path, not in it.

---

# 4. Module responsibilities

| Module | Owns | Reads | Writes | Must not |
| --- | --- | --- | --- | --- |
| `wfs-tree` | The `/world` namespace; open file state; the move queue; the audit log; control files | Shared scene; caller credentials | Audit log; name-table changes (via `wfs-scene`); replies to clients | Decide physics. Touch `/dev/arm0`. Block a thread indefinitely |
| `wfs-referee` | The 15 checks; the rule table; refusal sentences | Shared scene; `class_properties.csv`; rules file | Nothing persistent | Move anything. Take longer than its budget |
| `wfs-plan` | Grasp candidates; kinematics; collision model; trajectories (in a shared buffer) | Shared scene | The trajectory buffer | Command the arm. Outlive its time budget silently |
| `wfs-ctrl` | The active trajectory; the tick counter; the timing ring buffer | `/dev/arm0` state; trajectory buffer | `/dev/arm0` commands; heartbeat pulses; done pulses | Allocate, lock, log, or wait on anything slower |
| `wfs-armdrv` | `/dev/arm0`; command limits; the link to plant or servos | — | The link | Accept an out-of-limit command. Trust the sender |
| `wfs-safety` | The stop latch; limit and workspace checks; heartbeat supervision | `/dev/arm0` state; shared scene (zones, intruder blob) | Brake commands via the driver | Depend on anything of lower priority |
| `wfs-scene` | Object identities; the name table; support relations; **the shared scene block** | Clusters from `wfs-eyes`; hold notifications from `wfs-ctrl` | Shared scene; name table file | Be bypassed: nobody else writes the scene |
| `wfs-eyes` | Frame intake; point clouds; clusters and fitted shapes; coprocessor answers cache | The frame stream; the coprocessor | Cluster lists to `wfs-scene`; thumbnails | Block geometry on a model call. Pass unsanitised labels |
| `wfs-ask` | A conversation with a language model | `ls` output | Shell commands, as the invoking user | Hold any extra privilege |
| `common/` | Shared headers and small pure helpers | — | — | Include from any process folder |
| Plant (host) | The pretend physics and camera | Arm commands | Arm state; frames | Know anything about WorldFS's logic |
| Coprocessor (host) | Model inference | Image crops | Labels and hints | Find objects; decide positions |
| Dashboard (host) | Display | A read-only feed | Nothing | Send any command |

---

# 5. Data and state

## 5.1 State ownership

| State | Owner (only writer) | Readers | Where it lives | Survives a restart of the owner? |
| --- | --- | --- | --- | --- |
| Object identities, poses, shapes, states | `wfs-scene` | All | Shared memory | Rebuilt from frames; names from the name table |
| Name table (names, owners, modes) | `wfs-scene` | `wfs-tree` via shared scene | Text file | Yes |
| Places and zones | `wfs-scene` | All | Shared memory; scene config file | Yes (config) |
| Move queue | `wfs-tree` | — | Process memory | No. Queued callers get an error and retry |
| Open file state | `wfs-tree` | — | Process memory | No. Clients see errors and reopen |
| Audit log | `wfs-tree` | Anyone with read permission | Text file | Yes |
| Rule table | `wfs-referee` | — | Parsed from the rules file | Yes (re-read) |
| Active trajectory | `wfs-plan` writes; `wfs-ctrl` reads | — | Shared trajectory buffer | No. The move fails safely |
| Tick counter, timing statistics | `wfs-ctrl` | `wfs-tree` (for `.wfs/timing`) | Shared read-only block | No |
| Stop latch | `wfs-safety` | All | Process memory, mirrored read-only | Starts latched (stopped) |
| Joint limits, gains, thresholds | Compile-time `config.h` | All | Code | — |
| Coprocessor answers | `wfs-eyes` | — | Memory cache; recordings on the host | Rebuilt |

## 5.2 Data sizes (approximate)

| Item | Size | Rate |
| --- | --- | --- |
| One object record | about 260 bytes | — |
| Shared scene block | under 24 KB | Rewritten at 15 Hz |
| Arm state record | about 200 bytes | 1 kHz |
| Arm command record | about 80 bytes | 1 kHz |
| Trajectory, 10 s | about 600 KB (7 joints, position, velocity, acceleration, 10,000 samples) | Per move |
| Colour frame, compressed | 30 to 60 KB | 15 Hz |
| Depth frame, compressed | 60 to 120 KB | 15 Hz |
| Audit log line | about 150 bytes | Per write request |

---

# 6. Dependency rules

## 6.1 What may call what

A tick means "may send a request to". Blank means forbidden.

| From ↓ / To → | tree | referee | plan | ctrl | armdrv | safety | scene | eyes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| **tree** | — | ✔ | ✔ | ✔ | | ✔ (stop only) | ✔ (verify, rename) | |
| **referee** | | — | | | | | | |
| **plan** | | | — | | | | | |
| **ctrl** | pulse only | | | — | ✔ | pulse only | ✔ (hold notify, non-blocking) | |
| **armdrv** | | | | | — | | | |
| **safety** | | | | | ✔ (brake) | — | | |
| **scene** | | | | | | | — | |
| **eyes** | | | | | | | ✔ | — |

Everyone may read the shared scene block.

## 6.2 The rules behind the table

| Rule | Why |
| --- | --- |
| `referee` and `plan` call nobody | They are pure services. They can be restarted or replaced freely |
| Nothing calls `eyes` | Perception pushes; it is never pulled. A slow model call can never hold up a caller |
| Only `ctrl` and `safety` talk to `armdrv` | One door, two keys. Enforced by the security policy |
| `ctrl` sends only pulses upward | A pulse never blocks the sender |
| `tree` never touches `armdrv` | The interface layer must not be able to move the arm directly |
| `scene` is the only writer of the scene | One writer |
| `common/` includes nothing from a process folder | No cycles |
| Host programs never appear in a `qnx/` include path | The target must build alone |

## 6.3 Include rules (source level)

```
qnx/<process>/*.c   may include   qnx/common/*.h  and  its own headers
qnx/common/*        may include   only the C library and QNX headers
(pure) files        may include   only <math.h>, <stdint.h>, <string.h>, <stdbool.h>, common/math3d.h, common/config.h
```

A contract test checks the `(pure)` rule by compiling those files with the host compiler and no QNX headers on the path.

---

# 7. Fixed processing order

The order of a move is fixed (also in `constraints.md` 3.1).

| Step | Process | Why here |
| --- | --- | --- |
| 1 Resolve | tree | Nothing else makes sense without valid nodes |
| 2 Permission | tree | Cheapest refusal; needs only credentials |
| 3 Mode, existence, freshness, availability, rules | referee | Cheap, and they make later checks meaningful (no point checking physics on stale data) |
| 4 Payload, graspable, clear to lift | referee | About the object alone |
| 5 Capacity, load, fit, stability | referee | About the destination; produces the placement pose that planning needs |
| 6 Reach, path | plan | Most expensive; needs the placement pose |
| 7 Queue | tree | Only fully approved, fully planned requests wait for the arm |
| 8 Execute | ctrl, safety | |
| 9 Verify | scene | Approval was a prediction |
| 10 Reply, log | tree | The caller hears the truth |

**Why planning happens before queueing:** a request that cannot be planned should fail at once, not after waiting behind three others.

**Known consequence:** a plan made while another move is queued ahead may be stale by the time it runs. So step 8 begins with a quick re-check of freshness and collision against the current scene, and re-plans once if needed.

---

# 8. Runtime and deployment views

## 8.1 What runs when

| Trigger | Runs | Cost (target) |
| --- | --- | --- |
| Timer pulse, every 1 ms | `ctrl` loop body; `safety` checks | Under 100 microseconds each |
| Frame arrives, every 67 ms | `eyes` geometry; `scene` tracking; scene block rewritten | Under 60 ms |
| A new blob appears | One coprocessor call | 0.5 to 3 s, off the critical path |
| A read on `/world` | One `tree` thread; a scene copy | Under 50 microseconds |
| A write on `/world` | `tree` → `referee` → `plan` → queue | Under 1 ms to refuse; under 0.5 s to plan |
| A process dies | HAM restart | Seconds |
| Idle | Nothing but the 1 kHz loop and 15 Hz perception | — |

## 8.2 Threads

| Process | Threads | Why |
| --- | --- | --- |
| `tree` | A thread pool (4 to 8), plus one queue worker | Many clients; a blocked `mv` must not stop `ls` |
| `referee` | 1 | Requests are short and serialised |
| `plan` | 1 | One arm |
| `ctrl` | 1 real-time thread | Simplicity is safety |
| `armdrv` | 1 resource-manager thread, 1 link thread | |
| `safety` | 1 | |
| `scene` | 1 | One writer |
| `eyes` | 1 geometry thread, 1 network thread for the coprocessor | A model call must not delay geometry |

## 8.3 Deployment (walkthrough)

```mermaid
flowchart TB
    subgraph LAPTOP[Laptop]
        subgraph LINUX[Linux host: WSL2 or native Ubuntu]
            P[plant.py]
            C[coproc server.py]
            D[dashboard in a browser]
            subgraph VM[QEMU virtual machine]
                Q[QNX 8.0 + nine wfs processes]
            end
        end
        GPU[RTX 2060] -.-> C
    end
    Q <-- virtual network --> P
    Q <-- virtual network --> C
    Q -- virtual network --> D
```

## 8.4 Deployment (P1, real hardware)

| Piece | Replaces |
| --- | --- |
| Raspberry Pi 5 running QNX | QEMU |
| A depth camera on the Pi | The plant's frame stream |
| A low-cost arm on a serial servo bus | The plant's UDP link |
| The laptop | Coprocessor and dashboard only |

Only `armdrv/servo_backend.c` and `eyes/intake.c` change.

## 8.5 Source of truth

| Question | Source of truth | Not |
| --- | --- | --- |
| Where is an object? | The shared scene block | The plant; a model's answer |
| What is an object called? | The name table | The latest model answer |
| Who may move it? | The name table's owner and mode | The audit log |
| What did the arm do? | `/dev/arm0` state | The planned trajectory |
| Is the arm stopped? | `wfs-safety`'s latch | A flag in the tree |
| What is allowed? | The rules file as parsed by the referee | A comment in code |
| What happened? | The audit log | Anyone's memory |

**Sync rule:** the tree is a *view* of the scene. It caches nothing that could go stale. Every `readdir` and every property read comes from a fresh scene copy.

---

# 9. Cross-cutting concerns

| Concern | Approach | Where |
| --- | --- | --- |
| Time | Monotonic clock everywhere; nanoseconds in records; `ClockCycles()` only for the loop's own measurements | `common/` |
| Units | SI; suffixes for exceptions | Everywhere |
| Errors | Internal reason codes map to errno in one table | `common/errmap.h` |
| Logging | Audit log (user-visible actions) is separate from debug logs (per process, to `slog`). Real-time processes log through a ring buffer drained by a low-priority thread | `common/log.c` |
| Configuration | Compile-time constants in `config.h`; site data in `data/` | |
| Versioning | Version fields at the head of every shared struct and message | `ipc.h`, `shm.h` |
| Health | Each process publishes a heartbeat counter; `.wfs/status` shows them | `tree/control.c` |
| Security | Non-root; per-process types; restricted attach and connect | `security/` |
| Start-up and shutdown | Fixed start order; the tree mounts last and unmounts first | `image/startup.sh` |
| Testing hooks | `--truth`, `--loopback`, `--static`, lock-step | See `technical-doc.md` 8 |

## 9.1 Architecture smells

If you see one of these in a diff, stop.

| Smell | What it means |
| --- | --- |
| `wfs-tree` includes a header from `plan/` or `ctrl/` | A boundary is leaking |
| A new shared-memory region with two writers | P3 broken |
| A blocking `MsgSend` inside `ctrl/` | P2 broken |
| A model's answer used as a position | "Models advise, geometry decides" broken |
| The tree caching object data between requests | Staleness bugs incoming |
| A new process "to hold a few helpers" | Probably belongs in `common/` |
| A feature flag checked in the loop | Logic in the wrong place |
| The plant being asked for ground truth in normal mode | The test hook has leaked into the product |

---

# 10. Module interfaces (summary)

Signatures are indicative; the authoritative versions are in the headers.

| Module | Entry points |
| --- | --- |
| `referee` (pure) | `referee_judge(scene, request, rules) → verdict` |
| `placement` (pure) | `placement_find(place, footprint, grid) → pose or none` |
| `stability` (pure) | `stability_on_surface(object, place, pose) → bool`, `stability_stack(object, support) → bool` |
| `rules` (pure) | `rules_parse(text) → table or error line`, `rules_match(table, request) → effects` |
| `tracker` (pure) | `tracker_update(tracks, clusters, t) → events` |
| `relations` (pure) | `relations_compute(objects, places) → parents` |
| `plane`, `cluster`, `fit` (pure) | `plane_fit(points) → plane, inliers`, `cluster_points(points) → clusters`, `fit_shape(cluster) → shape, size, pose` |
| `kin`, `ik` (pure) | `kin_forward(q) → pose`, `kin_jacobian(q) → J`, `ik_solve(target, seed) → q or fail` |
| `collide` (pure) | `collide_min_distance(q, scene) → metres` |
| `rrt` (pure) | `rrt_connect(q0, q1, scene, budget, seed) → path or fail` |
| `traj` (pure) | `traj_build(path, limits, speed) → trajectory`, `traj_sample(traj, tick) → sample` |
| `law` (pure) | `law_compute(state, sample) → command` |
| `sanitize` (pure) | `sanitize_label(in, out)` |
| `shm` | `scene_map_ro() → handle`, `scene_snapshot(handle, out)` |
| `ipc` | `wfs_call(coid, req, reply)`, `wfs_pulse(coid, code, value)` |

---

# 11. Extension points

How to add something without touching core logic.

| To add | Do this | Do not |
| --- | --- | --- |
| A new property file | Add a row to the property table in `tree/io.c` and a formatter | Add a new handler |
| A new control file | Add a row in `tree/control.c` | Touch `connect.c` |
| A new referee check | Add a function in `checks.c`, a reason code, a sentence in `why.c`, a row in `errmap.h`, a test, and an entry in the order list | Reorder existing checks |
| A new rule verb | Extend the parser and matcher in `rules.c`; document it | Hard-code site policy in C |
| A new object class | A row in `class_properties.csv` | Change C code |
| A new place or zone type | A field in the place record (bump the version) | Special-case names |
| A new arm | A new back end file in `armdrv/`; regenerate kinematics from its model | Change `ctrl/` or `plan/` logic |
| A new camera | A new intake in `eyes/` | Change geometry |
| A new vision provider | A new mode in the host coprocessor | Change the JSON contract |
| A new view directory | A function in `tree/views.c` | Add a new mount |
| A new event type | An enum value and one emit call | A new stream |
| A new `wfs` subcommand | A case in the shell script that uses existing files | A new devctl, unless unavoidable |

---

# 11b. Worked examples: where does this go?

Three requests, and the reasoning that places each one.

## Example 1: "Show how long ago each object was last moved, in words"

- It is a new way of presenting data the scene already has (`t_moved_ns`).
- Presentation of object data is the tree's job, as a property.
- **Goes in:** a new row in the property table in `tree/io.c`, with a formatter. Nothing else changes.
- **Does not go in:** `wfs-scene` (it owns the fact, not its presentation), or a new process.

## Example 2: "Refuse to put anything within 5 cm of the bench edge"

- It is a constraint on where things may be placed.
- Placement constraints belong to the referee.
- A fixed number would be a site policy hard-coded in C, which section 11 forbids.
- **Goes in:** a new rule verb or a `limit` option in `referee/rules.c`, applied inside `placement.c`'s scoring; documented in the rules language.
- **Does not go in:** the planner (it would find the problem too late), or `config.h` as a constant (it is site policy, not a system constant).

## Example 3: "Make the arm slow down when the vision model is unsure what it is holding"

- It concerns speed, which the trajectory's time scaling controls.
- The input is label confidence, which lives in the scene.
- Speed scaling is decided before execution, by the referee's `slow` effects, and passed to the planner.
- **Goes in:** a built-in `slow` effect in the referee keyed on confidence; the planner already accepts a speed scale.
- **Does not go in:** `wfs-ctrl`. The control loop must not read confidence or make policy. It follows the trajectory it is given.

The pattern: find which module's *one job* the request belongs to. If the answer seems to be "the control loop", it is almost always wrong.

---

# 11c. Failure containment

What each process's death can and cannot affect. This table is the architecture's main promise.

| If this dies | Cannot affect | Can affect | Contained by |
| --- | --- | --- | --- |
| `wfs-eyes` | The arm; the tree's ability to answer reads; moves already executing | New moves (stale after 2 s); naming | Staleness rule; HAM restart |
| `wfs-scene` | The arm; the control loop | Tree freshness; verification of a move in progress (it fails `EIO`) | Staleness; name table on disk |
| `wfs-referee` | The arm; reads | All writes (`EIO`) | Timeout in the tree; HAM restart |
| `wfs-plan` | The arm; reads; refusals | Approved moves (`EIO`) | Timeout; HAM restart |
| `wfs-tree` | The arm; a move already handed to the controller completes to a safe placement | `/world` vanishes; queued callers get errors | HAM restart; persisted names and log |
| `wfs-ask` | Everything | Only itself | It has no special role |
| `wfs-ctrl` | The driver's limits; the watcher | The arm stops | Heartbeat; safety brakes |
| `wfs-armdrv` | — | The arm cannot be commanded; safety cannot brake through it | The plant or hardware must fail safe on link loss. **This is the one single point of failure**, by design: one door |
| `wfs-safety` | — | The stop function | The driver brakes when it hears no monitor for a set time |
| The coprocessor | Everything on QNX | New names | Replay or `unknown.N` |
| The plant | — | Everything physical (it is the world) | It stands in for reality |

---

# 11d. Start and stop matrix

| Process | Starts after | Starts in state | Stops before | On orderly shutdown |
| --- | --- | --- | --- | --- |
| `wfs-armdrv` | Network up | Disabled, braked | Last | Brake; close link |
| `wfs-safety` | `armdrv` | Stopped (latched) | After `ctrl` | Brake |
| `wfs-ctrl` | `safety` | Holding; no trajectory | After `tree` | Controlled stop |
| `wfs-scene` | — | Empty scene; names loaded | After `tree` | Save name table |
| `wfs-eyes` | `scene` | Waiting for frames | Any time | — |
| `wfs-referee` | `scene` | Rules loaded | After `tree` | — |
| `wfs-plan` | `scene` | Idle | After `tree` | — |
| `wfs-tree` | All of the above | Mode `observe` | First | Refuse new writes; finish the current move; unmount |
| `wfs-ask` | On demand | — | Any time | — |

**Why the tree mounts last and unmounts first:** `/world` existing is the signal that the system is ready. A user must never see the mount before it can answer truthfully.

---

# 12. Instructions for AI agents

- Name the module you are working in at the top of your plan. One module per change.
- If your change needs a new arrow on the component map, stop and say so. That is an architecture change.
- Never add an include that section 6.3 forbids.
- Never add a second writer to any state in section 5.1.
- If you need data another process owns, read the shared scene or send a message. Do not copy its logic.
- When adding an extension from section 11, follow the "do this" column exactly.

---

# 13. Open architecture questions

| ID | Question | Leaning | Decide by |
| --- | --- | --- | --- |
| AQ-1 | Should the referee be a library inside `wfs-tree` instead of a process? | Separate process: isolation and a clearer story. Costs one message round trip | 2026-12-12 |
| AQ-2 | Trajectory by shared buffer or by streaming samples to `ctrl`? | Shared buffer: `ctrl` never waits | 2026-12-09 |
| AQ-3 | One thread pool in `tree`, or a dedicated thread per blocked `mv`? | Pool for reads; one queue worker for moves; blocked clients are parked without holding a thread | 2026-12-12 |
| AQ-4 | Does `safety` read state from `/dev/arm0` itself or receive a copy from the driver? | Reads itself: independence | 2026-12-13 |
| AQ-5 | Name service or fixed channel IDs at start-up? | Name service if U-08 allows | 2026-12-09 |

Each becomes a decision record when settled.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `technical-doc.md` | Data structures, message layouts, algorithms |
| `flow.md` | Sequence diagrams for each action |
| `constraints.md` | The invariants these boundaries protect |
| `filesystem-spec.md` | The interface `wfs-tree` presents |
| `performance.md` | The budgets behind section 8 |
| `decisions.md` | Why these boundaries |
| `testing.md` | The contract tests that enforce them |
