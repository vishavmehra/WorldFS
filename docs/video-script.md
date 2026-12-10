# WorldFS: Video Script

| Field | Value |
| --- | --- |
| Document | `docs/video-script.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-10, lane L47. Nothing recorded. Every output named below is the intended output, not a captured one. Shots that need the first working `mv` on QNX in QEMU (lane L38, BUG-077) carry a marker, and Opus fills those later |
| Owner / authority | The user. `docs/competition-rules.md` section 4 wins over this file |
| Edit policy | A cue's In and Out times are the subtitle times. Change a narration line and its times together; the cue tables are the only source for both videos' subtitles |
| Related | `docs/submission.md`, `docs/competition-rules.md`, `docs/walkthrough.md` (the judge walkthrough), `qnx-evidence.md`, `README.md`, `diagrams/` |

---

# 0. What this file is

Two videos are made from this file, and both take their subtitles from it.

| Video | Length | Where it is shown | Script |
| --- | --- | --- | --- |
| **The film** | 2:45 (limit: under 3:00), 28 cues | The hackathon page, YouTube, the README | Section 3 |
| **The long walkthrough** | about 11:01, 97 cues | The GitHub release, with subtitles | Section 4 |

The film is the submission video. The walkthrough is for a judge who wants to see every step, with the code on screen.

---

# 1. Rules both videos obey

| Rule | What it means here |
| --- | --- |
| Under three minutes (film only) | The film ends at 2:45. Check the exported file, not this table |
| Shows the project running on its intended device | The QNX console in QEMU is on screen in every shot that makes a claim about QNX. No slides stand in for a run |
| No third-party trademarks | Only "WorldFS" and "QNX" appear on screen or are spoken. No arm maker, no simulator name, no model name, no other product. Crop browser tabs, window titles and the desktop task bar |
| No unlicensed music | None by default. Quiet room tone, key clicks and the arm's own sound are fine. A music track needs a licence that covers public upload, recorded in `docs/assets.md` first |
| Matches the tagged commit | Record from the tagged commit. Never splice two attempts into one command. A scene that fails is recorded again |
| Honest labels | The persistent caption `P` stays up for the whole video. Anything sped up carries "4x" |
| Honest numbers | A number is spoken only if it is in `results/` or a doc that says "measured". Every timing number is said with "measured in QEMU on a laptop" and never as a guarantee |
| Honest words | Say "simulated", "recorded" and "offline". Never "certified", "guaranteed", "hard real-time", "first" or "only" |
| Real output | Commands are typed at natural speed, not pasted. The output shown is what the run printed |

**Persistent caption `P`**, top right, whole video: `QNX SDP 8.0 in QEMU. Simulated arm and scene.`

---

# 2. How to read the cue tables

| Column | Meaning |
| --- | --- |
| Cue | `A` numbers are the film, `B` numbers the walkthrough |
| In, Out | When the subtitle appears and goes, as `m:ss.t` from the start of the video |
| On screen | What the viewer sees. A marker in this column means the shot cannot be recorded yet |
| Narration | The spoken line, word for word. It is also the subtitle |
| Typed | The exact command, typed on camera. `-` means nothing is typed |
| Caption | An extra lower-third caption. `P` means only the persistent caption |

**Markers.** `⟦awaiting: ...⟧` marks a fact or a shot that depends on a run not yet finished. Opus replaces each marker with the real value or removes the sentence. `grep -n "⟦awaiting" docs/video-script.md` lists all of them. Section 5 counts them.

**Pace.** Narration is timed at 2.3 words a second plus 0.3 s for a breath. Each cue is one subtitle of at most two lines, so it is short by design. A marker counts as two words.

**Making the subtitle files.** One entry per cue: the cue number, then `In --> Out` written as `hh:mm:ss,mmm`, then the narration. Wrap a line at 42 characters at the nearest space and never use more than two lines. Fill the markers first, then re-time any cue whose words changed.

```
1
00:00:01,000 --> 00:00:03,900
A file move, typed on QNX.
```

---

# 3. Script A: the film

Aim: 2:45. Calm, plain, no hype words. Let the arm do the impressing.

## 3.1 The first ten seconds

The command is typed in the first four seconds and the arm is moving by 0:05. The viewer sees a file move and a robot arm move the part before any explanation. The title card comes after, at 0:13.5.

If the first move is not reliable, nothing else in the film is worth recording. Fix that before anything else.

## 3.2 Look and sound

| Item | Choice |
| --- | --- |
| Layout | Split screen at 1920 by 1080. Console left (45%), simulated bench and arm right (45%), the loop-lateness strip along the bottom (10%) |
| Terminal | Large monospace, dark, a plain `# ` prompt, no personal text, history cleared |
| Motion | Slow push-ins on the terminal, long holds on the arm. The stillness during a refusal is the point |
| Sound | Room tone, key clicks, the arm. No music |
| Speed | Real time for every move in scenes 1, 3 and 4. Only the order packing in scene 7 may be sped up, and it says "4x" |

