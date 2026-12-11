# WorldFS — Content and Wording

| Field | Value |
| --- | --- |
| Document | `docs/content.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. All strings are proposals until the code that prints them exists |
| Owner / authority | The user approves voice and any public sentence |
| Edit policy | Keep in sync. A user-facing string is added here in the same change that adds it to code. `submission.md` sections 2 and 16 must match sections 2 and 3 here word for word |
| Related | `glossary.md`, `ui-design.md`, `filesystem-spec.md`, `submission.md`, `walkthrough.md`, `constraints.md` (honesty rules), `prompts.md` |

---

# 0. Purpose

## 0.1 Why this document exists

WorldFS talks to people in only a few places: error reasons, the helper's output, the manual page, the README, the video. There are few words, so each one matters, and they are written by several agents over several days. Without one source:

- The same refusal is explained three different ways.
- A cheerful marketing tone leaks into an error message.
- A claim slightly stronger than the evidence appears in the README.
- Units and number formats drift, and scripts that parse output break.

This file holds the voice, the rules, and the actual strings.

## 0.2 What is fixed and what is not

| Fixed (a contract; scripts may parse it) | Free (may be improved) |
| --- | --- |
| Property file formats | README prose |
| Status words | Video narration, within the claims rules |
| The `why` sentence pattern | Manual page explanations |
| `wfs` stage names and exit statuses | Dashboard labels |
| Event and audit line formats | Cookbook comments |

Changing anything in the left column is an interface change: it needs the user's approval and an update to `filesystem-spec.md` and `ui-design.md`.

---

# 1. Voice

## 1.1 In one line

**A calm engineer who tells you exactly what happened, with a number, and then stops.**

## 1.2 Qualities

| Quality | Means | Does not mean |
| --- | --- | --- |
| Plain | Short common words; one idea per sentence | Dumbed down |
| Exact | A number and a unit wherever one exists | Long |
| Honest | "estimated", "simulated", "in QEMU" where true | Apologetic |
| Calm | No exclamation marks, no alarm words unless there is an alarm | Flat or cold |
| Quietly playful | The idea itself is the joke (`File too large` for a heavy motor); we never add a second joke on top | Jokey, punning, mascot-voiced |
| Respectful | Assumes a capable reader | Lecturing |

## 1.3 The fun is in the mapping

The delight of WorldFS is that ordinary system messages turn out to be true about the world. That only works if **we never wink**. The system says "No space left on device" with a straight face. The `why` file then explains in plain engineering terms. The contrast is the charm.

| Do | Do not |
| --- | --- |
| `mv: … File too large` then "motor is about 3.1 kg…" | "Whoa, that motor's a chonker!" |
| "Move a file. Move the world." (tagline) | "Ctrl+Alt+Deliver!" |
| Let the audience laugh | Tell them it is funny |

## 1.4 Tone by place

| Place | Tone | Length |
| --- | --- | --- |
| `why` | Factual, neutral | One or two sentences |
| `wfs` output | Terse, tabular | Fits 80 columns |
| Log and event lines | Machine-first | One line |
| Manual page | Reference; complete | As needed |
| Cookbook | Friendly, practical | A comment per step |
| README | Clear, confident, bounded by evidence | Short |
| Video narration | Conversational, unhurried | About 140 words per minute |
| Devpost text | As README, a little warmer | About 900 words |

---

# 2. The core sentences

Pre-approved. Use verbatim. (Mirrors `submission.md` section 16.)

| Topic | Sentence |
| --- | --- |
| What | WorldFS mounts a robot workspace as a filesystem on QNX. |
| How | Objects are directories. Moving one moves the real part. |
| Truth | The command returns only when the camera confirms the result. |
| Errors | Impossible moves fail with the error codes programs already understand. |
| AI | Models advise; geometry decides. |
| QNX | A filesystem in QNX is a user process answering messages, so ours answers for the physical world. |
| Safety | Five independent layers stand between a request and the motors; none of them is the AI. |
| Scope | The arm and scene are simulated; timing was measured in QEMU. |
| Business | An order export becomes a packed tote with a six-line script. |

---

# 3. Taglines and pitches

(Mirrors `submission.md` section 2.)

| Use | Text |
| --- | --- |
| Tagline | The physical world as a QNX filesystem |
| Short | Move a file. Move the world. |
| 10 words | A robot cell you operate with `ls`, `mv` and permissions. |
| 25 words | WorldFS turns a robot workspace into a folder on QNX. Objects are files. Move a file and the arm moves the part, or the command fails with a real error. |

---

# 4. Reasons (`/world/.wfs/why`)

## 4.1 Pattern

```
<subject> <fact, with number and unit>. <limit or rule, with number and unit>.
```

- At most two sentences.
- The subject is the object or place by its tree name, without the `/world/` prefix.
- Numbers: three significant figures at most; units always.
- "about" before any estimated value; then "(estimated, treated as …)" when a margin was applied.
- No "sorry", "unfortunately", "please", "cannot" as the first word, "error", "failed to".
- Ends with a full stop and a newline.

## 4.2 The strings

`{…}` are filled at run time.

| Check | errno | Reason template |
| --- | --- | --- |
| Not permitted: object | `EACCES` | `{obj} belongs to {owner}:{group} with mode {mode}. You are {user} (groups: {groups}).` |
| Not permitted: destination | `EACCES` | `{place} is writable by {owner}:{group} only. You are {user} (groups: {groups}).` |
| Read-only mode | `EROFS` | `The mode is observe. Nothing moves in observe mode.` |
| Stopped | `ECANCELED` | `The emergency stop was set at {time}. Clear it to continue.` |
| Scene stale | `ESTALE` | `The scene is {age} s old. Requests are refused after {limit} s.` |
| Object not visible | `ESTALE` | `{obj} was last seen {age} s ago. It must be visible to be moved.` |
| Position uncertain | `ESTALE` | `The position of {obj} is not settled yet. Try again in a moment.` |
| Being moved | `EBUSY` | `{obj} is already being moved (job {id}).` |
| Queue full | `EBUSY` | `{n} moves are waiting. The limit is {max}.` |
| Too heavy | `EFBIG` | `{obj} is about {mass} kg ({kind}, treated as {treated} kg). The arm's limit is {limit} kg.` |
| Fragile, over the fragile mass cap | `EFBIG` | `{obj} is fragile and weighs about {g} g; the gentle grip carries fragile parts only up to {limit_g} g.` |
| Too big for the gripper | `ERANGE` | `{obj} is {width} mm across at its narrowest. The gripper opens to {max} mm.` |
| Something on top | `ENOTEMPTY` | `{other} is on top of {obj}. Move {other} first.` |
| Out of reach: object | `ERANGE` | `{obj} is {dist} m from the arm's base. The arm reaches {reach} m.` |
| Out of reach: destination | `ERANGE` | `{place} is {dist} m from the arm's base. The arm reaches {reach} m.` |
| No room | `ENOSPC` | `No free spot for {obj} on {place}: it needs {margin} mm from every edge and {clear} mm from neighbours.` |
| Would not fit a container | `ENOSPC` | `{obj} is {h} mm tall. {place} holds items up to {max} mm.` |
| Unstable | `ENOSPC` | `{obj} would overhang {place} by {over} mm. It needs {margin} mm of support.` |
| Load limit | `ENOSPC` | `{place} holds {now} kg and is limited to {limit} kg. {obj} adds {mass} kg.` |
| Rule | `EACCES` or `ENOSPC` per rule | `Rule {n} in /world/.wfs/rules: {rule text}.` |
| No path | `EHOSTUNREACH` | `No collision-free path was found from {src} to {dst} within {budget} s.` |
| No grasp | `EHOSTUNREACH` | `No safe way to grip {obj} was found from {n} candidates.` |
| Not a place | `ENOTDIR` | `{dst} is not a place. Objects can be moved only into places.` |
| Create | `EPERM` | `New objects cannot be created by writing. Objects appear when the camera sees them.` |
| Delete | `EPERM` | `Objects cannot be deleted. To take something out of use, move it to a place set aside for that.` |
| Copy (create at destination) | `EPERM` | `Objects cannot be copied. There is only one {obj}.` |
| Move a place | `EPERM` | `{place} is a fixed place and cannot be moved.` |
| Slipped | `EIO` | `{obj} was released early. It is now at {where}.` |
| Not confirmed | `EIO` | `The move finished but the camera did not see {obj} in {place} within {t} s. It is now at {where}.` |
| Lost | `EIO` | `{obj} was not seen after the move. Check the bench.` |
| Driver fault | `EIO` | `The arm stopped responding at {time}. The arm is holding position.` |

