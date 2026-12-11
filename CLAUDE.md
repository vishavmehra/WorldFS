# CLAUDE.md — WorldFS AI entry point

| Field | Value |
| --- | --- |
| Document | `CLAUDE.md` (repository root) |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Active. Updated 2026-12-09. Pure logic and host tests on main; QNX process glue on the draft branch being ported; SDP 8.0 installed; QEMU bring-up in progress. Nothing is measured on QNX yet |
| Authority | This file wins over any agent memory tool. `docs/constraints.md` wins over this file |
| Edit policy | Ask the user before changing anything here |
| Related | `docs/handover.md`, `docs/constraints.md`, `docs/models.md`, `docs/design-doc.md`, `docs/technical-doc.md` |

---

# 0. Why this file exists

Every AI session starts with no memory of the last one. Without one fixed entry point, four things go wrong on this project:

1. **The budget burns.** The user has a limited token budget and wants it maximised. An agent that reads all 34 documents before a one-line fix wastes most of a session.
2. **QNX APIs get invented.** QNX 8.0 is not Linux. Models have seen far more Linux code than QNX code and will confidently write calls that do not exist on QNX. One invented call can cost a day.
3. **The core gets damaged.** The 1 kHz control loop and the safety monitor are small and delicate. A well-meant "clean-up" there can break the timing numbers the whole submission rests on.
4. **The wrong tool gets used.** The user has more than 40 skills and MCP servers installed. Most are irrelevant to a C project on a real-time operating system. Section 7 says which to use for which job.

Read this file first, every session. Then follow the read order in section 1.

**If the code disagrees with the docs, stop and tell the user.** Do not silently pick one.

---

# 1. Read order

Read only as far down this table as the task needs. Stop when you have enough.

| Order | File | Why | When |
| --- | --- | --- | --- |
| 1 | `CLAUDE.md` | Rules, routing, conventions | Every session |
| 2 | `docs/handover.md` | Where the project is right now and what is next | Every session |
| 3 | `docs/constraints.md` | What you must never touch or do | Every session |
| 4 | `docs/mental-model.md` | How the system thinks, in plain English | First session, or when confused |
| 5 | `docs/design-doc.md` | What we are building and why | Before any feature work |
| 6 | `docs/technical-doc.md` | How it is built | Before any code |
| 7 | `docs/architecture.md`, `docs/flow.md` | Module boundaries and data flow | Before touching more than one module |
| 8 | `docs/filesystem-spec.md` | The exact contract of `/world` | Before touching `wfs-tree` |
| 9 | Everything else | Task-specific | Only when the task names it |

Task-specific look-ups:

| If the task is about | Read |
| --- | --- |
| A tunable number (gain, timeout, threshold) | `docs/config-thresholds.md` |
| Adding a library or package | `docs/dependencies.md` |
| A test, or a failing test | `docs/testing.md` |
| An error that came back | `docs/bugs.md` |
| Why something is the way it is | `docs/decisions.md` |
| Hackathon rules, dates, judging | `docs/competition-rules.md` |
| The video or the Devpost text | `docs/submission.md`, `docs/devpost.md`, `docs/video-script.md`, `docs/walkthrough.md` |
| Models, datasets, simulator assets | `docs/datasets.md`, `docs/assets.md` |
| Which feature is P0 or P1 | `docs/features.md`, `docs/roadmap.md` |
| The dashboard's look | `docs/ui-design.md` |
| Git went wrong | `docs/git-recovery.md` |

---

# 2. The project in one paragraph

WorldFS makes a physical space appear as a directory tree on QNX 8.0. A camera and vision models find objects and name them. A QNX resource manager serves them as files under `/world`. A physics and rules engine decides whether each file operation is physically possible and allowed. A hard real-time controller moves a robot arm so reality matches the filesystem. Typing `mv /world/shelf/gear /world/orders/1042/` makes a simulated arm pick the gear off the shelf and put it in that order's tote. It is an entry for the QNX Global Hackathon 2026, category Robotics & Medical.