## 3.3 Shot list

| Scene | Start | What it shows |
| --- | --- | --- |
| S1 | 0:00 | `mv` and the arm move the part |
| S2 | 0:12 | The title, then the world as a directory |
| S3 | 0:30 | A refusal, and `wfs why` |
| S4 | 0:56 | The emergency stop |
| S5 | 1:15 | The dashboard |
| S6 | 1:33 | QNX underneath: priorities and timing |
| S7 | 2:03 | Packing an order |
| S8 | 2:30 | The mechanisms and the close |

## 3.4 Cue table

| Cue | In | Out | On screen | Narration (one subtitle) | Typed | Caption |
| --- | --- | --- | --- | --- | --- | --- |
| A1 | 0:01.0 | 0:03.9 | S1. Split screen, recorded live: the QNX console in QEMU on the left, the simulated bench and arm at rest on the right. Typed at natural speed, not pasted. ⟦awaiting: QEMU mv run (lane L38)⟧ | A file move, typed on QNX. | `mv /world/shelf/upper/gear /world/orders/1042/` | P |
| A2 | 0:04.2 | 0:08.8 | Enter at 0:04. The arm reaches, grasps and lifts the gear. Real time, no speed-up. ⟦awaiting: QEMU mv run (lane L38)⟧ | And an arm picks the part up and carries it. | - | P |
| A3 | 0:09.3 | 0:13.1 | The arm sets the gear in tote 1042; the prompt returns. Hold two seconds. ⟦awaiting: QEMU mv run (lane L38)⟧ | The command returns when the camera confirms it. | - | Real time, not sped up |
| A4 | 0:13.5 | 0:17.7 | S2. Title card 0:13.5 to 0:16: WorldFS, the physical world as a QNX filesystem. Cut to the console. ⟦awaiting: QEMU mv run (lane L38)⟧ | WorldFS mounts a robot workspace as a directory tree. | `ls -l /world/shelf/upper` | P |
| A5 | 0:18.0 | 0:23.1 | The listing: one directory per object, size column in grams. ⟦awaiting: QEMU mv run (lane L38)⟧ | Objects are directories. A vision model named them, from recorded answers. | - | Vision answers are recorded (replay mode) |
| A6 | 0:23.5 | 0:27.3 | The pose of the gear printed as text. ⟦awaiting: QEMU mv run (lane L38)⟧ | ls and cat work as they always have. | `cat /world/shelf/upper/gear/.pose` | P |
| A7 | 0:30.5 | 0:34.3 | S3. Same split screen. The arm is at rest. ⟦awaiting: QEMU mv run (lane L38)⟧ | Now ask for something the arm cannot do. | `mv /world/shelf/lower/motor /world/orders/1043/` | P |
| A8 | 0:35.0 | 0:40.1 | The console prints the refusal line exactly as the run produced it. Hold the 3D view still: the stillness is the point. ⟦awaiting: QEMU mv run (lane L38)⟧ | The motor is too heavy. The error is File too large. | - | Refused before any motor turns |
| A9 | 0:40.8 | 0:46.3 | The sentence printed. ⟦awaiting: QEMU mv run (lane L38)⟧ | wfs why gives the reason in a sentence. The arm never moved. | `wfs why` | P |
| A10 | 0:47.0 | 0:51.6 | Hold on the still arm, then a slow push in on the terminal. ⟦awaiting: QEMU mv run (lane L38)⟧ | A rules and physics check decides before any motor turns. | - | P |
| A11 | 0:56.5 | 0:59.4 | S4. A long move in the background; the arm is in motion. ⟦awaiting: QEMU mv run (lane L38)⟧ | Start a move, then stop it. | `mv /world/shelf/lower/oil-bottle /world/orders/1044/ &` | P |
| A12 | 1:00.5 | 1:05.1 | Arm mid-motion; the stop typed. ⟦awaiting: QEMU mv run (lane L38)⟧ | The safety monitor is its own process, outside the planner. | `wfs stop` | P |
| A13 | 1:06.0 | 1:10.2 | The arm halts. The job's error line is shown as printed (check the exact words in the run). ⟦awaiting: QEMU mv run (lane L38)⟧ | The arm brakes, and the move ends: Operation canceled. | - | P |
| A14 | 1:11.0 | 1:14.3 | The status shows the latch released. ⟦awaiting: QEMU mv run (lane L38)⟧ | An operator releases it with wfs clear. | `wfs clear` | P |
| A15 | 1:15.5 | 1:19.7 | S5. Browser fills the frame: camera view of the bench, the job strip, the objects list. ⟦awaiting: dashboard connected to the QEMU /world⟧ | The dashboard watches the same tree. It is read-only. | - | P |
| A16 | 1:20.5 | 1:24.7 | Slow pan across the panels. Look for any logo before this is kept. ⟦awaiting: dashboard connected to the QEMU /world⟧ | Camera, jobs, events and the health of every process. | - | P |
| A17 | 1:26.0 | 1:29.8 | Close on the loop-lateness panel. ⟦awaiting: dashboard connected to the QEMU /world⟧ | Its numbers are read from files under /world. | - | Read-only display |
| A18 | 1:33.5 | 1:37.7 | S6. Console full screen. ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ | Under it is QNX: nine processes at fixed priorities. | `pidin \| grep wfs-` | P |
| A19 | 1:39.0 | 1:44.1 | The ladder from the priority diagram beside the pidin output. If pidin disagrees with the header, show pidin and say so on screen. ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ | Safety is highest. Then the arm driver and the control loop. | - | Priorities as configured in qnx/common/prio.h |
| A20 | 1:45.5 | 1:49.7 | Code panel: the timer set-up in qnx/ctrl/main.c. | A timer pulse wakes the control loop every millisecond. | `cat /world/.wfs/timing` | P |
| A21 | 1:51.0 | 1:59.1 | The timing file and the histogram. ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | Lateness, measured in QEMU on a laptop: worst ⟦awaiting: max_us⟧ microseconds over ⟦awaiting: N⟧ minutes. Not a guarantee. | - | Measured in QEMU on a laptop. Not a real-time guarantee. |
| A22 | 2:03.5 | 2:06.4 | S7. Three lines of CSV. ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧ | An order system exports a CSV. | `cat orders.csv` | P |
| A23 | 2:07.0 | 2:12.5 | The script runs; the arm packs. ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧ | A shell script moves each line's next free part into its tote. | `pack.sh orders.csv` | Shown at 4x |
| A24 | 2:14.0 | 2:20.0 | The tote filling; one printed result line per order line. ⟦awaiting: QEMU mv run (lane L38)⟧ | It is an ordinary mv. If one is refused, the script prints why. | - | P |
| A25 | 2:21.0 | 2:23.9 | The status file. ⟦awaiting: QEMU mv run (lane L38)⟧ | Each tote reports its own status. | `cat /world/orders/1043/.status` | P |
| A26 | 2:24.5 | 2:27.0 | The script text on screen. | Shell, not a robot language. | - | P |
| A27 | 2:30.5 | 2:36.0 | S8. The architecture diagram (diagrams/02-architecture.svg) with the six mechanism names listed beside it. | Two resource managers, message passing, timer pulses, fixed priorities and shared memory. | - | P |
| A28 | 2:37.5 | 2:43.0 | Closing card: the line above, github.com/vishavmehra/WorldFS, worldfs-qnx.web.app. Hold to 2:45. | Every program that works with files now works with the physical world. | - | Simulated arm and scene. Timing measured in QEMU. |