## 4.2.1 Proposed rows (2026-12-10)

These sentences are already in the code, written by the lane that needed them. Each has no row in 4.2, so each is proposed here in the same shape: one or two sentences, a subject, a number where there is one, and a full stop. When a row is accepted it moves into the 4.2 table and the "Proposed" mark leaves the code. Words are the code's, so nothing on the screen changes when a row is accepted. `{…}` are filled at run time.

| Where | errno | Reason template | Lives in |
| --- | --- | --- | --- |
| Reserved by another process | `EBUSY` | `{obj} is reserved by process {pid}.` | `why_format_locked` |
| Gone from the scene: object | `ENOENT` | `No object with id {id} is in the scene.` | `why_format_missing` |
| Gone from the scene: place | `ENOENT` | `No place with id {id} is in the scene.` | `why_format_missing` |
| Fragile support | `ENOSPC` | `{place} is fragile. Nothing can be stacked on it.` | `why_format_fragile_support` |
| Height unknown: stack | `ENOSPC` | `{name} was seen by a camera without depth, so its height is unknown; stacking onto it is refused to be safe.` | `why_format_height_unknown` |
| Height unknown: place in | `ENOSPC` | `{name} was seen by a camera without depth, so its height is unknown; placing anything in it is refused to be safe.` | `why_format_height_unknown` |
| Height unknown: fit | `ENOSPC` | `{name} was seen by a camera without depth, so its height is unknown; fitting it into a container is refused to be safe.` | `why_format_height_unknown` |
| Height unknown: stand | `ENOSPC` | `{name} was seen by a camera without depth, so its height is unknown; standing it on a surface is refused to be safe.` | `why_format_height_unknown` |
| Rule, label uncertain | `EACCES` or `ENOSPC` per rule | `Rule {n} in /world/.wfs/rules: {rule text}. The label of {obj} is uncertain, so the rule applies to be safe.` | `why_format_rule_unsure` |
| Rules file did not load | `EACCES` | `The site rules in {file} did not load: {reason}. Every move is refused until the file is fixed.` | `why_format_rules_failed` |
| Rules file did not load, at a line | `EACCES` | `The site rules in {file} did not load: line {n}, {reason}. Every move is refused until the file is fixed.` | `why_format_rules_failed` |
| Quota | `EACCES` | `{user} has moved {used} kg in the last hour. The limit is {limit} kg an hour and {obj} adds {mass} kg.` | `why_format_quota` |
| Quota ledger full | `EACCES` | `The quota ledger holds {n} users who have all moved parts in the last hour. Try again later.` | `why_format_quota_full` |
| Write into a view | `EROFS` | `Views are read-only. The objects they list are moved by their own path.` | `why_format_view_ro` |
| New name not valid | `EINVAL` | `The new name is not valid. Names are lower case letters, digits, '-', '_' and '.', and do not start with a dot.` | `why_format_bad_name` |
| Not an object | `EPERM` | `Only objects can be renamed or moved.` | `why_format_not_object` |
| Name taken | `EEXIST` | `{path} is already there. Names are not overwritten.` | `why_format_exists` |
| Name taken, in a what-if or a commit | `EEXIST` | `{place} already has something called {name}.` | `why_format_name_taken` |
| Name not allowed, in a what-if or a commit | `EINVAL` | `{name} is not a name an object may have.` | `why_format_name_invalid` |
| Into itself | `EINVAL` | `An object cannot be moved into itself.` | `why_format_into_self` |
| Referee silent | `EIO` | `A service needed to judge the move did not answer.` | `why_format_judge_silent` |
| Planner silent | `EIO` | `The planner did not answer.` | `why_format_plan_silent` |
| Controller refused | `EIO` or `EBUSY` | `The controller did not accept the move.` | `why_format_ctrl_refused` |
| Mode went to simulate while the move waited | `EROFS` | `The mode is simulate. Nothing moves in simulate mode.` | `why_format_simulate` |
| Too many obstacles for the planner | `EHOSTUNREACH` in a commit, `ENOSPC` in a plan | `No path was planned: the scene has more obstacles than the planner can hold.` | `why_format_obstacles` |
| Plan request unreadable | `EINVAL` | `The planner could not read the request to move {obj}. Try the move again.` | `why_format_plan_args` |
| Motion longer than one plan | `EFBIG` | `The motion for {obj} takes longer than the {max} s one plan can hold.` | `why_format_plan_long` |
| Door closed | `EBUSY` | `{path} is closed. Open it first.` | `why_format_door_closed` |
| Door moving | `EBUSY` | `{path} is moving. Try again in a moment.` | `why_format_door_moving` |
| Switch on | `EBUSY` | `{path} is running. Switch it off first.` | `why_format_switch_on` |
| Simulated placement: falls | `ENOSPC` | `{obj} would fall off {dst}. A simulated placement dropped it {mm} mm.` | `why_format_imagine_fall` |
| Simulated placement: tips | `ENOSPC` | `{obj} would tip over on {dst}. A simulated placement tilted it {deg} degrees.` | `why_format_imagine_tip` |
| Simulated placement: slides | `ENOSPC` | `{obj} would slide off its place on {dst}. A simulated placement moved it {mm} mm.` | `why_format_imagine_slide` |
| Simulated placement: rolls | `ENOSPC` | `{obj} would keep rolling on {dst}. It was still moving at {mm/s} mm/s after a simulated placement.` | `why_format_imagine_roll` |
| Simulated placement: disturbs a neighbour | `ENOSPC` | `Placing {obj} on {dst} would disturb {other} in a simulated placement.` | `why_format_imagine_disturb` |
| Rules checker: shadowed | none (a report line) | `line {n} never decides anything: line {m} comes first and covers every move it covers` | `rules_lint_text` |
| Rules checker: exemption void | none | `the unless on line {n} exempts nobody: line {m} refuses the same moves to everyone` | `rules_lint_text` |
| Rules checker: dead | none | `line {n} never applies: line {m} already refuses every move it would apply to` | `rules_lint_text` |
| Rules checker: redundant | none | `line {n} changes nothing: line {m} already gives the same or a stricter result` | `rules_lint_text` |
| Rules checker: unknown class | none | `line {n} names the class {class}, which is not in the class table, so it only fires on uncertain labels` | `rules_lint_text` |
| Rules checker: summary | none | `{file}: no findings` or `{file}: {n} findings, {m} errors` | `rules_lint_report` |
| Discard with no bin | `EROFS` | `There is no bin in {root}. An object is discarded by moving it into bin.` | `qnx/tools/wfs` (shell) |

