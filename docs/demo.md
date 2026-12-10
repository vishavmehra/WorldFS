# WorldFS — Demo Plan

| Field | Value |
| --- | --- |
| Document | `docs/demo.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Nothing recorded. Every command output below is the **intended** output, not a captured one. Rehearsed on paper against the referee on 2026-12-09 and amended (D-114). That rehearsal does not show that the moves succeed in physics: the dry run of the demo move currently fails (BUG-026) |
| Owner / authority | The user. The official hackathon rules win over this file |
| Edit policy | Keep in sync with `features.md`. If a feature is cut, change the scene that used it the same day |
| Related | `submission.md`, `features.md`, `design-doc.md` section 20, `competition-rules.md`, `ui-design.md`, `assets.md` |

---

# 0. Purpose

## 0.1 Why this document exists

The video is the only thing most judges will see first, and it must be under three minutes. Without a written plan:

- **The best moment comes too late.** Judges decide in the first 20 seconds whether to pay attention.
- **A scene depends on a feature that was cut.** Found out on recording day.
- **A claim slips in that is not true.** "Guaranteed real-time" said aloud over a QEMU window.
- **A trademark appears.** A logo on an object or a model name on screen, against the rules.
- **Recording day becomes debugging day.** Nothing was rehearsed.

## 0.2 What the demo must achieve

| In the first | The viewer must |
| --- | --- |
| 10 seconds | Understand the idea: files are objects |
| 45 seconds | Have seen an object move because of `mv` |
| 70 seconds | Believe physics and permissions are enforced |
| 100 seconds | See it do a business job with no robot programming |
| 150 seconds | See it survive a crash and see a measured timing number |
| 170 seconds | Know it is built on QNX mechanisms, by name |

## 0.3 Hard rules for the video

From the official rules. Re-check them in `competition-rules.md` before recording.

| Rule | What it means for us |
| --- | --- |
| Under three minutes | Target 2:50. Judges need not watch beyond three minutes |
| Shows the project running on the intended device | Real QNX in QEMU on screen, not slides |
| Public on YouTube, Vimeo, Facebook Video or Youku | Upload to YouTube as public or unlisted-but-viewable; confirm which the rules accept |
| No third-party trademarks | No brand names on objects, the arm, the terminal, or spoken |
| No copyrighted music without permission | No music, or music with a licence that covers public upload |
| Matches the description and the repo | Everything shown must be in the submitted commit |

## 0.4 Our own rules

1. **Record real output.** No faked terminal text. Judges will run the repo.
2. **Label simulation.** A caption stays up throughout: "QNX 8.0 in QEMU. Simulated arm and scene."
3. **Label speed-ups.** Anything faster than real time carries "4x".
4. **Say "measured in QEMU"** with every timing number.
5. **Keep the fun.** The stray apple and "you cannot copy stock, sadly" stay.
6. **Show the business.** The order-packing scene is not optional.

---

# 1. The scene

A parts-kitting bench at a small manufacturer. Stock on a shelf; one tote per customer order.

## 1.1 Layout

```
                 camera (overhead, 1.1 m)
                          |
   +------------------------------------------------+
   |  shelf/upper   gear gear.2 gear.3 bracket sensor-box|
   |  shelf/lower   oil-bottle  vial  solvent  motor |
   +------------------------------------------------+
   |                                                 |
   |   orders/1042   orders/1043   orders/1044       |   bench 1.2 x 0.8 m
   |   [ tote ]      [ tote ]      [ tote ]          |
   |                                                 |
   |   inbox [tray]        apple          bin [ ]    |
   |   bench/left (zone)                             |
   +------------------------[ arm ]------------------+
