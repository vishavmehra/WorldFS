# WorldFS — Flows

| Field | Value |
| --- | --- |
| Document | `docs/flow.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Design only |
| Owner / authority | The user. If a diagram here disagrees with `technical-doc.md`, stop and tell the user |
| Edit policy | Keep in sync. A new message or a changed order means a changed diagram, in the same commit |
| Related | `architecture.md`, `technical-doc.md`, `filesystem-spec.md`, `constraints.md` |

---

# 0. Purpose and the one rule

## 0.1 Why this document exists

`architecture.md` shows the boxes. This file shows what travels between them, in what order, for every action. It exists because:

- The hardest bugs in a multi-process system are ordering bugs: a reply sent twice, a check done after the thing it guards, a caller left waiting forever.
- A model asked to "add the unlink handler" needs to see exactly where it sits in the sequence.
- A judge asking "what happens when I type `mv`?" should get one diagram.

## 0.2 The one rule: data flows one way

```
World → camera → eyes → scene → shared block → (tree, referee, plan, safety read it)
Request → tree → referee → plan → ctrl → armdrv → world
```

- Perception flows **up** into the scene. Nobody writes the scene except `wfs-scene`.
- Requests flow **down** to the arm. Nobody commands the arm except through `wfs-armdrv`.
- The two streams meet only in the shared scene block, which is read-only to everyone but its writer.

**Why:** when data has one direction, there is always one place to look for where a value came from.

## 0.3 Notation

- Solid arrow: a synchronous QNX message (the sender blocks until the reply).
- Dashed arrow: a pulse or a read of shared memory (never blocks the sender).
- `alt` blocks show branches. Every branch ends in exactly one reply to the client.

---

# 1. Identity and permission flow

How the system knows who is asking.

```mermaid
sequenceDiagram
    participant U as User process (uid 1001)
    participant K as QNX kernel
    participant T as wfs-tree
    participant S as shared scene

    U->>K: rename("/world/shelf/gear", "/world/orders/1043/gear")
    K->>T: connect message (carries the client's identity)
    T->>K: ask for client credentials
    K-->>T: uid, gid, supplementary groups
    T-->>S: read owner, group, mode of gear, shelf, orders/1043
    alt all three allow write
        T->>T: continue to the referee
    else any refuses
        T-->>U: EACCES
    end
```

## 1.1 Responsibility

| Step | Who | Why there |
| --- | --- | --- |
| Carry the caller's identity | QNX kernel | It cannot be forged by the client |
| Fetch credentials | `wfs-tree` | It is the server that received the message |
| Store owner, group, mode | `wfs-scene` (name table) | One writer |
| Decide | `wfs-tree` (`perm.c`) | Cheapest possible refusal |
| Enforce who may attach and connect | QNX security policy | Outside any process's control |

## 1.2 Rules

- Credentials are always taken from the message, never from anything the client says about itself.
- Permission is checked on three things for a move: the object, the source place, the destination place.
- `wfs-ask` runs as the invoking user, so the same flow applies to it.

---

# 2. Event flow for every action

## 2.1 `ls /world/shelf` (readdir)

```mermaid
sequenceDiagram
    participant U as ls
    participant T as wfs-tree
    participant S as shared scene
    U->>T: open(/world/shelf)
    T-->>S: snapshot
    T-->>U: handle
    U->>T: read (directory entries)
    T-->>S: snapshot
    T-->>U: entries: bracket, gear, gear.2, sensor-box
    U->>T: close
```

No other process is involved. Reads never touch the arm path.

## 2.2 `cat gear/.pose` (property read)

```mermaid
sequenceDiagram
    participant U as cat
    participant T as wfs-tree
    participant S as shared scene
    U->>T: open(.pose), read
    T-->>S: snapshot
    T->>T: format one line of text
    T-->>U: "x=0.412 y=-0.087 z=0.031 roll=0 pitch=0 yaw=37\n"
```

## 2.3 `tail -f gear/.pose` (live read)

```mermaid
sequenceDiagram
    participant U as tail -f
    participant T as wfs-tree
    participant S as shared scene
    U->>T: read (at end of data)
    T->>T: park the request, do not reply
    Note over T: later, a frame moves the gear
    S-->>T: scene version changed (pulse from wfs-scene)
    T->>T: gear moved more than 1 cm?
    T-->>U: reply with the new line
    U->>T: read again (parked again)
```

The client is reply-blocked while parked. No thread in `wfs-tree` is held. If the client is killed, the unblock handler removes the parked request.

## 2.4 `mv` across places — see section 5 (the main scenario)

## 2.5 `mv gear cog` in one directory (rename only)

```mermaid
sequenceDiagram
    participant U as mv
    participant T as wfs-tree
    participant SC as wfs-scene
    U->>T: rename(shelf/gear, shelf/cog)
    T->>T: same parent → label change
    T->>T: permission: write on object and place
    T->>SC: set name (id, "cog", user_named=1)
    SC->>SC: update name table file and scene
    SC-->>T: ok
    T-->>U: 0
```

No referee, no planner, no motion.

## 2.6 `rm x` (discard)

Same as the main move scenario with the destination fixed to `/world/bin`. Refused with `EROFS` if there is no bin.

## 2.7 `chmod` / `chown`

```mermaid
sequenceDiagram
    participant U as chmod
    participant T as wfs-tree
    participant SC as wfs-scene
    U->>T: chmod(node, mode)
    T->>T: caller is owner, or in operator group?
    alt allowed
        T->>SC: set mode (id, mode)
        SC-->>T: ok
        T-->>U: 0
    else
        T-->>U: EPERM
    end
```

## 2.8 `touch x` (observe now)

`wfs-tree` asks `wfs-scene` to mark the object for immediate re-observation and replies when the next frame has confirmed or failed to confirm it.

## 2.9 `cp`, `touch new`, hard link

```mermaid
sequenceDiagram
    participant U as cp / touch / ln
    participant T as wfs-tree
    U->>T: open(O_CREAT) or mknod or link
    T-->>U: EPERM (or EMLINK for a hard link)
```

One hop. Nothing else hears about it, except the audit log.

## 2.10 `echo 1 > .wfs/estop`

```mermaid
sequenceDiagram
    participant U as echo
    participant T as wfs-tree
    participant SF as wfs-safety
    participant D as wfs-armdrv
    U->>T: write(estop, "1")
    T->>SF: ESTOP set (handled at the caller's priority)
    SF->>D: brake
    D-->>SF: braked
    SF-->>T: latched
    T-->>U: 1 byte written
    Note over T: any mv in progress is replied ECANCELED
```

Because the request inherits the caller's priority, a high-priority operator's stop is handled ahead of a low-priority script's queued work.

## 2.11 `flock x`

`wfs-tree` records the lock against the open file. Other callers' moves on that object get `EBUSY`. The lock is released on unlock or on the last close.

---

# 3. State machines

## 3.1 World mode

```mermaid
stateDiagram-v2
    [*] --> observe: boot
    observe --> simulate: operator writes "simulate"
    observe --> act: operator writes "act" (safety armed)
    simulate --> observe
    simulate --> act: operator, safety armed
    act --> observe
    act --> simulate
    act --> act_stopped: emergency stop
    act_stopped --> act: operator re-arms
    act_stopped --> observe
```

| Mode | Reads | Writes |
| --- | --- | --- |
| `observe` | Yes | `EROFS` |
| `simulate` | Yes | Judged, planned, tree updated as if done; no motion |
| `act` | Yes | Real |
| `act_stopped` | Yes | `ECANCELED` |

## 3.2 Object life cycle

```mermaid
stateDiagram-v2
    [*] --> tentative: blob seen once
    tentative --> [*]: not seen again
    tentative --> resting: seen in 5 consecutive frames (`appear` event)
    resting --> moving: position changes
    moving --> resting: still for 0.5 s (`nudged` event, or `moved` if the parent changed)
    resting --> held: gripper closes on it
    held --> resting: gripper opens, object supported
    resting --> occluded: not visible, view blocked
    occluded --> resting: visible again
    resting --> lost: not visible for 5 s, view clear (`vanish` event)
    lost --> [*]
```

## 3.3 A move request

```mermaid
stateDiagram-v2
    [*] --> received
    received --> refused: permission or referee says no
    received --> planning: approved
    planning --> refused: no reach or no path
    planning --> queued: trajectory ready
    queued --> executing: arm free, re-check passes
    queued --> planning: re-check fails (once)
    executing --> verifying: arm reports done
    executing --> recovering: slip, obstacle, tracking error
    executing --> cancelled: emergency stop
    recovering --> failed: object set down safely
    verifying --> succeeded: camera confirms
    verifying --> failed: not where expected
    refused --> [*]: reply errno
    succeeded --> [*]: reply 0
    failed --> [*]: reply EIO
    cancelled --> [*]: reply ECANCELED
```

Every path ends in exactly one reply.

## 3.4 Safety latch

```mermaid
stateDiagram-v2
    [*] --> stopped: boot
    stopped --> armed: operator re-arms, all checks pass
    armed --> stopped: stop file, missed heartbeat, limit breach, driver fault
```

## 3.5 Process health

Each process is `starting`, `healthy`, `degraded` (a dependency is missing) or `dead`. `.wfs/status` shows all nine.

---

# 4. Perception pipeline

```mermaid
flowchart LR
    F[frame: colour + depth] --> B[back-project]
    B --> M[remove arm points]
    M --> P[find and remove planes]
    P --> C[cluster]
    C --> S[fit shape]
    S --> T[track: match to known objects]
    T --> R[relations: on / in]
    R --> W[write shared scene]
    T -- unnamed blob --> N[name via coprocessor]
    N -- label --> T
    W -. pulse .-> TREE[wfs-tree: wake live readers, emit events]
```

| Stage | Process | Blocks on | If it fails |
| --- | --- | --- | --- |
| Frame intake | `eyes` | The network | Staleness grows |
| Back-project to fit | `eyes` | Nothing | Frame skipped |
| Track, relations, write | `scene` | Nothing | Scene not updated; staleness grows |
| Name | `eyes` network thread | The coprocessor | Blob stays `unknown.N` |

The naming branch is off to the side on purpose. A slow or dead model never delays the main line.

---

# 5. End-to-end sequence: the main scenario

`mv /world/shelf/upper/gear /world/orders/1043/`

```mermaid
sequenceDiagram
    autonumber
    participant U as mv (user process)
    participant T as wfs-tree
    participant R as wfs-referee
    participant P as wfs-plan
    participant C as wfs-ctrl
    participant D as wfs-armdrv
    participant SF as wfs-safety
    participant SC as wfs-scene
    participant W as world (plant)

    U->>T: rename(src, dst)
    T->>T: resolve both paths; fetch credentials; check permissions
    T->>R: JUDGE(object, destination, uid, gid)
    R-->>R: read shared scene; run checks 1 to 13
    R-->>T: approved + placement pose
    T->>P: PLAN(object, placement, speed scale)
    P-->>P: grasp, inverse kinematics, path, timing
    P-->>T: trajectory handle, duration
    T->>T: enqueue; park the client (no reply yet)
    T->>C: EXEC(handle)
    C-->>T: accepted
    loop every 1 ms
        C->>D: read state
        C->>D: write command
        D->>W: command (UDP)
        W-->>D: state (UDP)
        C--)SF: heartbeat pulse
        SF->>D: read state, check limits
    end
    C--)SC: hold notify (object held / released)
    C--)T: EXEC_DONE pulse (ok)
    T->>SC: VERIFY(object, expected place and pose)
    SC-->>T: confirmed
    T->>T: append audit log
    T-->>U: 0
