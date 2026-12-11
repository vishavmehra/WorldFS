# WorldFS — Submission Pack

| Field | Value |
| --- | --- |
| Document | `docs/submission.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. All text is draft. Every `[MEASURED: …]` slot must be filled from `results/` or the sentence removed |
| Owner / authority | The user. Only the user submits |
| Edit policy | Keep in sync with `walkthrough.md`, `business-case.md` and `results/`. Text here is copied to Devpost and the README, so it must obey `constraints.md` honesty rules |
| Related | `competition-rules.md`, `walkthrough.md`, `business-case.md`, `content.md`, `qnx-evidence.md`, `checklist.md` section F |

---

# 0. Purpose

## 0.1 Why this document exists

A hackathon is judged from four things: a video, a description, a repository, and whatever a judge chooses to open. Good work with a weak description loses to weaker work described well. This file holds every word and asset that leaves the repository, so that:

- The text is written calmly before deadline day, not at 23:00.
- Every claim can be checked against a measurement or removed.
- The same sentence appears the same way in the video, the README and the form.

## 0.2 How to use it

| When | Do |
| --- | --- |
| During the build | Fill `[MEASURED]` slots as results arrive |
| 2026-12-14 | Final read against section 12 (claims audit) |
| 2026-12-15 | Copy sections 3 to 5 into the form; follow section 11 |
| After submitting | Record the links in section 13 |

## 0.3 Slot notation

| Notation | Meaning |
| --- | --- |
| `[MEASURED: x]` | A number from `results/`. If not measured by submission, delete the sentence |
| `[LINK: x]` | A URL filled on submission day |
| `[IF P0-DONE: x]` | Keep only if that feature passed its acceptance test |
| `[VERIFY]` | Check a fact against the official page before submitting |

---

# 1. Identity

| Item | Text |
| --- | --- |
| Name | WorldFS |
| Pronounced | "world F S" |
| One-line tagline | The physical world as a QNX filesystem |
| Short tagline (alt) | Move a file. Move the world. |
| Category | Robotics & Medical |
| Bonus sought | Best Use of QNX-specific Technologies (and Best Codelab only if a codelab is finished) |
| Licence | MIT |
| QNX version | QNX SDP 8.0 (QNX Everywhere) |
| Target | QEMU x86_64 |
| Toolchain | `qcc`, GNU make |

---

# 2. The elevator pitch, by length

Use the one that fits the field. Do not improvise new ones on deadline day.

**10 words.** A robot cell you operate with `ls`, `mv` and permissions.

**25 words.** WorldFS turns a robot workspace into a folder on QNX. Objects are files. Move a file and the arm moves the part, or the command fails with a real error.

**50 words.** WorldFS mounts a robot workspace at `/world` on QNX 8.0. A camera fills the tree; every object is a directory. `mv` makes a simulated arm move the part and returns only when the camera confirms it. Impossible or forbidden moves fail with ordinary error codes. Any script, file manager or AI agent can drive it.

**100 words.** Robot arms are affordable; making one do your job is not. WorldFS removes the robot programming layer for pick-and-place work. A QNX resource manager serves the workspace as a filesystem: shelves and totes are directories, parts are entries, properties are small files. `mv /world/shelf/gear /world/orders/1042/` makes the arm move the gear and returns only after the camera sees it there. Too heavy, no room, not yours: the command fails with the error any program already understands. An order export becomes a packed tote with a six-line script. Nine isolated QNX processes; a 1 kHz control loop that vision and AI cannot disturb.

---

# 3. Devpost "About the project" text

Markdown, ready to paste. Around 900 words. Trim from the bottom if the form limits length.

```markdown
## Inspiration

A robot arm now costs less than the work of making it useful. Integration is
commonly quoted at several times the robot's price, and the people who can
program one are scarce. Meanwhile every business already runs on files: order
exports, pick lists, permissions, logs. And every program, every script and
every AI model already knows how to use a filesystem.

So we asked a slightly absurd question: what if the physical world were one?

QNX is the one operating system where that question has a clean answer. In QNX
a filesystem is just a user process that answers messages for a path. So we
wrote one whose files are real objects.

## What it does

WorldFS mounts a robot workspace at `/world`.

- `ls /world/shelf` lists what the camera sees on the shelf.
- `cat /world/shelf/gear/.pos` prints where the gear is.
- `mv /world/shelf/gear /world/orders/1042/` makes a robot arm pick up the
  gear and put it in order tote 1042. The command returns only after the
  camera confirms the gear is there.
