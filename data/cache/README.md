# data/cache

These files are the answers the coprocessor gives in `replay` mode.

**They are hand-written stubs, not model output.** No model produced them. Each file says so with
`"stub": true`, and `_meta.model` reads "none: hand-written stub". The confidence values in
`labels.json` are invented placeholders. Masses come from `docs/assets.md` where it gives one,
otherwise they are `null`.

**The colour words in `labels.json` are PLACEHOLDERS.** They are the 11-word vocabulary of decision
D-72 (black white grey red orange yellow green blue purple pink brown), picked by eye from each
object's `rgba` in `host/plant/scene.py`. Nobody has yet checked which word the camera side
(`color_name_rgb`, lane L3) gives each *rendered* object, and light and shading move a colour. Until
an integration run confirms the word for each object, a stub key can miss and the reply is `NONE`
(the object keeps its generic name). The run must record the words it sees and fix the keys here.

| Object (shape) | Key in `labels.json` | rgba the word was chosen from |
| --- | --- | --- |
| gear (cylinder) | `cylinder grey` | 0.55 0.57 0.60 |
| bracket (box) | `box grey` | 0.75 0.77 0.80, light grey; grey rather than white |
| sensor-box (box) | `box green` | 0.15 0.55 0.35 |
| oil-bottle (cylinder) | `cylinder yellow` | 0.90 0.80 0.30 |
| vial (cylinder) | `cylinder blue` | 0.30 0.55 0.95 |
| solvent (cylinder) | `cylinder orange` | 0.90 0.60 0.10 (the white band is not the body) |
| motor (box) | `box black` | 0.10 0.10 0.10 and 0.25 0.25 0.28 |
| ball-bearing (sphere) | `sphere grey` | 0.30 0.31 0.33, dark grey; grey rather than black |
| apple (sphere) | `sphere red` | 0.80 0.10 0.10 |
| tote (box) | `box blue` | 0.20 0.35 0.75 |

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
- `_meta.prompt_version` equals the version in `host/coproc/prompts.py` (rule R-7).
- Every label is a plain noun (`a-z` and hyphens, at most `WFS_LABEL_MAX` characters).
- Every command is one of the four whitelisted forms of `docs/prompts.md` 1.3, at most
  `WFS_ASK_MAX_CMDS` of them.

When real answers are recorded, they replace these files with `"stub": false`.