**North star:** *Every program that works with files now works with the physical world.*

If a change does not serve that sentence, or does not serve the judging criteria in `docs/competition-rules.md`, it probably does not belong in this project.

## 2.1 Hard facts every session needs

| Fact | Value |
| --- | --- |
| Deadline | 2026-12-15 14:00 US Eastern = 2026-12-16 00:30 India (IST) |
| Our own submit target | 2026-12-15 21:00 IST, leaving 3.5 hours of buffer |
| Target OS | QNX SDP 8.0 (QNX Everywhere, free non-commercial licence) |
| Target machine | QEMU x86_64. Raspberry Pi 5 is optional and unplanned |
| Robot | Simulated 7-joint arm in MuJoCo, on the laptop host |
| Developer machine | Windows laptop, RTX 2060 (6 GB), 32 GB RAM. Linux work happens in WSL2 or a native Ubuntu boot |
| Repository licence | MIT |
| What must be honest | Simulated arm and scene; timing measured in QEMU; nothing is certified |

---

# 3. Tech stack

| Part | Tech | Folder | Notes |
| --- | --- | --- | --- |
| QNX processes (9) | C11, built with `qcc` | `qnx/` | No C++. No external libraries in the core |
| Filesystem manager | QNX resource manager framework | `qnx/tree/` | Process name `wfs-tree`. Serves `/world` |
| Arm driver | QNX resource manager | `qnx/armdrv/` | `wfs-armdrv`. Serves `/dev/arm0` |
| Control loop | C11, timer pulses | `qnx/ctrl/` | `wfs-ctrl`. 1 kHz. No allocation, no locks |
| Safety monitor | C11 | `qnx/safety/` | `wfs-safety`. Highest priority |
| Referee | C11 | `qnx/referee/` | `wfs-referee`. Physics and rules checks |
| Planner | C11 | `qnx/plan/` | `wfs-plan`. Grasp, inverse kinematics, path |
| Scene | C11, shared memory | `qnx/scene/` | `wfs-scene`. Tracker and world model |
| Eyes | C11 | `qnx/eyes/` | `wfs-eyes`. Depth geometry, coprocessor client |
| Ask | C11 or shell | `qnx/ask/` | `wfs-ask`. Language agent, optional |
| Helper | POSIX shell | `qnx/tools/` | `wfs` command |
| Simulated world | Python 3.10+, `mujoco` | `host/plant/` | Runs on the laptop, not on QNX |
| Vision coprocessor | Python | `host/coproc/` | Modes: `replay`, `local`, `hosted` |
| Dashboard | Plain HTML, CSS, JavaScript | `host/dashboard/` | No framework, no build step |
| Tests | Shell and Python | `tests/` | Run on host and on QNX |

## 3.1 Portability rules

- **Everything under `qnx/` must build for both `x86_64` and `aarch64le`.** Why: QEMU is the showcase target, and a Raspberry Pi 5 is the path to real hardware. No inline assembly, no assumptions about pointer size beyond 64-bit.
- **No Linux-only calls in `qnx/`.** No `epoll`, no `inotify`, no `/proc/self`, no `io_uring`, no `eventfd`. Why: they do not exist on QNX or behave differently.
- **`host/` may assume Linux.** It never ships on the target.
- **Pure logic is kept separate from QNX calls.** The referee's checks, the inverse kinematics and the tracker are plain C with no OS calls, so they compile and unit-test on the host. Why: fast tests without booting QEMU.

---

# 4. Coding conventions

## 4.1 Language and style