```

## 5.1 Where each refusal leaves the sequence

| Leaves after step | Reply | Motion |
| --- | --- | --- |
| 2 (permission) | `EACCES` | None |
| 5 (referee) | The check's errno | None |
| 8 (planner) | `ERANGE` or `EHOSTUNREACH` | None |
| 11 (controller busy, queue full) | `EAGAIN` | None |
| During the loop: emergency stop | `ECANCELED` | Stopped |
| During the loop: slip or obstacle | `EIO` or `EHOSTUNREACH` | Object set down safely |
| After verify: not confirmed | `EIO` | Completed, but result differs; tree corrected |

## 5.2 Timing of one move (targets)

| Phase | Time |
| --- | --- |
| Steps 1 to 2 | Under 0.2 ms |
| Steps 3 to 5 | Under 50 ms |
| Steps 6 to 8 | Under 500 ms |
| Execution | 5 to 12 s |
| Verification | One or two frames, under 150 ms |
| Reply and log | Under 1 ms |

---

# 6. Persistence flows

## 6.1 What is saved, when

| Data | Saved by | When | Format |
| --- | --- | --- | --- |
| Name table | `wfs-scene` | On every name, owner or mode change; and every 10 s if dirty | Text, rewritten atomically (write temp, rename) |
| Audit log | `wfs-tree` | On every write request, after the reply is decided | Text, append |
| Rules | The user, by writing `.wfs/rules` | On write | Text; parsed by the referee; old rules stay if the new file fails to parse |
| Timing results | `tests/` scripts | On test runs | CSV |
| Recorded model answers | Host `record.py` | When recording | JSON |

## 6.2 Rules reload

```mermaid
sequenceDiagram
    participant U as operator
    participant T as wfs-tree
    participant R as wfs-referee
    U->>T: write(.wfs/rules, new text)
    T->>T: caller in operator group?
    T->>R: RULES_RELOAD(text)
    alt parses
        R-->>T: n rules loaded
        T->>T: save file; log
        T-->>U: bytes written
    else error
        R-->>T: error at line k
        T-->>U: EINVAL (why file names the line)
    end
