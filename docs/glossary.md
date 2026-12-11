# WorldFS — Glossary

| Field | Value |
| --- | --- |
| Document | `docs/glossary.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08 |
| Owner / authority | The user settles naming disputes |
| Edit policy | Keep in sync. A new term is added here in the same change that first uses it. One name per thing; a synonym is a bug |
| Related | `content.md` (wording shown to users), `ui-design.md`, `filesystem-spec.md`, `technical-doc.md`, `architecture.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS borrows words from three worlds that use them differently: operating systems ("file", "device", "mount"), robotics ("pose", "plan", "plant"), and business ("order", "stock", "kit"). Agents and people drift: the same thing becomes "object", "item", "part", "entity" and "thing" in four files, and then two of those start to mean different things.

This file fixes one word for each idea. It also explains the QNX and robotics terms in plain language, because the user and the judges are not all specialists in both.

## 0.2 How to use it

| If you are | Do |
| --- | --- |
| Writing code | Use the "In code" column for identifiers |
| Writing anything a user reads | Use the term exactly; see `content.md` for sentences |
| Unsure which of two words | The **bold** term is the one. The "Not" column lists words to avoid |
| Adding a concept | Add a row first |

## 0.3 Conventions

- **Bold** is the chosen term.
- "Not" lists rejected synonyms.
- "In code" is the identifier root.
- Units are SI: metres, kilograms, seconds, radians, unless a name says otherwise.

---

# 1. Core product terms

| Term | Meaning | In code | Not |
| --- | --- | --- | --- |
| **WorldFS** | The whole system: a filesystem whose entries are physical objects | `wfs` | "World FS", "worldfs" in prose, "Poltergeist" (a rejected name) |
| **world** | The physical workspace WorldFS serves; also the mount point `/world` | `world` | "environment", "scene" (which means something narrower) |
| **tree** | The directory tree under `/world`, as seen by programs | `tree` | "hierarchy", "namespace" in user text |
| **object** | One physical thing the arm could move. Appears as a directory | `obj`, `wfs_object_t` | "item", "entity", "thing", "part" in code |
| **part** | An object that is stock for an order. Business word; used only in user-facing business text | — | Do not use in code |
| **place** | A fixed location that can hold objects: a surface or a container. Appears as a directory | `place`, `wfs_place_t` | "location", "zone", "bin", "slot" |
| **surface** | A place objects sit *on*: bench, shelf | `PLACE_SURFACE` | "table" as a type |
| **container** | A place objects go *in*: a tote | `PLACE_CONTAINER` | "box", "bin" |
| **tote** | An open-top container used for one order | — | "bin", "crate" |
| **order** | A customer request; a tote directory under `/world/orders/<number>` | — | "job" (which means something else) |
| **property** | One fact about an object, exposed as a dot-file | `prop` | "attribute" (clashes with file attributes), "field" |
| **control directory** | `/world/.wfs`: status and control files | `ctl` | "config dir", "proc" |
| **move** | The physical act of relocating one object from one place to another | `move` | "transfer", "pick", "action" |
| **request** | One file operation arriving at the tree | `req` | "command" (ambiguous), "call" |
| **job** | An accepted request to move, from acceptance to reply | `job`, `wfs_job_t` | "task" (reserved for agent work), "order" |
| **queue** | Accepted jobs waiting for the arm | `queue` | "backlog" |
| **refusal** | A request rejected *before* any motion, with an error code | `refuse` | "rejection", "denial", "error" alone |
| **failure** | A job that started and did not complete | `fail` | "error" alone |
| **reason** | The one-sentence explanation of the last refusal or failure, in `/world/.wfs/why` | `why` | "message", "explanation" |
| **verification** | The camera confirming that the object is where the job said it would be | `verify` | "confirmation", "check" alone |
| **mode** | `observe`, `simulate` or `act`: what the system will do with a move request | `mode` | "state" |
| **stop** | The emergency stop latch. Set = nothing moves | `estop` | "halt", "kill", "pause" (which is different) |
| **pause** | A temporary hold by the safety monitor that clears by itself | `pause` | "stop" |
| **rule** | One line of site policy in `/world/.wfs/rules` | `rule` | "policy" (reserved for QNX security policy), "constraint" |
| **helper** | The `wfs` command | `wfs` | "CLI", "tool" |
| **dashboard** | The display-only web page | `dash` | "UI", "console", "control panel" |