## 3.5 Chapter starts

| Start | Chapter |
| --- | --- |
| 0:00 | Cold open |
| 0:13 | The world is a directory |
| 0:30 | A refusal |
| 0:56 | The emergency stop |
| 1:15 | The dashboard |
| 1:33 | QNX underneath |
| 2:03 | One job: pack an order |
| 2:30 | Close |

## 3.6 Notes for the editor

- Scenes are recorded separately from the same tagged commit, with the plant reset between them. Each take starts and ends with two seconds of stillness.
- S3, S4 and S7 each use a different object, so one scene's move cannot spoil the next. Reset the plant before each.
- The film never shows the offline dashboard or the offline world tree as if it were the QNX run.
- Where the run prints something different from the intended text (for example the exact words of the stop message), keep the run's words on screen and change the narration to match.

---

# 4. Script B: the long walkthrough

Aim: about 11:01, in ten chapters. The code is on screen when it is named. Every chapter after the first two follows a real run on QNX in QEMU.

## 4.1 Chapters

| Start | Chapter |
| --- | --- |
| 0:00 | What WorldFS is |
| 0:45 | On any laptop, no QNX |
| 2:05 | Booting QNX in QEMU |
| 2:57 | The first move |
| 4:09 | Refusals |
| 5:06 | Stop and safety |
| 5:41 | What QNX does here |
| 8:24 | Crash isolation |
| 9:05 | Packing an order |
| 10:01 | Honest status |

