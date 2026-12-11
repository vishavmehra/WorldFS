# WorldFS — Technical Document (HOW)

| Field | Value |
| --- | --- |
| Document | `docs/technical-doc.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Design only. Nothing here has been compiled or run |
| Owner / authority | The user. Single source of truth for HOW it is built |
| Edit policy | Keep in sync with the code. Change `design-doc.md` first if the WHAT changes |
| Related | `design-doc.md`, `architecture.md`, `flow.md`, `filesystem-spec.md`, `config-thresholds.md`, `testing.md`, `performance.md` |

---

# 0. Purpose and conventions

## 0.1 Why this document exists

Nine processes, written by different AI models across many sessions, must agree on message layouts, units, priorities and error codes. Without one place that fixes them:

- Two processes disagree on a struct layout and read garbage after a restart.
- A model invents a QNX call, and nobody notices until link time, or worse, run time.
- A number is tuned in one file and silently contradicted in another.

## 0.2 How to read it

- Sections 1 to 4 are contracts. Change them only with a decision record.
- Section 5 is algorithms. Each has a formula, the reasoning and the test that guards it.
- Section 12 lists what is still unknown. Read it before trusting any QNX-specific detail.

## 0.3 The VERIFY convention

QNX API details in this document were read from the QNX 8.0 documentation. They have **not** been compiled. Anything uncertain is marked:

```c
// VERIFY IN QNX 8.0: <what to check>
```

A `VERIFY` stays until someone builds and runs the code on SDP 8.0 and removes it in the same commit, with a note in `diff.md`.

## 0.4 Units and frames

| Quantity | Unit | Notes |
| --- | --- | --- |
| Length | metre | |
| Angle | radian | Degrees only in user-facing text |
| Mass | kilogram | Grams only in `st_size` and user-facing text |
| Time | second | Suffix `_ms`, `_us`, `_ns` when not seconds |
| Force, torque | newton, newton-metre | |
| Frame | Robot base frame: x forward, y left, z up, origin at the arm's base | Every pose in the system is in this frame |

---

# 1. System overview

## 1.1 The split

| Side | What runs there | Why |
| --- | --- | --- |
| QNX target (QEMU) | The nine `wfs-*` processes: the entire product | This is what is judged |
| Laptop host | The simulated world, the vision models, the dashboard | They stand in for hardware, a GPU and a monitor |

The QNX side must not be able to tell the simulated world from real hardware. It sees a device at `/dev/arm0` and a stream of camera frames.

## 1.2 Layers on the target

| Layer | Process | Owns | Depends on | Must never |
| --- | --- | --- | --- | --- |
| Interface | `wfs-tree` | The `/world` path tree; permission checks; the request queue; the audit log | scene (shared memory), referee, plan | Decide physics; talk to the arm |
| Judgement | `wfs-referee` | The 15 checks; site rules; `why` text | scene | Move anything; block for more than 50 ms |
| Planning | `wfs-plan` | Grasp choice, inverse kinematics, collision checks, path, timing | scene | Send commands to the arm directly |
| Control | `wfs-ctrl` | The 1 kHz loop; the active trajectory | armdrv, safety | Allocate, lock, log to disk, or wait on anything slow |
| Hardware | `wfs-armdrv` | `/dev/arm0`; command limits; the link to the plant or servos | — | Accept a command outside limits |
| Safety | `wfs-safety` | Limits, workspace, heartbeat, emergency stop latch | armdrv (read), ctrl (heartbeat) | Depend on any process below it in priority |
| World model | `wfs-scene` | Tracker; identities; relations; the shared scene block | eyes | Be written by anyone else |
| Perception | `wfs-eyes` | Frame intake; depth geometry; the coprocessor client | The network | Block scene updates on a model call |
| Agent | `wfs-ask` | Turning English into shell commands | A hosted or local model | Run with more rights than its user |

## 1.3 Priorities

QNX priorities run from 1 (lowest) to 255. Non-root processes are normally limited to a lower ceiling.

```c
// qnx/common/prio.h
// VERIFY IN QNX 8.0: the highest priority available to a non-root process
// with the abilities we grant in the security policy.
#define WFS_PRIO_SAFETY   62
#define WFS_PRIO_ARMDRV   60
#define WFS_PRIO_CTRL     58
#define WFS_PRIO_TREE     30   /* threads inherit the caller's priority */
#define WFS_PRIO_REFEREE  28
#define WFS_PRIO_PLAN     25
#define WFS_PRIO_SCENE    20
#define WFS_PRIO_EYES     12
#define WFS_PRIO_ASK       8
```

| Why this order | |
| --- | --- |
| Safety above all | It must run even if everything else spins |
| Driver above control | A command in flight must reach the hardware |
| Control above everything slow | The loop must never wait for vision or planning |
| Tree mid-level, inheriting | An urgent caller's request is handled at the caller's urgency |
| Eyes near the bottom | It is the least predictable and may be starved safely; staleness handles it |

All three top processes use `SCHED_FIFO`. The rest use round-robin.

---

# 2. Repository layout

```
worldfs/
  LICENSE                       MIT
  README.md                     What it is; build; run; QNX version, target, toolchain
  CLAUDE.md                     AI entry point
  qnx-evidence.md               QNX mechanism -> file:line -> video timestamp
  Makefile  common.mk           QNX recursive make; x86_64 and aarch64le
  docs/                         This documentation pack
  qnx/                          Everything that runs on QNX (C11)
    common/
      config.h                  Every tunable number
      prio.h                    Process priorities
      ipc.h                     Message types and structs
      shm.h  shm.c              Shared scene block: map, read with sequence lock
      math3d.h  math3d.c        Vectors, quaternions, transforms (pure)
      log.h  log.c              Append-only audit log writer
      errmap.h                  Refusal reason -> errno
    tree/
      main.c                    Attach /world; dispatch loop; thread pool
      connect.c                 open, unlink, rename, mknod, link, readlink
      io.c                      read, write, stat, chmod, chown, utime, lseek, lock
      perm.c                    Mode, owner, group checks from client credentials
      stream.c                  Blocking reads and notify for live files
      views.c                   by-class/, by-color/
      control.c                 The .wfs/ files
      queue.c                   Move request queue
    referee/
      main.c                    Receive loop
      checks.c                  The 15 checks (pure logic)
      placement.c               Occupancy grid and footprint search (pure)
      stability.c               Support and tipping tests (pure)
      rules.c                   Rule file parser and matcher (pure)
      why.c                     Refusal sentences
    scene/
      main.c
      tracker.c                 Assignment and Kalman filters (pure)
      relations.c               "on" and "in" from geometry (pure)
      names.c                   Name table; persistence across restarts
      shm_writer.c              The only writer of the shared block
    eyes/
      main.c
      intake.c                  Frame receive (TCP) and decode
      backproject.c             Depth pixel -> 3D point (pure)
      armmask.c                 Remove the arm's own points
      plane.c                   RANSAC plane fit (pure)
      cluster.c                 Voxel-grid Euclidean clustering (pure)
      fit.c                     Box, cylinder, sphere fitting (pure)
      coproc_client.c           HTTP client for the coprocessor
      sanitize.c                Label -> safe file name (pure)
    plan/
      main.c
      grasp.c                   Grasp candidates and ranking (pure)
      kin.c                     Forward kinematics and Jacobian (pure)
      ik.c                      Damped least-squares inverse kinematics (pure)
      collide.c                 Capsule-box distance (pure)
      rrt.c                     RRT-Connect (pure)
      traj.c                    Quintic time parametrisation (pure)
    ctrl/
      main.c
      loop.c                    The 1 kHz loop          [PROTECTED]
      law.c                     PD + gravity compensation (pure)
      timing.c                  Lateness ring buffer
    armdrv/
      main.c                    Attach /dev/arm0         [PROTECTED]
      limits.c                  Command validation       [PROTECTED]
      sim_backend.c             UDP link to the plant
      servo_backend.c           Serial servo bus (P1)
    safety/
      main.c                                             [PROTECTED]
      monitor.c                 Limit and workspace checks
      watchdog.c                Heartbeat supervision
      estop.c                   Latch and re-arm
    ask/
      agent.c
    supervisor/
      setup.c                   High Availability Manager conditions and actions
    security/
      worldfs.secpol            Security policy source
    image/
      worldfs.build             Additions to the mkqnximage build
      startup.sh                Process start order
    tools/
      wfs                       Helper script
      trace.sh                  Capture a kernel trace of one mv
      man/worldfs.7
  host/                         Off-target (Python 3.10+)
    plant/
      plant.py                  MuJoCo stepping, clocks, bridges
      camera.py                 Offscreen colour and depth render
      bridges.py                UDP (arm) and TCP (frames) servers
      scenes/                   MJCF scene files
    coproc/
      server.py                 HTTP server implementing the contract
      local.py                  Open-vocabulary detector on the GPU
      hosted.py                 Relay to a hosted API
      replay.py                 Recorded answers
      recordings/
    dashboard/
      index.html  app.js  style.css
  data/
    class_properties.csv        Density, fragile, container, graspable per class
    site.rules                  Site rules
    warehouse_scene.xml              The kitting bench
    orders.csv                  The warehouse order export
  tests/
    unit/                       Host unit tests for pure logic
    contracts/                  Protected contract tests
    gen_scenes.py               Scene test set generator
    moves.yaml                  Move test set
    run.sh                      Full plan in QEMU
  results/
    summary.md  timing.csv  trace/
