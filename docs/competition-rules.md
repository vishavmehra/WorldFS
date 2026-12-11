# WorldFS — Competition Rules Digest

| Field | Value |
| --- | --- |
| Document | `docs/competition-rules.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Digest written 2026-12-08 from pages read on 2026-12-07. **Not a substitute for the official rules** |
| Owner / authority | The official pages win: `qnx.devpost.com`, `qnx.devpost.com/rules`, `qnx.devpost.com/updates`, `qnx.devpost.com/resources` |
| Edit policy | Change only after re-reading the official page. Note the date of the re-read in section 12 |
| Related | `submission.md`, `walkthrough.md`, `constraints.md`, `roadmap.md`, `checklist.md`, `assets.md` |

---

# 0. Purpose and authority

## 0.1 Why this document exists

Hackathons are lost on rules as often as on quality: a video four seconds too long, a private repository, a logo in a screenshot, a missing licence file. This digest puts every rule that affects us in one place, each with "what it means for us" and a date by which we comply.

## 0.2 What goes wrong without it

| Failure | Consequence |
| --- | --- |
| A rule nobody read | Disqualification, or a submission the judges cannot open |
| A rule everybody "remembers" differently | The video is cut to the wrong length |
| A rule that changed in an update post | We comply with last month's version |
| Criteria forgotten during design | A clever project that scores low |

## 0.3 Authority

- **The official pages are the only authority.** This file is a convenience.
- If this file and an official page disagree, the official page is right and this file must be fixed.
- Anything marked **VERIFY** has not been confirmed word for word and must be checked before submission.
- Agents must not answer a rules question from memory. Read this file; if it does not say, say "I don't know" and point to the official page.

---

# 1. Key dates

All official times are US Eastern. India Standard Time is 10.5 hours ahead of Eastern Standard Time in December.

| Event | Official time (Eastern) | India time (IST) | Our target |
| --- | --- | --- | --- |
| Submissions open | 2026-11-02 11:00 | 2026-11-02 21:30 | — |
| **Submissions close** | **2026-12-15 14:00** | **2026-12-16 00:30** | **2026-12-15 21:00 IST** |
| Judging period | 2027-01-15 to 2027-01-29, 10:00 to 17:00 | — | Be reachable |
| Community voting | Same window as judging | — | Share the short clip |
| Winners announced | On or around 2027-02-04 | — | — |

## 1.1 Our internal dates

| Date (IST) | Internal deadline |
| --- | --- |
| 2026-12-14 23:00 | Every warehouse scene rehearsed; timing measured |
| 2026-12-15 09:00 | Code freeze; commit tagged |
| 2026-12-15 16:00 | Video edited and checked |
| 2026-12-15 18:00 | Video uploaded; Devpost fields drafted |
| 2026-12-15 21:00 | Submitted |
| 2026-12-16 00:30 | Hard deadline |

**Why 21:00 and not midnight:** uploads fail, forms reject fields, and video processing takes time. Three and a half hours is the margin.

---

# 2. Eligibility

| Rule | What it means for us | Status |
| --- | --- | --- |
| Individuals aged 18 or over; teams of eligible individuals; organisations | The developer is an adult individual | ✅ |
| An individual may join more than one team and may also enter individually | No conflict | ✅ |
| Country and residency restrictions | **VERIFY** on the official rules page that residents of India are eligible. Devpost hackathons usually exclude a short list of countries; do not assume | ⏳ |
| Employees of the sponsor and related parties are normally excluded | Not applicable | ✅ |
| Team size limit | **VERIFY** the maximum if a teammate joins | ⏳ |
| Must register on Devpost for this hackathon | Confirm registration is done | ⏳ |

---

# 3. What must be built

| Rule | What it means for us |
| --- | --- |
| A working software project that runs on or targets **QNX 8.0** (QNX Everywhere) | Real SDP 8.0. Not 7.x. Not "QNX-like" |
| It must be either (1) an application, driver, library or component running on QNX 8.0 on any supported hardware **including QEMU**, or (2) a host tool that builds, tests, analyses or supports QNX 8.0 software | We are type (1): nine processes and two resource managers on QNX in QEMU |
| Targets can be QEMU or Raspberry Pi 5; no other hardware needed | QEMU x86_64 is a fully valid target |
| Pick exactly **one** category | Robotics & Medical |
| The project must be new, or if it existed before, significantly updated during the submission period | New. First commit must be inside the period, and it is (period opened 2026-11-02) |
| The project must function as shown in the video and described in the text | Tag the submitted commit; show nothing that is not in it |
| The project must install and run consistently on the platform it is meant for | `make start` from a clean clone; replay mode needs no key and no GPU |
| Third-party SDKs, APIs and data may be used if the entrant is authorised to use them under their terms | Licence ledger in `assets.md`; model terms in `datasets.md` |

## 3.1 The five categories

| Category | Description, in brief | Ours? |
| --- | --- | --- |
| Robotics & Medical | Systems where timing, safety or reliability is critical | **Yes** |
| Automotive & Mobility | Vehicle software | No |
| Low-level Software | Drivers, board support | No (though we write two resource managers) |
| Developer Tooling & Host Tools | Tools that support QNX development | No |
| Open-Source Contribution & Ports | Ports of existing software; must be a new repository | No |

**Why Robotics & Medical and not Low-level:** the product is a robot system. The resource managers are the means. A judge in the robotics category will weigh the whole; a judge in low-level would ask why there is a robot.

## 3.2 The warning in the organisers' update

An update post states that a repository that only mentions QNX in its README does not count, and that entries must point to the files, functions and output that demonstrate the QNX connection.

**What it means for us:** `qnx-evidence.md` at the repository root, mapping every QNX mechanism to a file and line, a command a judge can run, and a timestamp in the video. This is feature R5 and it is in the core slice.

---

# 4. Submission requirements

| Field or item | Requirement | Our plan | Status |
| --- | --- | --- | --- |
| Project name | — | WorldFS | ⏳ |
| Category | One of five | Robotics & Medical | ⏳ |
| Text description | Explains features and functionality | From `submission.md` | ⏳ |
| **Public code repository** | Public, with a detectable open-source licence | GitHub, MIT `LICENSE` at the root | ⏳ |
| **README** | Must state the QNX version, the target and the toolchain; build and run instructions | First screen of the README | ⏳ |
| **Walkthrough video** | Under three minutes; shows the project running on the intended device; uploaded publicly to YouTube, Vimeo, Facebook Video or Youku; link provided | 2:50; QNX in QEMU on screen; YouTube | ⏳ |
| Video content limits | No third-party trademarks; no copyrighted music or other material without permission | Unbranded scene; no brand names shown or spoken; no music or licensed music | ⏳ |
| Codelab URL | Optional; needed only for the Best Codelab bonus | P1; skip unless ready | ⏳ |
| Language | **VERIFY**: materials normally must be in English or include a translation | English | ⏳ |
| Testing access | If the project needs credentials to test, provide them | Not needed: replay mode | ✅ by design |

## 4.1 Video rules, restated as a checklist

- [ ] Total length under 3:00 (judges are not required to watch beyond three minutes).
- [ ] Shows the software actually running on QNX 8.0 in QEMU.
- [ ] Publicly viewable without logging in.
- [ ] Hosted on one of the four allowed platforms.
- [ ] No third-party logos or brand names visible or spoken.
- [ ] No music, or music we hold a licence for that covers public upload.
- [ ] Nothing shown that the submitted commit cannot do.

---

# 5. Judging

## 5.1 Stages

| Stage | What is judged | What it means for us |
| --- | --- | --- |
| Stage one | Pass or fail: does the project reasonably fit the theme and reasonably apply the required APIs or SDKs? | The QNX connection must be obvious in the first screen of the README and the first 30 seconds of the video |
| Stage two | Four equally weighted criteria | See below |

## 5.2 The four criteria (equal weight)

| # | Criterion | The rules' wording, in brief | Our evidence |
| --- | --- | --- | --- |
| 1 | **Technological implementation** | Quality of the build; effective, non-trivial use of QNX | Nine QNX processes; two resource managers; 1 kHz loop with measured timing; message passing with priority inheritance; security policy; High Availability Manager; kernel trace |
| 2 | **Design** | A complete, coherent product rather than a proof of concept | One mount; manual page; helper; modes; dry run; audit log; dashboard; order workflows; `make start` |
| 3 | **Potential impact** | A credible case for a real problem in a market QNX serves; why QNX is the right fit | Integration cost and skills evidence; three first markets; the order-packing scene |
| 4 | **Innovation and AI creativity** | A creative, non-obvious use of QNX | The resource manager mounting physical reality; AI that names the tree and drives it through shell |

## 5.3 Tie-breaks

Ties are broken by the higher score on the first criterion, then the next, and finally by the judges' vote.

**What it means for us:** technological implementation is the first tie-breaker. When in doubt, invest in the depth and honesty of the QNX work.

## 5.4 How judging may be done

The rules allow judging by expert panels, peer review, automated AI-driven analysis, or a mix.

**What it means for us:**

- The repository may be read by an automated tool. Clear structure, a truthful README and `qnx-evidence.md` help a machine reader as much as a human one.
- Do not pad the repository to impress a tool. An accurate one is safer.

## 5.5 Who the judges are

The listed judges are QNX staff, including leaders in middleware and tooling engineering, product management, open source, developer ecosystem, academic partnerships, developer relations and systems development.

**What it means for us:** they know QNX deeply. Invented APIs, loose timing claims and vague "real-time" language will be noticed. A resource manager used well will be appreciated.

---

# 6. Prizes

| Prize | Amount (USD) | Extras | Count |
| --- | --- | --- | --- |
| Grand Prize | 10,000 | A podcast episode; a conversation with the QNX chief executive | 1 |
| Category winner | 4,000 each | A conversation with a senior QNX executive | 5 |
| Category runner-up | 2,000 each | — | 5 |
| Honourable mention | 1,000 each | — | 3 |
| Bonus: Best Codelab / Tutorial | 3,500 | — | 1 |
| Bonus: Best Use of QNX-specific Technologies | 3,500 | — | 1 |
| Community Choice | Feature on the sponsor's blog and social channels; merchandise | — | 1 |

## 6.1 Stacking

A single project may win **one overall prize, one bonus prize and Community Choice**.

| Our realistic targets | Why |
| --- | --- |
| Category winner or Grand Prize | The main aim |
| Best Use of QNX-specific Technologies | The project is built on the resource manager framework |
| Community Choice | The `mv` clip is understandable in five seconds |

Maximum cash for one project: 10,000 + 3,500 = **13,500**.

## 6.2 Prize practicalities

**VERIFY** on the official page: tax forms, payment method and timing, and how a prize is split in a team. Prizes are normally paid to the submitting entrant; tax is the winner's responsibility.

---

# 7. Organiser guidance mapped to our design

| Guidance (from the hackathon pages and QNX blog posts) | Our response |
| --- | --- |
| "Point to the files and functions that show the QNX connection" | `qnx-evidence.md` (R5) |
| QEMU is a first-class target | The whole walkthrough runs there |
| QNX is promoting "physical AI": AI on top of a deterministic real-time base | Slow AI and a 1 kHz loop on one machine is exactly this story |
| Past QNX hackathon judges praised completeness and documentation | `make start`, manual page, this documentation pack |
| Past judges praised product and commercial thinking | `business-case.md`; the order scene |
| Past judges praised real use of thread priorities and QNX interfaces | `prio.h`; priority inheritance shown in a trace (A11) |
| QNX lists validated ports (for example ONNX Runtime, OpenCV) | P1 on-target vision uses them |

---

# 8. After the deadline

| Question | Answer |
| --- | --- |
| May the repository change between the deadline and judging? | **Unknown (U-11). VERIFY.** Many Devpost hackathons freeze submissions at the deadline and allow no changes; some allow bug fixes |
| What we do until verified | Treat the tagged commit as final. Any later work happens on a separate branch and does not alter what the submission links to |
| May the video be replaced? | Assume no |
| Must the project stay available? | Keep the repository public and the video up through winner announcement at least |

---

# 9. Intellectual property and publicity

| Topic | Rule, in brief | For us |
| --- | --- | --- |
| Ownership | Entrants keep ownership of their submissions | We keep WorldFS |
| Licence to the sponsor | The sponsor receives a non-exclusive licence to use submissions for judging and, typically, promotion. **VERIFY** the exact scope | Acceptable |
| Open source | The repository must carry an open-source licence | MIT |
| Third-party material | Must be used within its licence | Ledger in `assets.md` |
| Originality | The work must be the entrant's own | It is; AI assistance is disclosed in "How we built it" |
| QNX licence | QNX Everywhere is free for **non-commercial** use | The hackathon entry is non-commercial. A commercial product would need a commercial QNX licence; we say so in the business case |

---

# 10. Compliance checklist with dates

| # | Item | By (IST) | Owner | Status |
| --- | --- | --- | --- | --- |
| 1 | Eligibility for residents of India confirmed on the official rules page | 2026-12-09 | User | ⏳ |
| 2 | Registered for this hackathon on Devpost | 2026-12-09 | User | ⏳ |
| 3 | Public repository created; first commit inside the period | 2026-12-09 | User | ⏳ |
| 4 | `LICENSE` (MIT) at the root; the host shows it as detected | 2026-12-09 | Haiku | ⏳ |
| 5 | README states QNX SDP 8.0, QEMU x86_64, `qcc` | 2026-12-14 | Haiku | ⏳ |
| 6 | README has build and run steps that work from a clean clone | 2026-12-14 | Sonnet | ⏳ |
| 7 | `qnx-evidence.md` complete and accurate | 2026-12-14 | Haiku + user | ⏳ |
| 8 | Licence ledger complete for every third-party asset and model | 2026-12-14 | User | ⏳ |
| 9 | Every scene object and the arm checked for logos | 2026-12-14 | User | ⏳ |
| 10 | Video under 3:00 | 2026-12-15 16:00 | User | ⏳ |
| 11 | Video shows QNX in QEMU; caption present | 2026-12-15 16:00 | User | ⏳ |
| 12 | No trademarks, no unlicensed music | 2026-12-15 16:00 | User | ⏳ |
| 13 | Video public on an allowed platform | 2026-12-15 18:00 | User | ⏳ |
| 14 | Category set to Robotics & Medical | 2026-12-15 20:00 | User | ⏳ |
| 15 | Description matches what the commit does | 2026-12-15 20:00 | Opus review | ⏳ |
| 16 | Submitted commit tagged; tag pushed | 2026-12-15 09:00 | User | ⏳ |
| 17 | Submission page checked after submitting: video plays, links open in a private window | 2026-12-15 21:00 | User | ⏳ |
| 18 | Post-deadline change rule verified (U-11) | 2026-12-14 | User | ⏳ |

---

# 11. Self-scoring rubric

Score ourselves honestly before submitting. 1 is weak, 5 is strong. A 3 or below on any row is a reason to act.

| Criterion | Question | 1 | 3 | 5 | Our score |
| --- | --- | --- | --- | --- | --- |
| Technological implementation | Is the QNX use deep and does it work? | QNX is only the host OS | One real QNX mechanism | Several, each pointed to, with measurements | — |
| Technological implementation | Does a clean clone run? | No | With manual steps | One command | — |
| Design | Does it feel finished? | A script | Works with rough edges | Docs, errors, helper, modes | — |
| Potential impact | Is the problem real and is QNX the right fit? | Asserted | Plausible | Evidenced with sources and shown in the walkthrough | — |
| Innovation and AI | Is it non-obvious? | A known pattern | A twist | A judge says "I hadn't thought of that" | — |
| Honesty | Would every claim survive a judge rerunning it? | No | Mostly | Yes | — |

Fill the last column on 2026-12-14.

---

# 12. Disqualification traps

| Trap | How we avoid it |
| --- | --- |
| Video over three minutes | Target 2:50; check the final export |
| Private or missing repository | Open the link in a private window |
| No licence, or a licence the host does not detect | Standard `LICENSE` file, unmodified MIT text |
| README does not name the QNX version, target and toolchain | Put them in the first ten lines |
| Trademark in the video | Unbranded scene; generic words; review every frame |
| Unlicensed music | No music |
| The video shows something the repo cannot do | Record from the tagged commit; no spliced takes |
| Late submission | 21:00 IST target |
| Wrong category or none | Checked on the form |
| Project not on QNX 8.0 | SDP 8.0; version printed in the README and visible in the video's boot |
| An existing project presented as new | Not applicable |
| Ineligible entrant | Verify eligibility on day one |
| Third-party asset outside its licence | Ledger |
| Changing the submission after the deadline against the rules | Freeze until U-11 is answered |

---

# 13. Rules to design traceability

| Rule or criterion | Where our design answers it | Feature IDs |
| --- | --- | --- |
| Runs on QNX 8.0 | All of `qnx/` | B1, B8, B9 |
| Non-trivial QNX use | Resource managers, message passing, pulses, policy, HAM, trace | B1, B8, A1, A11, N10, R1, R3 |
| Complete product | Helper, modes, docs, walkthrough command | C2, C4, C5, N8, A4 |
| Real problem, QNX market | Business workflows | W1 to W6, N1, N6 |
| Creative use and AI | The tree; naming; agent | B3, B13, M4 |
| Installs and runs consistently | Replay mode; `make start` | R6, C4 |
| Points to the QNX connection | Evidence file | R5 |
| Video shows it running | The walkthrough script | `walkthrough.md` |

---

# 14. Frequently asked questions

| Question | Answer |
| --- | --- |
| Is QEMU really acceptable, or is hardware preferred? | The hackathon page states QEMU is a valid target and no other hardware is needed |
| Can the vision models run off QNX? | The rule is that the project runs on or targets QNX 8.0. Our product's nine processes do. We state plainly that large models run off-target |
| Can we use hosted AI APIs? | Yes, within their terms. The repo must still run consistently, which is why replay mode exists |
| Is AI-assisted coding allowed? | Nothing in the pages read forbids it, and the fourth criterion names AI creativity. **VERIFY** if the rules say anything specific; disclose it in the write-up regardless |
| Can one project enter two categories? | No. One category |
| Can we win a category and a bonus? | Yes: one overall, one bonus, and Community Choice |
| Can we submit the codelab later? | Assume it must be in by the deadline |
| What if a judge cannot run it? | Replay mode and `make start` exist for this. Also the video stands alone |
| Do we need a Raspberry Pi 5? | No |

---

# 15. Open questions to verify on the official pages

| ID | Question | Page | Status |
| --- | --- | --- | --- |
| V-1 | Are residents of India eligible? | Rules, eligibility | ⏳ |
| V-2 | Maximum team size | Rules | ⏳ |
| V-3 | May the repository or video change after the deadline? (U-11) | Rules | ⏳ |
| V-4 | Exact wording of the sponsor's licence to submissions | Rules | ⏳ |
| V-5 | Must the video be "public" or is "unlisted" acceptable? | Rules | ⏳ |
| V-6 | Language requirement | Rules | ⏳ |
| V-7 | Any statement on AI-generated code | Rules, FAQ | ⏳ |
| V-8 | Whether the codelab must be submitted by the same deadline | Rules | ⏳ |
| V-9 | Prize payment and tax process for winners in India | Rules | ⏳ |
| V-10 | Any new update post since 2026-12-07 | Updates | ⏳ |

---

# 16. Verification log

| Date | Page re-read | By | Changes made to this file |
| --- | --- | --- | --- |
| 2026-12-07 | Overview, rules, resources, updates | Opus | First digest (from summaries, not word for word) |

Template:

```
| YYYY-MM-DD | <pages> | <who> | <what changed here> |
```

---

# 16b. What a judge will probably do, in order

A guess at a judge's path, so each step lands well. Fifteen minutes at most.

| Minute | Judge does | What must be true |
| --- | --- | --- |
| 0 to 3 | Watches the video | The idea is clear in 10 s; an object moves by 0:42; QNX is visibly the platform |
| 3 to 4 | Reads the Devpost description's first paragraph | It says what, for whom, and why QNX, in plain words |
| 4 to 5 | Opens the repository | The README's first screen states QNX SDP 8.0, QEMU x86_64, `qcc`, and shows the one-command start |
| 5 to 7 | Looks for the QNX connection | `qnx-evidence.md` is linked from the README's first screen |
| 7 to 9 | Opens two or three files from the evidence table | The file and line exist; the code is readable; no invented API |
| 9 to 11 | Skims the folder structure | `qnx/` holds C for nine processes; `host/` is clearly the stand-in world |
| 11 to 13 | Looks for numbers | `results/` has timing, scene and move results with the command that made them |
| 13 to 15 | Maybe runs it | `make start` works in replay mode with no key and no GPU |

An automated reader, if used, will mostly see the README, the file tree and the code. The same things help it.

---

# 16c. The README's required opening block

The first ten lines of the README. Fill the brackets from measurement; remove any line that is not yet true.

```
# WorldFS — the physical world as a QNX filesystem