The rules checker's lines are printed as `<file>:<line>: warning: <clause>.` so an editor can jump to the line; the clause has no full stop and no newline of its own.

## 4.3 Examples filled in

```
motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
solvent belongs to stock:supervisor with mode 0770. You are vishav (groups: stock).
No free spot for vial on shelf/top: it needs 22 mm from every edge and 10 mm from neighbours.
orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m.
bearing is on top of gear. Move bearing first.
The scene is 2.4 s old. Requests are refused after 2.0 s.
```

## 4.4 After a success

`why` is empty after a successful move. It is not "ok" and not the last refusal. A script can test for emptiness.

---

# 5. Property files

Formats are a contract.

| File | Format | Example |
| --- | --- | --- |
| `.pos` | `x y z` in metres, three decimals, space-separated. When the camera could not measure the height, z is the word `unknown` | `0.412 -0.180 0.335`; height unknown: `0.412 -0.180 unknown` |
| `.size` | `x y z` in metres, three decimals. When the camera could not measure the height, z is the word `unknown` | `0.060 0.060 0.020`; height unknown: `0.060 0.060 unknown` |
| `.mass` | `<kg, three decimals> kg (<estimated|measured>)` | `0.310 kg (estimated)` |
| `.class` | One word | `gear` |
| `.color` | One lower-case colour word | `grey` |
| `.conf` | Two decimals, 0 to 1 | `0.91` |
| `.fragile` | `yes` or `no` | `no` |
| `.state` | One status word | `visible` |
| `.seen` | Seconds, one decimal, then ` s` | `0.1 s` |