```

## 2.1 File rules

| Rule | Why |
| --- | --- |
| Files marked `(pure)` contain no OS calls and no I/O | They compile and test on the host in milliseconds |
| Files marked `[PROTECTED]` need Opus review and the user's yes | They hold the timing and safety claims |
| One process, one folder | Module boundaries are folder boundaries |
| No file over 500 lines of C | Keeps diffs reviewable |
| `common/` may be included by anyone; nothing in `common/` includes a process folder | No cycles |

---

# 3. Data model

## 3.1 Scene objects

```c
// qnx/common/shm.h
#define WFS_SCENE_VERSION   1
#define WFS_MAX_OBJECTS     64
#define WFS_MAX_PLACES      32
#define WFS_NAME_LEN        48
#define WFS_CLASS_LEN       32

typedef enum { SHAPE_BOX, SHAPE_CYLINDER, SHAPE_SPHERE } wfs_shape_e;
typedef enum { ST_RESTING, ST_HELD, ST_MOVING, ST_OCCLUDED, ST_LOST } wfs_state_e;
typedef enum { MASS_PRIOR, MASS_VLM, MASS_MEASURED } wfs_mass_src_e;

typedef struct {
    double p[3];          /* position, metres, base frame            */
    double q[4];          /* orientation quaternion (w, x, y, z)     */
} wfs_pose_t;