---

# 2. The nine processes

| Term | One-line role | Binary |
| --- | --- | --- |
| **tree** | Serves `/world`; turns file operations into jobs | `wfs-tree` |
| **referee** | Decides whether a move is allowed and physically possible | `wfs-referee` |
| **planner** | Turns an accepted move into a joint trajectory | `wfs-plan` |
| **controller** | Runs the 1 kHz loop that follows the trajectory | `wfs-ctrl` |
| **arm driver** | The only process that talks to the arm; serves `/dev/arm0` | `wfs-armdrv` |
| **safety monitor** | Watches independently and can stop the arm | `wfs-safety` |
| **scene keeper** | The single writer of the shared scene | `wfs-scene` |
| **eyes** | Perception: depth geometry and naming requests | `wfs-eyes` |
| **agent** | Turns a sentence into shell commands | `wfs-ask` |

Host-side programs:

| Term | Role |
| --- | --- |
| **plant** | The physics simulation of arm and bench. A control-engineering word for "the thing being controlled" |
| **bridge** | The network link between the arm driver and the plant; stands in for motor electronics |
| **coprocessor** | The host program that runs or calls AI models for naming and for the agent |
| **supervisor** | The small QNX program or script that starts the nine processes and restarts them |

Not: "server", "daemon", "node", "service", "module" for a process; "simulator" for the plant in code (fine in prose).

---

# 3. Object states and properties

## 3.1 States

| State | Meaning |
| --- | --- |
| **visible** | Seen in the latest frame |
| **occluded** | Not seen now, but expected to still be there (something is in front) |
| **held** | In the gripper |
| **moving** | Position is changing and it is not held (pushed, falling, settling) |
| **lost** | Not seen for longer than the limit; removed from the tree |

Not: "hidden", "missing", "tracked", "grasped" as states.

## 3.2 Properties (dot-files)

| File | Content | Unit |
| --- | --- | --- |
| `.pos` | Centre position, bench frame | m |
| `.size` | Bounding dimensions | m |
| `.mass` | Mass, with "(estimated)" or "(measured)" | kg |
| `.class` | Shape class: `box`, `cylinder`, `sphere`, `other` | — |
| `.color` | Mean colour | name or RGB |
| `.conf` | Confidence in the name | 0 to 1 |
| `.fragile` | `yes` or `no` | — |
| `.state` | A state from 3.1 | — |
| `.seen` | Time since last seen | s |

## 3.3 Words about knowledge

| Term | Meaning |
| --- | --- |
| **measured** | Derived from geometry or from the arm's sensors |
| **estimated** | Suggested by a model or a lookup; carries a safety margin |
| **truth** / **ground truth** | What the plant knows exactly. Used only in tests and early development |
| **label** | The name a model suggests for an object |
| **name** | The filename the object actually has in the tree (a label made safe and unique) |
| **confidence** | The model's own score for a label |
| **stale** | The scene is older than the limit; requests that depend on it are refused |
| **scene age** | Time since the scene was last updated |

---

# 4. Filesystem terms

For readers who know robots better than operating systems.