Every file ends with one newline. No trailing spaces. No headers.

---

# 6. Status and control files

## 6.1 `/world/.wfs/status`

```
WorldFS 0.1.0   mode: act   stop: clear
arm     idle at home                loop 1000 Hz  worst late 41 us  overruns 0
scene   7 objects, 0.07 s old       camera 15 fps
queue   0 waiting
last    10:41:07 ok   mv shelf/gear -> orders/1042   8.2 s   by vishav
```

Label column is eight characters. "us" is used for microseconds in plain-text output so it survives any terminal encoding.

## 6.2 `/world/.wfs/mode`

Reads: one of `observe`, `simulate`, `act`, then a newline.
Writes accepted: exactly those words. Anything else: "Invalid argument".

## 6.3 `/world/.wfs/estop`

Reads: `0` or `1`. Writes accepted: `0`, `1`.

## 6.4 `/world/.wfs/version`

```
WorldFS 0.1.0 (ipc 1, shm 1) built 2026-12-14 commit abc1234 for QNX SDP 8.0 x86_64
```

## 6.5 `/world/.wfs/plan`

After a dry run:

```
gear: shelf -> orders/1042
would succeed
grasp     top-down, 31 mm opening
segments  approach 0.08 m, lift 0.06 m, transit 0.52 m, place, retreat 0.08 m
duration  about 7.9 s
```

