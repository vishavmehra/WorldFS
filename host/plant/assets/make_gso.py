"""Turn Google Scanned Objects models into visual meshes for the warehouse scene. Pure numpy.

    python host/plant/assets/make_gso.py <src_dir> [scene.yaml]

<src_dir> holds one folder per model, each with the model's `model.obj`, as in
github.com/kevinzakka/mujoco_scanned_objects (models/<name>/model.obj). Which models are used, and
what is done to each, is the SOURCES table below; the scene YAML says which classes (`scanned:`)
and which places (`visual: tray`) take a scanned mesh. The sizes come from host/plant/scene.py and
the YAML, so a mesh always matches the collision shape the plant uses (same rule as make_assets.py).

The source files are treated as untrusted data: only `v` and `f` lines are read, sizes are capped,
and every number and index is checked. What is written is geometry only: no texture, no UV, no
material. The textures of the scans carry store labels, barcodes and brand text, so none of them
is used (assets/CREDITS-gso.md says which, and why). The meshes are visual only; the plant never
collides with them.

Source models: Google Scanned Objects (Google Research), CC BY 4.0, via
kevinzakka/mujoco_scanned_objects.
Changes made here: faces welded across UV seams, one part cut out where the scan is a set (and the
gear's peg cut off), the mesh re-centred and scaled to the class envelope, tray walls straightened,
smooth normals added, texture and UV dropped.
"""
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))        # host/plant
sys.path.insert(0, str(HERE.parent.parent / "common"))
import cfg  # noqa: E402
import scene  # noqa: E402

MAX_SRC_BYTES = 8_000_000   # a source obj larger than this is refused
MAX_BYTES = 1_000_000       # the repo's per-file limit (the pre-commit hook)
MAX_TRIS = 5000             # tests/py/test_scene_visuals.py
PEG_TOP = 0.0068            # height of the top of the toy gear's peg in the source mesh, m
LICENCE = "CC BY 4.0, https://creativecommons.org/licenses/by/4.0/"
# what each output is made from: the GSO model name and what to cut out of it
SOURCES = {
    "gear": dict(model="GEARS_PUZZLES_STANDARD_gcYxhNHhKlI", part="loose gear at x < -0.07 m"),
    "tray": dict(model="Threshold_Tray_Rectangle_Porcelain", part="whole model"),
}


def read_obj(path):
    """(vertices (n, 3), triangles (m, 3)) from a text OBJ; anything else in the file is ignored."""
    path = Path(path)
    if path.stat().st_size > MAX_SRC_BYTES:
        raise ValueError(f"{path}: larger than {MAX_SRC_BYTES} bytes")
    verts, tris = [], []
    for line in path.read_text(errors="replace").splitlines():
        t = line.split()
        if not t:
            continue
        if t[0] == "v" and len(t) >= 4:
            verts.append([float(x) for x in t[1:4]])
        elif t[0] == "f" and len(t) >= 4:
            idx = [int(x.split("/")[0]) for x in t[1:]]
            tris += [[idx[0] - 1, idx[k] - 1, idx[k + 1] - 1] for k in range(1, len(idx) - 1)]
    v, f = np.array(verts, float), np.array(tris, int)
    if not len(v) or not len(f) or not np.isfinite(v).all() or f.min() < 0 or f.max() >= len(v):
        raise ValueError(f"{path}: not a usable mesh")
    return v, f


def weld(v, f, grid=1e-6):
    """Merge vertices at the same place (a scan splits them along UV seams), drop empty faces."""
    _, first, inv = np.unique(np.round(v / grid).astype(np.int64), axis=0, return_index=True,
                              return_inverse=True)
    inv = inv.ravel()
    f = inv[f]
    keep = (f[:, 0] != f[:, 1]) & (f[:, 1] != f[:, 2]) & (f[:, 0] != f[:, 2])
    return v[first], f[keep]


