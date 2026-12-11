# WorldFS — Interface Design

| Field | Value |
| --- | --- |
| Document | `docs/ui-design.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Nothing here is built yet |
| Owner / authority | The user. Visual choices are the user's |
| Edit policy | Keep in sync with `filesystem-spec.md` (the tree is the interface) and `content.md` (every word shown) |
| Related | `filesystem-spec.md`, `content.md`, `walkthrough.md`, `assets.md`, `features.md` (H group), `CLAUDE.md` section 7 (design tools) |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS has an unusual interface: its main screen is a terminal. That makes design easy to neglect and easy to get wrong. The judging criterion "design" covers how the thing feels to use, and for us that means:

- what `ls -l` prints and whether a stranger can read it;
- what a refusal says;
- what the helper command looks like;
- what the dashboard shows beside the terminal in the video.

Without this file, each of those gets decided ad hoc by whichever agent touches it, and the result is inconsistent.

## 0.2 The four surfaces

| # | Surface | Who uses it | Built with | Priority |
| --- | --- | --- | --- | --- |
| 1 | The tree itself, through ordinary tools | Everyone | The resource manager | P0 |
| 2 | The `wfs` helper command | Operators, scripts | C, on QNX | P0 |
| 3 | The dashboard | Viewers, the video | One HTML file, plain JS | P0 (minimal), P1 (full) |
| 4 | A file manager on the host | The walkthrough; non-technical users | An existing file manager over a network mount | P0 if U-01 and the mount work; else cut |

## 0.3 Design principles

| # | Principle | Meaning in practice |
| --- | --- | --- |
| 1 | The filesystem is the interface | If something can be a file, it is not a flag, a menu or an API |
| 2 | Surprise nobody who knows files | `ls`, `stat`, `mv`, permissions behave as on any system; where the world forces a difference, the error says why |
| 3 | Say why | Every refusal has a one-sentence reason in `/world/.wfs/why` |
| 4 | Truth over smoothness | Show "occluded", "stale", "estimated". Never show a guess as a fact |
| 5 | Readable at video size | Everything must be legible at 1080p scaled to a small player |
| 6 | Quiet by default | No colour, animation or sound that does not carry information |
| 7 | One name per thing | The words in `glossary.md` are the only words |

---

# 1. Surface 1: the tree as seen through ordinary tools

The detailed rules are in `filesystem-spec.md`. This section is about how it *looks*.

## 1.1 `ls /world`

```
$ ls /world
bench  inbox  orders  shelf  unsorted
```

- Places only. Lower-case. Short. No spaces.
- `.wfs` is hidden by the leading dot, as any dot-directory.

## 1.2 `ls -l /world/shelf`

```
$ ls -l /world/shelf
total 4
drwxrwxr-x  2 stock     stock       142 Dec 12 10:41 bearing
drwxrwxr-x  2 stock     stock       310 Dec 12 10:41 gear
drwxrwx---  2 stock     supervisor  480 Dec 12 10:41 solvent
drwxr-xr-x  3 root      stock         0 Dec 12 10:40 top
drwxrwxr-x  2 stock     stock        18 Dec 12 10:41 vial
```

| Column | Meaning here | Design note |
| --- | --- | --- |
| Mode | Who may move it | A locked-down item visibly differs (`rwxrwx---`) |
| Owner, group | Who is responsible | Real accounts on the QNX image |
| Size | Mass in grams | The single most delightful detail; keep it exact and stable |
| Time | When it last moved | Not when it was last seen; a still object keeps its time |
| Name | The label, made filename-safe | Lower-case, hyphens, a numeric suffix for duplicates: `gear`, `gear-2` |

**Rules**

- Names do not flicker. A name changes only when the object is renamed or re-identified after a long absence.
- Order is whatever `ls` sorts; we do not impose one.
- A place and an object both show as directories. A place has size 0.

## 1.3 `ls -a` on an object

```
$ ls -a /world/shelf/upper/gear
.  ..  .class  .color  .conf  .fragile  .mass  .pose  .seen  .size  .state
```

- Dot-files so a plain `ls` of an object is empty and tidy.
- Every property is one short line of text ending in a newline.

## 1.4 `cat` on properties

```
$ cat /world/shelf/upper/gear/.pose
x=0.412 y=-0.087 z=0.031 roll=0 pitch=0 yaw=37
$ cat /world/shelf/upper/gear/.mass
0.310 kg (estimated)
$ cat /world/shelf/upper/gear/.state
visible
```

| Rule | Why |
| --- | --- |
| Numbers first, units after, qualifier in brackets last | `cut -d' ' -f1` gets the number |
| Three decimals for metres and kilograms | Millimetre and gram precision; no false precision beyond |
| One line | Easy for scripts |
| States are single lower-case words | `visible`, `occluded`, `held`, `moving`, `lost` |

## 1.5 A successful move

```
$ mv /world/shelf/upper/gear /world/orders/1042/
$ 
```

Nothing is printed. The prompt returns after about eight seconds. **The pause is the interface**: it is how the user feels that something physical happened. Do not add a progress bar to plain `mv`.

## 1.6 A refused move

```
$ mv /world/bench/motor /world/shelf/lower/
mv: cannot move '/world/bench/motor' to '/world/shelf/lower/motor': File too large
$ cat /world/.wfs/why
motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
```

- The first line is the system's own; we only choose the error number.
- The `why` line follows the pattern in section 5.

## 1.7 The control directory

```
$ ls /world/.wfs
estop  events  log  mode  plan  rules  status  timing  version  why
```

All lower-case nouns. Reading always works for any user. Writing is limited by permission.

---

# 2. Surface 2: the `wfs` helper

A small program for things that are awkward with plain tools. It adds nothing that cannot be done through files; it is a convenience and a fallback.

## 2.1 Commands

| Command | Does | Plain-tool equivalent |
| --- | --- | --- |
| `wfs status` | One-screen summary | `cat /world/.wfs/status` |
| `wfs ls [place]` | A friendlier listing with state and position | `ls -l` plus several `cat`s |
| `wfs mv <src> <dst>` | A move with live progress | `mv` |
| `wfs rm <object>` | Discard one object: the same as a move to `/world/bin/`. No `-r`, no pattern (D-116) | `mv <object> /world/bin/` |
| `wfs why` | The last refusal's reason | `cat /world/.wfs/why` |
| `wfs dry <src> <dst>` (also `wfs plan`, the same command) | A dry run: would it work, and how | Write to `plan`, read it back |
| `wfs undo` | Move the last object back, from its `.history` | `mv` back by hand |
| `wfs inventory` | Write the inventory CSV (D-131) | None |
| `wfs report` | Write the report CSV (D-131) | None |
| `wfs ask <text>` | Hand a sentence to the optional language agent | No plain equivalent; needs `wfs-ask` |
| `wfs watch` | Follow events | `tail -f /world/.wfs/events` |
| `wfs stop` / `wfs clear` | Emergency stop and release | `echo 1 > estop` / `echo 0 > estop` |
| `wfs mode [observe\|simulate\|act]` | Show or set the mode | `cat` / `echo` on `mode` |
| `wfs timing` | Loop lateness summary | `cat /world/.wfs/timing` |

## 2.2 `wfs status`

```
WorldFS 0.1.0   mode: act   stop: clear
arm     idle at home                loop 1000 Hz  worst late 41 us  overruns 0
scene   7 objects, 0.07 s old       camera 15 fps
queue   0 waiting
last    10:41:07 ok   mv shelf/upper/gear -> orders/1042   8.2 s   by vishav
```

| Rule | Detail |
| --- | --- |
| Width | 80 columns maximum |
| Lines | Six |
| Alignment | Labels in a fixed 8-character column |
| Colour | Only the `stop:` and `mode:` values, and only on a terminal |
| Numbers | Units always shown |

## 2.3 `wfs ls`

```
$ wfs ls shelf
NAME      MASS      STATE     POSITION (m)            OWNER:GROUP        AGE
bearing   0.142 kg  visible   0.380 -0.240 0.335     stock:stock        0.1 s
gear      0.310 kg  visible   0.412 -0.180 0.335     stock:stock        0.1 s
solvent   0.480 kg  visible   0.455 -0.100 0.350     stock:supervisor   0.1 s
vial      0.018 kg  visible   0.300 -0.050 0.345     stock:stock        0.1 s
top/      (place)   2 objects
```

## 2.4 `wfs mv` with progress

```
$ wfs mv shelf/upper/gear orders/1042
checking    ok        reach, payload, space, stability, rules
planning    ok        0.31 s, 4 segments
moving      [#########...........]  grasp
verifying   ...
done        8.2 s     gear is in orders/1042
```

- Five fixed stages, always in this order, always these words.
- One line is rewritten in place for the bar; the rest append.
- On refusal, the failing stage shows `REFUSED`, then the `why` sentence, and the exit status is non-zero.

## 2.5 Exit statuses

| Status | Meaning |
| --- | --- |
| 0 | Done, and verified |
| 1 | Refused before motion (the error text says why) |
| 2 | Failed during motion; the world may have changed; read `why` |
| 3 | Usage error |
| 4 | WorldFS is not running or not mounted |

## 2.6 Help text

```
usage: wfs <command> [args]
  status                 one-screen summary
  ls [place]             list objects with state and position
  mv <object> <place>    move an object; waits until the camera confirms
  rm <object>            discard an object: a move to the bin
  plan <object> <place>  check a move without doing it
  dry mv|rm <args>       the same, as a command: dry mv <object> <place>, dry rm <object>
  undo                   move the last object back, from its .history
  inventory              every object as CSV, mass in grams
  report today           moves, refusals and finished orders per user, from the log
  commit [-n]            make /world match /whatif; -n prints the plan and moves nothing
  restore [-n] <time>    make /world match what /past/<time> shows
  lint rules [file]      check a site rules file before it is loaded
  audit verify [file]    check the audit chain of the log; with a key, the signatures too
  why                    reason for the last refusal
  ask <sentence>         ask in plain words; the same rules apply
  watch                  follow events
  mode [observe|simulate|act]
  stop | clear           emergency stop | release
  timing                 control-loop lateness
Paths may be given with or without the /world prefix.
```

---

# 3. Surface 3: the dashboard

A single web page on the host, shown beside the terminal in the video. It is **display only**: nothing on it can command the arm (constraint in `constraints.md`).

## 3.1 Purpose

| It must | It must not |
| --- | --- |
| Let a viewer see the arm move while the terminal is in view | Become the product |
| Show the tree updating live | Offer buttons that move things |
| Show loop timing and process health during the crash scene | Show any third-party logo |
| Be readable in a third of a 1080p frame | Need a build step or a network connection |

## 3.2 Layout

```
+--------------------------------------------------------------+
| WorldFS            mode: act      stop: clear        10:41:07 |
+--------------------------------------+-----------------------+
|                                      |  /world               |
|                                      |  ├─ bench             |
|          3D VIEW                     |  │  └─ motor   3.1 kg |
|      (arm, bench, objects,           |  ├─ shelf             |
|       labels floating over           |  │  ├─ gear    310 g  |
|       each object)                   |  │  ├─ solvent 480 g  |
|                                      |  │  └─ vial     18 g  |
|                                      |  └─ orders            |
|                                      |     └─ 1042           |
+--------------------------------------+-----------------------+
| loop lateness (us)  ▁▁▂▁▁▁▃▁▁▁▂▁▁▁   | tree ● referee ● plan ●|
| worst 41   overruns 0                | ctrl ● armdrv ● safety●|
|                                      | scene ● eyes ● ask ●  |
+--------------------------------------+-----------------------+
| 10:41:07 ok   mv shelf/upper/gear -> orders/1042   8.2 s   vishav  |
+--------------------------------------------------------------+
```

| Region | Content | Updates |
| --- | --- | --- |
| Header | Name, mode, stop state, clock | On change |
| 3D view | The plant's own camera, or a simple WebGL view from the scene | 15 to 30 fps |
| Tree | The live tree with mass | On event |
| Timing strip | A rolling histogram or sparkline of lateness; worst; overruns | 1 Hz |
| Process lights | Nine dots: green alive, amber restarting, red dead | On change |
| Last event | One line from the audit log | On event |

## 3.3 Minimal P0 version

If time is short, the dashboard is: the plant's rendered camera view as an image stream, the tree as text, and the nine process lights. The timing strip and the 3D labels are P1.

## 3.4 Data source

The dashboard reads from a small host-side bridge that reads `/world/.wfs/status`, `events` and `timing` over the network mount or a socket. It never talks to the arm driver. One direction only: QNX to browser.

## 3.5 States to design

| State | Header | 3D view | Tree |
| --- | --- | --- | --- |
| Normal, idle | mode and stop in neutral text | Arm at home | Steady |
| Moving | — | The moving object highlighted | The object's row marked "moving" |
| Refused | A one-line banner with the `why` sentence for 4 s | Nothing moves | Unchanged |
| Stopped | `stop: STOPPED` in the alert colour | Arm frozen; a border in the alert colour | Unchanged |
| Scene stale | "scene 2.4 s old" in the warning colour | Dimmed | Rows greyed |
| A process dead | Its light red | — | — |
| Disconnected | "no connection to WorldFS" | Blank | Blank |

---

# 4. Visual language

## 4.1 Colour

Few colours, each with one meaning. Chosen to work on a dark terminal background and for common colour-vision differences; never colour alone (always a word or shape too).

| Token | Hex | Meaning | Used for |
| --- | --- | --- | --- |
| `bg` | `#0E1116` | Background | Dashboard, terminal theme |
| `panel` | `#161B22` | Raised surface | Panels |
| `line` | `#2A313C` | Dividers | Borders |
| `text` | `#E6EDF3` | Primary text | Everything |
| `muted` | `#8B949E` | Secondary text | Labels, units |
| `accent` | `#4CC2FF` | Attention, not alarm | The moving object; the active row |
| `ok` | `#3FB950` | Healthy, done | Process lights; "ok" |
| `warn` | `#D29922` | Degraded | Stale scene; restarting |
| `stop` | `#F85149` | Stopped or refused | Stop state; refusal banner |

Contrast: `text` on `bg` and on `panel` exceeds 12:1; `muted` on `bg` exceeds 5:1. **Verify with a contrast checker before recording.**

## 4.2 Type

| Use | Face | Size (dashboard at 1080p) |
| --- | --- | --- |
| Everything in the terminal | The terminal's monospace | 20 to 22 pt for recording |
| Dashboard text | System monospace stack: `ui-monospace, "Cascadia Mono", Consolas, monospace` | 16 px body; 13 px labels; 22 px header |
| Video captions and title | The same monospace, or the system sans | 40 px or larger |

One family. No web fonts (no network, no licence question).

## 4.3 Spacing and shape

| Item | Value |
| --- | --- |
| Grid | 8 px |
| Panel padding | 16 px |
| Corner radius | 6 px |
| Borders | 1 px `line` |
| Shadows | None |
| Icons | None, except the process dots and tree lines |

## 4.4 Motion

| Where | Motion | Duration |
| --- | --- | --- |
| A row appearing in the tree | Fade in | 150 ms |
| A row moving to a new parent | Fade out, fade in at the new place | 150 ms each |
| The refusal banner | Slide down, hold, fade | 150 ms, 4 s, 300 ms |
| Process light change | Instant | — |
| Everything else | None | — |

If the user's system asks for reduced motion, all become instant.

## 4.5 Terminal theme for recording

| Setting | Value |
| --- | --- |
| Background | `#0E1116` |
| Foreground | `#E6EDF3` |
| Prompt | `$ ` only; no host name, no path decoration |
| Font size | Large enough that 80 columns fill half a 1080p frame |
| Cursor | Block, not blinking |
| Window | No tabs, no title-bar clutter |

---

# 5. Words on screen

All wording is governed by `content.md`. The patterns:

## 5.1 The `why` sentence

`<object> <fact with number and unit>. <the limit or rule with number and unit>.`

| Refusal | Sentence |
| --- | --- |
| Payload | "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg." |
| Space | "No free spot for vial on shelf/lower: it needs 21.5 mm from every edge and 10 mm from neighbours." |
| Reach | "orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m." |
| Permission | "solvent belongs to group supervisor. You are vishav (groups: stock)." |
| Stale | "The scene is 2.4 s old. Requests are refused after 2.0 s." |
| Rule | "Rule 3 in /world/.wfs/rules: fragile items may not go under heavy items." |

Two sentences at most. A number with a unit in each. No blame, no apology, no exclamation mark.

## 5.2 Status words

Fixed vocabulary: `ok`, `refused`, `failed`, `stopped`, `visible`, `occluded`, `held`, `moving`, `lost`, `observe`, `simulate`, `act`, `clear`, `STOPPED` (the only upper-case word).

---

# 6. Surface 4: the file manager

| Item | Decision |
| --- | --- |
| What | An ordinary graphical file manager on the host showing `/world` through a network mount from QNX |
| Why | Proves "any program", and is the most watchable scene |
| Design work | None in the file manager itself; it is unmodified. Our work is making the tree behave well under it |
| Risk | File managers probe: they read thumbnails, write hidden files, `stat` constantly. See `filesystem-spec.md` on refusing stray creates quietly |
| On screen | Crop to the window's content area so no third-party logo shows |
| Fallback | If the mount misbehaves, cut the scene; do not stage it |

## 6.1 What the user should experience

1. Open the `world` folder. See `shelf`, `bench`, `orders`.
2. Open `shelf`. See folders named for parts.
3. Drag `bearing` onto `orders/1043`. The cursor shows busy. The arm moves. The folder appears in its new place.
4. Drag `motor` onto `shelf/lower`. A standard error dialog: the file is too large.

Nothing about the file manager is customised. That is the point.

---

# 7. Accessibility

| Area | Requirement |
| --- | --- |
| Contrast | Body text at least 7:1; secondary at least 4.5:1 |
| Colour | Never the only signal: `STOPPED` is a word, lights have labels |
| Text size | Dashboard readable at 125% zoom without overlap |
| Motion | Honour reduced-motion |
| Keyboard | The dashboard has nothing to operate; it needs no focus handling beyond scrolling |
| Screen readers | The tree panel is a real nested list; the status line is a live region |
| The terminal | Inherits the user's terminal settings; `wfs` prints no colour when output is not a terminal or `NO_COLOR` is set |
| Video | Captions for all narration |

---

# 8. Design of failure

Failure is most of what a user sees in a physical system. Each failure has a designed look.

| Failure | Terminal | `why` | Dashboard |
| --- | --- | --- | --- |
| Refused by physics | The system error text | A sentence with numbers | Banner, 4 s |
| Refused by permission | "Permission denied" | Who owns it; who you are | Banner |
| Refused: scene stale | "Stale file handle" | Age and limit | Tree greyed |
| Failed in motion (dropped) | "Input/output error" | What was seen afterwards | Object marked `lost` or at its new, wrong place |
| Cancelled by stop | "Operation canceled" | "Emergency stop at 10:41:07" | Alert border |
| WorldFS not running | "No such file or directory" for `/world` | — | "no connection" |

**Rule:** after any failure, the tree shows where things actually are, as seen by the camera. It never shows where they were meant to be.

---

# 9. What is deliberately not designed

| Not built | Why |
| --- | --- |
| A graphical control panel with move buttons | Principle 1; and it would undercut the idea |
| A custom shell | Any shell works |
| A mobile view | Nobody needs it this week |
| Themes | One theme, chosen for video |
| Sounds | None |
| An installer or setup wizard | `make start` |
| A logo | The name in monospace is the mark |

---

# 10. Using the design tools

`CLAUDE.md` section 7 lists which tools are installed. For this file's work:

| Task | Tool category | Rule |
| --- | --- | --- |
| Dashboard layout and polish | The design-quality skills listed there | Apply to the dashboard HTML only; never to terminal output formats, which are fixed by this file |
| Diagrams for the README and video | The diagram skills listed there | Export to SVG or PNG; keep sources in `assets/` |
| Checking the dashboard in a browser | The browser-automation tools listed there | Screenshot at 1920×1080 and at the cropped third |
| Motion | Only what section 4.4 allows | No decorative animation |

A design skill's suggestion never overrides sections 1 and 2: the text formats are part of the filesystem contract.

---

# 11. Acceptance checks

| # | Check | How |
| --- | --- | --- |
| 1 | A stranger shown `ls -l /world/shelf` for 10 s can say what the size column is, once told "it's a robot's shelf" | `user-testing.md` |
| 2 | Every refusal in the walkthrough has a `why` sentence matching section 5.1's pattern | Read each |
| 3 | `wfs status` fits 80 columns and six lines | Run in an 80×24 terminal |
| 4 | The dashboard is legible when scaled to 640 px wide | Screenshot and shrink |
| 5 | No colour is the only carrier of a state | Greyscale screenshot |
| 6 | No third-party logo anywhere in a full-frame capture | Look |
| 7 | `wfs` prints no escape codes when piped | `wfs status | cat -v` |
| 8 | Contrast ratios meet section 7 | A contrast checker |
| 9 | Names in the tree do not change during a 60 s still scene | Watch `ls` in a loop |
| 10 | After each failure, the tree matches the camera | The contract tests |

---

# 12. Open design questions

| # | Question | Options | Decide by |
| --- | --- | --- | --- |
| UD-1 | Should `.mass` print kilograms or grams? | kg with three decimals (current); grams as an integer to match `st_size` | Day 3 |
| UD-2 | Should duplicates be `gear-2` or `gear.2`? | Hyphen (current); dot | Day 3 |
| UD-3 | Should the dashboard's 3D view be the plant's camera or our own render from the scene? | Plant camera (honest, easy); own render (shows what QNX believes) | Day 5 |
| UD-4 | Should `wfs mv` be shown in the video at all? | Only if plain `mv` fails U-01 | Day 1 |
| UD-5 | Light or dark for the README screenshots? | Dark (current) | Day 6 |

Record answers in `decisions.md`.

---

# 13. Instructions for AI agents

- The output formats in sections 1 and 2 are a contract. Changing a column, a word or a unit needs the user's approval and an update to `filesystem-spec.md` and `content.md`.
- Do not add a control to the dashboard that can cause motion.
- Do not add a framework, a bundler, a web font or an icon set.
- Use only the colour tokens in 4.1. If a new meaning needs a colour, ask.
- Use only the status words in 5.2.
- Dashboard work is Sonnet work. A visual review against section 11 is a Haiku task with screenshots; a disagreement goes to the user, not to Opus.
- Before calling the dashboard done, capture it at 1920×1080 and at 640 px wide and attach both to the report.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `filesystem-spec.md` | The exact behaviour behind section 1 |
| `content.md` | Every word shown to a user |
| `walkthrough.md` | Where each surface appears in the video |
| `assets.md` | Where captures and diagrams live |
| `features.md` | H group: helper, dashboard, documentation features |
| `glossary.md` | The fixed vocabulary |
| `user-testing.md` | Checks 1 and 9 |
| `constraints.md` | The display-only rule |