```

## 6.3 State ownership (summary)

| State | Writer |
| --- | --- |
| Scene | `wfs-scene` |
| Names, owners, modes | `wfs-scene` |
| Queue, open files, audit log | `wfs-tree` |
| Rules | `wfs-referee` |
| Trajectory | `wfs-plan` |
| Stop latch | `wfs-safety` |
| Arm link | `wfs-armdrv` |

---

# 7. Feature flows

## 7.1 Dry run

```mermaid
sequenceDiagram
    participant U as wfs dry
    participant T as wfs-tree
    participant R as wfs-referee
    participant P as wfs-plan
    U->>T: write(.wfs/plan, "mv shelf/gear orders/1043/")
    T->>R: JUDGE (dry flag)
    R-->>T: verdict, placement
    T->>P: PLAN (dry flag)
    P-->>T: duration, path length
    T->>T: store result for this caller
    T-->>U: bytes written
    U->>T: read(.wfs/plan)
    T-->>U: "approved; place at x=..; path 1.42 m; about 8.3 s"
```

Nothing reaches `wfs-ctrl`.

## 7.2 Simulate mode

As the main scenario up to step 8, then `wfs-tree` asks `wfs-scene` to apply a *virtual* move to a private overlay of the scene. The tree shows the overlay. Leaving `simulate` discards it.

## 7.3 Orders

```mermaid
flowchart LR
    A[moved event into orders/1043] --> B[tree reads .picklist]
    B --> C{contents match?}
    C -- all present --> D[.status = complete]
    C -- some missing --> E[.status = open]
    L[moved event out of a complete tote] --> F[.status = short + short event]