| Topic | Rule | Why |
| --- | --- | --- |
| C standard | C11, `-Wall -Wextra -Werror` | Warnings hide real bugs in pointer-heavy code |
| Indent | 4 spaces, no tabs | Consistent diffs |
| Braces | Opening brace on the same line | House style; do not reformat existing files |
| Line length | 100 columns | Fits a split screen in the film |
| Function length | Aim under 60 lines | Reviewable by a human in one screen |
| File length | Hard limit 500 lines of C | Forces module boundaries; keeps AI diffs small |
| Globals | Only `static` file-scope, and only in the process's own `main.c` | Hidden shared state breaks crash isolation |
| Dynamic memory | Allowed at start-up. **Forbidden** in `wfs-ctrl`, `wfs-safety`, `wfs-armdrv` after start | Allocation has unbounded time |
| Floating point | `double` in planning, `float` allowed in perception | Precision where it matters |
| Units | SI everywhere: metres, radians, kilograms, seconds | One unit system prevents the classic robot bug |
| Units in names | Suffix when not SI: `_ms`, `_us`, `_deg`, `_g`, `_mm` | Degrees and grams appear only in user-facing text |
| Error handling | Every QNX call's return value is checked | Silent failure is the worst failure on a robot |
| Comments | Say why, not what | The code already says what |

## 4.2 Where numbers and strings live

| Kind | Lives in | Never in |
| --- | --- | --- |
| Tunable numbers (gains, timeouts, thresholds, limits) | `qnx/common/config.h`, documented in `docs/config-thresholds.md` | Scattered literals in `.c` files |
| Process priorities | `qnx/common/prio.h` | Any other file |
| Message type codes | `qnx/common/ipc.h` | Any other file |
| errno mapping | `qnx/referee/why.c` and `docs/filesystem-spec.md` | Ad-hoc returns |
| User-facing sentences (`why` messages) | `qnx/referee/why.c` | Inline in checks |
| Class properties (density, fragile, container) | `data/class_properties.csv` | C source |
| Site rules | `data/site.rules` | C source |

Why: a judge or a new agent must be able to find every number in one place, and the config doc must be able to list them all.

## 4.3 Naming

| Thing | Pattern | Example |
| --- | --- | --- |
| Process | `wfs-<role>` | `wfs-tree`, `wfs-ctrl` |
| Source folder | Role name | `qnx/tree/`, `qnx/ctrl/` |
| Function | `<module>_<verb>_<noun>` | `referee_check_payload()` |
| Type | `<module>_<noun>_t` | `scene_object_t` |
| Constant | `WFS_<AREA>_<NAME>` | `WFS_CTRL_PERIOD_US` |
| Message struct | `wfs_msg_<name>_t` | `wfs_msg_move_req_t` |
| Test file | `test_<module>_<topic>.c` or `.py` | `test_referee_stability.c` |
| Branch | `ai/<short-task>` | `ai/tree-rename-handler` |
| Decision ID | `D-xx` | `D-07` |
| Bug ID | `B-xx` | `B-03` |
| Unknown ID | `U-xx` | `U-01` |
| Risk ID | `R-xx` | `R-02` |
| Acceptance test ID | `AT-xx` | `AT-05` |

## 4.4 Tests

- Every pure-logic function gets a host unit test in the same change.
- Contract tests in `tests/contracts/` are protected. Never delete, skip or weaken one. See `docs/testing.md`.
- A change is not "green" until `make test-host` passes. Target tests (`make test`) run before any merge that touches `qnx/`.

## 4.5 Data-format versioning

- The shared scene block starts with `uint32_t version`. Bump it on any layout change.
- Every message struct in `ipc.h` starts with a `uint16_t type` and `uint16_t version`.
- The coprocessor JSON carries `"v": 1`.
- Why: nine processes restart independently. A restarted process must detect a peer speaking an older layout instead of reading garbage.

---

# 5. How to work

## 5.1 Model routing (read this before spending a token)

The user wants token use maximised. The routing below is a rule, not a suggestion. Full detail is in `docs/models.md`.