```

## 1.2 What is in it and why

| Item | Path | Why it is there |
| --- | --- | --- |
| Gears (3: `gear`, `gear.2`, `gear.3`), bracket, sensor box | `/world/shelf/upper/` | Ordinary stock for orders. Three gears so that each scene has one left (scene 3 takes `gear`, scene 5 takes `gear.2`, scene 7 takes `gear.3`) |
| Oil bottle, glass vial | `/world/shelf/lower/` | Stock; the vial is fragile and moves slowly |
| Solvent bottle | `/world/shelf/lower/solvent` | Owned by group `supervisor`. Triggers "Permission denied". 100 mm tall, so `sam`'s scene-7 move fits |
| Motor, 3.1 kg | `/world/shelf/lower/motor` | Over payload. Triggers "File too large" |
| Ball bearing | `/world/bench/ball-bearing` | Nothing stacks on a sphere |
| Three totes | `/world/orders/1042`, `1043`, `1044` | One per order. 1042 starts nearly full: scene 3's gear fills it, so scene 4b gets "No space left on device" |
| Inbox tray | `/world/inbox` | Arrivals |
| Bin | `/world/bin` | Where `wfs rm` and `mv` send things (D-116) |
| The apple | `/world/bench/apple` | Someone's lunch. On no pick list. The light moment, and the drag-and-drop subject |
| Zone | `/world/bench/left` | A no-go zone for a later scene or the README |

## 1.3 Users

| User | Groups | Used for |
| --- | --- | --- |
| `alex` | `mover` | Most commands |
| `sam` | `mover`, `supervisor` | Shown once to move the solvent, if time allows |
| `ops` | `operator` | Mode changes, re-arm |

Names are generic on purpose.

## 1.4 Starting state checklist

- [ ] Mode is `act`; safety is armed.
- [ ] Tote 1042 holds enough parts that one more gear fits and a second does not (scene 3 adds the one, scene 4b is refused).
- [ ] `orders/1043/.picklist` and `orders/1044/.picklist` exist; both `.status` read `open`.
- [ ] `data/orders.csv` is the header plus three lines, all for order 1043 (`gear`, `bracket`, `sensor-box`), and matches the pick list of 1043. Order 1044 is not in the file: scene 7 packs it from its `.picklist` (D-121).
- [ ] Coprocessor in `replay` mode (repeatable), all objects already named.
- [ ] No object shows a logo from the camera's view or the 3D view.

---

# 2. Screen layout

| Region | Content | Share of screen |
| --- | --- | --- |
| Left | Terminal on QNX (large monospace, dark) | 45% |
| Right | 3D view of the arm and bench | 45% |
| Bottom strip | Control-loop timing: a live lateness trace and three numbers | 10% |
| Caption, top right | "QNX 8.0 in QEMU. Simulated arm and scene." | Always |

For scene 6 (file manager) the left region shows the QNX desktop's file manager instead of the terminal.

**Why this layout:** cause on the left, effect on the right, and the real-time evidence always in view so the "never noticed" line in scene 8 is visibly true.

Record at 1920 × 1080. Terminal font large enough to read at 720p on a phone.

---

# 3. The script

Total 2:50. Each scene lists what is typed, what should appear, the narration, the features it proves and the fallback.

## Scene 1 — Hook (0:00 to 0:10)

| | |
| --- | --- |
| On screen | Title card (2 s): "WorldFS — the physical world as a filesystem". Cut to the split screen, arm at rest |
| Typed | Nothing |
| Narration | "On QNX, everything is a file. We took that literally." |
| Proves | — |
| Fallback | None needed |

## Scene 2 — The world is a directory (0:10 to 0:26)

| | |
| --- | --- |
| Typed | `ls /world/shelf/upper` then `ls -l /world/shelf/upper` then `tail -f /world/shelf/upper/gear/.pose` (nudge the gear in the simulator) |
| Intended output | `bracket  gear  gear.2  gear.3  sensor-box`; then a long listing with sizes near 310, 310, 310, 90, 120; then a pose line that changes when the gear is nudged |
| Narration | "A camera and a vision model fill this directory. Nobody typed these names. Size is weight. And the files are live." |
| Proves | B1, B2, B4, B13, A1 (M6) |
| Fallback | If live streams are cut: `cat .pose` before and after the nudge |

## Scene 3 — Move the file, move the part (0:26 to 0:42)

| | |
| --- | --- |
| Typed | `mv /world/shelf/upper/gear /world/orders/1042/` then `ls /world/orders/1042` |
| Intended output | The command blocks about 8 seconds while the arm picks and places, then returns; `ls` shows `gear` |
| Narration | "Move the file, and the part moves. The command returns only when the camera confirms it." |
| Proves | B3, N3 |
| Fallback | None. This must work. If it is unreliable, fix it before anything else |
| Edit note | Do not speed this up. Real time sells it |

## Scene 4 — Physics and permissions (0:42 to 1:05)

| # | Typed | Intended message | Narration |
| --- | --- | --- | --- |
| a | `mv /world/shelf/lower/motor /world/orders/1043/` | `File too large` | "File too large: the motor is over the arm's payload." |
| b | `mv /world/shelf/upper/gear.2 /world/orders/1042/` | `No space left on device` (tote 1042 is full after scene 3) | "No space left on device: that tote is full." |
| c | `mv /world/shelf/lower/solvent /world/orders/1043/` | `Permission denied` | "Permission denied: solvent belongs to supervisors." |
| d | `cp -r /world/shelf/upper/bracket /world/orders/1043/` | `Operation not permitted` | "And you cannot copy stock, sadly." |
| e | `wfs why` | One sentence with numbers for the last refusal | "A physics and rules engine decides each of these before a motor turns." |

| | |
| --- | --- |
| Proves | B7, N1, N2 (reduced), N7 (M2, M3, M7) |
| Visual | The arm does not move at all during this scene. That stillness is the point |
| Fallback | If a check is not built, drop that line; keep at least payload and permission |

## Scene 5 — A business job, no robot programmer (1:05 to 1:32)

| | |
| --- | --- |
| Typed | `cat orders.csv`; `cat pack.sh`; `./pack.sh orders.csv` (marked 4x); `cat /world/orders/1043/.status`; `tail -1 /world/.wfs/log` |
| Intended output | Three CSV lines; a six-line script; the arm packs order 1043 (`gear.2`, `bracket`, `sensor-box`); `complete`; one log line with user, operation and verdict |
| Narration | "This file came from an everyday order system. Six lines of shell turned it into a robot job, checked against the pick list and logged. No robot programmer wrote anything." |
| Proves | W1, W2, W3, N6, H2 |
| Say on camera | It is an ordinary shell script that uses `ls` and `mv`. The CSV names a class (`gear`); the script packs the first free instance of it, so `gear.2` goes into 1043, because scene 3 already took `gear`. The script packs the order that came in as a CSV export; scene 7's AI packs the next one from a sentence |
| Fallback | If `.status` is not built: `ls` the tote and compare by eye with the CSV |

The script shown:

```sh
#!/bin/sh
while IFS=, read order item; do
  [ "$order" = order ] && continue
  mv "$(ls -d /world/shelf/*/"$item"* | head -1)" "/world/orders/$order/" \
    || echo "$order $item: $(wfs why)"