- If the move is impossible or not allowed, it fails with the error code any
  program already understands: `File too large` for too heavy, `No space left
  on device` when it will not fit, `Permission denied` when it is not yours to
  move.

Because it is a real filesystem, everything that works with files works with
the world: a six-line shell script packs a day's orders from a CSV; a graphical
file manager moves parts by drag and drop; an AI agent tidies the bench by
writing shell commands, and is held to the same permissions and physics as
anyone else.

## How we built it

Nine QNX processes, written in C against QNX SDP 8.0, running in QEMU x86_64:

- a **resource manager** that serves `/world` and turns `rename` into a
  physical job;
- a **referee** that checks every request against reach, payload, space,
  stability and site rules before anything moves;
- a **planner** with our own inverse kinematics, collision checks and
  trajectory generation;
- a **1 kHz control loop** on a QNX timer, at high priority;
- an **arm driver**, itself a resource manager, the only process allowed to
  command the arm;
- an independent **safety monitor** with an emergency stop latch;
- a **perception** process doing depth geometry in C, publishing the scene
  through shared memory;
- and an **AI agent** client.

They talk by QNX message passing, pulses and shared memory. There is no
robotics framework and no third-party library on the QNX side.

The arm and bench are simulated in a physics simulator on the host, connected
through a network bridge that stands in for motor electronics. A
vision-language model, used only to *name* objects, runs outside QNX; the
project also runs with cached answers, with no API key and no GPU.

AI coding assistants helped write and review code. We wrote the design and
verified the behaviour ourselves.

## Why QNX

Each piece of the idea leans on something QNX does natively:

- **Resource managers** make "a filesystem whose files are objects" a normal
  user program.
- **Priority scheduling** lets a 1 kHz loop share one machine with slow vision
  and AI work. [MEASURED: Over N minutes under load, the loop's worst lateness
  was X µs in QEMU on <host>.]
- **Process isolation** means one part can crash alone. [MEASURED: We kill the
  perception process mid-move; the arm completes the move / holds, writes are
  refused within X ms, and the system recovers in Y s with every name intact.]
- **Priority inheritance over messages** lets an urgent request overtake a
  queued one.
- **Pulses** deliver the stop signal without blocking the sender.
- **Shared memory** carries the scene from perception to readers without
  copying.

Every one of these is listed with file and line in `qnx-evidence.md`.

## Challenges we ran into

- Deciding what each file operation *means* physically. A copy is refused: you
  cannot duplicate stock. A delete is refused: you cannot destroy it.
- Replying to `mv` only after the world has actually changed, while keeping the
  filesystem responsive for everyone else.
- Keeping object identity stable while the arm hides things from the camera.
- [Replace with one or two real ones from docs/bugs.md.]

## Accomplishments that we're proud of

- A stranger understands the project in ten seconds.
- Ordinary, unmodified programs drive a robot arm.
- [MEASURED: X of Y test moves ended with the tree matching ground truth.]
- [MEASURED: The 1 kHz loop missed zero deadlines over N minutes.]
- Refusals never move the arm: [MEASURED: 0 of N refused requests produced
  motion.]

## What we learned

That an operating system's oldest abstraction is also a very good robot API,
and that the hard part is not motion but honesty: only say "done" when a camera
agrees.

## What's next

Real hardware; loose parts in bins; several arms sharing one tree; a published
codelab on writing a resource manager whose files are physical things.

## Honest scope

