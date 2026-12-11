# data/cache

These files are the answers the coprocessor gives in `replay` mode.

**They are hand-written stubs, not model output.** No model produced them. Each file says so with
`"stub": true`, and `_meta.model` reads "none: hand-written stub". The confidence values in
`labels.json` are invented stand-ins. Masses come from `docs/assets.md` where it gives one,
otherwise they are `null`.

**The colour words in `labels.json` are PLACEHOLDERS.** They are the 11-word vocabulary of decision
D-72 (black white grey red orange yellow green blue purple pink brown). Each key's word is what
`color_name_rgb` (`qnx/eyes/color.c`, lane L3) gives the object's *nominal* `rgba` in
`host/plant/scene.py`; `tests/unit/test_color_warehouse_materials.c` runs every material through it.
Nobody has yet checked which word the camera side gives each *rendered* object, and light and
shading move a colour. Until an integration run confirms the word for each object, a stub key can
miss and the reply is `NONE` (the object keeps its generic name). The run must record the words it
sees and fix the keys here.

| Object (shape) | Key in `labels.json` | rgba, and the word `color_name_rgb` gives it |
| --- | --- | --- |
| gear (cylinder) | `cylinder grey` | 0.55 0.57 0.60: grey |
| bracket (box) | `box grey` | 0.75 0.77 0.80: grey (light grey, not white) |
| sensor-box (box) | `box green` | 0.15 0.55 0.35: green |
| oil-bottle (cylinder) | `cylinder yellow` | 0.90 0.80 0.30: yellow |
| vial (cylinder) | `cylinder blue` | 0.30 0.55 0.95: blue |
| solvent (cylinder) | `cylinder orange` | 0.90 0.60 0.10: orange (the white band is a thin ring, not the body) |
| motor (box) | `box black` | body 0.10 0.10 0.10: black; drum 0.25 0.25 0.28: grey. The object's mean is black only while the drum is under about 44% of its pixels (about 40% from above) |
| ball-bearing (sphere) | `sphere grey` | 0.30 0.31 0.33: grey (dark grey, not black) |
| apple (sphere) | `sphere red` | 0.80 0.10 0.10: red |
| tote (box) | `box blue` | 0.20 0.35 0.75: blue |

Known weak spots, for the integration run: the motor's mean sits close to the black/grey line, and
if it reads grey its key becomes the bracket's `box grey`. The ball-bearing reads black if the render
is dimmer than about 0.55 of the nominal colour. The `bin` place (0.22 0.22 0.25) reads grey and the
`inbox` place (0.90 0.50 0.20) reads orange, so a place sent for labelling would be called `bracket`
or get no answer; places are not meant to be labelled.

Keys are unique per shape and colour. `tests/unit/test_coproc_proto.c` holds the exact request and
reply line for each row, and `tests/py/test_coproc_replay.py` sends those requests to the server, so
the C side and this cache cannot drift apart unnoticed.

| File | Prompt | Key | Value |
| --- | --- | --- | --- |
| `labels.json` | RP-1 and RP-2 | `"<class> <color>"` (from the `LABEL` request line), or the sha256 of the crop | `label`, `conf`, `fragile`, `mass_kg` |
| `agent.json` | RP-3 | the request sentence, lower-case | `cmds` (a list) or `cannot` (a reason) |

A stub has no crop to hash, so it is keyed on the class and colour the request line carries. A
real recording is keyed on the sha256 of the crop (`docs/assets.md` 4.4) and wins over a stub key.

Rules the server enforces when it starts, so a bad file stops it instead of giving a bad answer:

- `"v"` is 1, and `"stub"` is present.
- `_meta.prompt_version` is a whole number from 1 up to the version in `host/coproc/prompts.py`
  (rule R-7). An older one is read, with one line on stderr; a newer one stops the server.
- Every label is a plain noun (`a-z` and hyphens, at most `WFS_LABEL_MAX` characters).
- Every command is one of the four whitelisted forms of `docs/prompts.md` 1.3, at most
  `WFS_ASK_MAX_CMDS` of them.

When real answers are recorded, they replace these files with `"stub": false`.