or

```
motor: bench -> shelf/top
would be refused: File too large
motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
```

## 6.6 `/world/.wfs/timing`

```
period_us 1000
samples 600000
median_us 18
p99_us 44
p999_us 71
max_us 163
overruns 0
where host
window_max_us 163
```

`key value` per line, so `awk` can read it.

- `where` says where the numbers were measured: `host`, `qemu` or `target`. If the line is absent, the dashboard says "origin not stated", never "measured" (D-124).
- `window_max_us` is the worst lateness since the previous read of the file, so a trace plots windows and not the since-start `max_us` (D-124).

---

# 7. Event and audit lines

## 7.1 Events (`/world/.wfs/events`)

One line per change, for `tail -f`.

```
<HH:MM:SS.mmm> <kind> <subject> [<detail>]
```

| Kind | Example |
| --- | --- |
| `appear` | `10:40:12.331 appear shelf/gear` |
| `vanish` | `10:52:03.118 vanish bench/apple` |
| `moved` | `10:41:07.902 moved shelf/gear -> orders/1042` |
| `nudged` | `10:44:51.006 nudged bench/apple 0.04 m` |
| `renamed` | `10:40:14.870 renamed shelf/object-3 -> shelf/gear` |
| `state` | `10:41:02.440 state shelf/gear held` |
| `mode` | `10:39:58.001 mode act` |
| `stop` | `10:47:30.512 stop set by lead` |
| `clear` | `10:47:55.090 clear by lead` |
| `proc` | `10:49:10.220 proc wfs-eyes restarted` |
| `refused` | `10:42:19.553 refused bench/motor EFBIG` |
| `low` | `10:45:00.120 low bench/bolts 3` (count below the bin's `.min`; re-arms when the count is `.min` or more) |
| `short` | `10:46:11.004 short orders/1043 bracket` (a complete order lost a part; D-132) |

A `refused` line is written for every refused request (filesystem-spec FS-111). The subject is the path of the refused request; the detail is the errno name.

## 7.2 Audit (`/world/.wfs/log`)

One line per request that asked for a change, successful or not.

```
<ISO date-time with offset> <user> <result> <op> <src> -> <dst> [<duration> s] [<errno name>]
```

```
2026-12-12T10:41:07+05:30 vishav ok      mv shelf/gear -> orders/1042 8.2 s
2026-12-12T10:42:19+05:30 vishav refused mv bench/motor -> shelf/top EFBIG
2026-12-12T10:43:02+05:30 vishav refused mv shelf/solvent -> orders/1042 EACCES
2026-12-12T10:47:31+05:30 agent  failed  mv bench/apple -> inbox 3.1 s ECANCELED
```

Result words: `ok`, `refused`, `failed`. Fixed width, so columns align.

---

# 8. The helper's text

Stage names, in order, never changed: `checking`, `planning`, `moving`, `verifying`, `done`.

| Situation | Text |
| --- | --- |
| Refused | `checking    REFUSED   File too large` then the `why` sentence |
| Failed | `moving      FAILED    Input/output error` then the `why` sentence |
| Not running | `wfs: WorldFS is not mounted at /world` |
| Unknown command | `wfs: unknown command '{x}'. Try: wfs help` |
| Missing argument | `usage: wfs mv <object> <place>` |
| Stop set | `stopped. Nothing will move until: wfs clear` |
| Stop cleared | `cleared.` |
| Ask helper missing | `wfs: ask: wfs-ask is not installed on this system` (exit 1) |
| Mode shown | `mode: act` |
| Mode set | `mode: simulate (was act)` |

Help text is in `ui-design.md` section 2.6.

Commands the helper accepts: `status`, `ls`, `mv`, `rm`, `dry` (same as `plan`), `why`, `undo`, `inventory`, `report`, `ask`, `watch`, `stop`, `clear`, `mode`, `timing`, `help`.

---

# 9. The manual page

`wfs(1)` and `worldfs(7)`. Outline, with the opening of each section.

```
WORLDFS(7)

NAME
    worldfs — the physical world as a filesystem

DESCRIPTION
    WorldFS serves a robot workspace at /world. Places (a bench, a shelf,
    an order tote) and objects are directories. Facts about an object are
    small hidden files inside it. Moving an object's directory into a
    place makes the arm move the object there.

READING THE WORLD
    ls, stat, cat, find, tail -f work as on any filesystem. ...

MOVING THINGS
    mv <object> <place>
    The command blocks until the camera confirms the object is in the
    place, then returns 0. If the move is not allowed or not possible it
    returns an error and nothing moves. ...

WHAT YOU CANNOT DO, AND WHY
    Create, copy or delete objects. The world does not work that way. ...

ERRORS
    (the table from glossary.md 4.1, with the WorldFS meaning)

FILES
    /world/.wfs/status, mode, estop, why, plan, rules, events, log, timing, version

PERMISSIONS
    To move an object you need write permission on the object, on the
    place it is in, and on the place it is going to. ...

MODES
    observe, simulate, act

SAFETY
    WorldFS is not safety-certified. ...

EXAMPLES
    (six cookbook entries)

LIMITATIONS
    Separate rigid objects only. One arm. ...

SEE ALSO
    wfs(1)
```

Style: present tense; second person ("you") only in examples; no marketing.

---

# 10. Cookbook comments

Short scripts with one comment per step. Tone: a colleague's notes.

```sh
# Pack one order from a CSV of "order,part" lines.
while IFS=, read -r order part; do
    mv "/world/shelf/$part" "/world/orders/$order/" \
        || echo "$order: $part not packed: $(cat /world/.wfs/why)"
done < orders.csv
```

```sh
# Put anything that lands on the inbox onto the shelf.
tail -f /world/.wfs/events | while read -r _ kind subject _; do
    case "$kind $subject" in
        "appear inbox/"*) mv "/world/$subject" /world/shelf/ ;;
    esac
done
```

```sh
# What is on the shelf, heaviest first? (size is grams)
ls -lS /world/shelf
```

```sh
# Would it work? Ask without moving anything.
echo "mv shelf/gear orders/1042/" > /world/.wfs/plan && cat /world/.wfs/plan
```

---

# 11. Video narration rules

The script is in `walkthrough.md`. Rules for its wording:

| Rule | Why |
| --- | --- |
| About 140 words per minute; under 400 words in total | Room for the arm to move in silence |
| Say what is on screen, once, then let it play | The pause is the walkthrough |
| Numbers spoken exactly as in `results/`, with "in QEMU" | Honesty |
| Say "simulated" in the first 30 seconds | Honesty |
| No brand names except QNX and WorldFS | Trademark rule |
| No "revolutionary", "game-changing", "seamless", "cutting-edge", "AI-powered" | Empty words |
| "we" for the team; "you" for the viewer | Warmth |
| End on the idea, not on a feature list | Memory |

Opening line (draft): "This is a robot workspace. On QNX, it is also a folder."
Closing line (draft): "Every tool that works with files now works with the world."

---

# 12. Claims language

From `constraints.md` and `business-case.md` section 16. The short version:

| Say | Not |
| --- | --- |
| "simulated arm and scene" | "robot" without qualification in a claim |
| "measured in QEMU on a laptop" | "real-time guaranteed" |
| "worst observed lateness" | "worst-case" |
| "not safety-certified" | "safe", "certified", "compliant" |
| "a short script" | "no code" |
| "commonly quoted at several times the robot's price" (with source) | "5× cost reduction" |
| "we found no prior system that does this" | "first", "only" |
| "separate, rigid objects" | "any object" |
| "a vision-language model names objects" | "AI understands the scene" |
| "the AI agent writes shell commands" | "the AI controls the robot" |

---

# 13. Format rules

| Item | Rule | Example |
| --- | --- | --- |
| Numbers | Digits always in output | `3 objects` |
| Decimals | Point, never comma | `0.310` |
| Thousands | No separator in machine output; comma in prose | `600000`; "600,000 samples" |
| Units | A space before the unit; SI symbols | `3.0 kg`, `0.85 m`, `22 mm` |
| Microseconds | `us` in plain output; "µs" in prose and docs | |
| Time of day | 24-hour, `HH:MM:SS` | `10:41:07` |
| Dates | ISO: `2026-12-12` | |
| Paths in reasons | Without `/world/` | `shelf/top` |
| Paths in docs and examples | Full | `/world/shelf/top` |
| Names | Lower case; hyphens between words; a full stop and a number for the next instance of a name (D-73) | `gear.2` |
| Capitals | Sentence case. `STOPPED` is the only upper-case status | |
| Quotation | Straight quotes in output | `'gear'` |
| Arrows | `->` in output | `shelf/gear -> orders/1042` |
| Line ends | One newline; no trailing space | |
| Encoding | ASCII in all machine output | |
| Language | English. British or American spelling: pick one per document; code and output use American (`color`, `canceled`) to match system text | |

---

# 14. Words we do not use

| Word | Because | Instead |
| --- | --- | --- |
| "simply", "just", "easy" | If it were, they would not need telling | Say the step |
| "seamless", "robust", "powerful", "smart", "intelligent" | Empty | Say what it does |
| "leverages", "utilises" | Inflated | "uses" |
| "AI-powered" | Says nothing | Say what the model does |
| "magic", "magically" | The point is that it is not | — |
| "oops", "uh-oh", "whoops" | Not our voice | The reason |
| "invalid" alone | Says nothing | What was wrong and what is accepted |
| "fatal", "abort", "kill" in user text | Alarming near a robot | "stopped", "cancelled" |
| "user error" | Blame | What to do |
| "safe" as a claim | Not certified | "stopped", "refused", "held position" |

---

# 15. Checklist for any new string

- [ ] Uses glossary terms only.
- [ ] Has a number and a unit if a quantity is involved.
- [ ] Says what is true, then what the limit is.
- [ ] No blame, no apology, no exclamation mark.
- [ ] Fits the format rules in section 13.
- [ ] If machine-read, is ASCII and stable.
- [ ] Added to this file in the same commit.
- [ ] If public (README, video, Devpost): passes section 12.

---

# 16. Instructions for AI agents

- Take user-facing strings from this file. If the string you need is not here, add it here first, following section 4.1 or the relevant pattern.
- Do not "improve" a string in code without changing it here in the same commit.
- Do not change anything listed as fixed in section 0.2 without the user's approval.
- Do not add humour, emoji, or exclamation marks to any output.
- Do not write a public claim that is not supported by `results/` or by a source in `business-case.md`.
- When writing narration or README prose, reread sections 1.3 and 12 first.
- String upkeep is Haiku work; public text is Sonnet work with an Opus claims audit (`submission.md` section 12).

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `glossary.md` | The only words allowed |
| `ui-design.md` | Where each string appears and how it looks |
| `filesystem-spec.md` | The behaviour behind each reason |
| `submission.md` | Public text built from sections 2 and 3 |
| `walkthrough.md` | The narration |
| `constraints.md` | Honesty rules |
| `prompts.md` | Wording given to models, as opposed to people |
| `user-testing.md` | Whether people understand these strings |