def components(f, n):
    """Component label of every face, faces joined by shared vertices."""
    parent = np.arange(n)

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a
    for a, b, c in f:
        ra = find(a)
        for k in (b, c):
            rk = find(k)
            if rk != ra:
                parent[rk] = ra
    return np.array([find(a) for a in f[:, 0]])


def subset(v, f, mask):
    """The faces under mask, with unused vertices dropped."""
    f = f[mask]
    used, inv = np.unique(f, return_inverse=True)
    return v[used], inv.reshape(f.shape)


def cut_gear(v, f):
    """The one loose gear of the puzzle set: the component that lies wholly at x < -0.07 m."""
    label = components(f, len(v))
    for lab in np.unique(label):
        m = label == lab
        if m.sum() < 300:
            continue
        vv, _ = subset(v, f, m)
        if vv[:, 0].max() < -0.07:
            return subset(v, f, m)
    raise ValueError("gear: the loose gear was not found; is this the model named in SOURCES?")


def affine_fit(v, lo, hi):
    """v moved and scaled, axis by axis, so its bounding box is exactly lo..hi."""
    vlo, vhi = v.min(0), v.max(0)
    return lo + (v - vlo) * (np.asarray(hi) - lo) / (vhi - vlo)


def spin_to_round(v, steps=72):
    """v turned about z (about the centre of its bounding box) to the angle where its bounding box
    is the most nearly square, so fitting a round part to a round envelope stretches it least."""
    c = (v[:, :2].min(0) + v[:, :2].max(0)) / 2
    best = None
    for k in range(steps):
        a = np.pi * k / steps
        rot = np.array([[np.cos(a), -np.sin(a)], [np.sin(a), np.cos(a)]])
        xy = (v[:, :2] - c) @ rot.T
        ext = xy.max(0) - xy.min(0)
        skew = max(ext) / min(ext)
        if best is None or skew < best[0] - 1e-9:
            best = (skew, xy)
    out = v.copy()
    out[:, :2] = best[1]
    return out


def make_gear(src):
    v, f = weld(*read_obj(src))
    v, f = cut_gear(v, f)
    # the toy's peg sticks out under the gear (z < 6.8 mm, 5 mm across); cut it off, so the gear's
    # flat underside, like the plant's cylinder, is what stands on the shelf
    v, f = subset(v, f, v[f][:, :, 2].min(1) >= PEG_TOP)
    lo, hi = scene.class_aabb("gear")
    v = affine_fit(spin_to_round(v), np.array(lo), np.array(hi))
    # the box fit can leave a tooth tip a little outside the round collision shape; pull it in
    v[:, :2] *= min(1.0, hi[0] / np.hypot(v[:, 0], v[:, 1]).max())
    return v, f


def floor_height(v, f):
    """Height of a tray's inner floor: the mean height of its broad upward faces below 20 mm."""
    tri = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    area = np.linalg.norm(tri, axis=1)
    z = v[f].mean(1)[:, 2]
    low = (tri[:, 2] > 0.9 * area) & (z < 0.020)
    return float(np.average(z[low], weights=area[low]))