typedef struct {
    uint32_t  id;             /* permanent; also the inode number   */
    uint32_t  parent_id;      /* place or object that supports it   */
    char      name[WFS_NAME_LEN];
    char      cls[WFS_CLASS_LEN];
    wfs_shape_e shape;
    double    size[3];        /* box: w,d,h. cyl: r,r,h. sphere: r,r,r */
    wfs_pose_t pose;
    double    pos_var;        /* position variance, m^2             */
    double    mass_kg;
    wfs_mass_src_e mass_src;
    float     confidence;     /* label confidence, 0..1             */
    uint8_t   color_rgb[3];
    uint8_t   fragile;
    uint8_t   container;
    wfs_state_e state;
    uint32_t  uid, gid, mode; /* POSIX ownership and mode           */
    uint64_t  t_first_ns;     /* first seen                         */
    uint64_t  t_seen_ns;      /* last confirmed by the camera       */
    uint64_t  t_moved_ns;     /* last moved more than 1 cm          */
    uint32_t  locked_by_pid;  /* 0 if not reserved                  */
} wfs_object_t;
```

## 3.2 Places

```c
typedef struct {
    uint32_t  id;
    uint32_t  parent_id;       /* 0 for top-level places            */
    char      name[WFS_NAME_LEN];
    wfs_pose_t pose;           /* centre of the top surface         */
    double    extent[2];       /* surface width and depth, metres   */
    double    load_limit_kg;   /* 0 = unlimited                     */
    double    opening[3];      /* containers: opening w, d, depth   */
    uint8_t   is_container;
    uint8_t   is_zone;
    uint32_t  uid, gid, mode;
    uint64_t  t_changed_ns;
} wfs_place_t;
```

## 3.3 The shared block

```c
typedef struct {
    uint32_t  version;         /* WFS_SCENE_VERSION                 */
    volatile uint32_t seq;     /* odd while the writer is writing   */
    uint64_t  t_frame_ns;      /* time of the frame this reflects   */
    uint32_t  n_objects, n_places;
    wfs_object_t objects[WFS_MAX_OBJECTS];
    wfs_place_t  places[WFS_MAX_PLACES];
} wfs_scene_t;
```

- Created by `wfs-scene` with `shm_open("/wfs_scene", ...)` and mapped read-only by everyone else.
- Readers use a sequence lock: read `seq`, copy, read `seq` again; retry if it changed or is odd.
- **Why a sequence lock:** readers never block the writer and never take a kernel lock, so `wfs-ctrl` could read it safely if it ever needed to.
- **Size budget:** one object is about 260 bytes; one place about 150. The block is under 24 KB. A full copy is far cheaper than a message round trip.

## 3.4 Versioning and migration

| Change | Action |
| --- | --- |
| Add a field at the end of a struct | Bump `WFS_SCENE_VERSION`; old readers refuse to map |
| Change a field's meaning | Bump the version and add a decision record |
| A reader sees the wrong version | It logs once, reports unhealthy in `.wfs/status`, and retries every second |

There is no on-disk scene format in P0. The only persisted data is the name table (`names.c`) and the audit log, both plain text.

## 3.5 The name table

A text file, one line per identity, so that names survive a restart of `wfs-scene`.

```
# id  name       class     uid  gid  mode  user_named
17    gear       gear      1001 100  0664  0
18    gear.2     gear      1001 100  0664  0
23    solvent    bottle    1002 102  0660  1
```

## 3.6 The audit log

Append-only text, one line per request that asked for a change, successful or not (content.md 7.2). The line format is that of content.md 7.2 and filesystem-spec FS-121 (D-115):

```
<ISO date-time with offset> <user> <result> <op> <src> -> <dst> [<duration> s] [<errno name>]
```

```
2026-12-14T10:22:31+05:30 vishav ok      mv shelf/gear -> orders/1042 8.4 s
2026-12-14T10:22:44+05:30 vishav refused mv shelf/motor -> orders/1042 EFBIG
```

The earlier form of this section (uid, pid, `verdict=`, `rule=`) is withdrawn. The two lines above are format examples, not captured output.

---

# 4. Message contract between processes

All inter-process calls are QNX synchronous messages (`MsgSend` / `MsgReceive` / `MsgReply`). Asynchronous notifications are pulses.

## 4.1 Header

```c
// qnx/common/ipc.h
#define WFS_IPC_VERSION 1

