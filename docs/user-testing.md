# WorldFS — User Testing

| Field | Value |
| --- | --- |
| Document | `docs/user-testing.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. **No test has been run. Nobody has seen WorldFS.** Every "target" is a target |
| Owner / authority | The user runs the sessions and owns the results |
| Edit policy | Add results to section 10 as sessions happen. Never edit a result after the fact; add a note |
| Related | `business-case.md` (assumptions A2, A3), `ui-design.md` (acceptance checks 1 and 9), `content.md`, `walkthrough.md`, `submission.md`, `checklist.md` |

---

# 0. Purpose

## 0.1 Why this document exists

Two of the four judging criteria depend on other people's reactions: **design** (is it clear and pleasant to use?) and **potential impact** (would anyone want it?). The team cannot judge either alone, because the team already understands the idea.

A week leaves no time for a study. It leaves time for five small tests of fifteen minutes each, and those five can:

- Find the one confusing thing in the video's first ten seconds.
- Turn "we believe a non-roboticist can write the script" into "one did, in eleven minutes".
- Catch an error message that only makes sense to its author.

## 0.2 What this is not

| Not | Because |
| --- | --- |
| Market research | Five friendly people prove nothing about a market |
| A usability study | No sample, no controls |
| Customer discovery | That is the interview script in `business-case.md` 17e, after the hackathon |

Results are reported as exactly what they are: "we showed it to N people; here is what happened".

## 0.3 Honesty rules

| # | Rule |
| --- | --- |
| UT-1 | Report N, who they were (in general terms), and what they were shown |
| UT-2 | Report failures and confusion, not only successes |
| UT-3 | Never present a friend's enthusiasm as demand |
| UT-4 | Quote only with permission, and without names |
| UT-5 | If no test was run, the submission says nothing about user testing |

---

# 1. The five tests

| # | Test | Question | Needs | When | Time each |
| --- | --- | --- | --- | --- | --- |
| T1 | Ten-second test | Do people get the idea from the opening? | The 20-second clip, or even a sketch | From day 4; sketch from day 1 | 3 min |
| T2 | Read-the-listing test | Can people read `ls -l` of a shelf? | A screenshot or a text paste | From day 1 | 5 min |
| T3 | Error-message test | Do refusals make sense? | Six refusals as text | From day 1 | 5 min |
| T4 | Blank-file script test | Can a developer with no robotics background write the order script? | A working system (or a faithful stand-in) and the manual page | Day 6 | 20 min |
| T5 | Full-video test | Does the video hold attention and leave the right memory? | A rough cut | Day 7 morning | 10 min |

T1 to T3 need no working code. They can and should start on day one with text and a sketch, because they test the design, not the build.

---

# 2. Who to ask

| Group | For | How many | Where to find |
| --- | --- | --- | --- |
| Developers who do not do robotics | T1, T2, T3, T4 | 3 to 5 | Colleagues, friends, classmates |
| People who are not developers | T1, T5 | 2 | Family, friends |
| Someone who has worked with robots or embedded systems | T1, T3, T5 | 1 or 2 | Former colleagues; a community forum |
| Someone who has worked in a warehouse, lab or workshop | T1, T5 | 1, if possible | Personal network |

Five people in total is enough. One person can do several tests, but T1 must be their **first** contact with the idea.

**Do not tell them what it is beforehand.** "Can I show you something for two minutes and ask what you think it is?"

---

# 3. Consent and privacy

Say this before starting:

> "I'm testing a hackathon project, not you. There are no wrong answers. I'll take notes without your name. May I quote a sentence anonymously if it's useful?"

| Rule | Detail |
| --- | --- |
| No names in any file | "P1, developer, no robotics" |
| No recordings unless they offer | Notes are enough |
| No personal details | Role in general terms only |
| They can stop any time | — |
| Nothing they say about their employer is written down | — |

---

# 4. T1: the ten-second test

## 4.1 Purpose

The warehouse's first ten seconds must make a stranger say something close to "the files are real objects".

## 4.2 Material

- **Before the build:** a sketch. A screenshot of a terminal with `mv /world/shelf/gear /world/orders/1042/` beside a still image of an arm holding a gear. Label it honestly as a sketch if asked.
- **From day 4:** the real 20-second clip.

## 4.3 Script

1. "I'm going to show you something for ten seconds."
2. Show it. Ten seconds. Hide it.
3. "What did you just see?" (Write their exact words.)
4. "What do you think this is for?"
5. "What would you expect to happen if the thing were too heavy?"
6. Show it again, as long as they like. "Anything you'd change or didn't follow?"

## 4.4 Scoring

| Outcome | Meaning |
| --- | --- |
| **Got it**: they say, unprompted, that moving the file moved the object | Pass |
| **Half**: they see a robot and a terminal but do not connect them | The link needs to be more visible: timing, split screen, a caption |
| **Missed**: they describe something else | Rethink the opening |

**Target:** 4 of 5 "got it". Question 5 is a bonus: if anyone guesses "an error", the idea is landing fully.

## 4.5 What to change if it fails

| Symptom | Try |
| --- | --- |
| "It's a robot being controlled from a terminal" | Show `ls` first so the objects are seen as files before anything moves |
| They read the terminal and miss the arm | Larger arm view; start the arm sooner; a one-line caption |
| They miss the terminal | Larger font; fewer characters on screen |
| "Is that a simulation?" | Good; say so in the narration by then |

---

# 5. T2: read the listing

## 5.1 Material

```
$ ls -l /world/shelf
drwxrwxr-x  2 stock  stock       142 Dec 12 10:41 bearing
drwxrwxr-x  2 stock  stock       310 Dec 12 10:41 gear
drwxrwx---  2 stock  supervisor  480 Dec 12 10:41 solvent
drwxrwxr-x  2 stock  stock        18 Dec 12 10:41 vial
```

Tell them only: "This is a listing of a real shelf next to a robot."

## 5.2 Questions

1. "What's on the shelf?"
2. "What do you think the number before the date means?" (Mass in grams.)
3. "Which one is heaviest?"
4. "Is there anything here that not everyone can move? How do you know?"
5. "What do you think the date means?"

## 5.3 Scoring

| Question | Pass |
| --- | --- |
| 1 | Names the four items |
| 2 | Guesses weight, or accepts it at once when told |
| 3 | Solvent |
| 4 | Solvent, pointing at the mode or the group |
| 5 | Any guess; then tell them "when it last moved" and note their reaction |

**Target:** question 2 guessed or accepted instantly by 4 of 5 developers. If people find "size is grams" confusing instead of delightful, show `wfs ls` (with a labelled MASS column) in the video instead of raw `ls -l`.

Non-developers skip this test.

---

# 6. T3: error messages

## 6.1 Material

Show each refusal as the terminal shows it, one at a time: the command, the system's error line, then the `why` line.

| # | Command | Error | Why |
| --- | --- | --- | --- |
| a | `mv bench/motor shelf/top/` | File too large | motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg. |
| b | `mv shelf/vial shelf/top/` | No space left on device | No free spot for vial on shelf/top: it needs 22 mm from every edge and 10 mm from neighbours. |
| c | `mv shelf/solvent orders/1042/` | Permission denied | solvent belongs to stock:supervisor with mode 0770. You are vishav (groups: stock). |
| d | `mv shelf/gear orders/1044/` | Result too large | orders/1044 is 0.93 m from the arm's base. The arm reaches 0.85 m. |
| e | `mv shelf/gear orders/1042/` (bearing on top) | Directory not empty | bearing is on top of gear. Move bearing first. |
| f | `cp -r shelf/gear bench/` | Operation not permitted | Objects cannot be copied. There is only one gear. |

## 6.2 Questions, for each

1. Show only the command and the error line. "What do you think went wrong?"
2. Show the `why` line. "Is that clear? What would you do next?"

## 6.3 Scoring

| Per message | Pass |
| --- | --- |
| Error line alone | A right or near guess. Not essential |
| With `why` | They can say what happened and what to do, with no help |

**Target:** with `why`, 6 of 6 clear to 4 of 5 people.

## 6.4 Watch for

| Reaction | Meaning |
| --- | --- |
| A smile at "File too large" | The idea's charm works. Note which messages get it |
| "Treated as 4.7 kg?" confusion | Reword the margin, or drop it from the sentence and keep it in `plan` |
| "Result too large" baffles | Expected: it is the weakest mapping. Consider leading the video with a, b, c |
| "mode 0770" baffles non-admins | Consider "only the supervisor group may move it" |
| They want to know how to fix it | Consider a third sentence with the next step, for some reasons |

Record the exact wording people stumble on; `content.md` section 4 is edited from this.

---

# 7. T4: blank-file script

## 7.1 Purpose

Tests assumption A2 in `business-case.md`: a developer with no robotics background can write a working kitting script.

## 7.2 Who

A developer comfortable with shell or Python who has never programmed a robot. One is useful; three is good.

## 7.3 Set-up

| Item | State |
| --- | --- |
| System | Running, in `act` mode, warehouse scene, reset |
| If the system is not ready | `simulate` mode, or a stand-in `/world` directory tree with a script that sleeps and moves directories. **Say so in the result** |
| Given to them | The manual page; a terminal; `orders.csv`: a header (`order,part`) and three lines, all for order 1043 |
| Not given | The cookbook; any hint about `mv` |

## 7.4 Task

> "This folder is a real shelf and some order boxes. Here's a file listing which part goes in which order. Make it happen. Think aloud. You can read the manual page. I can't answer questions about how, only about what the task is."

## 7.5 Measure

| Measure | How |
| --- | --- |
| Time to first successful move | Stopwatch from "go" |
| Time to all five orders packed | Stopwatch |
| Lines in the final script | Count |
| Manual page lookups | Tally, and which section |
| Wrong turns | Notes: what they tried that did not work |
| What they did on a refusal | Notes |
| First words after it worked | Exact quote |

## 7.6 Targets

| Measure | Target |
| --- | --- |
| First move | Under 5 minutes |
| All orders | Under 15 minutes |
| Script | Under 10 lines |
| Completed without help | Yes |

## 7.7 What can be claimed

| Result | Sentence allowed in the submission |
| --- | --- |
| One person, real system, completed in 11 minutes | "A developer with no robotics experience packed five orders from a CSV in 11 minutes using only the manual page (one informal test)." |
| Same, on the stand-in tree | "…against a stand-in tree, before the arm was connected." |
| Did not complete | Nothing. Fix the manual page; note it in section 10 |
| Not run | Nothing |

---

# 8. T5: the full video

## 8.1 Material

A rough cut of the whole video. Sound on.

## 8.2 Script

1. "Watch this once. Don't stop it."
2. Watch **them**, not the video. Note the time whenever they look away, lean in, smile, or frown.
3. Hide it. "Tell me what that was, as if to a friend." (Exact words.)
4. "What's the one thing you remember?"
5. "Was any of it real, or was it a simulation?" (Checks the honesty statement landed.)
6. "What is QNX's part in it?" (Checks the platform message landed.)
7. "Anything boring? Anything confusing?"
8. "Who would use this?"

## 8.3 Scoring

| Check | Pass |
| --- | --- |
| Retell | Contains "files" (or "folders") and "robot" (or "arm") |
| One thing remembered | Ideally: "you move a file and it moves the thing" or "it said file too large" |
| Simulation | They know it was simulated |
| QNX | Any correct notion: "the operating system that lets them do that", "keeps the timing", "parts can crash" |
| Attention | No long look-away; if there is one, note the timestamp |
| Who would use it | Any plausible answer; note it |

**Target:** 3 of 3 retell correctly; 3 of 3 know it was simulated; 2 of 3 can say something true about QNX.

## 8.4 Editing from the result

| Finding | Edit |
| --- | --- |
| Look-away at a timestamp | Cut or shorten there |
| Nobody mentions QNX | Move a QNX moment earlier; add an on-screen line in scene 3 |
| They think it was a real robot | Say "simulated" earlier and show the simulation window edge |
| They remember the agent, not the idea | Shorten scene 7 |
| "Who would use this?" gets a blank | Scene 5 is not landing; show the CSV and the packed tote longer |

---

# 9. Note-taking sheet

One per session. Copy and fill.

```markdown
### Session <n> — <date>