| Term | Plain meaning | In WorldFS |
| --- | --- | --- |
| **mount point** | The path where a filesystem appears | `/world` |
| **path** | A slash-separated name | `/world/shelf/gear` |
| **directory** | A folder | Places and objects |
| **dot-file** | A file whose name starts with `.`; hidden by default | Properties |
| **`stat`** | The call that returns a file's metadata | Returns owner, mode, size (grams), time (last moved) |
| **inode** | A file's stable identity number | The object's stable ID |
| **mode** / **permission bits** | Who may read, write, enter | Who may see and move an object |
| **owner**, **group** | The account and group a file belongs to | Who is responsible for the object |
| **`rename`** | The system call behind `mv` | The request that becomes a move |
| **`unlink`**, **`rmdir`** | Delete | Refused |
| **errno** | The numeric error a call returns | How a refusal is reported |
| **`open`/`read`/`write`/`close`** | The basic file calls | Reading properties; writing control files |
| **blocking** | A call that does not return until done | `mv` blocks until verification |

The exact behaviour of each is in `filesystem-spec.md`.

## 4.1 Error codes used

| Name | System text | WorldFS meaning |
| --- | --- | --- |
| `EACCES` | Permission denied | You may not move this, or not into there |
| `EPERM` | Operation not permitted | This kind of operation is never allowed (create, delete, copy) |
| `EFBIG` | File too large | Too heavy for the arm, or a fragile part over the fragile mass cap (the `why` says which) |
| `ENOSPC` | No space left on device | No room, or it would be unstable, or over a load limit |
| `ERANGE` | Result too large | Out of the arm's reach |
| `EHOSTUNREACH` | No route to host | No collision-free path, or no safe grasp (D-118) |
| `ENOTEMPTY` | Directory not empty | Something is on top of it |
| `EBUSY` | Device or resource busy | Already being moved, or the queue is full |
| `ESTALE` | Stale file handle | The scene is too old to trust |
| `EIO` | Input/output error | The move started and failed |
| `ECANCELED` | Operation canceled | Stopped by the emergency stop |
| `EROFS` | Read-only file system | The mode is `observe` |
| `ENOENT` | No such file or directory | No such object or place |
| `EEXIST` | File exists | A name collision the system will not resolve |
| `EINVAL` | Invalid argument | A malformed write to a control file |

---

# 5. QNX terms

Plain-language meanings. Exact APIs must be checked in the QNX SDP 8.0 documentation.

| Term | Plain meaning | Where WorldFS uses it |
| --- | --- | --- |
| **QNX** | A real-time operating system built around a small kernel and message passing | The platform |
| **QNX SDP 8.0** | The software development platform, version 8.0: compiler, libraries, tools | What we build with |
| **QNX Everywhere** | The programme offering SDP 8.0 free for non-commercial use | Our licence |
| **microkernel** | A kernel that does very little itself; drivers and filesystems run as ordinary processes | Why a filesystem can be our own program |
| **resource manager** | A user process that registers a path and answers file requests for it | `wfs-tree` and `wfs-armdrv` |
| **pathname space** | The system-wide table of who serves which path | Where `/world` and `/dev/arm0` are attached |
| **message passing** | One thread sends a message and waits; another receives it, works, and replies | All process-to-process calls |
| **send / receive / reply** | The three steps of a QNX message exchange | Every request |
| **send-blocked**, **reply-blocked** | A sender waiting to be received; a sender waiting for the reply | A shell during `mv` is reply-blocked |
| **receive ID** | A handle identifying a received message, used to reply later | How the tree holds a reply |
| **channel**, **connection** | Where a server receives; what a client holds to send | Between every pair of processes |
| **pulse** | A tiny, fixed-size, non-blocking message | Timer ticks; heartbeat; stop; completion notices |
| **priority inheritance** | A server handling a message runs at the sender's priority | An urgent request is not stuck behind slow ones |
| **priority inversion** | A high-priority thread waiting on a low-priority one | What inheritance prevents |
| **scheduling policy** | How threads of equal priority share a CPU (FIFO, round-robin) | The loop uses FIFO |
| **timer** | A kernel object that delivers an event after a time or at a period | Drives the 1 kHz loop |
| **clock period** / **tick** | The kernel's time resolution | Must be fine enough for 1 ms |
| **shared memory** | A memory region mapped by several processes | The scene block |
| **process isolation** | Each process has its own memory; one crashing does not corrupt another | Why helpers can be killed safely |
| **security policy** | Rules that limit what each process type may do | Restricting who may attach paths and connect to the driver (if implemented) |
| **`qcc`** | The QNX compiler front end | Builds everything in `qnx/` |
| **`mkqnximage`** | A tool that builds a bootable QNX image for an emulator | Makes our QEMU image |
| **`pidin`** | A tool that lists processes and threads | Debugging |
| **kernel event trace** | A recording of scheduling and messaging events | Evidence for priorities (if done) |
| **QEMU** | An emulator that runs the QNX image on the laptop | Our target |
| **target**, **host** | The machine that runs QNX; the machine we develop on | QEMU guest; the Windows laptop |
| **`aarch64le`**, **`x86_64`** | Processor architectures | We target `x86_64`; ARM is optional |
| **`// VERIFY IN QNX 8.0:`** | A marker in code or docs for an unchecked QNX fact | Removed only after checking |