typedef struct {
    uint16_t type;       /* one of WFS_MSG_*            */
    uint16_t version;    /* WFS_IPC_VERSION             */
    uint32_t req_id;     /* echoed in the reply         */
} wfs_msg_hdr_t;
```

## 4.2 Message types

| Type | From → To | Payload | Reply |
| --- | --- | --- | --- |
| `WFS_MSG_JUDGE_REQ` | tree → referee | object id, destination place id, caller uid/gid, flags (dry run) | verdict, errno, placement pose, reason text |
| `WFS_MSG_PLAN_REQ` | tree → plan | object id, placement pose, speed scale | status, trajectory handle, duration |
| `WFS_MSG_EXEC_REQ` | tree → ctrl | trajectory handle | accepted or busy |
| `WFS_MSG_EXEC_DONE` (pulse) | ctrl → tree | result code | — |
| `WFS_MSG_VERIFY_REQ` | tree → scene | object id, expected place id, expected pose | confirmed, or where it actually is |
| `WFS_MSG_HOLD_NOTIFY` | ctrl → scene | object id, held or released | ack |
| `WFS_MSG_RULES_RELOAD` | tree → referee | — | number of rules loaded, or error line |
| `WFS_MSG_ESTOP` | tree → safety | set or clear, caller uid | latched state |
| `WFS_PULSE_TICK` | timer → ctrl | — | — |
| `WFS_PULSE_HEARTBEAT` | ctrl → safety | tick counter | — |
| `WFS_PULSE_FRAME` | eyes → scene | — | — |

## 4.3 Rules

| Rule | Why |
| --- | --- |
| Every message starts with `wfs_msg_hdr_t` | A receiver can reject a wrong version before reading the body |
| A server replies within its budget or replies "busy" | A blocked client holds a thread in `wfs-tree` |
| `wfs-ctrl` never does a blocking `MsgSend` to anything slower than itself | The loop must not inherit someone else's delay |
| Long work is acknowledged at once and finished with a pulse | The trajectory takes seconds; the request must not hold a reply-blocked chain through `ctrl` |
| Trajectories pass by handle, not by value | A 10-second trajectory at 1 kHz is 10,000 samples; it lives in a shared buffer |

## 4.4 Server lookup

Each process registers a name so others can find it.

```c
// VERIFY IN QNX 8.0: name_attach()/name_open() are still the recommended
// local name service, and what security-policy rule a non-root process needs.
name_attach_t *att = name_attach(NULL, "wfs/referee", 0);
int coid = name_open("wfs/referee", 0);
```

---

# 5. Core algorithms

Each algorithm lists its inputs, the method, why that method, and the test that guards it.

## 5.1 Back-projection

**Input:** depth image `d(u,v)` in metres, intrinsics `fx, fy, cx, cy`, camera-to-base transform `T`.

```
x_c = (u - cx) * d / fx
y_c = (v - cy) * d / fy
z_c = d
p_base = T * [x_c, y_c, z_c, 1]
```

**Why:** the standard pinhole model. Exact in simulation.
**Guard:** `test_backproject.c` projects a known point both ways and checks agreement to 0.1 mm.

## 5.2 Plane removal

**Method:** RANSAC. Repeat `WFS_PLANE_ITERS` (200) times: pick 3 points, fit a plane, count inliers within `WFS_PLANE_TOL_M` (4 mm). Keep the best. Remove inliers. Repeat for up to 4 planes whose normal is within 10 degrees of vertical.

**Why RANSAC:** robust to objects sitting on the surface. Why vertical-normal only: we want supports, not object faces.
**Guard:** `test_plane.c` with a synthetic table plus noise recovers height to 1 mm.

## 5.3 Clustering

**Method:** insert remaining points into a voxel grid of `WFS_VOXEL_M` (5 mm). Flood-fill connected voxels (26-neighbourhood). Discard clusters with fewer than `WFS_CLUSTER_MIN_PTS` (80) points.

**Why voxels:** a k-d tree is more general but more code. A grid is O(n) and has no allocation after start-up.
**Guard:** `test_cluster.c`: two boxes 2 cm apart yield two clusters; touching boxes yield one (a known limit).

## 5.4 Shape fitting

**Method:**
1. Principal axes of the cluster by a 3×3 covariance eigen-decomposition.
2. Oriented bounding box along those axes.
3. Fit a sphere (least squares) and a vertical cylinder.
4. Choose the primitive with the lowest mean residual, with a bias toward box.

**Why primitives:** stability, grasp and collision checks are simple and fast on primitives, and the warehouse objects are well approximated.
**Guard:** `test_fit.c` on synthetic point sets for each shape.

## 5.5 Tracking

**Method:**
- Cost between track `i` and cluster `j`:
  `c = w_d * dist + w_s * size_diff + w_c * color_diff`, gated at `WFS_TRACK_GATE_M` (8 cm).
- Solve the assignment with the Hungarian algorithm.
- Each track runs a constant-position Kalman filter on its centre.
- Unmatched clusters start tentative tracks; 5 consecutive hits confirm.
- Unmatched tracks become occluded if the arm or another object blocks the view, otherwise count toward lost (5 s).

**Why Hungarian:** with at most 64 objects it is instant and globally optimal; greedy matching swaps identities when objects are close.
**Guard:** `test_tracker.c`: two objects crossing paths keep their identities; an object hidden for 3 s keeps its identity.

## 5.6 Support relations

**Method:** A is *on* B if the bottom of A is within `WFS_ON_TOL_M` (8 mm) of the top of B and their footprints overlap by more than 50% of A's footprint. A is *in* B if B is a container and A's centre lies inside B's opening box.

**Why geometric:** no learning needed, and it is exactly what determines the parent directory.
**Guard:** `test_relations.c`.

## 5.7 Mass estimate

```
mass = volume(shape, size) * density(class) * fill_factor(class)
```

`density` and `fill_factor` come from `data/class_properties.csv`. For unknown classes a vision-language model is asked; its answer is stored with `MASS_VLM`. The payload check uses a 20% margin for `MASS_MEASURED` and 50% for the other two.

**Why a margin by source:** an estimate from a look-up deserves less trust than a measurement.
**Guard:** `test_mass.c` on table entries.

## 5.8 Placement search

**Input:** destination surface with an occupancy grid at `WFS_GRID_M` (5 mm); object footprint.

**Method:**
1. Grow the footprint by `WFS_CLEARANCE_M` (10 mm).
2. Slide it across the grid at 4 orientations (0, 45, 90, 135 degrees).
3. For each free position, score = distance to nearest edge + distance to nearest neighbour, both capped.
4. Return the highest score, or "no space".

**Why exhaustive:** the grid is small (a 1.2 × 0.8 m bench is 240 × 160 cells) and the search runs once per move.
**Guard:** `test_placement.c`: fills a surface until "no space"; never returns an overlapping pose.

## 5.9 Stability

**On a surface:** project the centre of mass straight down. It must fall inside the contact footprint shrunk by a margin `m = max(WFS_STAB_MIN_M, k * height)`.

**Stacking:** the support's top must be flat (box or cylinder end), larger than the footprint, not fragile, and not a sphere.

**Why this simple rule:** it is conservative and explainable. A forward physics rollout is a P1 improvement.
**Guard:** `test_stability.c`: a tall thin box near an edge is refused; a cube in the middle is accepted; anything on a sphere is refused.

## 5.10 Payload with reach

For each joint, the static torque from gravity on the payload at the farthest waypoint:

```
tau_i = | J_v_i(q)^T * [0, 0, -m*g] |
```

where `J_v_i` is the column of the linear Jacobian for joint `i`. Refuse if any `tau_i` exceeds `WFS_JOINT_TORQUE_LIMIT[i]` minus the arm's own gravity load.

**Why at the farthest waypoint:** it is the worst case on the planned path.
**Guard:** `test_payload.c`.

## 5.11 Inverse kinematics

**Method:** damped least squares, iterated.

```
dq = J^T (J J^T + lambda^2 I)^-1 * e  +  (I - J^+ J) * k * (q_mid - q)
```

- `e` is the 6-vector pose error.
- `lambda` is the damping (`WFS_IK_LAMBDA`, 0.05), raised near singularities.
- The second term uses the arm's spare degree of freedom to pull joints toward mid-range.
- Stop when position error < 0.5 mm and orientation error < 0.5 degrees, or after 200 iterations.
- Seed from the previous solution.

**Why damped least squares:** stable near singularities, simple, and needs only a 6×6 solve.
**Guard:** `test_ik.c`: forward kinematics of the solution matches the target for 1,000 random reachable poses; unreachable poses return failure, not garbage.

## 5.12 Collision checking

Arm links are capsules; objects and places are oriented boxes. Minimum capsule-to-box distance must exceed `WFS_COLLISION_MARGIN_M` (15 mm). The held object is attached to the gripper as an extra box.

**Guard:** `test_collide.c`.

## 5.13 Path search

1. Try a straight line in joint space, checked every 2 degrees.
2. If blocked, RRT-Connect with a 300 ms budget and a fixed random seed per request.
3. Shortcut-smooth the result.

**Why a fixed seed:** the same request gives the same path, so tests are repeatable.
**Guard:** `test_rrt.c`: finds a path around a wall; reports failure in a sealed box within the budget.

## 5.14 Time parametrisation

Quintic polynomial per segment, zero velocity and acceleration at the ends, duration chosen so no joint exceeds its velocity, acceleration or jerk limit. The whole trajectory is scaled by the speed factor from rules (`slow`) and from "loaded container".

**Guard:** `test_traj.c`: limits are never exceeded at any 1 ms sample.

## 5.15 Control law

```
tau = Kp * (q_des - q) + Kd * (qd_des - qd) + g(q)
```

`g(q)` is the gravity torque from the arm model. Gains are per joint, in `config.h`.

**Why joint-space PD with gravity compensation:** well understood, cheap (microseconds), and adequate for pick-and-place.
**Guard:** `test_law.c` on the pure function; tracking error measured in the plant.

## 5.16 The 1 kHz loop

```c
// qnx/ctrl/loop.c  [PROTECTED]
// VERIFY IN QNX 8.0: timer_create() with SIGEV_PULSE delivery to our channel,
// and that a 1 ms period is achievable with the configured system tick.
for (;;) {
    rcvid = MsgReceivePulse(chid, &pulse, sizeof pulse, NULL);
    uint64_t t0 = ClockCycles();
    record_lateness(t0);                 /* ring buffer, no I/O      */
    read(arm_fd, &state, sizeof state);  /* from wfs-armdrv          */
    sample = traj_sample(tick);          /* table lookup             */
    law_compute(&state, &sample, &cmd);  /* pure                     */
    write(arm_fd, &cmd, sizeof cmd);
    MsgSendPulse(safety_coid, prio, WFS_PULSE_HEARTBEAT, tick);
    record_duration(ClockCycles() - t0);
    tick++;
}
```

Rules for this loop: no `malloc`, no mutex, no `printf`, no file I/O, no blocking send to a lower-priority process.

**Guard:** a contract test greps `loop.c` for forbidden calls; timing is measured (section 9).

## 5.17 Rule matching

Rules are parsed once into a table. Matching a request walks the table top to bottom; the first `deny` that matches wins. `limit`, `keep` and `slow` accumulate.

**Guard:** `test_rules.c` with the site rule file and a malformed file (the old rules stay active and the error line is reported).

## 5.18 Label sanitising

A label from a model becomes a file name: lower-case; keep `a-z`, `0-9`, `-`; replace anything else with `-`; collapse repeats; trim to 32 characters; if empty, use `unknown`.

**Why:** a model's output is untrusted input. `../` or `;rm` must never reach a path.
**Guard:** `test_sanitize.c` with hostile strings. This is a protected contract test.

---

# 6. Public interfaces

## 6.1 The `/world` filesystem

The exact contract is `filesystem-spec.md`. Summary of handlers in `wfs-tree`:

| Handler | Table | Triggers | Notes |
| --- | --- | --- | --- |
| `open` | connect | Any open | Resolves the path to a node; checks read or write permission |
| `rename` | connect | `mv` | The main event. Queues a move |
| `unlink` | connect | `wfs rm` (D-116) | Move to bin |
| `mknod` | connect | `mkdir`, `touch` new | Zones only; else `EPERM` |
| `link` | connect | `ln -s`, `ln` | Symbolic allowed; hard refused |
| `readlink` | connect | Reading a link | Returns the object's current path |
| `read` | I/O | `cat`, `ls` | Property text; directory entries |
| `write` | I/O | `echo >` | Writable properties and control files |
| `stat` | I/O | `ls -l`, `find` | See the stat mapping |
| `chmod`, `chown` | I/O | Same | Stored in the name table |
| `utime` | I/O | `touch` existing | Forces re-observation |
| `lseek` | I/O | Seeks in property files | |
| `lock` | I/O | `flock` | Reservation |
| `notify` | I/O | `poll`, `select` | For live files |
| `devctl` | I/O | The `wfs` helper | Dry run, status |
| `close_ocb` | I/O | Last close | Releases locks |

```c
// VERIFY IN QNX 8.0: resmgr_attach() with _RESMGR_FLAG_DIR takes over the
// whole subtree under /world, and rename of a path under it is delivered to
// the connect table's rename handler with io_rename_extra_t naming the
// source. Confirm what the mv utility sends for two paths under one manager.
```

## 6.2 The `/dev/arm0` device

| Operation | Meaning |
| --- | --- |
| `read` | One `arm_state_t`: 7 joint positions, 7 velocities, 7 torques, gripper width, flags, tick |
| `write` | One `arm_cmd_t`: 7 torques (or positions, by mode), gripper target, tick |
| `devctl(ARM_ENABLE / ARM_DISABLE / ARM_BRAKE / ARM_STATUS)` | Control |

The driver rejects any command outside joint, torque or rate limits with `ERANGE` and counts the rejection.

## 6.3 The coprocessor contract (line protocol; the HTTP JSON form is not built)

**Status.** The implemented contract is the line protocol in `prompts.md` section 7, not the HTTP JSON below. D-43 chose the line protocol for replay mode and says an HTTP contract may wrap it later. D-64 added the error replies, the lookup rules and the limits. Hosted mode (D-98, D-102) sits behind the same line protocol in `host/coproc/`: the Gemini API names objects and the Claude Messages API answers `ask`. The JSON below is the earlier design and is kept only as the shape of a possible wrapper.

```
POST /v1/name
request:  { "v": 1, "image": "<base64 jpeg>", "depth": "<base64 png16, optional>",
            "boxes": [[x0,y0,x1,y1], ...], "known": ["gear","tote"] }