Participant: P<n> — <developer / non-developer / robotics / operations>; robotics experience: <none / some / professional>
Tests run: T1 T2 T3 T4 T5 (circle)
Material shown: <sketch / clip at commit … / rough cut v…>
System state for T4: <real act mode / simulate mode / stand-in tree / not run>

T1  What they said they saw (exact words):
    Outcome: got it / half / missed
    Guessed an error for "too heavy"? yes / no

T2  Q2 (size column): guessed / accepted at once / confused
    Q4 (who may move): right / wrong
    Notes:

T3  a b c d e f — clear with why? (y/n each)
    Stumbled on:
    Smiled at:

T4  First move: __ min   All orders: __ min   Lines: __   Completed alone: y/n
    Manual sections used:
    Wrong turns:
    First words when it worked:

T5  Retell (exact words):
    One thing remembered:
    Knew it was simulated: y/n      Said something true about QNX: y/n
    Look-aways at:
    Who would use it:

Permission to quote anonymously: y/n
Changes this suggests:
```

---

# 10. Results

Empty. Fill as sessions happen.

## 10.1 Summary table

| Session | Date | Participant | T1 | T2 Q2 | T3 clear /6 | T4 time, lines | T5 retell | Top finding |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | | |

## 10.2 Changes made because of testing

| Date | Finding | From | Change | Where |
| --- | --- | --- | --- | --- |
| | | | | |

## 10.3 Quotes (with permission, anonymous)

| Session | Quote | Usable where |
| --- | --- | --- |
| | | |

---

# 11. Running a session well

| Do | Do not |
| --- | --- |
| Stay quiet after asking | Explain while they think |
| Write their exact words | Paraphrase into what you hoped |
| Ask "what makes you say that?" | Ask "did you understand that it's a filesystem?" |
| Thank them for confusion | Defend the design |
| Stop at fifteen minutes | Keep them until they like it |
| Test the sketch on day one | Wait for a finished product |
| Change one thing between sessions | Change five and learn nothing |

**Leading questions to avoid:** "Isn't it cool that…", "You can see that the file moved, right?", "Would you use this?" (people say yes to be kind; ask what would stop them).

---

# 12. Schedule

| Day | Test | Material | Minimum |
| --- | --- | --- | --- |
| 12-09 | T2, T3 | Text pastes | 2 developers, by message if necessary |
| 12-09 | T1 | Sketch | 2 people |
| 12-12 | T1 | Real clip, once `mv` works | 3 people, new ones |
| 12-13 | T3 again | Real refusals | 1 or 2 |
| 12-14 | T4 | Real system | 1 developer (3 if possible) |
| 12-15 morning | T5 | Rough cut | 2 or 3 people |

T2 and T3 can be done by message: paste the text, ask the questions, record replies verbatim. Mark those results "remote, text only".

If time is very short, keep **T1 on the real clip** and **T5 on the rough cut**. Those two protect the video, which is most of the judging.

---

# 13. What goes in the submission

| If | Then |
| --- | --- |
| T4 ran on the real system and completed | The one sentence in 7.7, in "Accomplishments" |
| T1 or T5 changed the video | Nothing public; it simply made the video better |
| A quote is permitted and good | At most one, anonymous, in the Devpost text: *"…" — a developer seeing it for the first time* |
| Nothing ran | Nothing |

Never: "users loved it", "validated with users", "tested with customers", percentages from five people.

---

# 14. After the hackathon

If the project continues, real testing replaces this:

| Step | What |
| --- | --- |
| The ten conversations | `business-case.md` 17e |
| T4 with ten developers | A real time distribution |
| A day with a real kitting bench | Photograph it; list what our perception could not handle |
| An operator, not a developer, with the file manager | The night-shift story, tested |
| A quality lead reading the audit log | Assumption A4 |

---

# 14b. Ready-to-send messages

For remote sessions. Send, then say nothing until they answer.

**T2 by message**

```
Quick favour, 3 minutes, no wrong answers. Below is a listing of a real
shelf that sits next to a robot arm.

