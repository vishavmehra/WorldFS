# Credits: meshes made from Google Scanned Objects

Two meshes in this folder are derived from 3D scans in the **Google Scanned Objects** dataset
(Google Research; Downs et al., ICRA 2022, arXiv:2204.11918), taken from the MuJoCo conversion at
<https://github.com/kevinzakka/mujoco_scanned_objects>. The conversion's README states that its
assets (meshes and textures) are licensed **CC BY 4.0** (<https://creativecommons.org/licenses/by/4.0/>)
and its MJCF files MIT. The paper says the dataset is released under a Creative Commons licence;
the per-model page at Google's model hosting was not separately checked (VERIFY before the final
submission if a judge asks). The conversion states it is not affiliated with Google Research.

Required credit line (also in `docs/datasets.md`, section 15, once L10 adds it):

> Two visual meshes (a gear and a tray) are derived from 3D models in the Google Scanned Objects
> dataset by Google Research, licensed CC BY 4.0, obtained through kevinzakka/mujoco_scanned_objects.
> Changes: part cut out, re-scaled, tray walls straightened, texture and UV dropped.

| File | Source model (folder name in the conversion) | What was changed |
| --- | --- | --- |
| `gso_gear.obj` | `GEARS_PUZZLES_STANDARD_gcYxhNHhKlI`, the loose yellow gear only | Cut out of the puzzle set, the toy's 5 mm peg cut off, fitted to the gear's collision cylinder, smooth normals added, vertices welded across UV seams |
| `gso_tray_34x34x3.obj` | `Threshold_Tray_Rectangle_Porcelain` | Stretched to the 34 x 34 x 3 cm tray footprint, sloped walls made upright at the plant's 10 mm wall thickness, thick base brought to the plant's 10 mm floor, smooth normals added, vertices welded |

Made by `make_gso.py` from the unpacked model folders (it needs the two `model.obj` files; they are
not in the repo). Each output file starts with comment lines that repeat the source and the licence.

## No textures are used, on purpose

Both scans carry brand marks in their **textures**: the tray's underside shows the store brand's
name, a barcode and a country line; the gear toy's yellow gear shows its maker's name. Only the
geometry is used here. The look comes from the plant's own materials (steel for the gear, the
place's own colour for the tray). The meshes were rendered from the top, the underside and the sides
(2026-12-09) and carry no letters, logo or brand shape in their geometry.

## Fit

The meshes are visual only, drawn over the unchanged collision shapes (`scene.py`, group 2, no
contact, no mass). Sizes, masses and verdicts do not change. `tests/py/test_scene_visuals.py` holds
the gear to the gear's collision cylinder (no part outside it) and the tray to its footprint.

## Looked at and not used

| Candidate | Why not |
| --- | --- |
| `Victor_Reversible_Bookend` | A bookend with two small drawers; not a bracket. Black texture, nothing to fit |
| `Ecoforms_Cup_B4_SAN` | A tapered plant pot. Plain, but not a vial, bottle or can (open, 100 mm wide, 72 mm tall) |
| `Ecoforms_Plant_Container_Urn_55_Avocado` | A tapered plant pot; its underside carries a price label with a store logo and barcode |
| `Spectrum_Wall_Mount` | A wire hanger; its texture carries the package print (brand name and barcode) |

No scanned object found fits the vial, the oil bottle, the solvent can, the ball bearing, the
motor, the bracket, the sensor box or the apple without a logo or brand text. The bottles, cans and
boxes in the set are retail packaging (judged from the 1,030 model names; six models were
downloaded and rendered, two used and four rejected above; the rest were not opened). Those classes keep their procedural meshes (`make_assets.py`).