| Model | Role | Use it for | Never use it for |
| --- | --- | --- | --- |
| **Opus** | Planner and reviewer. Main agent only | Planning a feature before code. Reviewing a finished diff. Hard reasoning: real-time design, kinematics maths, concurrency. An error that has come back after two failed fixes | Writing routine code. Editing docs. Renames. Running tests. Any sub-agent role |
| **Sonnet** | Implementer | Writing and changing code from an approved plan. Writing tests. Debugging a first-time failure | Planning a feature from scratch. Final review of its own work |
| **Haiku** | Small tasks | Renames, formatting, doc updates, log entries, running commands and reporting output, search-and-summarise, boilerplate from a template | Anything in `wfs-ctrl`, `wfs-safety`, `wfs-armdrv`. Anything needing judgement about timing or safety |

Rules that follow from the table:

1. **Opus is only ever the main agent.** Do not spawn Opus sub-agents. Why: sub-agents re-read context, and Opus context is the most expensive kind.
2. **Opus plans, then hands off.** An Opus plan is 3 to 6 lines plus a file list. Sonnet implements it.
3. **Escalate to Opus on the second failure, not the first.** If Sonnet's fix fails twice on the same error, stop and bring Opus in with the error text and both attempts.
4. **Opus reviews every diff that touches a protected module** (`ctrl`, `safety`, `armdrv`, `tree/connect.c`). Haiku or Sonnet may not approve those.
5. **Haiku does the bookkeeping.** Handover, diff log, bug log and models log entries are Haiku work.
6. **Record which model did what** in `docs/models.md` section 5. Why: when a subsystem misbehaves, knowing who wrote it shortens the hunt.

## 5.2 Budget discipline

- Read the minimum (section 1).
- Do not paste whole files into the conversation. Quote the lines you mean.
- Do not re-read a file you have already read this session unless it changed.
- Prefer a `grep` to a full read when looking for one symbol.
- One task per session where possible. Finish, update handover, stop.
- If a task will clearly exceed the session, say so at the start and propose a split.

## 5.3 Plan before code

Before writing any code, post a plan of 3 to 6 lines and wait for the user's go-ahead unless the user has said to proceed without asking.

Plan format:

```
Change:  <one sentence>
Files:   <list, with new/edit>
Why:     <which feature ID or bug ID>
Verify:  <the exact command and what "pass" looks like>
Risk:    <what could break; which protected files are near>
```

Example of a good plan:

```
Change:  Add the rename connect handler to wfs-tree so mv reaches the referee.
Files:   qnx/tree/connect.c (edit), qnx/common/ipc.h (edit: add WFS_MSG_MOVE_REQ)
Why:     Feature B3 (move by mv)
Verify:  make test-host; then on QNX: mv /world/shelf/gear /world/orders/1042/ returns 0
         and ls shows gear in the tote
Risk:    ipc.h is shared by all nine processes; bump the message version
```

Example of a bad plan: "I'll implement the filesystem." It names no files, no test and no risk.

## 5.4 After code

In this order:

1. Run `make test-host`. If it touches `qnx/`, also `make` for the target.
2. Fix what you broke. Do not weaken a test to make it pass.
3. Update `docs/handover.md` (snapshot and next actions).
4. Append to `docs/diff.md`.
5. If you made a choice someone might "fix" later, append to `docs/decisions.md`.
6. If you hit a bug, a hallucinated API or a surprise, append to `docs/bugs.md`.
7. Add a row to the attribution log in `docs/models.md`.
8. Give the end-of-task report (5.9).

## 5.5 Never invent QNX APIs

This is the single most important working rule.

- If you are not certain a QNX function, flag, header or utility exists in **SDP 8.0** with the signature you are about to use, do not guess.
- Check the installed headers under `$QNX_TARGET/usr/include`, or the QNX 8.0 documentation, or ask the user.
- If you must write the call before it can be checked, mark it:

```c
// VERIFY IN QNX 8.0: resmgr_attach() flag _RESMGR_FLAG_DIR and the io_rename_t layout
```

