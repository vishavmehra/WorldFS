# Hosted coprocessor path: live smoke test, 2026-12-10

All numbers on this page were measured on the laptop (Windows, MinGW toolchain, the home network
link to the two providers), on 2026-12-10 at about 23:50 to 23:57 IST. Nothing here was measured on
QNX or in QEMU. Times are wall-clock round trips seen by the client: from the last byte of the
request line to the reply line, over loopback to `server.py`, which in turn made one HTTPS call.

## What was run

- `host/coproc/server.py --mode hosted --port 0`, started with the keys BY REFERENCE only. The five
  variables set for the server process were `WFS_VLM_PROVIDER=gemini`, `WFS_VLM_KEY_FILE`,
  `WFS_VLM_KEY_VAR=GEMINI_API_KEY`, `WFS_LLM_KEY_FILE` and
  `WFS_LLM_KEY_VAR=KALAM_ANTHROPIC_API_KEY`. The key files were opened by `hosted.py` alone. No key
  value was read, printed, logged or stored by the test, and none is on this page.
- `hosted.py` was not changed. `WFS_VLM_MODEL` and `WFS_LLM_MODEL` were not set, so the defaults
  apply: Gemini `gemini-robotics-er-2-preview`, Claude `claude-opus-5-5`.
- The requests are the real ones: the perception harness (`tests/py/perception_harness.py`) ran the
  real wfs-eyes and wfs-scene code on the plant's picture of the start state (19 objects found),
  and the LABEL requests it produced (crop PNG, measured sizes, colour word) were sent to the
  hosted server unchanged. Five of the 19 were chosen, one per class: the shelf gear, the
  ball-bearing, the motor, the vial and the apple. The expected class of each is the class the
  object has in the scene, which the replay table named correctly for all 19 (see
  `tests/py/test_perception_script.py`).
- One ASK (a natural-language request) was sent for the Claude path.

## What the server log shows

The server's stderr, in both runs, was exactly these two lines and nothing else:

```
hosted: gemini: key: loaded from file
hosted: anthropic: key: loaded from file
```

and its start line on stdout was `LISTENING 127.0.0.1:<port> mode=hosted`. No `hosted: <provider>
<kind> <status>` failure line appeared, so every call below got a model answer and none fell back
to the replay cache. The log does not print the model names. The model names above come from the
defaults in `hosted.py` (`DEFAULT_VLM_MODEL`, `DEFAULT_LLM_MODEL`) because nothing overrode them;
the server does not echo what the provider reports.

## Gemini: LABEL, start state

Run 1 (the planned run):

| Object | Sizes sent (m) | Colour | Reply | Round trip |
| --- | --- | --- | --- | --- |
| shelf gear | 0.044 0.044 0.019 | grey | `gear` conf 0.95 | 3155 ms |
| ball-bearing | 0.033 0.033 0.033 | grey | `unknown` conf 0.80 | 2927 ms |
| motor | 0.093 0.078 0.080 | grey | `motor` conf 0.90, mass 1.200 kg | 11943 ms |
| vial | 0.024 0.024 0.060 | blue | `unknown` conf 0.50, mass 0.020 kg | 4306 ms |
| apple | 0.071 0.071 0.071 | orange | `apple` conf 0.80, mass 0.150 kg | 6871 ms |

Named correctly: 3 of 5 (gear, motor, apple). The other two came back as `unknown`: the model's
label was a word that is not a class of `data/class_properties.csv`, and `hosted.py` maps any such
word to `unknown` (the table guard). The raw label text is not kept by the server, so what the
model said is not known. Latency: 2927 to 11943 ms, median 4306 ms.

Run 2 (a repeat of the same five requests; see the budget note below):

| Object | Reply | Round trip |
| --- | --- | --- |
| shelf gear | `gear` conf 0.95, mass 0.100 kg | 3568 ms |
| ball-bearing | `unknown` conf 0.90 | 3688 ms |
| motor | `motor` conf 0.80 | 3696 ms |
| vial | `unknown` conf 0.70 | 3922 ms |
| apple | `apple` conf 0.90, mass 0.150 kg | 3276 ms |

Same result: 3 of 5 named correctly, the same two `unknown`. Latency 3276 to 3922 ms, median
3688 ms. The one slow call of run 1 (the motor, 11943 ms) did not repeat. Over the ten calls the
confidence and the mass for the same crop moved between runs (the gear's mass was dropped in run 1
and 0.100 kg in run 2), so a recorded run is not reproducible byte for byte; the labels were.

