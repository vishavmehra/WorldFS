# WorldFS — Design Document (WHAT and WHY)

| Field | Value |
| --- | --- |
| Document | `docs/design-doc.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. No code exists yet; every number is a target unless marked measured |
| Owner / authority | The user. This is the single source of truth for WHAT we build and WHY |
| Edit policy | Keep in sync. If a feature changes, change it here first, then in `technical-doc.md` |
| Related | `technical-doc.md` (how), `features.md` (full list), `filesystem-spec.md` (exact contract), `walkthrough.md`, `business-case.md`, `competition-rules.md` |

---

# 0. Purpose and how to use this document

## 0.1 Why this document exists

WorldFS has many moving parts: a filesystem, a vision pipeline, a physics referee, a motion planner, a real-time controller and a safety monitor. Without one document that says what each part is *for*, three things go wrong:

- **Scope drifts.** Someone adds a clever feature that does not serve the walkthrough, the judges or the buyer, and a core feature slips.
- **Parts disagree.** The filesystem returns one error code, the docs promise another, and the walkthrough narration says a third.
- **The "why" is lost.** A later session "fixes" a deliberate choice (for example, that `cp` is refused) because nobody wrote down the reason.

## 0.2 How to read it

- This document says **what** and **why**. It never says how. Code-level detail is in `technical-doc.md`.
- Every feature carries a priority tag.

| Tag | Meaning | Rule |
| --- | --- | --- |
| **P0-core** | One of the 15 features that must ship by the deadline | Never cut |
| **P0** | Part of the full prototype | Cut only in the published cut order (`roadmap.md`) |
| **P1** | Makes it a complete product | After the deadline, or if ahead |
| **P2** | Nice to have | Only if someone asks |

- Feature IDs (B1, N3, A7, W2, M1 and so on) are defined in `features.md` and used everywhere.
- When this document and the code disagree, stop and tell the user.

---

# 1. One-line idea and tagline

**Idea:** A QNX resource manager that mounts a physical space as a directory tree, so that renaming a file makes a robot arm move the real object.

**Tagline:** *Every program that works with files now works with the physical world.*

**Thirty-second version:** A camera looks at a bench. Vision models name what they see. Those objects appear as folders under `/world` on a QNX machine. Type `mv /world/shelf/gear /world/orders/1042/` and a robot arm picks up the gear and puts it in order 1042's tote. Type `chmod a-w` on the solvent bottle and the arm refuses to touch it. Try to put a 3 kg motor in the tote and the answer is "File too large". Nothing here is a new command. It is the ordinary tools every computer already has, pointed at reality.

**Name:** WorldFS means "the world, as a file system". It follows the naming habit of real filesystems (`procfs`, `sysfs`, `tmpfs`), so an engineer understands it on sight.

---

# 2. Core equation

```
WorldFS = (what the camera sees) as files
        + (what physics and the site allow) as permissions and error codes
        + (a robot arm) as the thing that makes rename() true