def straighten(v, f, dx, dy, h, band=0.002):
    """A tray with sloped walls made into one with upright walls of scene.FLOOR_T, the thickness
    of the plant's walls, with its thick base brought to scene.FLOOR_T as well, so a part resting
    on the plant's floor rests on the mesh's floor and one against a wall touches the mesh's wall.
    Sideways, per height: the floor is stretched to the inner wall, the wall to its thickness."""
    wall = scene.FLOOR_T
    zf = floor_height(v, f)
    nrm = smooth_normals(v, f)
    bins = np.minimum((v[:, 2] / band).astype(int), int(v[:, 2].max() / band))
    mid = (np.arange(bins.max() + 1) + 0.5) * band
    out = v.copy()
    for axis, full in ((0, dx), (1, dy)):
        a = np.abs(v[:, axis])
        outer = np.zeros(len(mid))
        np.maximum.at(outer, bins, a)
        outer = np.maximum.accumulate(outer)                       # a sloped wall only widens
        inner = np.full(len(mid), np.nan)
        facing_in = (np.sign(v[:, axis]) * nrm[:, axis] < -0.3) & (v[:, 2] > zf + band)
        for k in np.unique(bins[facing_in]):
            inner[k] = a[facing_in & (bins == k)].mean()
        have = ~np.isnan(inner)
        inner = np.interp(mid, mid[have], inner[have])             # flat below the first band
        inner = np.minimum(inner, outer - 0.002)
        ao, ai = np.interp(v[:, 2], mid, outer), np.interp(v[:, 2], mid, inner)
        half = full / 2
        floor_side = a <= ai
        new = np.where(floor_side, a * (half - wall) / ai,
                       half - wall + (a - ai) * wall / (ao - ai))
        out[:, axis] = np.sign(v[:, axis]) * np.minimum(new, half)
    out[:, 2] = np.interp(v[:, 2], [0.0, zf, v[:, 2].max()], [0.0, scene.FLOOR_T, h])
    return out


def make_tray(src, dx, dy, h):
    v, f = weld(*read_obj(src))
    v = v - np.array([(v[:, 0].min() + v[:, 0].max()) / 2, (v[:, 1].min() + v[:, 1].max()) / 2,
                      v[:, 2].min()])
    # the scan is short in x and long in y; the footprint may be the other way round
    out = straighten(v, f, min(dx, dy), max(dx, dy), h)
    if dx > dy:
        out, f = out[:, [1, 0, 2]], f[:, [0, 2, 1]]    # the swap mirrors, so the winding flips
    return out, f


def smooth_normals(v, f):
    n = np.zeros_like(v)
    tri = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])    # area weighted
    for k in range(3):
        np.add.at(n, f[:, k], tri)
    return n / np.maximum(np.linalg.norm(n, axis=1), 1e-12)[:, None]


def write_obj(path, v, f, name, source):
    n = smooth_normals(v, f)
    lines = [f"# Derived from the Google Scanned Objects model {source} (Google Research,",
             f"# {LICENCE}), via github.com/kevinzakka/mujoco_scanned_objects.",
             "# Changed: welded, cut, scaled to the class envelope, normals added; no texture.",
             "# Made by host/plant/assets/make_gso.py. Credits: host/plant/assets/CREDITS-gso.md.",
             f"o {name}"]
    lines += [f"v {x:.6f} {y:.6f} {z:.6f}" for x, y, z in v]
    lines += [f"vn {x:.5f} {y:.5f} {z:.5f}" for x, y, z in n]
    lines += [f"f {a + 1}//{a + 1} {b + 1}//{b + 1} {c + 1}//{c + 1}" for a, b, c in f]
    Path(path).write_text("\n".join(lines) + "\n", newline="\n")
    size = Path(path).stat().st_size
    assert len(f) <= MAX_TRIS and size < MAX_BYTES, f"{name}: {len(f)} triangles, {size} bytes"
    print(f"{name}: {len(v)} vertices, {len(f)} triangles, {size} bytes, "
          f"lo={np.round(v.min(0), 4).tolist()} hi={np.round(v.max(0), 4).tolist()}")


def main(argv):
    src = Path(argv[1])
    yaml_path = Path(argv[2]) if len(argv) > 2 else cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
    spec = scene.scanned_spec(scene.load_yaml(yaml_path))
    for cls in spec["classes"]:
        model = SOURCES[cls]["model"]
        v, f = {"gear": make_gear}[cls](src / model / "model.obj")
        write_obj(HERE / f"{scene.SCANNED_VISUALS[cls][0][0]}.obj", v, f, cls, model)
    for fx in spec["fixtures"]:
        model = SOURCES["tray"]["model"]
        v, f = make_tray(src / model / "model.obj", fx["dx"], fx["dy"], fx["h"])
        write_obj(HERE / f"{fx['stem']}.obj", v, f, fx["stem"], model)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
