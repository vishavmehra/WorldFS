# WorldFS — Business Case

| Field | Value |
| --- | --- |
| Document | `docs/business-case.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Evidence gathered by web research on 2026-12-07 and 2026-12-08. No customer has been interviewed. No price has been tested |
| Owner / authority | The user |
| Edit policy | Keep in sync. Every external number carries a source. Anything we believe but have not checked is labelled "assumption" |
| Related | `design-doc.md` section 5, `walkthrough.md` scene 5, `submission.md`, `competition-rules.md` (criterion 3), `features.md` (W1 to W6) |

---

# 0. Purpose

## 0.1 Why this document exists

One of the four judging criteria is potential impact: a credible case for a real problem in a market QNX serves, and why QNX is the right fit. The user also wants WorldFS to be fun **and** visibly commercial. Without a written case:

- The walkthrough reads as a clever trick.
- The Devpost text makes claims nobody can source.
- Features get built that delight engineers and mean nothing to a buyer.

## 0.2 What this document is and is not

| It is | It is not |
| --- | --- |
| The argument that the problem is real and paid for today | A business plan |
| A map from each walkthrough moment to a buyer's reason to care | A market-size forecast (we give none) |
| A list of what we assume and how to test it | Evidence that anyone will buy |

## 0.3 Honesty rules for this document

1. Every external number has a link.
2. Numbers from vendors and blogs are labelled as such; they are not independent research.
3. We state no market size and no savings figure of our own, because we have measured none.
4. "Assumption" marks anything we believe without evidence.

---

# 1. The problem in one paragraph

A robot arm has become affordable. Making it do a particular job, connecting it to the software a business already runs, and changing the job when the product changes has not. That work needs robot programmers and integrators, who are scarce and expensive. So small manufacturers, laboratories and warehouses, who would benefit most from a flexible arm, are the ones least able to use one.

---

# 2. Evidence

## 2.1 Integration costs more than the robot

| Claim | Source | Kind of source |
| --- | --- | --- |
| A fully integrated cell costs about four to six times the robot's price, counting safety, tooling and programming, as a rule of thumb | A Yaskawa Motoman director, quoted by [engineering.com](https://www.engineering.com/story/time-and-money-how-much-do-industrial-robots-cost) | Trade press quoting a robot maker |
| The same four-to-six-times figure, attributed to the same person | [Inbolt](https://www.inbolt.com/resources/what-are-integration-costs) | Vendor article |
| In an automotive spot-welding example, hardware and software were about a quarter of total system cost; systems engineering made up much of the rest | A summary of a consulting study at [reliamag.com](https://reliamag.com/topics/guides/industrial-robot-roi-payback-integration-costs/index.md) | Secondary summary; read the original before quoting |
| Integration and programming typically 50 to 100% of hardware cost for a first cell | [A tooling vendor's guide](https://lanpdt.com/tech-talk-episode-19/) | Vendor article |

**How to use this:** say "integration is commonly quoted at several times the robot's price", with the first source. Do not state a single precise ratio as fact.

**Caveat we must always attach:** these figures cover the whole cell: grippers, fixtures, guarding, conveyors, safety assessment, as well as programming. WorldFS touches only programming and software connection.

## 2.2 The skills are missing

| Claim | Source | Kind |
| --- | --- | --- |
| 39% of US manufacturers surveyed cite lack of internal automation expertise as a major challenge | [Vention with IndustryWeek, 2025 survey](https://vention.io/blogs/industry/2025-state-of-market-report-1043) | Vendor-commissioned survey |
| 92% call automation critical for competitiveness, yet fewer than four in ten report significant or full adoption | Same | Same |
| In a 2022 global survey, 61% of respondents cited their company's lack of experience with robotic automation as an adoption barrier | A McKinsey survey as reported by [a robot-tooling vendor](https://cn.onrobot.com/ro/node/3669) | Secondary report; find the original before quoting |
| Only a small share of supply-chain respondents say they have the in-house expertise to manage and maintain robotic systems | [Supply Chain 247 on a Peerless Research study](https://www.supplychain247.com/article/robotics-interest-rising-companies-not-ready-yet) | Trade press |

## 2.3 Buying is not deploying

| Claim | Source | Kind |
| --- | --- | --- |
| The difference between purchasing a robot and deploying a complete automation system is one of the most persistent challenges in adoption | [Association for Advancing Automation](https://www.automate.org/robotics/industry-insights/small-manufacturers-are-supposed-to-be-automations-next-big-market-what-s-stopping-them) | Industry association |
| Even with simpler programming and packaged cells, purchasing a robot remains a difficult decision for many small and mid-size manufacturers | Same | Same |
| Reprogramming for new products needs skilled robot programmers who are not always easy to find | Practitioner commentary | Weak; do not quote |

## 2.4 What the evidence does not show

| We do not know | Why it matters |
| --- | --- |
| What share of integration cost is programming and software connection for pick-and-place cells | It is the only share WorldFS addresses |
| Whether IT staff at small firms would actually write shell scripts for a robot | The core adoption assumption |
| Whether file permissions are an acceptable access-control model to a quality or compliance officer | The lab market |
| What buyers would pay | Everything |

Section 9 says how to find out.

---

# 3. The insight

Almost every business already runs on files.

| Already a file | Where |
| --- | --- |
| The day's orders | A CSV export from the order system |
| A pick list | A spreadsheet or a printed sheet from one |
| Stock levels | A spreadsheet |
| Who may do what | Groups on a file server |
| What happened | A log |
| When things run | Scheduled tasks |

And every operating system, every programming language, every office worker who has dragged a file between folders, and every AI model already knows how to work with files.

**If physical objects are files, all of that existing software and skill applies to a robot with nothing in between.**

That is the whole idea. The technology (a QNX resource manager, perception, a planner) exists to make that sentence true.

---

# 4. What changes for a buyer

| Job | Today | With WorldFS | Walkthrough moment |
| --- | --- | --- | --- |
| Teach a new task | An integrator or robot programmer writes and tests a program | A staff member writes a few lines of shell, or edits a spreadsheet a script reads | Scene 5 |
| Connect to business software | A custom interface for each order or stock system | Anything that can export a file or run a script | Scene 5 |
| Control who may handle what | Built specially, if at all | File owners, groups and permissions | Scene 4c |
| Trace what happened | Built specially | An audit log of every request | Scene 5 |
| Change a site rule | A code change and retest by the vendor | One line in a text file | `features.md` A3, W6 |
| Test before running | A simulation licence and an expert | `simulate` mode and dry runs | `features.md` A4, N8 |
| Add a new part type | Reprogramming | A name, and maybe one rule line | W6 |
| Use an AI assistant | A vendor-specific integration | Any assistant that can write shell, held to the same rules | Scene 7 |
| Survive a software fault | Often a stopped line | One part restarts; the rest carries on | Scene 8 |
| Train an operator | A course on the vendor's pendant or software | Drag a folder | Scene 6 |

---

# 5. Who buys, and who uses

## 5.1 Buyers

| Buyer | Their problem | What WorldFS is to them |
| --- | --- | --- |
| A small manufacturer (10 to 250 people) | High mix, low volume; cannot justify an integrator for each change | The software that makes one flexible arm worth owning |
| A testing or research laboratory | Repetitive sample and consumable handling; strict traceability | Handling with built-in access control and audit |
| A spare-parts or e-commerce packer | Many small orders; kitting by hand | Orders packed from the order export |
| A robot integrator | Every customer is custom work | A reusable layer that cuts per-customer code |
| A robot arm maker | Arms are easy to sell, hard to deploy | Bundled software that shortens time to value |

## 5.2 Users inside the buyer

| User | What they do with it | Skill needed |
| --- | --- | --- |
| Operator | Moves things by typing or dragging; reads refusals | Using a computer |
| Technician | Writes and edits small scripts | Basic shell or Python |
| IT administrator | Sets users, groups, permissions, scheduled jobs | What they already do |
| Supervisor | Owns controlled stock; reads the shift report | None new |
| Quality or compliance lead | Reads the audit log; writes site rules | Plain text |

## 5.3 The economic buyer versus the champion

**Assumption:** the champion is a technical lead who sees the walkthrough and understands it in seconds; the economic buyer is an owner or operations manager who cares about changeover time and not hiring a specialist. The pitch to the first is the `mv` clip. The pitch to the second is scene 5.

---

# 6. First three markets

## 6.1 Kitting and order assembly

| | |
| --- | --- |
| The job | Pick parts from shelves into a tote per order |
| Why files fit | An order is a directory; a pick list is a file; a finished order is a directory whose contents match |
| What exists today | Manual picking; pick-to-light; large automated systems out of reach for small sites |
| Why us | Works from the order export the business already has |
| Hard part | Real bins hold many loose, touching parts; our perception handles separated parts only |
| Walkthrough | The kitting bench |

## 6.2 Laboratory handling

| | |
| --- | --- |
| The job | Move samples and consumables between racks, instruments and storage |
| Why files fit | A rack is a directory; permissions say who may handle what; the audit log is the chain of custody |
| What exists today | Dedicated liquid-handling and track systems; much manual work |
| Why us | Access control and traceability are built in, and QNX already serves medical devices |
| Hard part | Small tubes, tight racks, transparent labware; regulatory validation |
| Walkthrough | Not shown; described |

## 6.3 Machine tending and sorting

| | |
| --- | --- |
| The job | Feed a machine from an inbox tray; sort what comes out |
| Why files fit | Arrivals are events on a stream; sorting is a loop over a directory |
| What exists today | Custom cells per machine |
| Why us | An event-driven script is a few lines |
| Hard part | Cycle time; machine interfacing (P1-7) |
| Walkthrough | The inbox watcher in the cookbook |

## 6.4 Which first

Kitting. It is the easiest to understand, the objects are rigid, and the mapping from order to directory is exact. Its hard part (loose parts in bins) is a perception problem we can state plainly and that better vision will ease over time.

---

# 7. Alternatives a buyer has today

We name categories, not companies. No claim here is a comparison test.

| Alternative | Strength | Where WorldFS differs |
| --- | --- | --- |
| The robot maker's own programming environment | Mature; supported | Vendor-specific; a new skill to learn |
| Teach pendants and hand-guiding | No code for simple, fixed tasks | Not data-driven; a new order list means re-teaching |
| No-code and low-code robot software | Easier than code | Still a new tool and a new mental model; integrations per system |
| Robot middleware with a planning stack | Powerful; large community | Needs robotics engineers |
| An integrator | A finished cell | Cost and dependence; every change is a project |
| Learned "do what I say" robot models | Flexible in principle | Hard to audit; no access control; unpredictable |
| Doing it by hand | No capital | Labour, errors, traceability |

**Our position:** not a better robot programming tool. The absence of one.

---

# 8. How it could make money

Options to test, not decisions.

| Model | How it works | For | Against |
| --- | --- | --- | --- |
| Runtime licence per cell | A yearly fee per robot cell running WorldFS | Simple; scales with use | Needs a sales channel |
| Sold through arm makers | Bundled with the arm | Reaches buyers at the moment of purchase | Depends on partners |
| Sold through integrators | A layer they build on | They already have the customers | They may see it as a threat to billable hours |
| Industry packs | Ready rules, class tables and connector scripts for a sector | Recurring; captures know-how | Needs domain expertise |
| Support and validation help | For sites with compliance needs | High value in labs | Services do not scale |
| Open core | The filesystem open; fleet features paid | Adoption | Harder to monetise |

## 8.1 The QNX alignment

QNX Everywhere is free for non-commercial use. A commercial WorldFS cell would run on a commercial QNX licence. **A product whose every sale carries a QNX licence with it is aligned with the sponsor's business.** This is worth one sentence in the submission, stated plainly.

## 8.2 What we will not say

No price. No revenue projection. No market size. We have no basis for any of them.

---

# 9. Assumptions and how to test them

| # | Assumption | Cheapest test | Would change our mind |
| --- | --- | --- | --- |
| A1 | Programming and software connection are a large share of integration cost for pick-and-place | Ask three integrators for a cost breakdown of a recent small cell | The share is under about 15% |
| A2 | A technician with basic scripting can write a kitting job | Time one, from a blank file, with only the manual page | It takes hours, or they give up |
| A3 | IT staff will accept "the robot is a filesystem" | Show five of them the 20-second clip and ask what they would do with it | Blank looks |
| A4 | File permissions are acceptable access control | Ask two quality leads | They need electronic signatures and versioned approvals first |
| A5 | Separated, rigid parts cover enough real kitting | Photograph ten real kitting benches | Most are loose bins |
| A6 | Buyers value running on a certified-capable OS | Ask buyers in regulated settings | They do not care |
| A7 | Arm makers want bundled deployment software | Ask two | They already have their own |

**The measurable ones for the hackathon** (targets, none measured yet):

| Claim | Evidence to collect | Target |
| --- | --- | --- |
| A non-roboticist can set up a job | Time a developer with no robotics background from a blank file to a working kitting script | Under 15 minutes |
| Jobs are short | Lines of script for each cookbook job | Under 10 |
| Orders come out right | Share of test orders whose tote matches its pick list, confirmed by camera | 95% |
| Changeover needs no reprogramming | Add a new part type and pack it with no C change | Yes |

If even one of these is measured before submission, it goes in the write-up with the method.

---

# 10. Why now

| Trend | Why it helps |
| --- | --- |
| Open-vocabulary vision models can name everyday objects without training | The tree can fill itself; no per-site model training |
| Low-cost arms are widely available | The hardware is no longer the barrier |
| Language models write shell fluently | An AI agent can use the tree with no integration |
| QNX 8.0 is free for non-commercial use | A project like this can exist outside a large company |
| QNX is promoting AI on a deterministic base | The sponsor's own direction |

---

# 11. Why QNX is the right fit

| Requirement | Why QNX | Alternative and its cost |
| --- | --- | --- |
| A user process that owns a path tree | Native: the resource manager | A user-space filesystem bridge on a general-purpose OS, with a kernel round trip per call |
| A 1 kHz loop beside slow vision on one machine | Priority scheduling built for it | A separate real-time controller box |
| Each part can crash alone | Processes by design | Careful engineering on a monolithic kernel |
| An urgent request overtakes a queued one | Priority inheritance over messages | Custom priority handling |
| Only the driver may touch the arm, enforced by the OS | Security policies restrict attach and connect | Convention |
| A path to regulated markets | QNX's safety-certified products and its place in medical and industrial devices | Starting from nothing |

**Stated carefully:** WorldFS is not certified and uses the free, non-certified SDP. The point is that the platform has a certification path; ours would be a long road from here.

---

# 12. What would make this defensible

| Asset | Why it is hard to copy |
| --- | --- |
| The semantics | Deciding what every file operation means physically, consistently, is most of the design work. A copy that gets `stat` or `rename` subtly wrong breaks real tools |
| The referee | Rules and physics checks accumulate site knowledge |
| Industry packs | Class tables, rules and connector scripts per sector |
| Tool compatibility | A tested list of programs that work unchanged |
| Being first with a standard layout | If `/world` becomes the expected shape, tools get written for it |

**Honest view:** the idea is simple to state, and a capable team could reimplement it. The moat, if any, is execution and ecosystem, not a secret.

---

# 13. Risks to the business case

| Risk | Why it might be true | Response |
| --- | --- | --- |
| Real kitting is loose parts in bins | Section 6.1's hard part | Start with trays and kits of separated parts; improve vision |
| Cycle time is too slow | A careful arm takes 8 to 10 s per move | Target jobs where flexibility beats speed |
| Buyers want a button, not a shell | Many operators are not technical | The file manager; spreadsheets; an AI agent on top |
| Safety certification is a wall | Collaborative operation needs assessed safety functions | Fenced cells first |
| Integrators resist | It reduces billable programming | Sell it as letting them serve smaller customers profitably |
| An arm maker ships something similar | It is a natural feature | Stay arm-neutral |
| Vision mislabels cause wrong picks | Models err | Verification by camera; rules on zones and owners, not only names |

---

# 14. The pitch, at three lengths

**One sentence.** WorldFS lets any business run a robot arm with the file tools it already has: orders are folders, permissions are real access control, and a short script replaces a robot programmer for pick-and-place work.

**Thirty seconds.** A robot arm is affordable; making it do your job is not. Integration is commonly quoted at several times the robot's price, and the people who can do it are scarce. WorldFS makes the physical workspace appear as a folder on a QNX computer. Move a file and the arm moves the part. Your order system's export becomes a packed tote with six lines of script. Access control is file permissions. Every action is logged. And because it runs on QNX, the control loop is never disturbed by the AI that names the objects, and one part can crash without stopping the rest.

**Two minutes.** Add: the three markets; the caveat that the cost figures cover the whole cell; what is simulated; what we would measure next; and the QNX licence alignment.

---

# 15. Mapping to the judging criterion

Criterion 3 asks for a credible case for a real problem in a market QNX serves, and why QNX fits.

| Part of the criterion | Where we answer | Evidence |
| --- | --- | --- |
| A real problem | Sections 1, 2 | Four sourced claims on cost; four on skills |
| A market QNX serves | Sections 5, 6 | Robotics and medical are named QNX markets; laboratory handling sits beside medical devices |
| A credible case | Sections 4, 9 | A job-by-job table; stated assumptions with tests |
| Why QNX fits | Section 11 | Six requirements, each tied to a QNX mechanism |
| Shown, not only told | `walkthrough.md` scene 5 | A CSV becoming a packed, checked, logged tote |

---

# 16. Words to use and to avoid

| Use | Avoid | Why |
| --- | --- | --- |
| "commonly quoted at several times the robot's price" | "costs 5x" | It is a rule of thumb from a vendor |
| "the software share of integration" | "eliminates integration cost" | We touch one share |
| "for pick-and-place of separate, rigid parts" | "for any task" | Scope |
| "a short script" | "no code" | A script is code |
| "we have not interviewed customers" | Silence on the point | Honesty |
| "options to test" | "our business model" | Nothing is tested |
| "a path to regulated markets" | "certified", "compliant" | Not true |
| "we found no prior system" | "first", "only" | Brief search |

---

# 17. Next steps after the hackathon

| Step | Why | Effort |
| --- | --- | --- |
| Measure the four claims in section 9 | Turn targets into evidence | Days |
| Ten conversations: three integrators, three small manufacturers, two labs, two arm makers | Test A1 to A7 | Weeks |
| Real hardware (P1-13) | A simulated arm convinces engineers, not buyers | Weeks |
| A second scene with loose parts in a tray | Find the perception limit | Weeks |
| The codelab | Reach QNX developers | Days |
| Talk to QNX about a commercial path | The licence question | A conversation |

---

# 17b. Six short stories

Illustrations, not case studies. Nobody in them is real. They exist so a reader can picture the product in use, and so the warehouse's lines have somewhere to come from.

## Story 1: the gearbox shop

A twelve-person shop assembles small gearboxes to order. Each order needs a kit of eight to fifteen parts. Today a person walks the shelves with a printed list. With WorldFS, the order system's nightly export lands in a folder; a ten-line script reads it and moves parts into one tote per order; the shift lead reads a report in the morning that says which orders are complete and which are short of what.

**What it shows:** orders as directories; a script instead of a programmer; the report.

## Story 2: the stability lab

A testing lab pulls samples from storage on fixed days. Only two named people may handle controlled samples. With WorldFS, controlled samples belong to a group; anyone else's request is refused with "Permission denied" and the refusal is in the log. The audit log is the record of who moved what, when.

**What it shows:** permissions as real access control; the audit trail. **Caveat:** a regulated lab would need validation and signed records well beyond a log file.

## Story 3: the spare-parts counter

A distributor ships forty small orders a day. Parts arrive on an inbox tray. A watcher script sorts each arrival to its shelf by name. A second script packs orders. When a part does not fit a tote, the script gets "No space left on device" and starts a second tote.

**What it shows:** events; error codes a script can act on.

## Story 4: the integrator

An integrator with six engineers turns down small jobs because each needs custom code. With a WorldFS cell, a small job is a rules file, a class table and a connector script. They take jobs they used to refuse.

**What it shows:** the channel argument. **Assumption A1 and A7 apply.**

## Story 5: the night shift

Nobody technical works nights. The operator drags a folder in the file manager to re-route a part. When something is refused, the message says why in a sentence, and the supervisor reads the same sentence in the morning.

**What it shows:** the file manager; reasons in plain words.

## Story 6: the assistant

A site uses an AI assistant for stock questions. Someone asks it to tidy the bench. It reads the tree, writes five commands, and one is refused because the solvent belongs to supervisors. It says so and stops. Nobody wrote a robot integration for the assistant; it already knew how to use files.

**What it shows:** an agent held to the same rules as a person.

---

# 17c. A cost worksheet a buyer could fill in

We give no numbers. This is the shape of the comparison a buyer would make, so that the pitch asks the right questions.

| Line | Traditional cell | WorldFS cell | Notes |
| --- | --- | --- | --- |
| Arm | Same | Same | Not our concern |
| Gripper, fixtures, guarding | Same | Same | Not our concern |
| Safety assessment | Same | Same | Not reduced by us |
| Camera | Often none | One depth camera | An added cost |
| Controller computer | Vendor's | One QNX machine | Similar |
| Initial task programming | Integrator days | Staff hours (assumption A2) | **Where we claim a difference** |
| Connection to order or stock software | Custom interface | A script over an export | **Where we claim a difference** |
| Each product changeover | Integrator visit or trained programmer | A name and perhaps a rule line | **Where we claim a difference** |
| Access control and audit | Custom, if any | Included | **Where we claim a difference** |
| Operator training | Vendor course | Minutes | Assumption |
| Software licence | Vendor's | WorldFS plus QNX | An added cost |
| Cycle time | Tuned, fast | Careful, slower | **Against us** |

**How to use it in conversation:** ask the buyer to fill the left column from their last project. The four bold rows are the whole argument. If those rows are small for them, WorldFS is not for them.

---

# 17d. Objections and plain answers

| Objection | Answer | Honest weakness |
| --- | --- | --- |
| "A filesystem is a toy interface for a robot" | For free-form manipulation, yes. For moving named things between named places, it is exactly as expressive as the job | It does not cover assembly, insertion, or anything needing force control |
| "My operators do not use a shell" | They use a file manager, or a spreadsheet a script reads, or an assistant | The scripts still need someone to write them once |
| "What if the camera is wrong?" | The command only succeeds after the camera confirms the result; rules use zones and owners, not only names | A wrong name on an uncontrolled part can still cause a wrong pick |
| "Is it safe around people?" | The walkthrough is simulated and uncertified. A real cell would be fenced or use assessed safety functions | A long road |
| "Why not do this on a general-purpose OS?" | You can mount a user-space filesystem there. You do not get the control loop, fault isolation and priority behaviour on the same machine | A determined team could get close with a separate real-time controller |
| "It is slow" | It is careful. It suits jobs where changing the job often matters more than seconds per pick | True for high-volume lines |
| "What stops a vendor copying it?" | Nothing secret. Semantics, tool compatibility and industry packs take time | Section 12 |
| "Who supports it?" | Today, nobody; it is a hackathon project | True |

---

# 17e. A fifteen-minute interview script

For the ten conversations in section 17. Listen more than talk; do not pitch until question 7.

1. Tell me about the last time you changed what a robot (or a manual station) does. How long did it take, and who did it?
2. What did that change cost, roughly, and where did most of it go?
3. How does the station know what to do today? Where does that information come from?
4. Who is allowed to handle which items? How is that enforced?
5. If something goes wrong, how do you find out what happened?
6. Who on your staff writes scripts or spreadsheets with formulas?
7. (Show the 20-second clip.) What would you do with this?
8. What would stop you using it?
9. Who else would need to agree?
10. What would it need to do before you would try it on one bench?

**Record:** exact words for questions 7 and 8. Those are the test of assumptions A2 to A4.

---

# 17f. Signals that would tell us to stop

A business case should say what would end it.

| Signal | Meaning |
| --- | --- |
| Integrators say programming is a small line on their invoices | The cost we attack is not where the money is |
| Technicians cannot write the kitting script from the manual page | The core promise fails |
| Every real bench photographed is loose parts in bins | Our perception limit excludes the market |
| Quality leads reject file permissions outright | The lab market is closed without much more work |
| Arm makers already ship an equivalent | No channel |

Two or more of these, after ten conversations, means WorldFS stays a good walkthrough and a good codelab, which is still a fine outcome for a hackathon project.

---

# 18. Instructions for AI agents

- Do not add a number to this file without a link to where it came from.
- Do not state a market size, a price or a saving.
- Keep the "whole cell" caveat next to any integration-cost figure, here and in any text derived from this file.
- When writing public text from this file, use section 16.
- If a source link stops working or says something different, tell the user and update the row.
- Vendor articles and surveys are labelled as such. Do not present them as independent research.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | The product this case is for |
| `walkthrough.md` | Scene 5, where the case is shown |
| `submission.md` | The public text built from this |
| `features.md` | W1 to W6, the business workflow features |
| `competition-rules.md` | Criterion 3 |
| `constraints.md` | Honesty rules for public text |
| `user-testing.md` | The test for assumption A2 |