- Every `VERIFY` marker is listed in `docs/handover.md` under unknowns until someone confirms it on a real build.
- Known traps on QNX 8.0, from the migration notes: interrupt service routines are gone (use interrupt threads); `ClockPeriod()` can no longer change the tick at run time; Qnet is discontinued; `io-pkt` is replaced by `io-sock`.
- Things that exist on Linux and **not** as-is on QNX: `epoll`, `inotify`, `signalfd`, `timerfd`, `eventfd`, `/proc/<pid>/` text files, `sched_setaffinity` with the Linux signature, `prctl`.

## 5.6 Dependencies

- The QNX side has **zero** third-party libraries in P0. Only the C library and QNX's own libraries.
- Do not add a package to the host side without a row in `docs/dependencies.md` and the user's yes.
- Never install a package because a model "remembers" it. Check it exists.

## 5.7 Git

- One branch per AI task: `ai/<short-task>`.
- Checkpoint commit before any risky edit.
- Never `git push --force`, never `git reset --hard` on `main`, never rewrite history. See `docs/git-recovery.md`.
- Merge with `--no-ff` after the user approves.
- Commit message: `<area>: <what changed>` then a blank line then why. Areas: `tree`, `ctrl`, `safety`, `armdrv`, `referee`, `plan`, `scene`, `eyes`, `ask`, `host`, `tests`, `docs`, `build`.

## 5.8 When stuck

- After **two** failed attempts at the same problem, stop. Do not try a third variation.
- Write down: the exact error, what you tried, what you think is wrong.
- If you are Sonnet or Haiku, hand to Opus with that note.
- If you are Opus and still stuck, tell the user and propose the smallest experiment that would tell you more.
- Never "fix" a failure by deleting the test, widening a tolerance or commenting out a check.

## 5.9 End-of-task report

Always end a task with exactly this shape:

```
Done:   <what now works, in one or two sentences>
Files:  <path — new/edited, one per line>
Checks: <commands run and their results>
Next:   <the next concrete step>
Docs:   <which docs were updated>
Model:  <which model did the work, which reviewed>
```

If something is not done, say so in `Done`. "Written" is not "done". "Compiles" is not "works".

---

# 6. Priorities when choices conflict

When two good things pull in different directions, the higher row wins.

| Rank | Priority | Example |
| --- | --- | --- |
| 1 | Hackathon rules and honest claims | Do not show a trademark in the video. Do not call a QEMU number "guaranteed" |
| 2 | Safety and core invariants | The control loop never allocates. The safety monitor outranks everything |
| 3 | A real, non-trivial QNX connection | Prefer a QNX mechanism over a portable shortcut when both work |
| 4 | Shipping the 15 core features on time | Cut P0 extras before risking the core |
| 5 | The first ten seconds of the film | `mv` moving an object must work every single time |
| 6 | Business visibility | The order-packing scene |
| 7 | Everything else | Polish, extra commands, P1 |

---

# 7. Installed tools: which to use for which job

The user has many skills and MCP servers installed. The list below names each one explicitly. **Use only the ones marked "use" for the job named.** If a tool's behaviour is unclear, run its help once and report what it says before relying on it. Do not guess what a skill does from its name.

## 7.1 Design and UI (dashboard, video graphics, diagrams in the write-up)

| Tool | Use for | Notes |
| --- | --- | --- |
| Impeccable | Reviewing and polishing the dashboard's visual quality | Primary design reviewer |
| Taste | Second opinion on visual direction and restraint | Use when the dashboard looks generic |
| Emil Kowalski skill | Interaction and motion details on the dashboard | Small, purposeful motion only |
| Hallmark | Design-quality checks | Use with Impeccable, not instead of |
| GSAP Skills | Animation on the dashboard or title cards | Only if plain CSS transitions are not enough |
| Scroll World | Scroll-driven presentation pages | Only for an optional project landing page |
| Figma MCP | Reading or producing layout drafts | Only if the user shares a Figma file |

## 7.2 Diagrams