---

# 6. Robotics terms

For readers who know operating systems better than robots.

| Term | Plain meaning |
| --- | --- |
| **arm** | The robot manipulator: seven joints and a gripper |
| **joint** | One rotating connection between two links |
| **link** | A rigid segment of the arm |
| **gripper** | The two-finger hand |
| **end effector** | The working end of the arm (here, the gripper) |
| **degrees of freedom** | Independent ways to move; our arm has seven |
| **pose** | A position and an orientation together |
| **joint space** | Describing the arm by its seven joint angles |
| **Cartesian space** | Describing the gripper by its pose in the world |
| **forward kinematics** | Joint angles → where the gripper is |
| **inverse kinematics (IK)** | Where the gripper should be → joint angles that get it there |
| **Jacobian** | The matrix relating small joint motions to small gripper motions |
| **damped least squares** | A stable way to solve IK step by step |
| **null space** | Joint motion that does not move the gripper (a seven-joint arm has spare freedom) |
| **trajectory** | Joint positions (and velocities) as a function of time |
| **path** (motion) | The sequence of configurations, without timing. Not to be confused with a file path; say "motion path" when unclear |
| **waypoint** | A configuration the path passes through |
| **time parameterisation** | Giving a path timing that respects speed and acceleration limits |
| **collision check** | Testing whether the arm or held object would touch anything |
| **sampling planner (RRT)** | A planner that finds a path by trying random configurations |
| **grasp** | How the gripper holds an object: where, from which direction, how wide |
| **approach**, **retreat** | The straight moves into and out of a grasp or placement |
| **transit** | The carry between pick and place |
| **pick and place** | The whole sequence |
| **payload** | The heaviest object the arm may carry |
| **reach** | How far the gripper can get from the base |
| **workspace** | The volume the arm may move in |
| **control loop** | Code that runs at a fixed rate, comparing desired and actual and commanding the motors |
| **1 kHz** | A thousand times a second; one cycle per millisecond |
| **gains (Kp, Kd)** | How strongly the controller reacts to position and velocity error |
| **torque** | Twisting force at a joint |
| **tracking error** | Difference between commanded and actual joint position |
| **lateness** / **jitter** | How late a loop cycle started; the variation in that |
| **overrun** | A cycle that started more than one period late |
| **heartbeat** | A regular signal showing a process is alive |
| **latch** | A state that stays set until deliberately cleared |

## 6.1 Perception terms