$ ls -l /world/shelf
drwxrwxr-x  2 stock  stock       142 Dec 12 10:41 bearing
drwxrwxr-x  2 stock  stock       310 Dec 12 10:41 gear
drwxrwx---  2 stock  supervisor  480 Dec 12 10:41 solvent
drwxrwxr-x  2 stock  stock        18 Dec 12 10:41 vial

1. What's on the shelf?
2. What do you think the number before the date is?
3. Is there anything here not everyone can move? How can you tell?
```

**T3 by message**

```
Same project. Someone typed a command and got an error. For each, tell me
in one line what you think went wrong.

a) mv bench/motor shelf/top/      ->  File too large
b) mv shelf/vial shelf/top/       ->  No space left on device
c) mv shelf/solvent orders/1042/  ->  Permission denied
```

Then, after they reply:

```
Here's the explanation the system gives for each. Clear or not?

a) motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.
b) No free spot for vial on shelf/top: it needs 22 mm from every edge and 10 mm from neighbours.
c) solvent belongs to stock:supervisor with mode 0770. You are vishav (groups: stock).
```

**T1 by message** (send the clip or sketch with only this)

```
10 seconds of video. What did you just watch?
```

---

# 14c. The stand-in tree for T4

If the arm is not ready by day six, T4 can still test the *interface*. A stand-in that behaves like WorldFS from the shell's point of view:

```sh
#!/bin/sh
# tools/offline_world.sh — a stand-in world tree for interface testing only.
# It is NOT WorldFS. Results from it must be labelled "stand-in tree".
# Source it (. tools/offline_world.sh) to get wmv; running it rebuilds the tree.
# A private mktemp directory, not a fixed /tmp path another user could pre-create (SEC-28).
# The path is in $W after sourcing and in the last line printed.
W=$(mktemp -d) && [ -d "$W" ] || { echo "offline_world: mktemp -d failed" >&2; return 1 2>/dev/null || exit 1; }
mkdir -p "$W/shelf" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/.wfs"
for p in gear bearing vial solvent; do mkdir "$W/shelf/$p"; done
mkdir "$W/bench/motor"
: > "$W/.wfs/why"

