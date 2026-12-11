"""Scanned meshes (Google Scanned Objects, CC BY 4.0) are only a look, and are credited.

`scanned: [gear]` and `visual: tray` in a scene YAML swap two procedural visuals for meshes made by
host/plant/assets/make_gso.py. The collision shapes, masses and sizes must not move, the meshes must
carry no texture, and every one must say where it came from.
"""
import re
import sys

import mujoco
import numpy as np
import pytest

import cfg
import scene

ASSETS = cfg.REPO / "host" / "plant" / "assets"
YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
sys.path.insert(0, str(ASSETS))
import make_gso  # noqa: E402


def scanned_scene():
    """The warehouse YAML with the gear and the inbox tray taken from the scans."""
    spec = scene.load_yaml(YAML)
    spec["scanned"] = ["gear"]
    for p in spec["places"]:
        if p["name"] == "inbox":
            p["visual"] = "tray"
    return spec


def load(spec):
    return mujoco.MjModel.from_xml_string(scene.build_mjcf(
        spec, str(scene.arm_xml()).replace("\\", "/"), asset_dir=scene.ASSET_DIR.as_posix()))


def collision_state(m):
    """Everything the physics sees: every colliding geom's body, type, size and pose, and masses."""
    hit = np.flatnonzero((m.geom_contype | m.geom_conaffinity) > 0)
    return (m.geom_bodyid[hit], m.geom_type[hit], m.geom_size[hit], m.geom_pos[hit],
            m.geom_quat[hit], m.body_mass, m.body_inertia)


def test_a_scanned_look_does_not_change_the_physics():
    plain = load(scene.load_yaml(YAML))
    scanned = load(scanned_scene())
    for a, b in zip(collision_state(plain), collision_state(scanned)):
        assert np.array_equal(a, b)


def test_the_scanned_scene_draws_the_scans_not_the_procedural_meshes():
    m = load(scanned_scene())
    names = {mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_MESH, i) for i in range(m.nmesh)
             if not (mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_MESH, i) or "").startswith("arm_")}
    assert "gso_gear" in names and "gso_tray_34x34x3" in names
    assert "gear" not in names and "tote_34x34x3" not in names
    assert "tote_34x34x12" in names            # the order totes keep the procedural tote


def test_asset_spec_leaves_scanned_parts_to_make_gso():
    spec = scanned_scene()
    blender, scans = scene.asset_spec(spec), scene.scanned_spec(spec)
    assert "gear" not in blender["classes"] and "bracket" in blender["classes"]
    assert all(f["family"] != "tray" for f in blender["fixtures"])
    assert scans["classes"] == ["gear"]
    assert scans["fixtures"] == [{"stem": "gso_tray_34x34x3", "dx": 0.34, "dy": 0.34, "h": 0.03}]


def test_a_scene_that_names_no_scans_is_unchanged():
    bare = {"objects": [{"model": "gear"}], "places": [{"name": "t", "visual": "tote"}]}
    assert scene.scanned_spec(bare) == {"classes": [], "fixtures": []}
    assert scene.visuals_for(bare, "gear") == scene.VISUALS["gear"]


def test_every_scanned_mesh_is_geometry_only_and_credited():
    files = sorted(ASSETS.glob("gso_*.obj"))
    assert len(files) >= 2
    credits = (ASSETS / "CREDITS-gso.md").read_text()
    for f in files:
        text = f.read_text()
        head = text.split("\no ")[0]
        assert "Google Scanned Objects" in head and "CC BY 4.0" in head, f.name
        assert not re.search(r"^(vt|mtllib|usemtl)\b", text, re.M), f.name   # no texture, no UV
        assert f.name in credits, f.name
        assert any(s["model"] in head for s in make_gso.SOURCES.values()), f.name
    assert "CC BY 4.0" in credits and "kevinzakka/mujoco_scanned_objects" in credits