| Term | Plain meaning |
| --- | --- |
| **depth image** | An image where each pixel is a distance |
| **RGB-D** | Colour plus depth |
| **point cloud** | The depth image turned into 3D points |
| **intrinsics**, **extrinsics** | The camera's internal geometry; its pose in the world |
| **plane fit (RANSAC)** | Finding a flat surface in a point cloud by repeated random trial |
| **inlier** | A point that agrees with the fitted model |
| **voxel grid** | Dividing space into small cubes to thin out points |
| **cluster** | A group of nearby points, taken to be one object |
| **segmentation** | Splitting the cloud into objects |
| **primitive fit** | Describing a cluster as a box, cylinder or sphere |
| **bounding box** | The smallest box around a cluster |
| **track** | One object followed over time |
| **data association** | Deciding which new cluster is which existing track |
| **gate** | The maximum distance at which a cluster may match a track |
| **occlusion** | Something blocking the camera's view |
| **relation** | A fact like "A is on B" or "A is in C" derived from geometry |
| **vision-language model (VLM)** | A model that answers questions about an image in text |
| **crop** | The part of the image around one object, sent for naming |

---

# 7. Safety terms

| Term | Meaning |
| --- | --- |
| **layer** | One of five independent checks between a request and the motors |
| Layer 1: **permissions** | File permission check in the tree |
| Layer 2: **referee** | Physics and rule checks before planning |
| Layer 3: **planner limits** | Collision, joint and speed limits in planning |
| Layer 4: **driver limits** | The driver clamps or refuses commands outside hard limits |
| Layer 5: **safety monitor** | An independent process that can stop the arm |
| **hard limit** | A limit in the driver that nothing above it can override |
| **protective stop** | The safety monitor stopping motion by itself |
| **emergency stop** | A person setting the latch |
| **safe state** | Arm holding position, gripper unchanged, no new motion accepted |
| **intruder** | Something unexpected inside the workspace |
| **fail-safe** | Failing in the direction of not moving |

**Words never used about WorldFS:** "certified", "safety-rated", "compliant", "collaborative-safe", "guaranteed". It is none of those.

---

# 8. Business and walkthrough terms

| Term | Meaning |
| --- | --- |
| **kitting** | Collecting the parts for one order or assembly into one container |
| **pick list** | The list of parts and quantities for an order |
| **stock** | Parts on the shelf; also the name of the warehouse group that owns them |
| **changeover** | Switching a cell from one product or job to another |
| **integration** | The work of making a robot do a specific job in a specific place |
| **integrator** | A company that does that work |
| **cell** | One robot with its bench, tools and guarding |
| **high mix, low volume** | Many different products, few of each |
| **audit log** | The append-only record of every request and its result |
| **shift report** | A summary derived from the audit log |
| **controlled item** | An object only certain people may move (the solvent) |
| **supervisor** | The warehouse group allowed to move controlled items |
| **operator** | The person typing commands in the walkthrough |
| **cookbook** | The collection of short example scripts |
| **scene** (video) | One numbered part of the walkthrough script. Not the same as the perception scene; say "warehouse scene" or "video scene" when unclear |

---

# 9. Process and project terms

| Term | Meaning |
| --- | --- |
| **P0**, **P1** | Must be in the submission; nice to have |
| **core slice** | The 15 P0 features that make the central walkthrough work |
| **milestone (MS-n)** | A dated checkpoint with an exit test |
| **acceptance test (AT-x)** | The test that says a feature is done |
| **contract test (`c_*`)** | A test of a property that must never break |
| **invariant (I-n)** | A statement that is always true of the system |
| **requirement (FS-n)** | A numbered rule in the filesystem specification |
| **unknown (U-n)** | A fact we have not yet verified |
| **decision (D-n)** | A recorded design choice |
| **open point (OP-n)** | An unsettled question for the user |
| **protected file** | A file that changes only with an approved plan and a review |
| **plan** (agent) | A short written proposal before code: change, files, why, verify, risk |
| **review** | A different model tier reading a change against a checklist |
| **escalation** | Handing a problem to Opus after two failed attempts |
| **task** (agent) | One unit of agent work. Not a job (which is a move) |
| **session** | One continuous run of an agent |
| **handover** | The note that lets the next session start cold |
| **replay mode** | Running with cached model answers; no key, no GPU |
| **local mode**, **hosted mode** | A model on the laptop; a model over the network |
| **truth mode** | Perception bypassed with plant ground truth (development only) |
| **lock-step** | The plant advancing one step per command, for repeatable tests |
| **Opus**, **Sonnet**, **Haiku** | The three model tiers: planner and reviewer; implementer; small tasks |