| Tool | Use for |
| --- | --- |
| Archify | Architecture diagrams for `docs/architecture.md` and the video |
| Diagram Design | Cleaning up and styling diagrams for the submission |
| Draw IO | Editable diagrams the user may want to change by hand |

Mermaid inside the `.md` files remains the default for diagrams that live in docs. Use the tools above for diagrams that appear in the video or on Devpost.

## 7.3 Token usage and cost

| Tool | Use for |
| --- | --- |
| Caveman | Terse output mode to cut tokens on routine work |
| PonyTail | Token saving, as configured by the user |
| Rtk | Compressing command output before it reaches the model |
| Ccusage | Checking how many tokens a session used |
| OmniRoute | Routing requests between models per section 5.1 |
| Headroom | Watching remaining budget |

Use Ccusage at the end of each session and record the figure in `docs/models.md`.

## 7.4 Memory

| Tool | Use for |
| --- | --- |
| Mem0 | Long-term facts across sessions |
| mempalace | Structured memory, if the user has it populated |
| Cognee | Knowledge-graph memory |
| Agent memory | Per-agent memory |
| Beads | Task and issue tracking memory |

**Rule:** `docs/handover.md` wins over every memory tool. If a memory tool says one thing and handover says another, handover is right and the memory entry is stale. Never store secrets in any memory tool.

## 7.5 Codebase and knowledge

| Tool | Use for |
| --- | --- |
| Context7 | Looking up current library documentation. First stop for MuJoCo and Python APIs |
| Codegraph | Finding callers and dependencies across the nine processes |
| Graphify | Building a graph view of the codebase |
| Understand Anything | Explaining an unfamiliar file or subsystem |
| Open Knowledge | Knowledge-base look-ups |
| Codebase memory MCP | Remembering codebase structure between sessions |

For QNX APIs, Context7 may not have QNX 8.0. If it does not, fall back to the installed SDP headers and the official QNX documentation site. Do not accept an answer about a QNX call from any tool without a source.

## 7.6 Workflow and coding discipline

| Tool | Use for |
| --- | --- |
| SuperPowers | Structured plan, implement, verify workflow |
| planning-with-files (OthmanAdi) | Keeping the plan in files so it survives the session |
| Andrej Karpathy skills | Coding-discipline guidelines: small steps, no speculative code |
| Gstack | The user's stack workflow |
| Task Observer | Watching task progress |
| Prompt Master | Writing prompts for the coprocessor models and for `wfs-ask` |
| Claude Code Setup | Project set-up helpers |

## 7.7 Skill collections

| Tool | Use for |
| --- | --- |
| sickn33 agentic-awesome-skills | Look here for a skill only when no tool above fits |
| shanraisshan claude-code-best-practice | Best-practice reference |
| alirezarezvani claude-skills | Skill collection |
| Ecc | Skill collection |
| Founder skills | The business case, pitch text and Devpost story |

## 7.8 Agents and research

| Tool | Use for |
| --- | --- |
| Open Research | Prior-art and literature searches (for example, the search listed in `docs/handover.md`) |
| Oh my open agent | Multi-agent orchestration, only if the user asks for it |
| Haystack | Retrieval pipelines. Not needed in P0 |

## 7.9 Security

| Tool | Use for |
| --- | --- |
| Cloudflare Security Skill | Security review of the host-side services and the dashboard |
| Strix | Security testing of the coprocessor server and anything that listens on a port |

Run one security pass before submission on: label sanitising in `wfs-eyes`, the coprocessor HTTP server, and the dashboard's read-only link.

## 7.10 Testing and debugging

| Tool | Use for |
| --- | --- |
| Playwright MCP | Driving the dashboard in a browser for tests and screenshots |
| Chrome DevTools MCP | Inspecting the dashboard's console, network and performance |
| Sentry MCP | Not used in this project (no hosted service) |

## 7.11 Backend, deploy and automation