```

## 2.1 Value proposition, by audience

| Audience | What they get | Why they care |
| --- | --- | --- |
| A small manufacturer or lab | Robot jobs written as shell scripts or driven by a spreadsheet | Integration is commonly quoted at several times the robot's price; the skills to do it are scarce |
| An IT administrator | A robot controlled with permissions, groups, logs and scripts they already know | No new mental model, no new training |
| A robot integrator | A reusable layer between "customer's software" and "robot" | Less custom code per customer |
| A QNX judge | QNX's own signature mechanism, the resource manager, taken somewhere unexpected | It shows the platform's design is powerful, not just its speed |
| An AI agent | A robot it can drive with `ls`, `cat` and `mv` | Language models already know shell; no robot API to learn |

## 2.2 What WorldFS is not

| Not | Why we say so |
| --- | --- |
| A new robot programming language | The point is that there is nothing new to learn |
| A general robot brain | It does pick-and-place of rigid objects. It does not fold laundry |
| A safety-certified system | Nothing here is certified. We say so everywhere |
| A simulator | The simulator stands in for hardware. The product is the QNX software |
| A Linux FUSE filesystem ported to QNX | It is built on QNX's native resource manager framework from the start |

---

# 3. Design pillars

Five pillars. Each has a test. If a change fails a pillar's test, the change is wrong or the pillar must be changed on purpose in `decisions.md`.

## 3.1 Pillar 1: Nothing new to learn

**Meaning:** Every interaction uses a tool the user already has: `ls`, `mv`, `rm`, `cat`, `chmod`, `find`, `grep`, `tail`, a file manager, a script.

**Why:** The value is in the absence of a new interface. The moment we add `worldfs-move --object apple --to bowl`, we are one more robot API.

**Broken when:** A core action can only be done through our own `wfs` helper. The helper may offer conveniences (`wfs why`, `wfs undo`), never the only path.

## 3.2 Pillar 2: Every operation keeps its ordinary meaning

**Meaning:** `mv` moves. `rm` removes. `chmod` controls access. `stat` reports size and times. We extend meanings to the physical world; we never invert or surprise.

**Why:** Existing programs only work if the filesystem behaves the way they expect. A file manager that sees a successful `rename` must find the file at the new path.

**Broken when:** An operation succeeds but the tree does not reflect it, or an operation does something a Unix user would not predict from its name.

## 3.3 Pillar 3: The tree never lies

**Meaning:** What `ls` shows is what the camera currently believes, and a write reports success only after the camera has confirmed the result.

**Why:** A filesystem that says the gear is in the tote when it fell on the floor is worse than no filesystem. Trust is the product.

**Broken when:** A `mv` returns 0 and the object is not where the tree says; or stale information is shown without `.seen` growing.

## 3.4 Pillar 4: Refuse early, explain fully

**Meaning:** Anything impossible, forbidden or unsafe is refused before a motor turns, with a standard error code and a one-sentence reason in `.wfs/why`.

**Why:** A refusal costs nothing. A failed motion costs time, and on real hardware it costs parts. Clear reasons make scripts debuggable.

**Broken when:** The arm starts a motion that a check could have predicted would fail; or a refusal gives no reason.

## 3.5 Pillar 5: QNX does the heavy lifting, visibly

**Meaning:** Wherever QNX has a mechanism for the job (resource managers, message passing with priority inheritance, pulses, security policies, the High Availability Manager, kernel tracing), we use it and point to it.

**Why:** The judging criteria reward effective, non-trivial QNX use, and the organisers warn that naming QNX in the README is not enough.

**Broken when:** A portable shortcut replaces a QNX mechanism without a decision record; or a QNX mechanism is used but nobody can find where.

---

# 4. How the judging criteria are met

Four criteria, equal weight. Stage one is pass or fail on fitting the theme and using QNX 8.0.

| Criterion | What the rules ask | Our answer | Evidence a judge can check |
| --- | --- | --- | --- |
| Technological implementation | Quality of the build; effective, non-trivial QNX use | Nine cooperating QNX processes; a full filesystem resource manager; a 1 kHz loop with measured jitter; security policy; supervised restarts; a kernel trace | `qnx-evidence.md`; `results/`; the code |
| Design | A complete product, not a proof of concept | One mount point, a manual page, clear errors, a helper, a dashboard, three modes, dry runs, an audit log, order workflows | The walkthrough; the README; `features.md` |
| Potential impact | A credible case for a real problem in a market QNX serves, and why QNX fits | Robot integration cost and skill shortage; file operations as the interface; three first markets | `business-case.md`; the order-packing scene |
| Innovation and AI creativity | A creative, non-obvious QNX use | QNX's own driver mechanism mounting physical reality; AI used to populate the tree, to estimate physical properties, and as an agent that needs no robot API | The whole walkthrough |

## 4.1 Bonus prizes

| Prize | Our case |
| --- | --- |
| Best Use of QNX-specific Technologies | The project is built *on* the resource manager framework, not merely on QNX. Fourteen handlers, priority inheritance, pulses, security policy, High Availability Manager |
| Best Codelab / Tutorial (P1) | "Mount anything: write a filesystem resource manager for QNX 8.0", distilled from the simplest slice of `wfs-tree` |
| Community Choice | A five-second clip of `mv` moving an object is understandable without sound |

A project can hold one overall prize and one bonus prize. See `competition-rules.md`.

---

# 5. Context: who needs this and why now

## 5.1 The problem

Buying a robot arm is no longer the hard part. Making it do a specific job, connecting it to the software a business already runs, and changing that job next month is the hard part. It takes people with rare skills and it costs more than the robot.

Evidence, with sources, is in `business-case.md`. In short:

- A robot maker's rule of thumb puts a fully integrated cell at four to six times the robot's price, counting safety, tooling and programming.
- In a 2025 survey of US manufacturers, 39% named lack of internal automation expertise as a major challenge.
- An industry association describes the gap between buying a robot and deploying a working system as one of the most persistent barriers for small manufacturers.

Those figures cover the whole cell. WorldFS addresses only the programming and software-connection share. How large that share is for pick-and-place work is something we should measure, not assume.

## 5.2 The insight

Almost every business already runs on files: order exports, pick lists, stock spreadsheets, shared folders, scheduled scripts. Every operating system, every language and every AI model already knows how to list, read, move and protect files.

If physical objects *are* files, then all of that existing software and skill applies to a robot with no translation layer.

## 5.3 Why QNX

| QNX property | Why it matters here |
| --- | --- |
| Any user process can own part of the path tree | The filesystem is an ordinary program, not a kernel module |
| Hard real-time scheduling | A slow, jittery vision pipeline can share a machine with a 1 kHz control loop |
| Process isolation by design | Vision, filesystem, planner and driver each crash alone |
| Priority inheritance over messages | An urgent stop overtakes a queued move with no special code |
| Security policies | Only the driver may touch the arm, enforced by the OS |
| QNX's markets | Robotics and medical devices are where QNX already sells |

## 5.4 First three markets

| Market | The job | Why files fit |
| --- | --- | --- |
| Kitting and order assembly | Pick parts from shelves into a tote per order | An order is a directory; a pick list is a file |
| Laboratory handling | Move samples and consumables between racks and storage | Permissions say who may handle what; the audit log is the chain of custody |
| Machine tending and sorting | Feed a machine and sort what comes out | Arrivals are events on a stream; sorting is a loop over a directory |

The walkthrough uses the first, because it is the easiest to understand and uses rigid, separate objects.

---

# 6. Core user flow

## 6.1 The loop

Every use of WorldFS is the same four steps.

| Step | User does | System does | Time (target) |
| --- | --- | --- | --- |
| 1. Look | `ls`, `cat`, `find`, `tail -f` | Serves the current scene from shared memory | Under 1 ms |
| 2. Decide | Writes a command or a script | Nothing | Human time |
| 3. Ask | `mv`, `rm`, `chmod`, or any program that calls them | Checks permission, physics and rules; plans; moves; verifies | Under 1 ms to refuse; 5 to 15 s to move |
| 4. Confirm | Reads the exit status, or `ls` again | Returns 0 or an error code; updates the tree | Immediate |

## 6.2 Key decisions the user makes

| Decision | How it is expressed |
| --- | --- |
| What to move where | The two paths in `mv` |
| Who may move what | `chown`, `chmod`, groups |
| Where the arm may not go | Removing search permission on a zone |
| What the site forbids | Lines in `.wfs/rules` |
| Whether to try before doing | `simulate` mode or a dry run |
| How careful to be | `.fragile` on an object; `slow` rules |

## 6.3 Session shapes

| Shape | Example | Who |
| --- | --- | --- |
| Interactive | An operator moves a few items by typing or dragging | Anyone |
| Automated | A shell loop sorts the bench | A technician |
| Data-driven | A script reads an order CSV and packs totes | An IT administrator |
| Event-driven | A watcher reacts to arrivals in the inbox tray | A technician |
| Scheduled | A nightly job tidies the bench | An IT administrator |
| Agent-driven | A language model is asked to pack an order | Anyone |

---

# 7. System: the tree

**Features:** B1, B2, B4, A8, A9, A14, C8. **Priority:** B1, B2, B4 are P0-core.

## 7.1 What it is

`/world` is a directory tree that mirrors the physical scene.

| Thing | Appears as | Why this choice |
| --- | --- | --- |
| A place (surface, container, zone) | A directory | Things are *in* or *on* it |
| An object | A directory | Objects can hold objects (a tote holds gears), and need properties |
| A property | A dot-file inside the object | `ls` shows contents; `ls -a` shows what the thing is |
| A live query | A directory of symbolic links (`by-class/`, `by-color/`) | Works like `/dev/disk/by-id` |
| System control | Files under `.wfs/` | Hidden from a casual `ls`; no new commands needed |

## 7.2 Why objects are directories and not files

We considered making each object a plain file. We rejected it because:

- A tote with parts in it must be both an object (it can be moved) and a container (things are in it).
- Properties need a home. Dot-files inside a directory are readable with `cat`; extended attributes would need special tools.
- `mv` of a directory is still a single `rename`, so nothing is lost.

Recorded as a decision in `decisions.md`.

## 7.3 What `ls -l` means

| Column | Meaning |
| --- | --- |
| Mode, owner, group | Who may move it |
| Size | Mass in grams |
| Time | When it last moved |
| Name | The model's label, or the user's rename |

**Why mass as size:** it makes `du` report load, `find -size` find heavy things, and "File too large" the natural error for over-payload. It turns a pun into a consistent system.

## 7.4 Names

- The vision model's class is the default name. Duplicates get a suffix: `gear`, `gear.2`.
- A name follows the object's identity through moves and brief occlusion.
- A user rename wins over the model from then on.

**Why stable names matter:** scripts refer to objects by path. If names flickered, nothing could be automated.

## 7.5 Edge cases

| Case | Behaviour |
| --- | --- |
| Vision cannot name a new object yet | It appears as `unknown.1` until naming returns |
| Vision mislabels | The user writes the right class to `.class`; it sticks |
| An object leaves the camera's view | It stays in the tree; `.seen` grows; after 5 s with a clear view it is removed |
| An object falls off every known place | It appears in `/world/lost+found` |
| Two identical objects swap places while unseen | Identities may swap. We accept this and say so |

---

# 8. System: reading the world

**Features:** B2, A1, A2, H3, H4, H7. **Priority:** B2 is P0-core; the rest P0.

## 8.1 What reading offers

| Need | Command | Result |
| --- | --- | --- |
| What is here? | `ls /world/shelf` | Names of objects on the shelf |
| Where exactly? | `cat gear/.pose` | Position and orientation |
| Is it still there? | `cat gear/.seen` | Seconds since last confirmed |
| Tell me when it moves | `tail -f gear/.pose` | A new line on every move |
| What happened? | `tail -f .wfs/events` | A line per arrival, departure, appearance |
| What is heavy? | `find /world -size +500` | Objects over 500 g |
| What moved today? | `find /world -newer mark` | Objects moved since a marker |
| Give me a record | `tar cf scene.tar /world` | A snapshot of the whole scene |

## 8.2 Design rules for reading

- **Reads never block on motion.** They are answered from a shared snapshot. Why: monitoring must keep working while the arm is busy.
- **Every property is one short line of text.** Why: `cat`, `grep`, `cut` and `awk` work without a parser.
- **Reading out of the world is always allowed** (subject to read permission). Copying a property file to disk is fine. Why: information is free; matter is not.
- **Live streams wake only on change.** Why: a `tail -f` that polls wastes the CPU the control loop needs.

---

# 9. System: changing the world

**Features:** B3, B5, B6, A5, A6, A7, A10. **Priority:** B3 is P0-core.

## 9.1 Operations and their physical meaning

| Operation | Physical meaning | Why this mapping |
| --- | --- | --- |
| `mv a/x b/` | Pick x from a, place it in b | `rename` already means "this thing is now there" |
| `mv x y` (same directory) | Relabel only | A rename within a directory changes a name, not a location |
| `rm x` | Carry x to the bin | The nearest physical meaning of "delete" |
| `mkdir zone` | Define a named zone on a surface | A directory is a place |
| `rmdir zone` | Remove an empty zone | Same |
| `touch x` | Look again at x | "Update the access time" becomes "observe now" |
| `chmod`, `chown` | Change who may move x or enter a zone | Unchanged meaning, physical effect |
| `ln -s x link` | A name that follows x | Symbolic links already follow their target |
| `flock x` | Reserve x | Advisory locks already mean "mine for now" |

## 9.2 What is deliberately refused

| Operation | Refusal | Why |
| --- | --- | --- |
| `cp x b/` | Operation not permitted | Matter cannot be copied. The tree must never show stock that does not exist |
| `touch newthing` | Operation not permitted | Matter cannot be created |
| `ln x b/x` (hard link) | Too many links | One object, one location |
| Writing to `.pose` | Permission denied | Position is measured, not declared. Use `mv` |

These refusals are features. They are the proof that the filesystem follows physics, and they are memorable in the walkthrough.

## 9.3 Atomic moves

A `mv` is all-or-nothing from the caller's point of view.

- **Success** means the camera has confirmed the object at the destination.
- **Failure** means the object has been set down somewhere stable, the scene re-observed, and the tree shows the truth.

**Why:** scripts chain commands. A script must be able to trust an exit status.

## 9.4 One arm, one move

Requests queue. Higher-priority callers go first; within a priority, first come first served.

**Why:** one arm cannot do two things. A visible, fair queue is simpler and safer than clever interleaving.

---

# 10. System: refusals and error messages

**Features:** B7, N7. **Priority:** B7 is P0-core.

## 10.1 The mapping

| Situation | Message the user sees | Why this code |
| --- | --- | --- |
| No such object | No such file or directory | Literal |
| Not allowed | Permission denied | Literal |
| Copy or create | Operation not permitted | The standard "you may never do this" |
| Over payload | File too large | Size is mass |
| Destination full or overloaded | No space left on device | Literal, physically |
| Target out of reach | Result too large | The pose is outside the range |
| No safe path | No route to host | There is no route |
| Carries things that would fall | Directory not empty | It is not empty, and that is the problem |
| Moving, held or locked | Device or resource busy | Literal |
| Not seen recently | Stale file handle | The handle is stale |
| Grasp slipped, result unverified | I/O error | The physical I/O failed |
| Emergency stop during move | Operation canceled | Literal |
| Observe-only mode | Read-only file system | Literal |

## 10.2 The `why` file

Standard error codes are short. After any refusal, `cat /world/.wfs/why` (or `wfs why`) gives one sentence with numbers.

Good example:

> Refused: shelf/upper carries 1.82 kg of a 2.00 kg limit; motor is 3.10 kg (source: prior). Rule: built-in load check.

Bad example:

> Error 28.

**Why both:** programs need codes; people need sentences. Each caller sees only their own last refusal.

---

# 11. System: the referee

**Features:** N2, N3, A3, A4, A5, A6. **Priority:** P0. A reduced version (permission, payload, capacity, reach) is in the core slice.

## 11.1 What it is for

The referee is what separates WorldFS from a file browser with a robot attached. It judges every write against physics, the arm's limits and the site's rules, before anything moves.

## 11.2 The fifteen checks

| # | Check | Asks | Refusal |
| --- | --- | --- | --- |
| 1 | Mode | Is the world accepting writes? | Read-only file system |
| 2 | Existence | Do both ends exist? | No such file or directory |
| 3 | Permission | May this user do this? | Permission denied |
| 4 | Freshness | Has the camera confirmed both recently? | Stale file handle |
| 5 | Availability | Is the object free? | Device or resource busy |
| 6 | Site rules | Does a rule forbid it? | Permission denied |
| 7 | Payload | Can the arm carry it at that reach? | File too large |
| 8 | Graspable | Can the gripper hold it? | Result too large |
| 9 | Clear to lift | Will anything fall off it? | Directory not empty |
| 10 | Capacity | Is there free space at the destination? | No space left on device |
| 11 | Load | Can the destination bear the weight? | No space left on device |
| 12 | Fit | Does it fit through the container's opening? | No space left on device |
| 13 | Stability | Will it rest stably there? | No space left on device |
| 14 | Reach | Can the arm reach every waypoint? | Result too large |
| 15 | Path | Is there a collision-free path? | No route to host |

**Why this order:** cheapest first. Most refusals are decided in microseconds, before any planning.

## 11.3 Site rules

A site writes its own policy as text, one rule per line, in `.wfs/rules`.

```
deny   move   class=solvent        unless group=supervisor
deny   place  any                  on fragile=1
limit  place  on=shelf/upper       load<=2000
keep   class=vial                  upright
slow   fragile=1                   speed<=0.25
zone   bench/left                  closed when hand_present
```

**Why text rules:** changing a site policy should be a one-line edit by the site, not a code change by us. This is the "changeover without reprogramming" claim.

## 11.4 After the move

Approval is a prediction, so the result is checked by the camera. If the object is not where it should be, the tree is corrected and the caller gets an I/O error.

---

# 12. System: permissions and users

**Features:** N1, H6. **Priority:** N1 is P0-core.

## 12.1 The model

Ordinary Unix permissions, with physical effect.

| Bit | On an object | On a place |
| --- | --- | --- |
| Read | May read its properties | May list it |
| Write | May move, rename or discard it | May add to or remove from it |
| Search (execute) | May look inside it | The arm may enter its space |
| Sticky | Not used | Only an object's owner may remove it |

## 12.2 Groups

| Group | May |
| --- | --- |
| `viewer` | Read |
| `mover` | Move what they have write permission on |
| `supervisor` | Also move controlled stock |
| `operator` | Also edit rules, change mode, re-arm after a stop |

## 12.3 Why this matters commercially

Controlled stock, restricted areas and "who did what" are real requirements in labs, pharmacies and factories. Here they come free, using tools an IT department already audits.

---

# 13. System: perception

**Features:** B11, B12, B13. **Priority:** all P0-core.

## 13.1 The split

| Part | Does | Runs on | Why |
| --- | --- | --- | --- |
| Geometry | Finds surfaces, separates blobs, fits shapes, tracks identity | QNX, every frame | Control and physics depend on it; it must not need a network |
| Meaning | Names a blob; says if it is a container or fragile; guesses mass | A large model off the QNX machine, only for new blobs | Large models are slow and need a GPU |

**Rule: models advise, geometry decides.** A model's answer only attaches a name to a blob the depth pipeline already found. Position, size and every physical check come from measured geometry.

## 13.2 Honest limits

| Works | Does not work |
| --- | --- |
| Rigid, separate objects 2 to 12 cm wide | Cloth, liquids, transparent glass |
| A fixed overhead depth camera | A moving camera |
| A tidy bench | Dense clutter and piles |

---

# 14. System: motion

**Features:** B8, B9, A12, A15. **Priority:** B8, B9 are P0-core.

## 14.1 What the user experiences

The user never sees motion planning. They see: the command blocks, the arm moves smoothly, the command returns.

## 14.2 Design choices

| Choice | Why |
| --- | --- |
| Top-down grasps first | Simple, reliable for the warehouse objects |
| Transit at a safe height | Avoids most collisions without search |
| A 1 kHz control loop | The standard rate for arm control; it is the timing claim we measure |
| Slower for fragile or loaded objects | A visible sign the rules are real |
| A driver at `/dev/arm0` | The QNX side cannot tell simulation from hardware |

## 14.3 When motion fails

| Event | What the user sees |
| --- | --- |
| Grasp closes on nothing | One retry, then I/O error |
| Object slips | Arm sets down, I/O error, tree corrected |
| New obstacle appears | Pause, re-plan, or "No route to host" |
| Emergency stop | "Operation canceled" |

---

# 15. System: safety

**Features:** N5, N11, A11, A13. **Priority:** N5 is P0-core.

## 15.1 Five layers

| Layer | Stops |
| --- | --- |
| 1. File permissions | A user moving what they may not |
| 2. Rules and physics | Forbidden or impossible requests |
| 3. Planning | Paths through things or closed zones |
| 4. Driver limits | Any out-of-range command, from anyone |
| 5. Independent monitor | Runaway motion, a hung controller |

**Why layers that do not trust each other:** a bug in the planner must not be able to move the arm outside its limits.

## 15.2 Emergency stop

`echo 1 > /world/.wfs/estop`, or `wfs stop`. It latches. Re-arming needs a deliberate write by an operator.

**Why a file:** it works from any terminal, any script, any remote login, with no client.

## 15.3 What we do not claim

Not certified. Not a substitute for guarding on a real cell. The person-nearby behaviour in P0 is a simple heuristic.

---

# 16. System: business workflows

**Features:** W1 to W6. **Priority:** P0.

## 16.1 Orders as directories

| Path | Meaning |
| --- | --- |
| `/world/orders/1042/` | The tote for order 1042 |
| `/world/orders/1042/.picklist` | What should be in it |
| `/world/orders/1042/.status` | `open`, `complete` or `short` |

## 16.2 The showcase

An ordinary order system exports a CSV. A six-line script reads it and packs each order. The camera checks each tote against its pick list. The audit log records who packed what.

```sh
while IFS=, read order item; do
  mv "/world/shelf/$item" "/world/orders/$order/" || echo "$order $item: $(wfs why)"