Paste this table into the video description as chapter marks.

## 4.2 Cue table

| Cue | In | Out | On screen | Narration (one subtitle) | Typed | Caption |
| --- | --- | --- | --- | --- | --- | --- |
| B1 | 0:00.5 | 0:07.3 | Title card, then the split screen: console left, simulated bench right. | This is the long walkthrough of WorldFS, an entry in the Robotics and Medical category. | - | P |
| B2 | 0:07.9 | 0:13.9 | (same) | It makes a physical workspace appear as a directory tree on QNX 8.0. | - | P |
| B3 | 0:14.5 | 0:21.3 | (same) | Move a file, and a simulated arm moves the part. Or the move is refused. | - | P |
| B4 | 0:21.9 | 0:27.8 | (same) | The arm and the scene are simulated. Nothing here is certified for safety. | - | Simulated arm and scene. Not certified. |
| B5 | 0:28.4 | 0:35.7 | (same) | Every timing number is measured in QEMU on a laptop. None of them is a guarantee. | - | P |
| B6 | 0:36.3 | 0:43.6 | (same) | First, what runs on any laptop. Then QNX in QEMU. Then the evidence, and the gaps. | - | P |
| B7 | 0:45.1 | 0:51.0 | A host terminal. | Most of the system runs with no QNX, no key and no network. | - | P |
| B8 | 0:52.8 | 0:58.8 | (same) | Clone the repository, make the Python environment, and fetch the arm model once. | `git clone https://github.com/vishavmehra/WorldFS.git && cd WorldFS` | P |
| B9 | 1:00.6 | 1:04.3 | (same) | make host-test builds and runs the C tests. | `make host-test` | P |
| B10 | 1:04.9 | 1:10.5 | (same) | They cover the referee, the planner, the kinematics and the message formats. | - | P |
| B11 | 1:11.1 | 1:16.1 | The last line: host-test: N passed, 0 failed. ⟦awaiting: host-test line from the tagged commit⟧ | The last line is the count: ⟦awaiting: passed count⟧ passed, none failed. | - | P |
| B12 | 1:17.9 | 1:21.7 | (same) | make start-host starts the simulated bench and arm. | `make start-host` | P |
| B13 | 1:22.3 | 1:27.8 | (same) | It also starts the vision server in replay mode, and the dashboard. | - | P |
| B14 | 1:28.4 | 1:34.0 | Browser at http://127.0.0.1:8765: the no connection page. | Without QNX there is no /world, so the dashboard says no connection. | - | P |
| B15 | 1:34.6 | 1:40.9 | Browser at http://127.0.0.1:8765/api/frame.jpg: the bench and the arm at rest. | The camera picture of the simulated bench is still available at its own address. | - | P |
| B16 | 1:42.7 | 1:49.1 | ⟦awaiting: argument names of tools/start_host.sh after the rename pass⟧ | In offline mode the same page plays recorded data, and says so on screen. | `sh tools/start_host.sh start offline` | Offline data, labelled on the page |
| B17 | 1:49.7 | 1:56.6 | codelab/README.md in an editor. | The codelab is a fifteen-minute tour of the same idea, with no QNX at all. | - | P |
| B18 | 1:57.2 | 2:03.5 | (same) | What needs QNX is the real /world, the control loop and the safety monitor. | - | P |
| B19 | 2:05.0 | 2:11.9 | A second terminal. | Now the QNX side. It needs QNX SDP 8.0 on Linux or WSL2, and QEMU. | - | P |
| B20 | 2:13.7 | 2:18.7 | (same) | In that terminal, source the SDP environment and run make start. | `source ~/qnx800/qnxsdp-env.sh` | P |
| B21 | 2:20.5 | 2:27.4 | Build output, then the QEMU console boots. | That builds the QNX programs with qcc, builds the image, and boots it in QEMU. | `make start` | P |
| B22 | 2:28.0 | 2:34.4 | The boot transcript scrolling. | In seven boots, the shell prompt appeared 3.06 to 11.36 seconds after power on. | - | Measured in QEMU on a laptop, seven boots. Not a QNX figure. |
| B23 | 2:35.0 | 2:39.2 | The wfs-start lines. ⟦awaiting: all nine processes up on the merged build⟧ | wfs-start prints one line for each process it starts. | - | P |
| B24 | 2:41.0 | 2:46.9 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The programs start with the arm stopped, and the tree in observe mode. | `wfs status` | P |
| B25 | 2:48.7 | 2:55.5 | Then wfs clear typed on the next line. ⟦awaiting: QEMU mv run (lane L38)⟧ | wfs mode act allows moves, and wfs clear releases the stop. An operator does both. | `wfs mode act` | P |
| B26 | 2:57.3 | 3:05.0 | ⟦awaiting: QEMU mv run (lane L38)⟧ | ls shows the shelf. Each object is a directory, and the size column is mass in grams. | `ls -l /world/shelf/upper` | P |
| B27 | 3:06.8 | 3:11.9 | ⟦awaiting: QEMU mv run (lane L38)⟧ | Properties are small files. This one holds where the gear is. | `cat /world/shelf/upper/gear/.pose` | P |
| B28 | 3:13.7 | 3:21.0 | Console and bench side by side. Real time, no speed-up. ⟦awaiting: QEMU mv run (lane L38)⟧ | Now the move. mv sends one rename request to wfs-tree, the resource manager that serves /world. | `mv /world/shelf/upper/gear /world/orders/1042/` | P |
| B29 | 3:21.6 | 3:27.5 | (same) | wfs-tree checks permission, then asks the referee whether the move is physically possible. | - | P |
| B30 | 3:28.1 | 3:34.1 | (same) | Then it asks the planner for a collision-free path, and queues the job. | - | P |
| B31 | 3:34.7 | 3:41.5 | (same) | It does not reply. The shell stays blocked, as it would on a slow disk. | - | P |
| B32 | 3:45.1 | 3:51.5 | (same) | The control loop drives the arm through its device. The scene watches the camera. | - | P |
| B33 | 3:53.3 | 4:01.4 | Then ls /world/orders/1042 shows the gear. ⟦awaiting: QEMU mv run (lane L38)⟧ | When the scene sees the gear in the tote, the reply goes back and mv exits with zero. | `echo $?` | P |
| B34 | 4:03.2 | 4:08.3 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The events file records what happened, one line for each change. | `cat /world/.wfs/events` | P |
| B35 | 4:09.8 | 4:16.2 | (same) | Now the refusals. Each one is an ordinary error that any program already understands. | - | P |
| B36 | 4:18.0 | 4:24.8 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The motor is over the arm's payload, so the move fails with File too large. | `mv /world/shelf/lower/motor /world/orders/1043/` | P |
| B37 | 4:26.6 | 4:30.4 | ⟦awaiting: QEMU mv run (lane L38)⟧ | wfs why gives the reason in one sentence. | `wfs why` | P |
| B38 | 4:32.2 | 4:38.6 | ⟦awaiting: QEMU mv run (lane L38)⟧ | wfs plan checks a move without doing it, so a script can ask first. | `wfs plan shelf/lower/motor orders/1043` | P |
| B39 | 4:40.4 | 4:44.6 | ⟦awaiting: full-tote refusal beat (BUG-073)⟧ | A full tote gives No space left on device. | `mv /world/shelf/upper/gear.2 /world/orders/1042/` | P |
| B40 | 4:46.4 | 4:51.0 | ⟦awaiting: a non-root user on the QEMU image⟧ | An object that belongs to another group gives Permission denied. | `mv /world/shelf/lower/solvent /world/orders/1043/` | P |
| B41 | 4:52.8 | 4:57.9 | ⟦awaiting: QEMU mv run (lane L38)⟧ | And you cannot copy stock, so a copy is refused too. | `cp -r /world/shelf/upper/bracket /world/orders/1043/` | P |
| B42 | 4:58.5 | 5:04.9 | The 3D view held still. | In every case the arm stayed still. The refusal comes before any motor turns. | - | P |
| B43 | 5:06.4 | 5:12.3 | (same) | wfs-safety is a separate process, with the highest configured priority of the nine. | - | P |
| B44 | 5:14.1 | 5:18.4 | Then wfs stop typed while the arm moves. ⟦awaiting: QEMU mv run (lane L38)⟧ | Start a move in the background, then stop it. | `mv /world/shelf/lower/oil-bottle /world/orders/1044/ &` | P |
| B45 | 5:20.2 | 5:27.0 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The stop latches. The driver brakes the arm, and the move ends with Operation canceled. | `wfs stop` | P |
| B46 | 5:28.8 | 5:33.4 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The estop file reads one while the latch is set. | `cat /world/.wfs/estop` | P |
| B47 | 5:35.2 | 5:40.3 | ⟦awaiting: QEMU mv run (lane L38)⟧ | The latch holds until an operator releases it with wfs clear. | `wfs clear` | P |
| B48 | 5:41.8 | 5:49.5 | The README table: mechanism, file, what it does, how to check. | Now the QNX evidence. Every mechanism is listed with its file in the README and in qnx-evidence.md. | - | P |
| B49 | 5:50.1 | 5:55.2 | qnx/tree/main.c on screen. | First, the resource manager. wfs-tree calls resmgr_attach with the directory flag. | - | P |
| B50 | 5:55.8 | 6:00.0 | (same) | That makes it the owner of everything under /world. | - | P |
| B51 | 6:00.6 | 6:08.3 | qnx/tree/connect.c: tree_rename returning the no-reply code. | The rename handler is in connect.c. It runs the checks and hands the job to the queue. | - | P |
| B52 | 6:08.9 | 6:11.4 | (same) | Then it returns without replying. | - | P |
| B53 | 6:12.0 | 6:15.3 | qnx/tree/queue.c and tree_conn_unblock in connect.c. | The queue replies later, from another event. | - | P |
| B54 | 6:15.9 | 6:20.6 | (same) | If the user presses Control-C, the unblock handler answers instead. | - | P |
| B55 | 6:21.2 | 6:25.4 | qnx/armdrv/io.c: arm_devctl and the WFS_ARM_DCMD cases. | The arm is a second resource manager, at /dev/arm0. | - | P |
| B56 | 6:26.0 | 6:31.1 | (same) | The controller and the safety monitor talk to it with devctl. | - | P |
| B57 | 6:31.7 | 6:35.9 | qnx/ctrl/main.c: the timer, the pulse, SCHED_FIFO and mlockall. | A timer pulse wakes the control loop every millisecond. | - | P |
| B58 | 6:36.5 | 6:41.1 | (same) | It runs at a fixed priority, with its memory locked. | - | P |
| B59 | 6:41.7 | 6:44.6 | qnx/common/prio.h beside the priority ladder diagram. | Priorities are fixed in one header. | - | P |
| B60 | 6:45.2 | 6:51.2 | (same) | Safety is highest, then the arm driver and the controller, then everything slower. | - | P |
| B61 | 6:53.0 | 6:58.1 | ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ | On the running system, pidin shows what each process really got. | `pidin \| grep wfs-` | P |
| B62 | 6:58.7 | 7:04.2 | ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ | In an earlier QEMU run, some priorities did not match the header. | - | docs/bugs.md: BUG-050 |
| B63 | 7:04.8 | 7:09.9 | (same) | That is open bug 50, so we show what pidin says. | - | P |
| B64 | 7:10.5 | 7:13.4 | qnx/common/seqlock.h and qnx/scene/main.c. | The scene lives in shared memory. | - | P |
| B65 | 7:14.0 | 7:20.8 | (same) | One process writes it under a sequence lock, and the others read it without copying. | - | P |
| B66 | 7:21.4 | 7:26.0 | qnx/common/ipc.h. | Processes talk by messages and pulses, defined in one header. | - | P |
| B67 | 7:26.6 | 7:30.8 | (same) | Every message starts with a type and a version. | - | P |
| B68 | 7:31.4 | 7:36.1 | qnx/security/worldfs.secpol. ⟦awaiting: security policy active on the QEMU image⟧ | A security policy says which process may attach which path. | - | P |
| B69 | 7:36.7 | 7:40.9 | qnx/supervisor/supervisor.c: posix_spawn and waitpid. | wfs-supervisor starts each process, and restarts one that dies. | - | P |
| B70 | 7:41.5 | 7:48.8 | tools/mkimage.sh, then the two builds. | The image is built with mkqnximage, and the same sources build for x86_64 and for aarch64le. | - | Built, 0 errors, 0 warnings, both architectures (2026-12-10) |
| B71 | 7:50.6 | 7:56.5 | ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | Now the timing. The control loop keeps a histogram of every tick's lateness. | `cat /world/.wfs/timing` | P |
| B72 | 7:57.1 | 8:04.8 | ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | Measured in QEMU on a laptop, over ⟦awaiting: N⟧ minutes: median ⟦awaiting: p50⟧, p99 ⟦awaiting: p99⟧ microseconds. | - | Measured in QEMU on a laptop. Not a real-time guarantee. |
| B73 | 8:05.4 | 8:09.2 | ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | Worst ⟦awaiting: max⟧ microseconds, with ⟦awaiting: n⟧ overruns. | - | Measured in QEMU on a laptop. Not a real-time guarantee. |
| B74 | 8:09.8 | 8:16.2 | ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | Earlier runs on a busy laptop managed only 621 to 740 ticks a second. | - | docs/bugs.md: BUG-048 |
| B75 | 8:16.8 | 8:22.7 | (same) | That is open bug 48, so we measure again on a quiet machine. | - | P |
| B76 | 8:24.5 | 8:29.6 | ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | Now we kill the vision process while the arm is idle. | `slay wfs-eyes` | P |
| B77 | 8:30.2 | 8:38.8 | ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | The tree goes stale after two seconds, and new moves are refused as stale instead of using old data. | - | P |
| B78 | 8:40.6 | 8:46.5 | ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | wfs-supervisor sees the death, restarts the process, and the events file says so. | `tail -n 5 /world/.wfs/events` | P |
| B79 | 8:47.1 | 8:49.6 | ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | Every object keeps its name. | - | P |
| B80 | 8:50.2 | 8:56.1 | (same) | The names live in the scene's name table, not in the vision process. | - | P |
| B81 | 8:57.9 | 9:03.9 | ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | The control loop is a different process, so its timing file keeps updating. | `cat /world/.wfs/timing` | P |
| B82 | 9:05.7 | 9:13.0 | ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧ | Here is the business case. An order system exports a CSV, one line for each part. | `cat orders.csv` | P |
| B83 | 9:14.8 | 9:18.5 | ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧ | pack.sh reads it, one line at a time. | `pack.sh orders.csv` | Shown at 4x |
| B84 | 9:19.1 | 9:26.4 | (same) | It takes the next free part of that class and moves it into the order's tote. | - | P |
| B85 | 9:27.0 | 9:33.4 | ⟦awaiting: QEMU mv run (lane L38)⟧ | It is an ordinary mv, so the same referee and the same permissions apply. | - | P |
| B86 | 9:34.0 | 9:40.8 | (same) | A refused move prints its reason, and the script carries on with the next line. | - | P |
| B87 | 9:42.6 | 9:50.7 | ⟦awaiting: QEMU mv run (lane L38)⟧ | Each tote has a pick list and a status file. The status says whether the order is complete. | `cat /world/orders/1043/.status` | P |
| B88 | 9:52.5 | 9:59.8 | ⟦awaiting: QEMU mv run (lane L38)⟧ | wfs report today counts moves, refusals and finished orders for each user, from the audit log. | `wfs report today` | P |
| B89 | 10:01.3 | 10:08.5 | (same) | Now the gaps. The arm and the scene are simulated, so no real robot has moved. | - | P |
| B90 | 10:09.1 | 10:15.5 | ⟦awaiting: rehearsal count for the first move⟧ | We rehearsed the first move ⟦awaiting: N⟧ times, and it succeeded ⟦awaiting: M⟧ times. | - | P |
| B91 | 10:16.1 | 10:18.6 | (same) | The vision answers are recorded. | - | P |
| B92 | 10:19.2 | 10:26.5 | (same) | A hosted model can name objects live, outside QNX, but this walkthrough does not use one. | - | P |
| B93 | 10:27.1 | 10:32.6 | (same) | Timing is QEMU on a laptop. Real hardware numbers are future work. | - | P |
| B94 | 10:33.2 | 10:39.1 | (same) | A driver for a real servo arm exists, tested against an emulated board. | - | P |
| B95 | 10:39.7 | 10:42.6 | (same) | No real arm has been connected. | - | P |
| B96 | 10:43.2 | 10:50.9 | (same) | The code is MIT licensed. Every claim here has a file or a result you can open. | - | P |
| B97 | 10:51.5 | 10:58.8 | (same) | Every program that works with files now works with the physical world. Thank you for watching. | - | Simulated arm and scene. Timing measured in QEMU. |