```

Status is computed from the current scene and the pick list, with one latch: once `.status` has read `complete`, the next missing part sets `short` and not `open` (D-132). The latch is the only state kept between reads.

## 7.4 Low stock

A bin directory may hold a `.min` file. After every `moved` event out of that bin, `wfs-tree` counts its contents; if below `.min`, it emits `low <bin>` on the event stream once. It re-arms when the count is `.min` or more (D-132). The kinds `low` and `short` are in content.md 7.1.

## 7.5 Vision restart

```mermaid
sequenceDiagram
    participant H as QNX HAM
    participant E as wfs-eyes
    participant SC as wfs-scene
    participant T as wfs-tree
    Note over E: crashes
    H->>H: death detected
    H->>E: restart
    Note over SC: no frames → t_frame stops advancing
    T-->>T: reads still served; .seen grows
    T-->>T: after 2 s: writes get ESTALE
    E->>SC: frames resume
    SC-->>T: scene fresh
    T-->>T: writes accepted again
```

## 7.6 The language agent

```mermaid
sequenceDiagram
    participant U as user
    participant A as wfs-ask
    participant M as language model
    participant T as wfs-tree
    U->>A: wfs ask "pack order 1044"
    A->>T: ls -R /world (as the user)
    A->>M: tree listing + pick list + rules of engagement
    M-->>A: mv lines
    A->>A: reject any line that is not mv / rm / ls / cat / wfs
    A->>T: dry run each line
    A-->>U: show commands and verdicts; "proceed?"
    U->>A: yes
    A->>T: run each mv (as the user)