response: { "v": 1, "objects": [ { "box_index": 0, "label": "gear", "confidence": 0.91,
            "container": false, "fragile": false, "mass_g": 140 } ] }
```

- `boxes` are the image-space boxes of blobs that need names. The coprocessor names them; it does not find them.
- Timeout `WFS_COPROC_TIMEOUT_MS` (5000). On timeout the blob stays `unknown.N`.

## 6.4 The plant links

| Link | Transport | Format |
| --- | --- | --- |
| Arm | UDP, one datagram each way per tick | `arm_cmd_t` out, `arm_state_t` back, little-endian packed |
| Frames | TCP stream | 104-byte header + JPEG + raw uint16 depth (`width * height * 2` bytes, little-endian millimetres). A real camera sends JPEG only, with `depth_len` 0 (D-38, D-86, D-104) |

The frame header is `wfs_frame_hdr_t` in `qnx/common/ipc.h`, packed little-endian as Python `struct` format `<IHHHHIQII4f7d`: magic, version, encoding bits, width, height, sequence, time in ns, `color_len`, `depth_len`, the intrinsics `fx fy cx cy`, and the camera pose (position 3 and quaternion 4, all doubles). It carries the intrinsics and the pose, so `wfs-eyes` needs no calibration file (D-38). The header has an encoding bit for a 16-bit PNG depth image, but the plant sends raw depth (D-86).

## 6.5 The dashboard link

Read-only TCP: the scene snapshot as JSON at 10 Hz, timing statistics at 1 Hz, audit log lines as they are written.

---

# 7. Platform integration

## 7.1 What is QNX-specific and where it lives

| QNX mechanism | File | Fallback if it does not work as expected |
| --- | --- | --- |
| Resource manager for `/world` | `tree/main.c`, `connect.c`, `io.c` | None. This is the project |
| Resource manager for `/dev/arm0` | `armdrv/main.c` | None |
| Client credentials for permissions | `tree/perm.c` | Run single-user and say so |
| Deferred reply and notify for live files | `tree/stream.c` | Polling files (cut feature A1) |
| Timer pulses | `ctrl/loop.c` | `clock_nanosleep` with absolute time |
| `ClockCycles()` | `ctrl/timing.c` | `clock_gettime(CLOCK_MONOTONIC)` |
| Shared memory | `common/shm.c` | Message passing for scene queries |
| Name service | all `main.c` | Fixed channel IDs passed at start-up |
| High Availability Manager | `supervisor/setup.c` | A parent supervisor process using `waitpid` |
| Security policy | `security/worldfs.secpol` | `procmgr_ability()` drops at start-up |
| Kernel tracing | `tools/trace.sh` | Our own timing ring buffer only |
| Custom boot image | `image/` | Start processes by hand from a script |

## 7.2 Tiered fallback plan

| Tier | Meaning | Example |
| --- | --- | --- |
| A | The QNX mechanism works as designed | HAM restarts vision |
| B | A simpler QNX mechanism replaces it | A supervisor process restarts vision |
| C | The feature is cut and the docs say so | No automatic restart; staleness still works |

Never fall back silently. A tier change is a decision record and a handover note.

## 7.3 Start-up order

1. `wfs-armdrv` (device exists)
2. `wfs-safety` (latched stopped)
3. `wfs-ctrl` (holding)
4. `wfs-scene` (creates the shared block)
5. `wfs-eyes`
6. `wfs-referee`, `wfs-plan`
7. `wfs-tree` (mounts `/world`, mode `observe`)
8. An operator switches to `act` and re-arms

**Why this order:** nothing can command the arm before the safety monitor exists, and `/world` does not appear until everything behind it is ready.

---

# 8. Development harness

| Harness | What it does | Why |
| --- | --- | --- |
| Host unit tests | Compile every `(pure)` file with the host compiler and run tests | Sub-second feedback |
| Stub arm | `armdrv` with a `--loopback` back end that echoes commands as state | Test `ctrl` with no plant |
| Ground-truth scene | `wfs-scene --truth` reads object poses straight from the plant | Develop motion before perception works |
| Replay coprocessor | Recorded answers | No key, no GPU, repeatable |
| Lock-step plant | Advances one step per command | Deterministic tests |
| Stub tree | `wfs-tree --static` serves a hard-coded tree | Day-one check of `ls` and `mv` plumbing |

---

# 9. Performance budgets (summary)

Full detail: `performance.md`. All are targets until measured.

| Quantity | Budget |
| --- | --- |
| Control loop period | 1,000 microseconds |
| Loop wake-up lateness, worst, in QEMU | Under 200 microseconds |
| Loop work time | Under 100 microseconds |
| Emergency stop, file write to brake command | Under 2 ms |
| `stat` round trip | Under 50 microseconds median |
| Refusal on permission | Under 1 ms |
| Referee, all 15 checks | Under 50 ms |
| Planning | Under 500 ms typical; 300 ms cap on path search |
| Geometry pipeline per frame | Under 60 ms |
| New object to named directory | Under 3 s |
| Memory, all nine processes | Under 64 MB |

---

# 10. Testing (summary)

Full detail: `testing.md`.

| Level | What | Where |
| --- | --- | --- |
| Unit | Every pure function | Host and QNX |
| Contract (protected) | Loop has no forbidden calls; sanitiser rejects hostile labels; refused moves cause zero motion; errno mapping matches the spec | Host and QNX |
| Scene set | 50 generated scenes against ground truth | QEMU, lock-step |
| Move set | 120 should-succeed, 80 should-refuse | QEMU, lock-step |
| Resilience | Kill each process, 20 trials | QEMU |
| Timing | 10-minute loop measurement, idle and loaded | QEMU |
| Manual | The walkthrough script, end to end | QEMU |

---

# 11. Tooling and scripts

| Tool | Purpose |
| --- | --- |
| `make`, `qcc` | Build |
| `mkqnximage` | Build the QEMU image |
| `tools/trace.sh` | Capture a kernel trace of one `mv` |
| `tests/run.sh` | Full plan |
| `tests/gen_scenes.py` | Scene set with a fixed seed |
| `host/coproc/record.py` | Record hosted-model answers into `recordings/` |
| Pre-commit hook | Blocks edits to protected files without a marker; greps for forbidden calls |

---

# 12. Unknowns to confirm

Each has an ID used in `handover.md`. Resolve the first five on day one.

| ID | Question | Why it matters | If yes | If no |
| --- | --- | --- | --- | --- |
| U-01 | Does QNX 8.0 `mv` send one `rename` for two paths under the same resource manager? | The whole walkthrough | Proceed | Ship `wfs mv` and use programs that call `rename` directly |
| U-02 | Does a directory resource manager receive `rename` with enough information to identify the source node? | Same | Proceed | Resolve the source by path string |
| U-03 | What does the Developer Desktop file manager send on drag and drop? | Feature M1 | Use it | Use a terminal file manager or a Python script |
| U-04 | Can QEMU on this laptop use hardware virtualisation (WSL2 nested, or native Ubuntu)? | Timing numbers | Measure there | Dual-boot Ubuntu, or report honest slower numbers |
| U-05 | What 1 ms timer resolution is available, and how is the tick configured in 8.0? | The 1 kHz claim | Proceed | Run at the best achievable rate and say so |
| U-06 | Are `ham` and the security policy tools in the free QNX Everywhere packages? | Features N10, R1 | Use them | Tier B fallbacks |
| U-07 | What is the highest priority a non-root process may use? | `prio.h` | Keep values | Scale all priorities down, keeping the order |
| U-08 | Does `name_attach` need a specific ability or policy rule? | Server lookup | Add the rule | Pass channel IDs at start-up |
| U-09 | Is the hosted spatial-reasoning model usable on a free tier for this account? | Naming quality | Use it | Local open-weights detector |
| U-10 | Does the open-vocabulary detector fit in 6 GB of GPU memory? | Local mode | Use it | Smaller model, or replay only |
| U-11 | Do the hackathon rules allow repository changes between the deadline and judging? | Post-deadline work | Improve on a branch | Freeze |
| U-12 | Does `io_notify` on our manager make `tail -f` wake correctly? | Feature A1 | Keep | Polling fallback |

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | What each system is for |
| `architecture.md` | The component map and dependency rules |
| `flow.md` | Sequence diagrams for every action |
| `filesystem-spec.md` | The exact `/world` contract |
| `config-thresholds.md` | Every `WFS_*` constant with its safe range |
| `testing.md` | Test catalogue and contracts |
| `performance.md` | Budgets and how to measure |
| `dependencies.md` | What may be installed |
| `decisions.md` | Why these choices |