## 4.3 Notes for the editor

- The host-only chapter runs on the laptop with no QNX. Say so on screen: the persistent caption changes to `Host only. Simulated arm and scene.` for that chapter.
- The offline dashboard may appear in that chapter only, with its own on-screen label. It never appears next to a claim about QNX.
- In the QNX chapters, show the file on the left and the run on the right whenever a mechanism is named.
- The two gap cues (priorities and loop rate) are in the script on purpose. If a later run fixes them, re-record the cue with the new result and remove the apology; do not keep both.

---

# 5. Markers still open

| Marker | Film cues | Walkthrough cues |
| --- | --- | --- |
| ⟦awaiting: QEMU mv run (lane L38)⟧ | 16 | 18 |
| ⟦awaiting: pidin priorities on the QEMU image (BUG-050)⟧ | 2 | 2 |
| ⟦awaiting: measured timing numbers from QEMU (BUG-048)⟧ | 1 | 4 |
| ⟦awaiting: dashboard connected to the QEMU /world⟧ | 3 | 0 |
| ⟦awaiting: a non-root user on the QEMU image⟧ | 0 | 1 |
| ⟦awaiting: full-tote refusal beat (BUG-073)⟧ | 0 | 1 |
| ⟦awaiting: wfs-eyes restart seen on QEMU⟧ | 0 | 5 |
| ⟦awaiting: security policy active on the QEMU image⟧ | 0 | 1 |
| ⟦awaiting: orders.csv and pack.sh placed on the QEMU image⟧ | 2 | 2 |
| ⟦awaiting: all nine processes up on the merged build⟧ | 0 | 1 |
| ⟦awaiting: host-test line from the tagged commit⟧ | 0 | 1 |
| ⟦awaiting: argument names of tools/start_host.sh after the rename pass⟧ | 0 | 1 |
| ⟦awaiting: rehearsal count for the first move⟧ | 0 | 1 |