done < orders.csv
```

**Why this scene matters:** it is the moment the walkthrough stops being a clever trick and becomes a product. No robot programmer wrote anything.

## 16.3 Supporting features

| Feature | What it adds |
| --- | --- |
| Low-stock events | A bin with a `.min` file raises a `low` event when it runs short |
| Shift report | `wfs report today` summarises moves, refusals and completed orders per user |
| Changeover | A new part type needs a name and maybe one rule line |

---

# 17. System: the language agent

**Features:** M4. **Priority:** P0, second in the cut order.

`wfs ask "pack order 1044"` gives a language model the output of `ls` and asks for shell commands. The commands are dry-run, shown, and then executed.

| Design choice | Why |
| --- | --- |
| The model gets no robot API | The point is that it needs none |
| Commands are shown before running | The user stays in charge |
| The agent runs as the user | It passes the same permissions and physics as a person |
| It is optional | The product must work with no model at all |

---

# 18. System: modes and dry runs

**Features:** N8, A4. **Priority:** P0.

| Mode | Reads | Writes | Use |
| --- | --- | --- | --- |
| `observe` | Yes | Refused | A camera-only digital twin; the safe default |
| `simulate` | Yes | Judged and planned; tree updates as if done; nothing moves | Testing a script |
| `act` | Yes | Real | Production |

A single command can be dry-run by writing it to `.wfs/plan`.

**Why:** being able to test a robot script safely, with no simulator licence and no expert, is a selling point in its own right.

---

# 19. System: resilience

**Features:** N4, N10, M5. **Priority:** N4 P0; N10 P0, third in the cut order.

| If this dies | The user sees | Recovery |
| --- | --- | --- |
| Vision | `.seen` grows; writes refused as stale after 2 s; reads still work | Restarted automatically |
| Scene | Tree frozen; writes stale | Restarted; identities rebuilt |
| Planner | One `mv` fails | Restarted |
| Filesystem | `/world` vanishes briefly | Restarted; remounts |
| Controller | Arm stops within 2 ms | Restarted stopped; operator re-arms |

**Why this is a headline:** it is the plainest demonstration of what a microkernel buys you, and it is a business feature called uptime.

---

# 20. The first ten minutes

What a new user (or a judge following the README) meets, in order.

| Time | Moment | Teaches |
| --- | --- | --- |
| 0:00 | `make start` boots QNX; the dashboard opens | It is one command |
| 0:30 | `ls /world` | The world is a directory |
| 0:45 | `ls -l /world/shelf` | Size is weight; names came from vision |
| 1:15 | `cat /world/shelf/gear/.pose` | Properties are text |
| 1:45 | `mv /world/shelf/gear /world/orders/1042/` | Moving a file moves the object |
| 2:30 | `ls /world/orders/1042` | The tree tells the truth |
| 3:00 | `mv` the motor; "File too large"; `wfs why` | Physics is enforced and explained |
| 4:00 | `chmod a-w solvent`; `mv` refused | Permissions are physical |
| 5:00 | `cp gear ...` refused | The filesystem follows physics |
| 6:00 | The order CSV script | This is a business tool |
| 8:00 | `kill` the vision process | The system survives faults |
| 9:00 | `cat .wfs/timing` | The real-time claim is measured |

**Rule:** the first `mv` must succeed on the first try, every time. If it is flaky, nothing else matters.

---

# 21. Interface: terminal, helper and dashboard

## 21.1 Terminal

The terminal is the primary interface. No colours or special characters are required.

## 21.2 The `wfs` helper

Conveniences only. Everything it does can be done with plain files.

| Command | Does | Plain equivalent |
| --- | --- | --- |
| `wfs status` | Health and mode | `cat .wfs/status` |
| `wfs why` | Last refusal | `cat .wfs/why` |
| `wfs dry mv a b` | Dry run | Write to `.wfs/plan`, read it back |
| `wfs stop` | Emergency stop | `echo 1 > .wfs/estop` |
| `wfs mode act` | Change mode | `echo act > .wfs/mode` |
| `wfs undo` | Move the last object back | `mv` using `.history` |
| `wfs inventory` | CSV of everything | `find` and `cat` |
| `wfs report today` | Shift summary | Read `.wfs/log` |
| `wfs ask "..."` | Language agent | None |

## 21.3 Dashboard

A single web page for the video and for monitoring. Four panes: 3D view of the scene, the tree, the timing graph, the audit log. Read-only. Detail in `ui-design.md`.

---

# 22. Visual and audio direction

| Element | Direction | Why |
| --- | --- | --- |
| Terminal | Dark background, one monospace font, large enough to read in a phone-sized video | Most viewers watch small |
| Dashboard | Quiet, flat, few colours; one accent for "moving" and one for "refused" | The arm is the star, not the interface |
| Scene | Plain bench, plain totes, unbranded objects | The rules forbid third-party trademarks in the video |
| Captions | "QNX 8.0 in QEMU. Simulated arm and scene." throughout | Honesty |
| Audio | Calm narration; no music, or licensed music only | The rules forbid unlicensed music |

---

# 23. Accessibility

| Need | Provision |
| --- | --- |
| Screen readers | The whole product is text in a terminal |
| Colour blindness | The dashboard never uses colour alone; states also carry a word |
| Small screens | The video uses large type and a simple split |
| Non-native English | Plain sentences in `why` messages and docs |
| No sound | The video is fully understandable muted, with captions |

---

# 24. Non-negotiable rules

1. A successful `mv` means the camera has confirmed the object at the destination.
2. Nothing moves without passing the referee.
3. `cp` and creation in `/world` are always refused.
4. The control loop, safety monitor and arm driver never allocate memory or take locks after start-up.
5. Only `wfs-armdrv` talks to the arm.
6. Every claim in the video is true and checkable. Simulation is labelled. Timing is "measured in QEMU".
7. No trademark appears in the video.
8. Every QNX mechanism we claim is listed in `qnx-evidence.md` with a file and line.
9. The product works with no AI model reachable, using replay or the class table.
10. Tunable numbers live in one place.

---

# 25. Out of scope

| Not doing | Why |
| --- | --- |
| Cloth, liquids, transparent objects, dense clutter | Open research problems; promising them would undermine the rest |
| Learned movement policies | Geometry planning is enough for the walkthrough and easier to explain |
| A mobile robot | One arm, one bench |
| Multiple arms (P0) | P1 |
| A real arm (P0) | P1; the driver is designed for it |
| A database | Files are the point |
| A cloud service | Everything runs on one laptop |

---

# 26. Feature summary

Full detail is in `features.md`.

| Group | Count | Core |
| --- | --- | --- |
| Basic | 13 | 11 |
| Necessary | 11 | 2 |
| Required | 7 | 2 |
| Advanced | 15 | 0 |
| Convenience | 8 | 0 |
| Helpful | 7 | 0 |
| Business workflows | 6 | 0 |
| Signature moments | 8 | 0 |
| **P0 total** | **75** | **15** |
| P1 | 29 | — |

---

# 27. North star

*Every program that works with files now works with the physical world.*

When choosing between two designs, pick the one that lets more existing programs work unchanged.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `technical-doc.md` | How each system here is built |
| `features.md` | Every feature with ID, priority and acceptance test |
| `filesystem-spec.md` | The exact contract of `/world` |
| `business-case.md` | Evidence, markets, pricing options |
| `walkthrough.md` | The video script and scene |
| `mental-model.md` | The same ideas with no jargon |
| `decisions.md` | Why each deliberate choice was made |
| `competition-rules.md` | The rules these choices answer to |
| `roadmap.md` | What ships when, and the cut order |
