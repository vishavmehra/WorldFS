# WorldFS — Mental Model (plain English, no code)

| Field | Value |
| --- | --- |
| Document | `docs/mental-model.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08 |
| Owner / authority | The user |
| Edit policy | Keep in sync with `design-doc.md`. No code and no formulas here, ever |
| Related | `design-doc.md`, `technical-doc.md`, `glossary.md`, `flow.md` |

---

# 0. Purpose

## 0.1 Why this document exists

The design document says what WorldFS does. The technical document says how. Both assume you already *get* it. This document is for getting it.

It exists because:

- A new AI session that understands the idea makes good small decisions by itself. One that only has rules makes rule-shaped mistakes.
- The walkthrough narration, the README and the Devpost text all need the idea in plain words.
- When two parts of the system seem to disagree, the right answer is usually "what would a sensible filesystem do?" and "what would a careful person at a workbench do?". This document teaches both.

## 0.2 What goes wrong without it

| Without a shared mental model | Result |
| --- | --- |
| An agent treats `/world` as a database with a file-shaped front | It adds custom commands and breaks "nothing new to learn" |
| An agent treats the arm as the product | It optimises motion and neglects the tree's honesty |
| An agent treats the AI model as the brain | It lets a label decide where the arm goes |
| An agent treats safety as one check | It removes "redundant" layers |

## 0.3 The rule for this file

No code. No formulas. No function names. If you need those, you are in the wrong document.

---

# 1. The whole system in five sentences

1. A camera looks at a workbench, and software works out where each separate thing is and how big it is.
2. A vision model gives each thing a name, and the things appear as folders inside a folder called `/world`.
3. When someone moves one of those folders, a careful referee first asks whether that is allowed and physically possible.
4. If it is, a robot arm does the move, steered a thousand times a second by a small, strict program that nothing else is allowed to disturb.
5. The system only says "done" after the camera has looked again and seen the thing where it was meant to go.

---

# 2. Core ideas, with everyday pictures

## 2.1 The world is a filing cabinet

Think of the workbench as a filing cabinet that happens to be made of real objects.

- A **shelf** is a drawer.
- A **tote** on the bench is a folder inside a drawer.
- A **gear** in the tote is a sheet of paper inside the folder.

You already know how to use a filing cabinet. You look in a drawer, you move a sheet from one folder to another, you lock a drawer so only some people can open it. WorldFS lets a computer do exactly those things, with the same commands it uses for ordinary files.

## 2.2 The label maker

Nobody writes the labels on the folders. A vision model looks at each new thing once and says "that is a gear". Think of it as a helpful colleague with a label maker who walks past, sticks a label on anything new, and leaves.

Two things about this colleague:

- They are **usually right, sometimes wrong**. So you can peel off a label and write your own, and yours stays.
- They are **not in charge of where anything is**. They only name things. Where a thing is, and how big it is, comes from measuring, not from the colleague's opinion.

## 2.3 The referee

Before anything moves, a referee looks at the request. The referee is like a careful storeroom supervisor who has seen every mistake before:

- "That's too heavy for this arm."
- "That shelf is already full."
- "You're not allowed to touch the solvent."
- "If you lift that tray, the cup on it will fall."
- "It'll tip over if you put it there."

The supervisor says no *before* anyone lifts anything, and always says why. A "no" costs nothing. A dropped part costs a lot.

## 2.4 The steady hand

The arm is moved by a very small program that does one thing: a thousand times every second, it checks where the arm is, checks where it should be, and nudges it. Think of a person carrying a full cup of coffee across a room. They cannot stop paying attention for even a moment, and they do not let anyone talk to them while they do it.

That is why this program is kept apart from everything else and given the right of way. The camera can be slow. The label maker can take three seconds. The steady hand does not care and is never made to wait.

## 2.5 The watcher

Standing behind the steady hand is a watcher with one job and one button. The watcher checks, every thousandth of a second, that the arm is inside its limits and that the steady hand is still awake. If anything is wrong, the watcher presses stop. The watcher outranks everyone and trusts no one.

## 2.6 The honest clerk

The part that shows you the folders is an honest clerk. The clerk has two rules:

- **Never say "done" until it has been checked.** After a move, the clerk asks the camera to look again. Only then do you hear "done".
- **Never pretend to know.** If the camera has been blind for a couple of seconds, the clerk says "I can't act on this, my information is stale", and still lets you read what was last known.

## 2.7 Size is weight

In an ordinary filing system, a file's size is how many bytes it holds. Here, a thing's size is how much it weighs. This one decision makes many ordinary tools suddenly useful: "show me everything bigger than 500" means "everything heavier than half a kilo", and "file too large" means "too heavy to lift".

## 2.8 Locks are real

On a computer, you can mark a file so that only its owner may change it. Here, that same mark means only its owner may *move the object*. Mark a zone of the bench as closed and the arm will not go there. Nothing new was invented; an old idea was given a physical meaning.

## 2.9 You cannot photocopy a gear

On a computer you can copy a file. In the world you cannot copy a gear. So the system refuses to copy things, and refuses to create things out of nothing. This is not a limitation. It is the proof that the filing cabinet follows the laws of physics.

You *can* copy information out: a photo of the gear, a note of where it is. Reading is free. Matter is not.

---

# 3. How one request flows, step by step

Someone types: move the gear from the shelf to order 1043's tote.

| Step | Who | What happens, in plain words |
| --- | --- | --- |
| 1 | The honest clerk | "Is there a gear on the shelf? Is there a tote for 1043?" |
| 2 | The honest clerk | "Is this person allowed to move the gear, take from the shelf, and add to the tote?" |
| 3 | The referee | "Is the system in a state where things may move? Have we seen both the gear and the tote recently? Is the gear free?" |
| 4 | The referee | "Do the site's own rules forbid this?" |
| 5 | The referee | "Is it light enough? Can the gripper hold it? Is anything sitting on it?" |
| 6 | The referee | "Is there room in the tote? Can the tote take the weight? Will it fit through the opening? Will it sit stably?" The referee picks the exact spot |
| 7 | The planner | "Can the arm reach the gear and the spot? Is there a way to get from one to the other without hitting anything?" The planner draws the route |
| 8 | The clerk | Puts the request in the queue. One arm, one job at a time |
| 9 | The steady hand | Follows the route, a thousand small corrections a second |
| 10 | The watcher | Watches every one of those corrections |
| 11 | The camera and tracker | Look again. "Is the gear in the tote?" |
| 12 | The honest clerk | "Done." And writes it in the log book |

If the answer at any step from 1 to 7 is no, nothing moves, and the person is told which step said no and why.

If something goes wrong at step 9 (the gear slips), the arm puts down whatever it has somewhere safe, the camera looks again, the folders are corrected to show the truth, and the person is told it failed.

---

# 4. How the "seeing" works

## 4.1 Two kinds of seeing

There are two quite different jobs, done by different parts.

| Job | Question | Done by | Speed | Can it be wrong? |
| --- | --- | --- | --- | --- |
| Measuring | "Where are the separate lumps, and how big is each?" | Geometry on the QNX machine, using the depth camera | Every frame | Rarely, and it knows how unsure it is |
| Naming | "What is this lump called?" | A large vision model somewhere else | Once per new lump | Sometimes |

## 4.2 Why split it

Because they have different consequences.

- If **measuring** is wrong, the arm reaches for the wrong place. That is dangerous. So measuring is done locally, every frame, with no network, by methods that are simple and checkable.
- If **naming** is wrong, a gear is called a "wheel". That is annoying, and fixable by writing the right name. So naming can be slow, far away, and occasionally mistaken.

**The rule: the label maker advises, the tape measure decides.**

## 4.3 How a thing gets and keeps its identity

A new lump appears on the bench.

1. It has to be seen a few times in a row before it counts. One-frame ghosts are ignored.
2. It gets a permanent number, like a library card number. That number never changes.
3. It is called "unknown" until the label maker comes back with a name.
4. From then on, each frame, the system matches lumps to the things it already knows by asking "which known thing is nearest, about the same size, about the same colour?"
5. If the arm picks it up, its position is simply "wherever the hand is".
6. If something blocks the view, it is assumed to still be there.
7. If the view is clear and it is gone for several seconds, it is taken off the list.

This is why you can pick up a gear, put it down somewhere else, and its folder keeps its name, its owner and its history.

## 4.4 What the system cannot see

Honesty about limits matters more than pretending.

| Cannot handle | Why |
| --- | --- |
| Cloth, cables, anything floppy | It has no fixed shape to measure |
| Liquids | Same |
| Clear glass | The depth camera sees through it |
| A heap of things touching | The lumps cannot be separated |
| Two identical things swapped while nobody is looking | Nothing distinguishes them |

---

# 5. How the "deciding" works

## 5.1 Cheap questions first

The referee asks its questions in a deliberate order: the quick ones first, the expensive ones last. Checking a permission takes a blink. Working out whether a route exists takes real effort. Most "no" answers come from the quick questions, so most refusals are instant.

## 5.2 The three sources of "no"

| Source | Example | Who sets it |
| --- | --- | --- |
| Permissions | "You may not move the solvent" | Whoever owns the object or the place |
| Site rules | "Nothing goes on top of anything fragile" | The site, in a plain text list |
| Physics and the arm | "Too heavy", "no room", "would tip", "out of reach" | Nature and the hardware |

## 5.3 Fairness promises

The system makes these promises to whoever uses it. They are why it can be trusted.

| Promise | Why it matters |
| --- | --- |
| A "no" never moves anything | Trying something is always safe |
| Every "no" comes with a reason and the numbers behind it | You can fix the request |
| The same request in the same situation gets the same answer | Scripts behave predictably |
| "Done" means checked | Scripts can chain steps |
| What you see is what the camera currently believes | No hidden state |
| If the system is unsure, it says so and refuses to act | No acting on guesses |
| You only see the reason for *your own* last refusal | Others' business stays theirs |

## 5.4 Guessing weight

The system has to judge weight before lifting. It does this the way a person does: "that looks like a steel gear about this big, so it's probably about this heavy". It keeps a small table of what common things are made of, and for unfamiliar things it asks the vision model for a rough guess.

Because a guess is a guess, it leaves a bigger safety margin for guessed weights than for measured ones. Later, when the arm actually lifts something, it could feel the real weight and remember it.

---

# 6. Edge behaviours: failure, loss, recovery

## 6.1 If a part of the system dies

Each part is a separate worker in a separate room. If one faints, the others carry on, and a supervisor wakes the fainted one up.

| Who faints | What you notice | What happens next |
| --- | --- | --- |
| The camera reader | The "last seen" number on everything starts climbing. After two seconds, requests to move are refused as stale. You can still look | It is restarted and everything refreshes |
| The tracker | The folders freeze as they were | Restarted; it remembers the names from its notebook |
| The planner | One move fails | Restarted; the next move works |
| The referee | Moves are refused with a general error | Restarted; it re-reads the rule list |
| The clerk | The `/world` folder vanishes for a moment | Restarted; the folder comes back as it was |
| The steady hand | The watcher stops the arm at once | Restarted in a stopped state; a person must re-arm it |
| The watcher | The driver notices the watcher is silent and brakes | Restarted; a person must re-arm |

## 6.2 If a move goes wrong halfway

The arm never just freezes holding something over the bench. It lowers what it has to the nearest safe spot, lets go, backs away, and the camera looks. The folders then show where things really ended up. The person is told the move failed.

## 6.3 If something falls on the floor

It is no longer on any known place. It shows up in a folder called `lost+found`, which is what filing systems have always called the place for things that have lost their home.

## 6.4 If a person reaches in

If something large and unknown moves into the working area, the arm slows down, and if it gets close, the arm pauses until it is clear. This is a simple precaution, not a certified safety system.

## 6.5 The stop button

Anyone can stop the arm by writing a single character to a single file, from any terminal, any script, any remote login. Once stopped, it stays stopped until someone with the right role deliberately re-arms it.

---

# 7. Where the logic lives (for engineers)

No code here; just a map from the pictures above to the real parts.

| Picture | Real part | Folder |
| --- | --- | --- |
| The honest clerk | `wfs-tree` | `qnx/tree/` |
| The referee | `wfs-referee` | `qnx/referee/` |
| The planner | `wfs-plan` | `qnx/plan/` |
| The steady hand | `wfs-ctrl` | `qnx/ctrl/` |
| The watcher | `wfs-safety` | `qnx/safety/` |
| The hand's nerves | `wfs-armdrv` | `qnx/armdrv/` |
| The tape measure | `wfs-eyes` (geometry) | `qnx/eyes/` |
| The memory for faces | `wfs-scene` | `qnx/scene/` |
| The colleague with the label maker | The vision coprocessor | `host/coproc/` |
| The supervisor who wakes people up | QNX's High Availability Manager | `qnx/supervisor/` |
| The interpreter | `wfs-ask` | `qnx/ask/` |
| The pretend world | The plant | `host/plant/` |

---

# 8. A worked story: one working day at a small parts shop

**08:00.** Priya, the storeroom lead, logs in. She types a listing of the shelf and sees gears, brackets, sensor boxes, oil, vials, a solvent bottle and a motor. Nobody typed that list; the camera and the label maker did overnight when the delivery was unpacked.

**08:05.** Three orders came in by email. The office system has exported them to a small text file, as it always does. Priya runs the usual script over the file. For each line it moves one item from the shelf to the right tote.

**08:06.** The arm starts. Gear to tote 1043. Bracket to 1043. Sensor box to 1043. After each one, the script waits for "done". Each "done" means the camera saw the part in the tote.

**08:09.** A line in the file asks for the motor. The script gets "file too large". It prints the reason: the motor weighs about three kilos and the arm's limit at that reach is well under that. Priya makes a note to pack that one by hand. Nothing moved; no harm done.

**08:12.** Order 1044 needs a vial. The vial is marked fragile, so the arm moves at a quarter of its normal speed. Nobody told it to this time; it is a line in the site's rule list that was written once, months ago.

**08:15.** A new trainee, Arjun, tries to move the solvent bottle into a tote. "Permission denied." The solvent belongs to the supervisors' group. Priya, who is in that group, moves it herself. The log now shows who moved it and when.

**08:20.** A courier bumps the bench. The camera reader crashes. Priya does not notice at first. The next move in her script comes back "stale". A few seconds later the system has restarted the camera reader by itself, everything is fresh again, and she reruns the last line. The arm never stopped holding its position during any of this.

**10:30.** The gear bin is running low. A line appears in the event stream. A little script that has been watching that stream all morning sends the purchasing clerk a message.

**12:00.** Someone leaves an apple on the bench. It shows up in the folder as `apple`. It is on no pick list. Arjun drags the apple's folder onto the bin's folder in the file manager, as a joke. The arm picks up the apple and drops it in the bin. Arjun stops laughing and goes to get his lunch back.

**16:45.** Priya asks for the day's summary: forty-one moves, three refusals, eight orders completed, one short. The short order is the one with the motor.

**17:00.** A scheduled job runs, as it does every evening. Anything left on the bench that belongs on the shelf goes back to the shelf.

Nobody in this story wrote a robot program. Nobody called an integrator. The only "code" was a script a few lines long that someone wrote once.

---

# 8b. A second story: a bad afternoon

Things going wrong, and what each part does about it.

**14:00.** Arjun writes his first script. It loops over everything on the bench and moves it to the upper shelf. He runs it.

**14:00:01.** The first item is a ball bearing. The referee says there is room on the shelf, and it will sit stably on a flat board. The arm moves it. "Done."

**14:00:12.** The second item is a block. The best free spot the referee can find is on top of the ball bearing's neighbour. Fine. Moved. "Done."

**14:00:25.** The third is the glass vial. The only space left on the upper shelf is too close to the edge for something tall and thin. "No space left on device." The reason file says the vial would not rest stably at the best free position. Arjun's script, which does not check for errors, carries on to the next item.

**14:00:26.** The fourth is the motor. "File too large." Carries on.

**14:00:27.** The fifth is the solvent. "Permission denied." Carries on.

**14:00:28.** The sixth is a sponge. Halfway to the shelf, the sponge, being squashy, slips out of the gripper. The steady hand notices the gripper has closed further than it should. The arm stops, lowers, and lets go over the bench. The camera looks. The sponge is on the bench, about ten centimetres from where it started. The folders show it there. The script gets "I/O error" and carries on.

**14:00:40.** Arjun's sleeve crosses into the working area as he reaches for his tea. The arm slows to a crawl, then pauses. He pulls his arm back. It resumes.

**14:00:55.** Priya sees the mess and writes a single character to the stop file from her own terminal across the room. The arm brakes at once. Arjun's script gets "operation cancelled" on whatever it was doing, and every later line gets the same.

**14:02.** Priya reads the log. Every attempt is there: six requests, two done, three refused before anything moved, one failed safely, and a stop. She re-arms the system. Arjun adds error checking to his script.

What this story shows:

- Three of the six requests were stopped by the referee and **cost nothing**.
- The one physical failure ended with the object somewhere safe and the folders telling the truth.
- A careless script could not make the system do anything forbidden, impossible or dangerous.
- The stop worked from another terminal, instantly, and stayed stopped.
- The log made it possible to see exactly what happened.

---

# 8c. Analogies that mislead

Every picture in section 2 is useful and slightly wrong. Know where each breaks.

| Picture | Where it breaks |
| --- | --- |
| Filing cabinet | Sheets of paper do not fall over, weigh three kilos or block each other. Real objects do, which is why the referee exists |
| Label maker | A label maker never changes its mind. The vision model might call the same thing by two names on two days, which is why the first name sticks unless a person changes it |
| Storeroom supervisor | A human supervisor uses judgement. The referee uses fixed checks in a fixed order and will refuse things a person would allow |
| Steady hand | A person carrying coffee adapts. The steady hand follows a route it was given; adapting is the planner's job |
| The watcher | A human watcher understands context. This one knows only limits and a heartbeat |
| Size is weight | Disk tools count in blocks and round up, so `du` is approximate. The exact figure is in the mass property |
| Locks are real | File permissions stop the *system* from moving a thing on your behalf. They do not stop a person from walking up and taking it |

---

# 9. Common misunderstandings

| People think | Actually |
| --- | --- |
| "The AI controls the robot" | No. The AI names things and can suggest commands. Geometry decides where things are; the referee decides what is allowed; a small strict program moves the arm |
| "It's a robot with a file-based remote control" | The files are not a remote control for the robot. They are a description of the world, and the robot is how the description is made true |
| "`mv` sends a move command" | `mv` says "this thing is now there". The system works out the how |
| "The errors are jokes" | They are the standard error codes, chosen because their ordinary meanings fit exactly |
| "Refusing `cp` is a missing feature" | It is the filing cabinet obeying physics |
| "It's real-time because it's fast" | It is real-time because the steady hand is never made to wait, however slow everything else is |
| "The safety layers are redundant" | They do not trust each other on purpose. A mistake in one must not get past the next |
| "If vision is down, the system is down" | Reading still works; the arm holds; only new moves are refused |
| "The simulation is the product" | The simulation is a stand-in for an arm and a camera. The product is the software on QNX |
| "The names come from a list we typed" | They come from a vision model looking at the scene |

---

# 10. Questions and answers

**Why folders for objects, not plain files?**
Because a tote is both a thing you can move and a place you can put things. A folder is both.

**Why does the command wait until the arm finishes?**
Because that is what the command means. A move that returns before it has happened would make every script a guess.

**What if two people ask at once?**
There is one arm, so there is a queue. Urgent requests go first.

**What if the label is wrong?**
Write the right one. It sticks.

**Can it work without the vision model at all?**
Yes. New things are called "unknown" and are treated as fragile, and the system still measures, tracks and moves them.

**Why not just use an app with buttons?**
Because then only that app could control the arm. This way every program ever written that can move a file can.

**Is it safe?**
It has five independent layers and a stop that latches. It is not certified, and on real hardware it would sit behind proper guarding.

**Why QNX?**
Because on QNX an ordinary program can be a filesystem, a slow program cannot hold up a fast one, and each part can fail alone.

---

# 11. What each part is *for* (intent statements)

| Part | Its one intent |
| --- | --- |
| The tree | To be a true, current, ordinary-looking description of the world |
| The referee | To say no early, and say why |
| The planner | To find a way that hits nothing |
| The steady hand | To follow the route without ever being late |
| The watcher | To stop the arm the instant anything is wrong |
| The driver | To be the single door to the hardware, and to refuse nonsense |
| The tape measure | To know where things are without asking anyone |
| The memory for faces | To keep each thing the same thing over time |
| The label maker | To save people from typing names |
| The supervisor | To wake up whoever fainted |
| The interpreter | To let people ask in their own words, without getting extra powers |

If a proposed change makes a part better at something that is *not* its intent, question the change.

---

# 12. What the user should feel, moment by moment

| Moment | Feeling we want |
| --- | --- |
| First listing of `/world` | "Oh. It's just a folder." |
| Seeing names nobody typed | "It knows what these are." |
| The first move | "It actually did it." A small jolt of delight |
| The first refusal | "It told me exactly why." Respect |
| Trying to copy a gear | A laugh, then "of course" |
| Changing a permission and being refused | "This is real access control." |
| Running the order file | "I could do this at work." |
| Killing a process and watching it recover | "This is solid." |
| Reading the timing numbers | "They measured it." Trust |

If a feature does not serve one of these, or makes one worse, think twice.

---

# 13. Loops at different time scales

| Every | What turns over | Who |
| --- | --- | --- |
| Thousandth of a second | Arm correction; watcher's check | Steady hand, watcher |
| Fifteenth of a second | A new camera frame; lumps measured; things matched | Tape measure, memory |
| Second or so | A new thing gets its name | Label maker |
| Few seconds | One move, start to verified finish | Everyone |
| Minutes | An order is packed | A script |
| Day | A shift report; a tidy-up job | Scheduled scripts |
| Months | A rule is added to the site's list | A person |

## 13.1 Cause and effect

| If this changes | Then this follows |
| --- | --- |
| The camera stops | "Last seen" grows; writes refused after two seconds; reads continue |
| A thing is lifted by the arm | Its position follows the hand; its state reads "held" |
| A thing is placed | Its parent folder changes; an "arrive" event is sent; its "last moved" time updates |
| A permission is removed | The next request to move that thing is refused, instantly |
| A rule line is added | The next matching request is refused, citing that line |
| The stop file is written | The arm brakes within about two thousandths of a second; the current move reports "cancelled" |
| A tote's contents match its pick list | Its status reads "complete" |
| A bin's count drops below its minimum | A "low" event is sent |

---

# 14. Sanity checks for any change

Before changing anything, ask these in order. If any answer is "no" or "not sure", stop and ask.

1. Would an ordinary file tool still behave sensibly after this change?
2. Could the tree ever show something the camera does not believe?
3. Could anything move without the referee having said yes?
4. Could the steady hand ever be made to wait?
5. Does every "no" still come with a reason?
6. Does it still work with the label maker unreachable?
7. Would a careful storeroom supervisor agree with the new behaviour?
8. Can a judge see and check the claim this change supports?

---

# 15. One-paragraph versions, for reuse

Copy these when a short explanation is needed. They are checked for accuracy.

**For an engineer (40 words):** WorldFS is a QNX resource manager that serves a perceived physical scene as a directory tree. A rename is judged by a physics and rules engine, executed by a 1 kHz controller, and acknowledged only after the camera verifies the result.

**For a business reader (40 words):** WorldFS lets a robot arm be run with the same file tools every office already uses. Orders become folders, permissions become real access control, and a short script replaces a robot programmer for pick-and-place jobs.

**For anyone (20 words):** Objects on a workbench show up as files on a computer. Move the file, and a robot arm moves the object.

**For a child:** The computer can see the table. Everything on it is a folder. If you drag a folder somewhere else, the robot puts the real thing there.

---

# 16. Instructions for AI agents

- Use the pictures in section 2 when explaining; use the real names in section 7 when coding.
- If a design question is not answered by any document, answer it by asking what an ordinary filesystem would do and what a careful person at a workbench would do. If the two disagree, ask the user.
- Never add code, formulas or function names to this file.
- If the design changes, update the story in section 8 so it stays true.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | The same ideas with features, priorities and tables |
| `technical-doc.md` | The code-level detail this file deliberately leaves out |
| `flow.md` | The step-by-step flows as diagrams |
| `glossary.md` | Exact meanings of the terms used here |
| `filesystem-spec.md` | Precisely what each file operation does |
| `walkthrough.md` | How these ideas are shown in under three minutes |