Type `mv /world/shelf/gear /world/orders/1042/` and a robot arm moves the real part.

| | |
|---|---|
| QNX version | QNX SDP 8.0 (QNX Everywhere) |
| Target      | QEMU x86_64 (`mkqnximage`). Builds for aarch64le |
| Toolchain   | `qcc` from SDP 8.0, GNU make |
| Category    | Robotics & Medical |
| Run it      | `make start` (replay mode: no API key, no GPU) |
| QNX usage   | See [qnx-evidence.md](qnx-evidence.md): every QNX mechanism, with file and line |
| Honest scope| Simulated arm and scene. Timing measured in QEMU. Not safety-certified |
```

---

# 16d. Devpost form field map

Where each field's content comes from. Exact field names on the form may differ; **VERIFY** when filling it in.

| Field | Source | Notes |
| --- | --- | --- |
| Project name | — | WorldFS |
| Tagline / elevator pitch | `submission.md` | Under the form's character limit |
| About: inspiration | `submission.md` | |
| About: what it does | `submission.md`, from `design-doc.md` 1 and 2 | |
| About: how we built it | `submission.md`, from `models.md` 9 and `architecture.md` | Disclose AI assistance |
| About: challenges | `submission.md`, from `bugs.md` | Real ones only |
| About: accomplishments | `submission.md`, from `results/` | Measured numbers |
| About: what we learned | `submission.md` | |
| About: what's next | `submission.md`, from `roadmap.md` 2.4 | |
| Built with | — | QNX SDP 8.0, C, Python, MuJoCo (text only; fine on Devpost, not in the video) |
| Category | — | Robotics & Medical |
| Repository link | — | Public |
| Video link | — | Public |
| Codelab link | — | Leave empty unless ready |
| Image gallery | `submission.md` screenshots list | No logos |
| Team | — | As registered |

---

# 16e. The video script against the rules

| Scene | Rule at risk | Check |
| --- | --- | --- |
| 1 Title | Trademarks | Only "WorldFS" and "QNX" appear |
| 2 Listing | Shows it running | Real terminal on QNX |
| 3 First move | Matches the repo | From the tagged commit; not spliced |
| 4 Refusals | Matches the repo | Each refusal is a real return value |
| 5 Order script | Trademarks | The CSV has no real company names |
| 6 File manager | Trademarks | The desktop shows no third-party logos; crop if needed |
| 7 Agent | Trademarks | No model name on screen or spoken |
| 8 Crash | Honest claims | Numbers read out match `results/`; "in QEMU" said |
| 9 Close | Trademarks; claims | The mechanism list is QNX's own; the cost statement is sourced in the write-up |
| All | Length | Under 3:00 |
| All | Music | None, or licensed |

---

# 16f. Time-zone table for the deadline

| Place | Local deadline |
| --- | --- |
| US Eastern (official) | 2026-12-15 14:00 |
| UTC | 2026-12-15 19:00 |
| India (IST) | 2026-12-16 00:30 |
| Our target (IST) | 2026-12-15 21:00 |
| Our target (UTC) | 2026-12-15 15:30 |

Eastern Standard Time is UTC−5 in December. India is UTC+5:30. The difference is 10 hours 30 minutes.

---

# 16g. Worked example: settling a compliance doubt

**Doubt.** On 2026-12-14 someone asks: "Can we say 'powered by' a named vision model in the video? It would impress."

**Step 1: find the rule.** Section 4: no third-party trademarks in the video.
**Step 2: is the thing a trademark?** A commercial model's name is very likely a mark.
**Step 3: is there a way to get the benefit without the risk?** Yes: say "a vision-language model" in the video; name and credit it in the README and the Devpost text, where naming tools is normal.
**Step 4: decide.** Generic words in the video. Named credit in text.
**Step 5: record.** One line in `decisions.md` if it was a close call.

The pattern for every doubt: rule, fact, safer alternative, decision, record. When still unsure, take the safer reading; nobody loses a hackathon for being too careful about a logo.

---

# 17. Instructions for AI agents

- Never answer a rules question from memory. Use this file; if it is silent or marked VERIFY, say so.
- Never edit this file without having re-read the official page in the same session. Log the re-read in section 16.
- If a design choice conflicts with a rule here, stop and use the conflict template in `constraints.md`.
- When writing public text, check sections 4.1 and 12.
- Do not submit, upload or publish anything. The user does that.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `submission.md` | The Devpost text and final package |
| `walkthrough.md` | The video that must obey section 4 |
| `constraints.md` | The honesty rules for public text |
| `assets.md` | The licence ledger |
| `roadmap.md` | The dates |
| `checklist.md` | Pre-launch verification |
| `business-case.md` | The evidence for criterion 3 |
