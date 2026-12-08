# data/cache

These files are the answers the coprocessor gives in `replay` mode.

**They are hand-written stubs, not model output.** No model produced them. Each file says so with
`"stub": true`, and `_meta.model` reads "none: hand-written stub". The confidence values and the
colour words in `labels.json` are invented placeholders. Masses come from `docs/assets.md` where it
gives one, otherwise they are `null`.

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