---

# 10. Abbreviations

| Abbreviation | Expansion |
| --- | --- |
| AT | Acceptance test |
| FK, IK | Forward, inverse kinematics |
| FS | Filesystem (and the prefix for filesystem requirements) |
| IPC | Inter-process communication |
| IST | India Standard Time (UTC+5:30) |
| ET | US Eastern Time |
| kHz | Kilohertz |
| LLM | Large language model |
| MS | Milestone |
| µs, ms | Microsecond, millisecond |
| RGB-D | Colour plus depth |
| RRT | Rapidly-exploring random tree |
| RTOS | Real-time operating system |
| SDP | Software development platform |
| SHM | Shared memory |
| UDP, TCP | Network protocols |
| VLM | Vision-language model |
| WFS | WorldFS (code prefix) |

---

# 11. Confusable pairs

| Do not confuse | With | Difference |
| --- | --- | --- |
| **object** | **place** | An object can be moved; a place cannot |
| **refusal** | **failure** | Before motion; after motion started |
| **stop** | **pause** | Latched until cleared by a person; clears by itself |
| **label** | **name** | What a model suggests; what the file is called |
| **measured** | **estimated** | From geometry or sensors; from a model, with a margin |
| **job** | **task** | A move in progress; a unit of agent work |
| **job** | **order** | One move; a customer's tote |
| **rule** | **security policy** | A site rule in a text file; a QNX mechanism restricting processes |
| **mode** (run) | **mode** (file) | `observe`/`simulate`/`act`; permission bits. Say "run mode" or "file mode" when unclear |
| **path** (file) | **path** (motion) | A name; a sequence of arm configurations |
| **scene** (perception) | **scene** (video) | The current set of objects; a numbered part of the walkthrough |
| **scene** | **world** | What perception currently believes; the physical workspace |
| **plant** | **planner** | The simulated arm and bench; the process that makes trajectories |
| **controller** | **driver** | Runs the loop; talks to the hardware |
| **verification** | **validation** | The camera confirming a move; (not used) |
| **host** | **target** | The laptop; QNX in the emulator |
| **truth** | **scene** | What is; what we believe |
| **lateness** | **latency** | How late a cycle started; how long something took. Use "duration" for the second |

---

# 12. Naming rules for code

| Thing | Rule | Example |
| --- | --- | --- |
| Binaries | `wfs-<role>` | `wfs-tree` |
| Functions | `<module>_<verb>_<noun>`, lower snake case | `referee_check_payload` |
| Types | `wfs_<noun>_t` | `wfs_object_t` |
| Constants | `WFS_<AREA>_<NAME>[_UNIT]` | `WFS_VERIFY_TOL_M` |
| Messages | `MSG_<NOUN>_<VERB>` | `MSG_MOVE_REQ` |
| Pulses | `PULSE_<MEANING>` | `PULSE_VERIFIED` |
| Enumerators | `<TYPE>_<VALUE>` | `STATE_OCCLUDED` |
| Files | Lower case, one topic | `connect.c`, `perm.c` |
| Tests | `test_<module>_<topic>`, `c_<property>` | `c_reply_once` |
| Environment variables | `WFS_<AREA>_<THING>[_UNIT]` | `WFS_MODEL_TIMEOUT_S` |
| Units in names | Suffix when not obvious | `_m`, `_kg`, `_rad`, `_us`, `_ms`, `_ns` |

Identifiers use the terms in sections 1 to 3. `item`, `entity`, `thing`, `loc`, `bin`, `cmd` (for a move) do not appear in code.

---

# 12b. The vocabulary in one worked sentence