A cue with no marker can be recorded now, from the host or from the files in the repository.

---

# 6. Recording checks

## 6.1 Before recording

- [ ] The tagged commit is checked out clean, and the QNX image is built from it.
- [ ] `make start` works twice in a row from that checkout.
- [ ] Each scene has been run five times; the count is written in the rehearsal log (section 6.3).
- [ ] The timing numbers have been measured for ten minutes, with the load named, and written down.
- [ ] Terminal history cleared; notifications off; no other windows; no bookmarks bar.
- [ ] Every object, the arm and every window checked for a logo or a brand name.

## 6.2 After recording

- [ ] The film is under 3:00 in the exported file.
- [ ] The persistent caption is present for the whole video, and "4x" for sped-up clips.
- [ ] The narration matches what is on screen, and every figure spoken matches `results/`.
- [ ] Watched once muted (does it still make sense?), once on a phone (is the terminal readable?).
- [ ] Someone who has not seen the project says in one sentence what it does.
- [ ] Subtitles built from the cue table, with every marker filled.

## 6.3 Rehearsal log

| Date | Scene | Runs | Passed | Problem seen | Fix |
| --- | --- | --- | --- | --- | --- |
| - | - | - | - | Nothing rehearsed yet | - |

A scene is ready at five passes out of five.

---

# 7. Hand-off to the video lanes

| Item | Where |
| --- | --- |
| Narration and subtitles | The cue tables in sections 3 and 4 |
| Architecture, sequence and priority diagrams | `diagrams/02-architecture.svg`, `03-mv-sequence.svg`, `05-priority-ladder.svg` (lane L48) |
| Order-packing script on screen | `qnx/tools/pack.sh` |
| Judge walkthrough, step by step | `docs/walkthrough.md` |
| The claims behind every spoken fact | `README.md`, `qnx-evidence.md`, `results/` |