| Tool | Use for |
| --- | --- |
| n8n | Not used in P0. A possible P1 showcase of an order system feeding a CSV |
| Supabase MCP | Not used. There is no database |
| Vercel MCP | Only if an optional landing page is deployed |

## 7.12 Media and documents

| Tool | Use for |
| --- | --- |
| Artlist | Licensed music or sound for the video. Confirm the licence covers a public YouTube upload |
| Unlimited OCR | Reading text out of screenshots or scanned pages, if needed |

## 7.13 3D, motion and video

| Tool | Use for |
| --- | --- |
| Blender MCP | Making or adjusting simple 3D assets for the simulated scene (totes, shelf, bench) and rendering title-card stills |

## 7.14 Installed tools NOT to use on this project, and why

| Tool | Why not |
| --- | --- |
| Supabase MCP | No database in the design. Adding one adds a dependency and a failure point |
| Sentry MCP | Nothing is hosted; errors are in local logs and the audit log |
| n8n (in P0) | Automation glue distracts from the QNX core |
| Haystack (in P0) | No retrieval problem to solve |
| Scroll World (in P0) | A landing page is not judged |
| Any memory tool as a source of truth | `docs/handover.md` is the source of truth |

## 7.15 Tools on the user's list that are NOT installed

Do not call these, do not assume they exist, and do not suggest installing them without asking: Anatomy, Unslop, 21st.dev MCP, Awwwards skills, shadcn MCP, Google Stitch, Frontend Design (Anthropic), UI/UX Pro Max, Vercel Web Design Guidelines, Vercel React Best Practices, Motion Design (LottieFiles), Web Quality Skills, Claude hud, Claude mem, Company Brain, Elephant-Goldfish Model, Deerflow, Bolna, AI Job Search, BLA, Agent Browser, Blender Skills, Vibe Draw, Sketch to 3D, Scenario Skills, ThreeRT, Motionmaxxing, Claude Animated Shorts, HyperFrames, Remotion Skills, Google AI Studio (as a skill), Gemini Skills, Google GenAI Skills.

The Gemini **API** is still used by the vision coprocessor (`docs/datasets.md`). That is an API key, not one of the skills above.

---

# 8. Quick reference

## 8.1 Commands

| Command | What it does | Where |
| --- | --- | --- |
| `source ~/qnx800/qnxsdp-env.sh` | Sets up the QNX toolchain | Host shell. Path varies by install |
| `make` | Builds all QNX processes for x86_64 | Repo root |
| `make image` | Builds the bootable QEMU image | Repo root |
| `make run` | Boots QNX in QEMU | Repo root |
| `make start` | Builds the image and boots QNX in QEMU (start `make start-host` first: plant, coprocessor in replay, dashboard) | Repo root |
| `make test-host` | Pure-logic unit tests on the host | Repo root |
| `make test` | Full test plan in QEMU, lock-step | Repo root |
| `python3 host/plant/plant.py --scene data/warehouse_scene.xml` | Starts the simulated world | Host |
| `python3 host/coproc/server.py --mode replay` | Starts the coprocessor | Host |
| `wfs status` | Health of all processes | QNX console |
| `wfs why` | Reason for the last refusal | QNX console |
| `wfs stop` | Emergency stop | QNX console |

These targets are the plan. Until the Makefile exists, check `docs/handover.md` for what really works.

## 8.2 Where things are

| Looking for | Go to |
| --- | --- |
| The rename handler | `qnx/tree/connect.c` |
| Property files and `stat` | `qnx/tree/io.c` |
| Permission checks | `qnx/tree/perm.c` |
| The 15 checks | `qnx/referee/checks.c` |
| Refusal sentences | `qnx/referee/why.c` |
| The 1 kHz loop | `qnx/ctrl/loop.c` |
| Priorities | `qnx/common/prio.h` |
| Every tunable number | `qnx/common/config.h` |
| Message definitions | `qnx/common/ipc.h` |
| The security policy | `qnx/security/worldfs.secpol` |
| The warehouse scene | `data/warehouse_scene.xml` |
| Recorded model answers | `host/coproc/recordings/` |