The arm and scene are simulated. Timing was measured in QEMU on a laptop.
WorldFS is not safety-certified and uses the non-commercial QNX SDP 8.0. It
handles separate, rigid objects on a bench. We have not interviewed customers.
```

---

# 4. "Built with" field

Comma-separated, as Devpost expects. Tool names are fine in text; they must not appear in the video.

```
qnx, qnx-sdp-8, c, qemu, resource-manager, message-passing, python, mujoco, robotics, computer-vision, vision-language-model, shell
```

Add a model or provider name only if it was really used in the final build, and after checking its licence in `dependencies.md`.

---

# 5. README plan

The README is the judge's second stop. It is short; detail lives in linked files.

| # | Section | Length | Source |
| --- | --- | --- | --- |
| 1 | Opening block | 10 lines | `competition-rules.md` 16c |
| 2 | A short animated clip of `mv` and the arm | 1 image | `assets.md` |
| 3 | What it is | 3 sentences | Section 2 here, 50 words |
| 4 | Run it | 5 lines | `make start` and requirements |
| 5 | Try these commands | 10 lines | `walkthrough.md` cookbook |
| 6 | How QNX is used | A 6-row table and a link | `qnx-evidence.md` |
| 7 | Architecture | One diagram and a link | `architecture.md` |
| 8 | Results | A small table | `results/summary.md` |
| 9 | What is simulated, what is real | 5 lines | Section 3 "Honest scope" |
| 10 | Repository layout | 10 lines | `technical-doc.md` |
| 11 | Credits and licences | Links | `dependencies.md` |
| 12 | Licence | 1 line | MIT |

## 5.1 "Run it" block

The README's block (two terminals; the simulated world is `make start-host`, not part of `make start`):

```sh
# Requirements: QNX SDP 8.0 (free non-commercial licence), QEMU, Python 3.12, the host set-up
git clone https://github.com/vishavmehra/WorldFS.git && cd WorldFS
make start-host                       # terminal 1: simulated arm, coprocessor in replay mode, dashboard
source ~/qnx800/qnxsdp-env.sh        # terminal 2, your SDP path
make start                            # builds the image, boots QNX in QEMU
# then, in the QNX shell:
wfs mode act ; wfs clear
ls -l /world/shelf/upper
mv /world/shelf/upper/gear /world/orders/1042/
```

**Check on a clean clone before submitting.** A run block that fails is worse than none. The host half was run from a fresh clone on 2026-12-10 (`results/judge-run/README-run-2026-12-10.md`); the QNX half was checked by reading only.

## 5.2 "Try these" block

```sh
cat /world/shelf/upper/gear/.pose          # where is it?
mv /world/shelf/lower/motor /world/orders/1043/   # too heavy: File too large
cat /world/.wfs/why                        # the reason, in a sentence
echo simulate > /world/.wfs/mode           # dry-run everything
tail -f /world/.wfs/events                 # watch the world change
```

---

# 6. Video

The script, timings and fallbacks are in `walkthrough.md`. This section holds only what the form needs.

| Item | Value |
| --- | --- |
| Title | WorldFS — the physical world as a QNX filesystem |
| Length | Under 3:00 (target 2:50) |
| Host | A public video site accepted by the rules [VERIFY which] |
| Visibility | Public (not unlisted, unless the rules allow it) [VERIFY] |
| Description | Section 2, 50 words, plus the repository link |
| Thumbnail | Terminal with the `mv` line on the left, the arm mid-move on the right. No logos |
| Captions | Uploaded from the narration script; helps judges watching muted |
| Music | None |

## 6.1 Video description text

```
WorldFS mounts a robot workspace at /world on QNX SDP 8.0. Objects are
directories. `mv` moves the real part, and returns only when the camera
confirms it. Built for the QNX Global Hackathon 2026.

The arm and scene are simulated. Timing measured in QEMU.

Code: [LINK: repo]
```

---

# 7. Image gallery

Six images, in this order. Each is a real capture from the tagged commit.

| # | Shows | Caption |
| --- | --- | --- |
| 1 | Split view: `mv` typed; arm carrying the gear | "Move a file. The arm moves the part." |
| 2 | `ls -l /world/shelf` with sizes as grams | "The camera fills the tree. Size is mass in grams." |
| 3 | Three refusals with their error text | "Impossible moves fail like any file operation." |
| 4 | The order script and the packed tote | "Six lines of shell pack an order from a CSV." |
| 5 | The architecture diagram | "Nine isolated QNX processes." |
| 6 | The timing histogram | "[MEASURED] 1 kHz loop lateness under load, in QEMU." |

Rules: no third-party logos in frame; terminal font large; captions under 12 words.

---

# 8. Bonus prize: Best Use of QNX-specific Technologies

If the form has a field or a place to argue for a bonus, use this. Otherwise it is the content of `qnx-evidence.md`'s opening.

```markdown
WorldFS is built on the mechanisms that make QNX different, not merely
compiled for it:

1. Resource managers: two of them. `/world` (objects as directories) and
   `/dev/arm0` (the arm as a device).
2. Synchronous message passing between nine processes, with the reply to
   `rename` deliberately held until the physical world has changed.
3. Priority inheritance: an urgent request raises the priority of the server
   handling it.