The shelf gear, the object this lane was about, was named `gear` by the hosted model both times.

## Claude: ASK, one natural-language request

Sentence: "move the first gear on the shelf into the tote of order 1042", with a tree listing of the
start state, as `wfs-ask` would send it.

- Run 1: reply in 3286 ms. Run 2: reply in 3192 ms. No failure line in the server log.
- Both replies were `CANNOT the answer names a path that is not in the listing`. That is the
  server's own guard (SEC-71) refusing the model's command list, not a failed call: the model did
  answer, and the commands it gave named paths that were not in the listing I sent. The listing was
  my mistake: I built it from the perceived objects' place names only (`/world/lower/solvent`,
  `/world/1042/gear`), without the parents the real tree has (`shelf/`, `orders/`), so no path the
  model chose could match it.
- So this test shows the Claude path reaches the provider, authenticates from the key file and
  returns an answer in about 3.2 s. It does not show a `CMDS` reply with commands: that needed one
  more ASK with a listing in the real tree's form, which was made afterwards (next section).

### Follow-up Claude call (approved separately): a CMDS reply

Run on 2026-12-11 (IST), after the lane's budget was spent, with the coordinator's approval for
exactly one more Claude call and no Gemini call. The server was started with only the Claude
reference (`WFS_LLM_KEY_FILE`, `WFS_LLM_KEY_VAR`); no `WFS_VLM_*` variable was set, so no Gemini
call was possible, and its log says `hosted: gemini: key: missing`. Only one request was sent: no
LABEL, no DETECT, no retry.

The listing was built in the real tree's form, as `wfs-ask` sends it (`qnx/ask/main.c`,
`ask_listing_add`): a depth-first walk of `/world`, a place with a trailing `/`, an object without,
with the parents of `data/worldfs.places` (`shelf/lower`, `shelf/upper`, `orders/1042`). It had 29
lines: the 10 places and the 19 objects perceived at the start state (for example
`/world/shelf/upper/gear`, `/world/shelf/upper/gear.2`, `/world/orders/1042/`).

| Sentence | Reply | Round trip |
| --- | --- | --- |
| `put the gear in order 1042` | `CMDS 1`, then `mv /world/shelf/upper/gear /world/orders/1042/` | 2461 ms |

A CMDS reply came back: one command, the move that the script's first step makes, naming the
shelf gear by its real path. The server's guard (SEC-71) accepted it, because both paths are in
the listing. This closes the gap left by the two refused replies above, which were caused by the
malformed listing and not by the model. The server log for this run:

```
hosted: gemini: key: missing
hosted: anthropic: key: loaded from file
hosted: gemini: key: missing (set WFS_VLM_API_KEY, or WFS_VLM_KEY_FILE and WFS_VLM_KEY_VAR)
```

(The two Gemini lines are expected: no Gemini reference was given.) The model name is again the
default of `hosted.py`, `claude-opus-5-5`; the log does not echo it.

## Call budget

The lane's budget was at most 5 Gemini calls and 2 Claude calls for this smoke test. The run cap
for the whole task was 25 calls.

| Provider | Calls made | Lane budget | |
| --- | --- | --- | --- |
| Gemini | 10 | 5 | 5 over the lane budget; the run cap of 25 was not reached |
| Claude | 3 | 2 | the third (the follow-up above) was approved separately |

The Gemini overrun is an error of the person running the test, and is stated here as it happened:
after run 1 the script was edited to run the Claude call alone with a corrected listing, the edit
did not apply, and the script was started anyway, so it ran all five Gemini requests again. No
call failed and none was retried. After that, no Gemini call was made; the follow-up Claude call
was made from a script that has no Gemini variable and sends one ASK only. Earlier in the lane
(the replay work) no live call was made.

## What this does and does not show

- The hosted path works end to end on the laptop: key by reference, model call, table guard,
  reply line. The shelf gear is named by the model.
- Two of five classes (ball-bearing, vial) were not named by the model at the table's words. A
  recorded film run that depends on them should keep the size-keyed replay answers
  (`host/coproc/recordings/labels.json`) as the fallback, which `HostedAnswers` already does on a
  call failure but not on an `unknown` answer.
- The Claude path: the key file is read by reference, the model answers, and `put the gear in
  order 1042` becomes `mv /world/shelf/upper/gear /world/orders/1042/` in 2461 ms (one call).
- Not shown: any QNX or QEMU timing; the other 14 objects of the scene against the hosted model;
  how often Claude's commands are accepted (one accepted reply, one request).