A paragraph that uses the core terms correctly. Read it to check your own usage.

> The **operator** types `mv /world/shelf/gear /world/orders/1042/`. The shell sends a **request** (a `rename`) to the **tree**. The tree checks **permissions**, then asks the **referee**, which reads the **scene** and finds the **object** `gear` **visible** on the **place** `shelf`, light enough, with room in the **tote**. The request becomes a **job** in the **queue**. The **planner** produces a **trajectory**; the **controller** follows it at 1 kHz through the **arm driver**, while the **safety monitor** watches. While carried, the gear is **held**. After release, **eyes** sees it in the tote, the **scene keeper** updates the scene, and **verification** succeeds. Only then does the tree reply, and the prompt returns. Had the gear been too heavy, the request would have been a **refusal** with "File too large" and a **reason** in `/world/.wfs/why`; had it slipped mid-carry, a **failure** with "Input/output error".

The same paragraph, wrong (every bold word is a mistake):

> The **user** runs a **command**. The **filesystem server** asks the **validator**, which checks the **item** in the **bin**. The **task** goes to the **motion node**… the **camera module** **confirms** it and the **error** is shown.

---

# 12c. Units and frames

| Quantity | Unit | Note |
| --- | --- | --- |
| Length, position | metre | Three decimals in output |
| Mass | kilogram in `.mass`; gram in `st_size` | The only place grams appear |
| Angle | radian in code; degree only in user-facing explanations | |
| Time | second in output; ns, µs, ms in code with suffixes | |
| Force | newton | Gripper force |
| Speed | m/s; rad/s | |
| Frequency | Hz | |

| Frame | Meaning | In code |
| --- | --- | --- |
| **bench frame** | Origin at the arm's base on the bench; X forward, Y left, Z up. All user-visible positions | `_b` |
| **camera frame** | The camera's own axes | `_c` |
| **gripper frame** | Attached to the gripper | `_g` |
| **place frame** | Origin at a place's corner; used for placement search | `_p` |

A position with no frame stated is in the bench frame.

---

# 12d. Words in the video

The narration uses a smaller vocabulary than the code. These substitutions apply **only** to spoken and on-screen video text (`competition-rules.md`: no third-party trademarks).

| In the repository we say | In the video we say |
| --- | --- |
| The simulator's name | "a physics simulation" |
| The arm maker's name | "a seven-joint arm" |
| A model's or provider's name | "a vision-language model", "a language model" |
| The emulator's name | "an emulator" (naming it is probably fine, but generic is safer; VERIFY) |
| Resource manager | "a QNX resource manager" (QNX's own term; fine) |
| The helper | "a small helper command" |
| Coprocessor | "a model running outside QNX" |

---

# 13. Adding or changing a term

1. Check that no existing term already covers it.
2. Add a row in the right section, with "Not" synonyms if there are tempting ones.
3. If it appears in user-facing text, add it to `content.md`.
4. If it renames something, change every use in the same commit (`git grep`), and note the rename in `diff.md`.
5. A rename of anything in section 1 or 2 needs the user's approval; those words are in the video.

---

# 14. Instructions for AI agents

- Use the bold term. Do not introduce a synonym for variety.
- When you meet an unfamiliar word in a task description, look here before guessing.
- When you need a new concept, add the term here in the same change.
- In user-facing text, also follow `content.md`.
- Do not use any word from the "never used" list in section 7 in any file.
- If two documents use different words for the same thing, that is a documentation bug: fix both to match this file and note it in `diff.md`.
- Glossary upkeep is Haiku work.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `content.md` | The sentences built from these words |
| `ui-design.md` | Where the words appear on screen |
| `filesystem-spec.md` | The exact behaviour behind section 4 |
| `technical-doc.md` | The structures and messages named here |
| `architecture.md` | The nine processes |
| `mental-model.md` | The ideas behind the words |
| `config-thresholds.md` | Constants named by section 12's rule |
| `models.md` | The three model tiers |