## 8.3 Good versus bad agent behaviour

**Task:** "The control loop sometimes wakes up late. Fix it."

Bad:

> Rewrites `loop.c` to use a busy-wait, adds a `malloc` for a bigger buffer, changes the priority in three files, and reports "fixed, jitter is now zero" without measuring.

Good:

> Posts a plan: "Measure first. Add nothing to the loop. Check whether the lateness lines up with `wfs-eyes` frames by reading the timing ring buffer and the kernel trace." Runs it, reports the measured distribution with and without vision running, and finds that QEMU was not using KVM. Proposes a host-side fix, touches no protected file, and logs the finding in `docs/bugs.md`.

The difference: the good agent measured before changing, stayed out of the protected module, and reported numbers it had actually seen.

## 8.4 Doc-writing style

- Plain English, short sentences.
- Dates as `YYYY-MM-DD`. Deadlines with a time zone.
- Every rule has a "why".
- Tables for anything compared.
- Say "target" for a number not yet measured. Say "measured" only for a number someone ran.
- No brand names in anything that will appear in the video.

## 8.5 When to say "I don't know"

Say it when:

- You are asked whether a QNX call exists and you have not checked.
- You are asked for a timing number that has not been measured.
- You are asked whether a hackathon rule allows something and `docs/competition-rules.md` does not say.
- You are asked about a tool's behaviour and you have not run it.

"I don't know, here is how to find out" is always an acceptable answer on this project. A confident wrong answer is not.

## 8.6 Glossary essentials

| Term | Meaning |
| --- | --- |
| Place | A directory that is a surface, container or zone |
| Object | A directory that is a tracked physical thing |
| Property | A dot-file inside an object |
| Referee | The process that approves or refuses a request |
| Plant | The simulated world (MuJoCo) |
| Coprocessor | The off-target vision models |
| Resource manager | A QNX process that owns part of the path tree |
| Stale | The camera has not confirmed something recently |
| Core slice | The 15 features that must ship |

Full list: `docs/glossary.md`.

---

# 9. Definition of done

A task is done only when every line is true:

- [ ] The plan was posted and matched what was built.
- [ ] `make test-host` passes on the user's machine, not only in your head.
- [ ] If `qnx/` changed: it builds for x86_64 with no warnings.
- [ ] No protected file was touched without Opus review and the user's yes.
- [ ] No test was deleted, skipped or loosened.
- [ ] No new dependency without a row in `docs/dependencies.md`.
- [ ] Every unverified QNX call carries a `VERIFY` marker and is listed in handover.
- [ ] No tunable number was added outside `config.h`.
- [ ] `docs/handover.md`, `docs/diff.md` and `docs/models.md` are updated.
- [ ] The end-of-task report was given in the standard shape.

---

# 10. Session etiquette

| Moment | Do |
| --- | --- |
| Session start | Read this file, handover, constraints. State in one line what you understand the task to be |
| Before code | Post the plan |
| During | One module at a time. Checkpoint commits |
| Something surprising | Stop and say so. Do not route around it |
| Running low on budget | Stop at a clean point, update handover with the half-done hand-off template |
| Session end | End-of-task report. Ccusage figure into `docs/models.md` |

---

# 11. Final reminder

Three things win or lose this hackathon:

1. `mv` moves an object, every time, on camera.
2. The QNX connection is real, deep and pointed to file by file.
3. Every claim is one the judges can check.

Protect those three. Everything else can be cut.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `docs/handover.md` | Current state and next actions |
| `docs/constraints.md` | The walls |
| `docs/models.md` | Full model routing, task cards, attribution log |
| `docs/design-doc.md` | What and why |
| `docs/technical-doc.md` | How |
| `docs/competition-rules.md` | Rules, dates, judging |
| `docs/roadmap.md` | Day-by-day plan and cut order |
| `docs/checklist.md` | What to verify before approving a diff |