def sloped_tray(k=12, n=6):
    """A closed, hollow tray with sloped walls and a thick base: outer and inner frusta, a floor
    and an underside, each a ring grid. Half widths: 55 mm to 84 mm (x), 126 mm to 157 mm (y)."""
    h, zf, wall = 0.035, 0.012, 0.008
    verts, tris = [], []

    def ring(z, hx, hy):
        t = np.linspace(0, 1, n, endpoint=False)
        pts = ([(hx - 2 * hx * s, -hy) for s in t] + [(-hx, -hy + 2 * hy * s) for s in t]
               + [(-hx + 2 * hx * s, hy) for s in t] + [(hx, hy - 2 * hy * s) for s in t])
        start = len(verts)
        verts.extend((x, y, z) for x, y in pts)
        return list(range(start, start + len(pts)))

    def band(a, b, flip=False):
        m = len(a)
        for i in range(m):
            p, q, r, s = a[i], a[(i + 1) % m], b[(i + 1) % m], b[i]
            tris.extend(([p, s, r], [p, r, q]) if flip else ([p, q, r], [p, r, s]))

    def cap(r, z, flip=False):
        c = len(verts)
        verts.append((0.0, 0.0, z))
        for i in range(len(r)):
            tris.append([c, r[(i + 1) % len(r)], r[i]] if flip else [c, r[i], r[(i + 1) % len(r)]])

    wx, wy = lambda z: 0.055 + 0.029 * z / h, lambda z: 0.126 + 0.031 * z / h   # noqa: E731
    outer = [ring(z, wx(z), wy(z)) for z in np.linspace(0, h, k)]
    for a, b in zip(outer[:-1], outer[1:]):
        band(a, b, flip=True)
    cap(outer[0], 0.0)
    inner = [ring(z, wx(z) - wall, wy(z) - wall) for z in np.linspace(h, zf, k)]
    band(outer[-1], inner[0], flip=True)
    for a, b in zip(inner[:-1], inner[1:]):
        band(a, b, flip=True)
    cap(inner[-1], zf, flip=True)
    # rings run clockwise seen from above, so a flipped cap or band faces up (or into the cavity)
    return np.array(verts), np.array(tris)


def test_straighten_makes_sloped_walls_upright_and_the_floor_the_plants():
    v, f = sloped_tray()
    out = make_gso.straighten(v, f, 0.34, 0.34, 0.03)
    assert out[:, 2].min() == pytest.approx(0.0) and out[:, 2].max() == pytest.approx(0.03)
    assert np.abs(out[:, 0]).max() == pytest.approx(0.17, abs=1e-6)
    assert np.abs(out[:, 1]).max() == pytest.approx(0.17, abs=1e-6)
    # the outside is upright: above the base, the widest point at every height is the rim's
    z = out[:, 2]
    for lo in np.arange(0.012, 0.028, 0.004):
        band = (z >= lo) & (z < lo + 0.004)
        assert np.abs(out[band, 0]).max() == pytest.approx(0.17, abs=0.0015)
    # the inside is upright too: the inner wall stands one wall thickness in from the outside
    n = make_gso.smooth_normals(out, f)
    inward = (np.sign(out[:, 0]) * n[:, 0] < -0.3) & (z > scene.FLOOR_T + 0.004)
    assert inward.any()
    assert np.abs(out[inward, 0]).max() == pytest.approx(0.17 - scene.FLOOR_T, abs=0.0015)
    assert np.abs(out[inward, 0]).min() > 0.17 - scene.FLOOR_T - 0.0015
    # the floor is at the plant's floor
    assert make_gso.floor_height(out, f) == pytest.approx(scene.FLOOR_T, abs=0.0005)


def test_fit_and_weld_helpers():
    v = np.array([[0, 0, 0], [1, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 2.0]])
    f = np.array([[0, 1, 3], [0, 2, 3], [0, 3, 3]])
    wv, wf = make_gso.weld(v, f)
    assert len(wv) == 4 and len(wf) == 2          # the doubled vertex merged; the empty face went
    fit = make_gso.affine_fit(v, np.array([-1, -2, -3.0]), np.array([1, 2, 3.0]))
    assert fit.min(0).tolist() == [-1, -2, -3] and fit.max(0).tolist() == [1, 2, 3]