# wmv: behaves like mv on the real system — waits, then moves or refuses.
wmv() {
    obj=$(basename "$1")
    case "$obj" in
        motor)   echo "mv: cannot move '$1': File too large" >&2
                 echo "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg." > "$W/.wfs/why"; return 1 ;;
        solvent) echo "mv: cannot move '$1': Permission denied" >&2
                 echo "solvent belongs to stock:supervisor with mode 0770. You are $(id -un) (groups: stock)." > "$W/.wfs/why"; return 1 ;;
    esac
    sleep 8 && mv "$1" "$2" && : > "$W/.wfs/why"
}

echo "stand-in tree (not WorldFS) built at $W"
```

The participant is told: "use `wmv` where you would use `mv`; it takes a few seconds because a robot is doing it." This tests whether the *idea* is scriptable by a newcomer. It does not test WorldFS, and any sentence drawn from it says "stand-in".

---

# 14d. Reading five results without fooling yourself

| Temptation | Correction |
| --- | --- |
| "4 of 5 got it: 80% of users understand" | Four friends did. Say "4 of 5 people we showed" |
| Remembering the enthusiastic one | Read the notes of the confused one twice |
| Explaining away a miss ("they weren't paying attention") | Judges will not be paying attention either |
| Changing nothing because most passed | The one who missed is the cheapest feedback you will ever get |
| Testing again with the same people | They now know the answer; find new ones |
| Counting your own team | No |

---

# 15. Instructions for AI agents

- Do not invent a participant, a quote, a time, or a result. Section 10 is filled only from the user's notes.
- Do not write any public sentence about user testing unless section 10 supports it, and then only in the forms in sections 7.7 and 13.
- When the user pastes session notes, file them with the sheet in section 9 and update 10.1. That is Haiku work.
- When a finding suggests a wording change, propose the change to `content.md` and wait for the user; do not edit fixed strings on your own.
- Preparing test material (sketch, text pastes, the stand-in tree for T4) is Sonnet work. Label every sketch as a sketch.
- An AI model's opinion of the walkthrough is not a user test and is not recorded here.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `business-case.md` | Assumptions A2 and A3; the later interview script |
| `ui-design.md` | The listing and helper formats under test |
| `content.md` | The reasons under test in T3 |
| `walkthrough.md` | The video under test in T1 and T5 |
| `submission.md` | Where a result may be cited |
| `checklist.md` | Recording-day checks |
| `roadmap.md` | Whether there is time on each day |
| `constraints.md` | Honesty rules |