```

## 7.7 Person nearby

`wfs-scene` flags a large unnamed moving blob inside the workspace. `wfs-safety` reads the flag from the shared scene each tick, scales the speed limit, and pauses below the near threshold. `wfs-ctrl` obeys the speed limit by stretching time along the trajectory.

## 7.8 Undo

`wfs undo` reverses the newest line in any object's `.history` (filesystem-spec 5.2, features C3). It does not read the audit log. There is no uid filter: the tree's permission check refuses what the caller may not do. The reverse is an ordinary `mv` and can be refused like any other.

`wfs undo` refuses, and does not guess, when:
- two lines share the newest second (a tie);
- the newest line is not a move;
- the object has moved since;
- the old place is cut short or shown as `?`;
- the old path is occupied;
- the old place is gone.

---

# 8. Refresh, error and save timing

## 8.1 Refresh policy

| Thing | Refreshed |
| --- | --- |
| Shared scene | Every frame (15 Hz) |
| Directory listings | On every read, from the scene |
| Property text | On every read, from the scene |
| Views (`by-class`) | On every read |
| Order status | On every read |
| Dashboard | 10 Hz scene, 1 Hz timing |
| Thumbnails | When an object is first confirmed and after each move |

## 8.2 Error flows

| Failure | Detected by | Client sees | System does |
| --- | --- | --- | --- |
| Referee does not answer in 100 ms | `wfs-tree` timeout | `EIO` | Marks referee degraded |
| Planner does not answer in 2 s | `wfs-tree` timeout | `EIO` | Marks planner degraded |
| Controller rejects (busy) | Reply | Queued, or `EAGAIN` if non-blocking | — |
| Driver rejects a command | `wfs-ctrl` | `EIO` | Controlled stop; logged |
| Heartbeat missed twice | `wfs-safety` | `ECANCELED` | Brake; latch |
| Client killed while parked | Unblock pulse to `wfs-tree` | — | Request cancelled; if executing, the arm finishes placing safely |
| Scene version mismatch | Reader | `ESTALE` on writes | Reader reports unhealthy |
| Coprocessor timeout | `wfs-eyes` | Nothing | Blob stays unknown; retry later |
| Plant link lost | `wfs-armdrv` | `EIO` | Driver reports fault; safety brakes |

## 8.3 When things are written to disk

Never in the control path. The audit log is written by `wfs-tree` after the reply is decided. The name table is written by `wfs-scene` between frames. Real-time processes write only to memory.

---

# 9. External interfaces

| Interface | Direction | Transport | Used for | Status |
| --- | --- | --- | --- | --- |
| `/world` | In from any process | QNX resource manager messages | Everything | ⏳ |
| `/dev/arm0` | In from `ctrl`, `safety` | QNX resource manager messages | Arm state and commands | ⏳ |
| Plant arm link | Out and in | UDP, 1 kHz | Commands and state | ⏳ |
| Plant frame stream | In | TCP, 15 Hz | Colour and depth | ⏳ |
| Coprocessor | Out and in | HTTP, JSON | Naming and hints | ⏳ |
| Language model | Out and in | HTTPS (hosted) or local | `wfs-ask` | ⏳ |
| Dashboard feed | Out | TCP, read-only | Display | ⏳ |
| Hosted model APIs | Out from the host coprocessor | HTTPS | Naming in `hosted` mode | ⏳ |

Nothing listens for inbound connections on QNX except the dashboard feed, which is read-only and bound to the virtual network.

---

# 10. Worked trace: a refused move, message by message

`mv /world/shelf/lower/motor /world/orders/1043/` by user `alex`.

| # | From → To | Message | Content | Time (target) |
| --- | --- | --- | --- | --- |
| 1 | mv → tree | rename | Both paths | 0 |
| 2 | tree | — | Resolve: motor id 31, place orders/1043 id 9 | +20 µs |
| 3 | tree → kernel | credentials | uid 1001, gid 100 | +30 µs |
| 4 | tree | — | Permission: motor 0664 alex:mover → ok; places ok | +50 µs |
| 5 | tree → referee | JUDGE | id 31 → place 9 | +80 µs |
| 6 | referee | — | Mode act ✔; exists ✔; fresh ✔; free ✔; rules ✔ | +150 µs |
| 7 | referee | — | Payload: 3.10 kg × 1.5 margin > limit at reach → **refuse** | +300 µs |
| 8 | referee → tree | reply | `EFBIG`, reason text | +320 µs |
| 9 | tree | — | Store reason for uid 1001; append audit log | +400 µs |
| 10 | tree → mv | reply | `EFBIG` | +420 µs |

The planner, the controller, the driver and the arm never hear about it.

---

# 11. Instructions for AI agents

- Before adding a message, add it to the right diagram here in the same change.
- Count the replies on every branch you write. Each client request gets exactly one.
- Never add a solid (blocking) arrow out of `wfs-ctrl` or `wfs-safety`.
- Never add an arrow into `wfs-eyes`.
- If a flow needs data to travel against the one-way rule, stop and ask.
- Diagrams are Mermaid. Keep participant names as used here.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `architecture.md` | The component map and dependency rules |
| `technical-doc.md` | Message layouts and algorithms |
| `filesystem-spec.md` | What each file operation must return |
| `constraints.md` | Invariants I-1, I-2, I-10 that these flows implement |
| `testing.md` | Tests that exercise each flow |
| `mental-model.md` | The same flows in plain words |