done < "$1"
```

The script text above is intended, not yet run. `ls -d` lists `gear`, `gear.2`, `gear.3` in that order, and `head -1` takes the first one still on the shelf.

## Scene 6 — Programs that never heard of robots (1:32 to 1:46)

| | |
| --- | --- |
| On screen | The graphical file manager on the QNX desktop, showing `/world/bench` with thumbnails. Drag the `apple` folder onto `bin` |
| Result | The arm carries the apple to the bin |
| Narration | "Any program that works with files now works with the world. This file manager has never heard of robots." |
| Proves | M1, M8, C8 |
| Fallback 1 | A terminal file manager doing the same move |
| Fallback 2 | A three-line Python script: `import os; os.rename("/world/bench/apple", "/world/bin/apple")` |

## Scene 7 — An AI that needs no robot API (1:46 to 2:04)

| | |
| --- | --- |
| Typed | `wfs ask "pack order 1044"` |
| Intended output | Three `mv` lines into `/world/orders/1044/`, for `gear.3`, `oil-bottle` and `vial` (the gear line names `gear.3`: scenes 3 and 5 took `gear` and `gear.2`, so `gear.3` is the only gear left on the shelf); a line "dry run: all approved"; a prompt to proceed; then the arm executes (marked 4x) |
| Narration | "A language model already knows shell. Given only this directory, it writes the commands, and it passes the same permissions and physics as everyone else." |
| Proves | M4, A4 |
| Story line | Scene 5's script packed the order that came in as a CSV export. Here the AI packs the next one, 1044, from a sentence, using its `.picklist` (D-121) |
| Fallback | Cut the scene. Use the 18 seconds to show `sam` moving the solvent (100 mm tall, so it fits), and a `find /world -size +200` inventory query |

## Scene 8 — Kill it on camera (2:04 to 2:26)

| | |
| --- | --- |
| Typed | `slay wfs-eyes` (or `kill`), `cat /world/orders/1043/gear.2/.seen` twice, `mv /world/orders/1043/gear.2 /world/orders/1044/` (refused), wait, `wfs status`, the same `mv` (works) |
| Intended output | `.seen` climbing; `Stale file handle`; then status showing eyes restarted; then a successful move |
| Bottom strip | The lateness trace stays flat. A CPU-hog process is visibly running |
| Narration | "Vision just crashed. The arm held, the tree went stale, QNX restarted it. The one-kilohertz control loop never noticed." Then read the measured numbers: "Worst wake-up lateness, [X] microseconds, measured in QEMU over [N] minutes." |
| Proves | N4, N10, R2 (M5) |
| Fallback | If automatic restart is cut: restart the process by hand on camera and say so. The staleness behaviour alone still makes the point |

## Scene 9 — Built on QNX (2:26 to 2:50)

| | |
| --- | --- |
| On screen | The architecture diagram (8 seconds) with a list beside it: resource manager, synchronous message passing, priority inheritance, timer pulses, shared memory, security policy, High Availability Manager, kernel trace. Then a closing card with the repository address |
| Narration | "Nine QNX processes, one resource manager, no robotics framework. Integrating a robot is commonly quoted at several times the robot's price. WorldFS turns the software part of that into file operations every IT team already knows. Every program that works with files now works with the physical world." |
| Proves | R5; the business case |
| Fallback | None needed |

---

# 4. Timing budget

| Scene | Start | Length | Running total |
| --- | --- | --- | --- |
| 1 Hook | 0:00 | 10 s | 0:10 |
| 2 Directory | 0:10 | 16 s | 0:26 |
| 3 First move | 0:26 | 16 s | 0:42 |
| 4 Refusals | 0:42 | 23 s | 1:05 |
| 5 Order script | 1:05 | 27 s | 1:32 |
| 6 File manager | 1:32 | 14 s | 1:46 |
| 7 Agent | 1:46 | 18 s | 2:04 |
| 8 Crash | 2:04 | 22 s | 2:26 |
| 9 QNX and close | 2:26 | 24 s | 2:50 |

**If the cut runs long:** shorten scene 7 first, then scene 2's `ls -l`, then scene 4d. Never shorten scene 3.

---

# 5. Narration script, clean copy

About 300 words, for 2:50 at a calm pace.

> On QNX, everything is a file. We took that literally.
>
> A camera and a vision model fill this directory. Nobody typed these names. Size is weight. And the files are live.
>
> Move the file, and the part moves. The command returns only when the camera confirms it.
>
> File too large: the motor is over the arm's payload. No space left on device: that tote is full. Permission denied: solvent belongs to supervisors. And you cannot copy stock, sadly. A physics and rules engine decides each of these before a motor turns.
>
> This file came from an everyday order system. Six lines of shell turned it into a robot job, checked against the pick list and logged. No robot programmer wrote anything.
>
> Any program that works with files now works with the world. This file manager has never heard of robots.
>
> A language model already knows shell. Given only this directory, it writes the commands, and it passes the same permissions and physics as everyone else.
>
> Vision just crashed. The arm held, the tree went stale, QNX restarted it. The one-kilohertz control loop never noticed. Worst wake-up lateness: [measured figure], in QEMU.
>
> Nine QNX processes, one resource manager, no robotics framework. Integrating a robot is commonly quoted at several times the robot's price. WorldFS turns the software part of that into file operations every IT team already knows.
>
> Every program that works with files now works with the physical world.

**Voice:** calm, plain, no hype words. Let the arm do the impressing.

---

# 6. What each judging criterion sees

| Criterion | Scenes that carry it | The single frame to remember |
| --- | --- | --- |
| Technological implementation | 3, 8, 9 | The flat timing strip while vision is dead |
| Design | 2, 4, 5 | `wfs why` giving a sentence with numbers |
| Potential impact | 5, 9 | A CSV becoming a packed tote |
| Innovation and AI creativity | 3, 6, 7 | Dragging a folder and the arm moving |

---

# 7. Recording plan

## 7.1 Tools

| Need | Tool | Notes |
| --- | --- | --- |
| Screen capture | Any recorder at 1080p, 30 or 60 frames per second | Capture the whole composed layout, or capture regions separately and compose |
| 3D view | The dashboard's 3D pane, or the simulator's own viewer | Check for logos |
| Terminal | The QEMU console or an SSH session into QNX | Large font, dark theme, no personal prompt text |
| Voice | A quiet room and any decent microphone | Record separately; lay over the cut |
| Edit | Any editor that can speed up a clip and add captions | Keep cuts simple |
| Music | None, or a track from a licensed library whose licence covers public upload | Record the licence in `assets.md` |

## 7.2 Before recording

- [ ] The submitted commit is tagged and checked out clean.
- [ ] `make demo` from a clean checkout works twice in a row.
- [ ] Each scene has been run five times; note how many succeeded.
- [ ] The timing numbers have been measured for 10 minutes and written down.
- [ ] The terminal history is cleared; the prompt shows nothing personal.
- [ ] Notifications off; no other windows; no bookmarks bar.
- [ ] Every object and the arm checked for logos.

## 7.3 Recording

- One take per scene. Keep every take.
- Leave two seconds of stillness at the start and end of each take.
- Type at a natural speed; do not paste commands (pasting looks faked).
- If a scene fails, do not hide it in the edit by splicing two attempts into one command. Re-record the scene.

## 7.4 After recording

- [ ] Total length under 3:00.
- [ ] Caption present for the whole video.
- [ ] Speed-up labels present.
- [ ] Narration matches what is on screen.
- [ ] Timing figures spoken match `results/`.
- [ ] Watch once muted: does it still make sense?
- [ ] Watch once on a phone: is the terminal readable?
- [ ] Someone who has not seen the project watches it and says what it does in one sentence.

---

# 8. Rehearsal log

Run each scene and record the result. A scene is ready at 5 out of 5.

| Date | Scene | Runs | Passed | Problem seen | Fix |
| --- | --- | --- | --- | --- | --- |
| — | — | — | — | Nothing rehearsed yet | — |

Template:

```
| YYYY-MM-DD | <scene #> | <n> | <n> | <what went wrong> | <B-xx or fix> |
```

---

# 9. Risks and fallbacks

| ID | Risk | Early sign | Fallback |
| --- | --- | --- | --- |
| R-D1 | `mv` does not send a plain `rename` | Day-one test fails (U-01) | `wfs mv`; scenes 5 and 6 use programs that call `rename` directly |
| R-D2 | The first move is unreliable | Fewer than 5 of 5 in rehearsal | Simplify: larger object, shorter path, top-down grasp only |
| R-D3 | The file manager misbehaves on drag | It copies, or creates temporary files | Terminal file manager, then the Python script |
| R-D4 | Timing looks bad in QEMU | Lateness spikes | Enable hardware virtualisation; pin cores; report honest numbers |
| R-D5 | The agent writes wrong commands | Dry run refuses | Show the refusal (it is a feature), or cut the scene |
| R-D6 | Automatic restart not built | N10 cut | Restart by hand on camera; say so |
| R-D7 | A logo is spotted late | Review | Replace the object; re-record that scene |
| R-D8 | The video runs over | Rough cut over 3:00 | Cut order in section 4 |
| R-D9 | The plant stutters while recording | Laptop under load | Record the 3D view from a replayed log of plant state |
| R-D10 | Narration sounds rushed | Over 320 words | Cut words, not scenes |

---

# 10. Shorter cuts

## 10.1 Twenty seconds (social, Community Choice)

| Time | Shot |
| --- | --- |
| 0 to 3 s | `ls /world/shelf/upper` |
| 3 to 14 s | `mv` and the arm moving (real time, trimmed) |
| 14 to 18 s | `chmod a-w`, then `Permission denied` |
| 18 to 20 s | Card: "WorldFS. The physical world as a filesystem. Built on QNX 8.0." |

No narration needed. Captions only.

## 10.2 Sixty seconds

Scenes 1, 3, 4 (a and c only), 5 (trimmed), 9 (closing line only).

## 10.3 The README demo (for a judge at a terminal)

```sh
make demo-host                              # terminal 1: the simulated world and the dashboard
make demo                                   # terminal 2: builds the image and boots QNX in QEMU
# then, in the QNX shell (the programs start stopped, in observe mode):
wfs mode act ; wfs clear
ls -l /world/shelf/upper
mv /world/shelf/upper/gear /world/orders/1042/
mv /world/shelf/lower/motor /world/orders/1043/ ; wfs why
cat /world/.wfs/timing
```

Five commands after the set-up, about two minutes. `README.md` ("Run it on QNX") is the version a judge follows; keep the two the same. `make demo` does not start the simulated world: that is `make demo-host`, a separate program.

---

# 11. Questions judges may ask, and honest answers

| Question | Answer |
| --- | --- |
| Is the robot real? | No. A simulated arm in a physics engine. The QNX side talks to a driver at `/dev/arm0` and cannot tell the difference. Real hardware is the next step |
| Do the vision models run on QNX? | The large models run off-target as a coprocessor. Geometry, tracking and everything the control depends on run on QNX. A small on-target model is planned |
| Are the deadlines guaranteed? | No. We report what we measured in QEMU on a laptop. On real hardware we would expect better and would measure again |
| What stops a script from doing something dangerous? | Five layers: permissions, rules and physics, collision-free planning, driver limits, an independent monitor. It is not certified |
| Has this been done before? | Devices as files is old; Plan 9 did it decades ago. We found no system where perceived objects are files and `rename` causes motion. Our search was brief |
| Why QNX and not Linux with FUSE? | On QNX a user process owns part of the path tree natively, the caller's priority follows its request, and each part can crash alone. The control loop shares the machine with vision without being disturbed |
| What does it not handle? | Cloth, liquids, transparent objects, dense clutter |
| How was it built? | One developer with AI coding models under a written routing policy; see `models.md` |

---

# 12. Instructions for AI agents

- Do not change the script without the user's yes.
- If a feature used by a scene changes status, update that scene's "Proves" and "Fallback" the same session.
- Never write a captured output into this file unless it was actually captured. Until then every output here is "intended".
- When a timing figure is measured, replace the bracketed placeholder in sections 3 and 5 and cite `results/timing.csv`.
- Do not add a scene. Suggest it in `roadmap.md` under "later".

---

# 13. Timeline to recording

| Date | Demo task |
| --- | --- |
| 2026-12-09 | Day-one checks U-01 and U-03; scene file loads |
| 2026-12-12 | Scene 3 works once |
| 2026-12-13 | Scenes 2, 3, 4 rehearsed |
| 2026-12-14 | Scenes 5 to 8 rehearsed; timing measured; fallbacks chosen |
| 2026-12-15, morning IST | Record all scenes; record narration |
| 2026-12-15, afternoon IST | Edit; checks in 7.4; upload |
| 2026-12-15 21:00 IST | Submitted |

---

# 14. On-screen text

Every piece of text that appears in the video, so it can be checked for accuracy and trademarks in one place.

| Where | Text | Shown |
| --- | --- | --- |
| Title card | WorldFS — the physical world as a filesystem | 0:00 to 0:02 |
| Persistent caption | QNX 8.0 in QEMU. Simulated arm and scene. | Whole video |
| Speed label | 4x | During sped-up clips in scenes 5 and 7 |
| Timing strip labels | period 1000 us · worst lateness [X] us · overruns [N] | Whole video |
| Scene 8 overlay | vision process killed | 2:06 to 2:10 |
| Scene 8 overlay | restarted by QNX | When status shows it |
| Scene 9 list | resource manager · message passing · priority inheritance · timer pulses · shared memory · security policy · High Availability Manager · kernel trace | 2:28 to 2:40 |
| Closing card | Every program that works with files now works with the physical world. [repository address] | 2:44 to 2:50 |

Rules for on-screen text:

- "QNX" appears because it is the sponsor's own platform and the rules ask for the project to be shown on it. No other company or product name appears.
- No model names. No arm maker's name. No simulator name on screen (credit it in the README).
- Numbers shown are the measured ones. Brackets above are placeholders until measured.

---

# 15. Footage checklist

Tick each clip as it is captured. Capture a spare of everything.

| Clip | Scene | Length needed | Captured | Spare |
| --- | --- | --- | --- | --- |
| Title card | 1 | 2 s | ⏳ | ⏳ |
| Arm at rest, split screen | 1 | 8 s | ⏳ | ⏳ |
| `ls`, `ls -l` | 2 | 8 s | ⏳ | ⏳ |
| `tail -f` with nudge | 2 | 8 s | ⏳ | ⏳ |
| First `mv`, full length | 3 | 16 s | ⏳ | ⏳ |
| Four refusals and `wfs why` | 4 | 23 s | ⏳ | ⏳ |
| CSV, script, packing run | 5 | 60 s raw, cut to 27 s | ⏳ | ⏳ |
| `.status` and log line | 5 | 5 s | ⏳ | ⏳ |
| File-manager drag | 6 | 14 s | ⏳ | ⏳ |
| Fallback: terminal file manager | 6 | 14 s | ⏳ | — |
| Agent run | 7 | 50 s raw, cut to 18 s | ⏳ | ⏳ |
| Kill, stale, recover | 8 | 22 s | ⏳ | ⏳ |
| Timing strip close-up | 8 | 5 s | ⏳ | ⏳ |
| Architecture diagram | 9 | 12 s | ⏳ | — |
| Closing card | 9 | 6 s | ⏳ | — |
| Narration, full | all | 2:50 | ⏳ | ⏳ |

---

# 16. A worked rehearsal

What one honest rehearsal of scene 3 looks like, so the log in section 8 is filled the same way each time.

1. Reset the plant to the starting state (section 1.4).
2. Start a timer. Type the `mv` command by hand.
3. Watch three things: does the arm grasp cleanly, does it place inside the tote, does the command return 0.
4. Type `ls /world/orders/1042`. Is `gear` listed?
5. Compare with the plant's own state. Is the gear really in that tote?
6. Note the duration.
7. Repeat five times without changing anything.

Record: `2026-12-13 | 3 | 5 | 4 | run 3: grasp slipped, EIO returned, tree correct | B-07, lower approach speed`.

A 4 out of 5 is not ready. Find the cause, fix it, and run five more.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `submission.md` | The Devpost text, screenshots and final checklist |
| `features.md` | Feature IDs and acceptance tests behind each scene |
| `competition-rules.md` | Video rules and judging criteria |
| `ui-design.md` | The dashboard and on-screen graphics |
| `assets.md` | Scene objects, licences, music |
| `performance.md` | How the timing numbers are measured |
| `business-case.md` | The evidence behind the closing line |