4. Pulses for the emergency stop and for timer ticks.
5. A high-resolution timer driving a 1 kHz loop at fixed priority.
6. Shared memory for the scene, with a single writer.
7. Per-process isolation and restart: any helper can be killed and comes back.
8. [IF P0-DONE: Security policies that restrict which process may attach which
   path and connect to which channel.]
9. [IF P0-DONE: Kernel event tracing to show the scheduler's behaviour during a
   move.]

Each item is listed with file, function and line in `qnx-evidence.md`.
```

---

# 9. Codelab (only if finished)

| Item | Plan |
| --- | --- |
| Title | "Write a QNX resource manager whose files are physical objects" |
| Promise | In 45 minutes, `ls` shows objects from a simulated scene, and `mv` prints the physical job it would run |
| Steps | 1 Set up SDP and QEMU · 2 A static tree · 3 `stat` with meaning · 4 Intercept `rename` · 5 Hold the reply · 6 Map failures to errno · 7 Where to go next |
| Code | A self-contained `codelab/` folder, under 400 lines, no plant required |
| Rule | Submit the link only if every step was run on a clean machine |

A half-finished codelab is not submitted. See `roadmap.md` for whether there is time.

---

# 10. Judging criteria: where each is answered

| Criterion | In the video | In the text | In the repo |
| --- | --- | --- | --- |
| Technological implementation | Scenes 3, 8 | "How we built it", "Why QNX" | `qnx-evidence.md`, `results/`, tests |
| Design | Scenes 2, 4, 6 | "What it does" | Manual page, cookbook, error table |
| Potential impact | Scene 5 | "Inspiration", "Honest scope" | `docs/business-case.md` |
| Innovation and AI creativity | Scenes 1, 7 | "What it does", last paragraph | `docs/models.md`, `qnx/ask/` |

---

# 11. Submission-day runbook

Times are IST on 2026-12-15. The official deadline is 2026-12-16 00:30 IST.

| Time | Step | Done |
| --- | --- | --- |
| 09:00 | Tag the commit. `make test`. Commit `results/` | ☐ |
| 09:30 | Clean-clone check: `make start` on a fresh clone | ☐ |
| 10:00 | Record (see `checklist.md` O4) | ☐ |
| 14:00 | Edit to under 3:00. Export. Watch once muted, once with sound | ☐ |
| 15:30 | Upload the video. Set public. Open it in a private window | ☐ |
| 16:00 | Fill every `[MEASURED]` slot or delete the sentence | ☐ |
| 16:30 | Final README. Push. Check the repository is public and shows the licence | ☐ |
| 17:00 | Capture the six gallery images | ☐ |
| 17:30 | Fill the form. Paste section 3. Select the category | ☐ |
| 18:30 | Claims audit (section 12) on the pasted text | ☐ |
| 19:00 | Preview the page. Click every link in a private window | ☐ |
| 19:30 | The user reads the whole page once, aloud | ☐ |
| 20:00 | **Submit** | ☐ |
| 20:15 | Screenshot the confirmation. Record links in section 13 | ☐ |
| 21:00 | Own deadline. Nothing changes after this except typos | ☐ |

**If something breaks after 18:00:** submit what works. A complete submission of a smaller walkthrough beats an incomplete one of a larger walkthrough.

---

# 12. Claims audit

Run on the final text. Every row must be "yes" or the phrase is removed.

| # | Check | Yes |
| --- | --- | --- |
| 1 | Every number appears in `results/` with the command that produced it | ☐ |
| 2 | Every timing number says "in QEMU" and names the host | ☐ |
| 3 | "Simulated" appears in the first screen of the README and in the video | ☐ |
| 4 | No "certified", "compliant", "safe for", "production-ready" | ☐ |
| 5 | No "first", "only", "nobody has" | ☐ |
| 6 | No "no code" (a script is code) | ☐ |
| 7 | No market size, price or saving | ☐ |
| 8 | Any integration-cost figure is attributed and carries the "whole cell" caveat | ☐ |
| 9 | Every feature mentioned passed its acceptance test on the tagged commit | ☐ |
| 10 | AI assistance is disclosed | ☐ |
| 11 | No third-party trademark in the video or gallery | ☐ |
| 12 | Every QNX mechanism named is in `qnx-evidence.md` with a file and line that exist | ☐ |
| 13 | The video shows the tagged commit | ☐ |

---

# 13. Record of submission

Fill after submitting.

| Item | Value |
| --- | --- |
| Submitted at (IST) | |
| Commit hash and tag | |
| Repository URL | |
| Video URL | |
| Devpost project URL | |
| Category selected | |
| Bonus indicated | |
| Confirmation screenshot saved at | |
| Known gaps at submission | |

---

# 14. After submission

| When | What |
| --- | --- |
| Until the judging period ends ([VERIFY] dates in `competition-rules.md`) | Keep the repository public and the tagged commit intact. Do not force-push |
| If the rules allow post-deadline commits [VERIFY] | Fixes go on a branch; the tag stays where it is |
| Community voting, if open | Share the project link; no vote trading |
| If a judge asks a question | Answer from the docs; do not claim anything new |
| After results | Write up what was learned in `handover.md` |

---

# 15. Questions a judge might ask, with answers

| Question | Answer |
| --- | --- |
| Is the robot real? | No. It is a physics simulation. The QNX side does not know: it talks to a driver |
| Does plain `mv` really work, or a wrapper? | [MEASURED: plain `mv` from the QNX shell sends one rename, which we intercept.] If the experiment says otherwise, say so and show `wfs mv` |
| Where is QNX actually used? | `qnx-evidence.md`: every mechanism with file and line |
| What does the AI do? | It names objects and writes shell commands. It never decides whether a move is allowed |
| Why not Linux with a user-space filesystem? | You would get the tree. You would not get the 1 kHz loop, isolation and priority behaviour on the same machine without a second controller |
| How real-time is it in an emulator? | We report measured lateness in QEMU and say so. Hardware numbers are future work |
| What breaks it? | Touching or stacked identical parts; transparent objects; anything needing force control |
| Is there a business? | A hypothesis with sourced evidence and stated assumptions; no customers yet |

---

# 16. Text snippets for reuse

Short, pre-approved sentences. Use them verbatim so the story is the same everywhere.

| Topic | Sentence |
| --- | --- |
| What | "WorldFS mounts a robot workspace as a filesystem on QNX." |
| How | "Objects are directories. Moving one moves the real part." |
| Truth | "The command returns only when the camera confirms the result." |
| Errors | "Impossible moves fail with the error codes programs already understand." |
| AI | "Models advise; geometry decides." |
| QNX | "A filesystem in QNX is a user process answering messages, so ours answers for the physical world." |
| Safety | "Five independent layers stand between a request and the motors; none of them is the AI." |
| Scope | "The arm and scene are simulated; timing was measured in QEMU." |
| Business | "An order export becomes a packed tote with a six-line script." |

---

# 16b. Reduced-scope versions of the text

If the build stops early, the text shrinks with it. Decide which column applies on 2026-12-14 evening.

| If the build reached | Remove from section 3 | Keep |
| --- | --- | --- |
| MS-6 (everything) | Nothing | All |
| MS-5 (no agent, no file manager, no order script) | The paragraph beginning "Because it is a real filesystem"; the agent bullet; scene 5 to 7 gallery images | `mv`, refusals, safety, restart, timing |
| MS-4 (no safety monitor, no permissions, no restart) | The isolation bullet; "Permission denied"; the safety monitor line | `ls`, `cat`, `mv`, two physics refusals, timing |
| MS-3 (no `mv`) | Everything about moving | A camera-filled, live, read-only tree on QNX: "a digital twin you can `ls`" |

A smaller true story is always available. Never describe a milestone that was not reached.

---

# 17. Instructions for AI agents

- Do not submit. Only the user submits.
- Do not fill a `[MEASURED]` slot from memory or expectation. Copy from `results/`, and cite the file.
- If a slot cannot be filled, delete the whole sentence; do not soften it into a vague claim.
- Do not add superlatives. Section 12 is the rule.
- Keep sections 2 and 16 identical in wording to `content.md`. If one changes, change both.
- Editing public text is Sonnet work; the final claims audit is an Opus review.
- If a rule in `competition-rules.md` conflicts with this file, the rules win. Tell the user.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `competition-rules.md` | What is required and forbidden |
| `walkthrough.md` | The video script |
| `business-case.md` | Sources for the impact text |
| `content.md` | Voice and shared wording |
| `assets.md` | Where images and clips live |
| `checklist.md` | Section F (submission) and O4 (recording) |
| `qnx-evidence.md` | The proof behind section 8 |
| `user-testing.md` | The ten-second test for the opening |
