"""The realistic look is only a look: same physics, same shapes, no marks, small assets.

The warehouse scene (data/warehouse_scene.xml, from tests/scenes/warehouse.yaml with `look: realistic`) draws
meshes, materials, lights and shadows on top of the plant's collision primitives. These tests hold
the meshes to those primitives, because the depth camera sees the meshes and the physics only the
primitives.
"""
import math
import re

import mujoco
import numpy as np
import pytest

import bridges
import camera
import cfg
import plant
import scene

XML = cfg.REPO / "data" / "warehouse_scene.xml"
YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
ASSETS = cfg.REPO / "host" / "plant" / "assets"
TOL_M = 0.0012          # a mesh may differ from its collision envelope by this much
DEPTH_TOL_M = 0.003     # and the depth camera must not see more than this
MAX_OBJ_BYTES = 1_000_000
MAX_PNG_BYTES = 256_000
MAX_TRIS = 5000


@pytest.fixture(scope="module")
def plain_xml(tmp_path_factory):
    """The same scene as plain primitives: the YAML without its `look`."""
    spec = scene.load_yaml(YAML)
    spec.pop("look")
    xml = tmp_path_factory.mktemp("plain") / "plain.xml"
    xml.write_text(scene.build_mjcf(spec, "ARM", name="plain"), newline="\n")
    return xml


def run(path, ticks=1200):
    p = plant.Plant(path)
    for i in range(ticks):
        val = tuple(q + 0.2 * math.sin(2 * math.pi * i / 400 + k)
                    for k, q in enumerate(plant.HOME_Q))
        p.apply_cmd(bridges.ArmCmd(i, bridges.MODE_POSITION, val, 0.02, 20.0))
        p.step()
    return p


def test_the_look_does_not_change_the_physics(plain_xml):
    a, b = run(plain_xml), run(XML)
    assert a.model.ngeom < b.model.ngeom                 # the look really added geoms
    assert np.array_equal(a.model.body_mass, b.model.body_mass)
    assert np.array_equal(a.model.body_inertia, b.model.body_inertia)
    assert a.state_hash() == b.state_hash()


def test_the_look_scene_collides_only_with_its_primitives():
    m = mujoco.MjModel.from_xml_string(scene.mjcf_text(XML))
    for g in range(m.ngeom):
        body = m.body(m.geom_bodyid[g]).name
        collides = m.geom_contype[g] or m.geom_conaffinity[g]
        if m.geom_type[g] == mujoco.mjtGeom.mjGEOM_MESH and not body.startswith(scene.ARM_PREFIX):
            assert not collides and m.geom_group[g] == scene.VISUAL_GROUP, body
        elif collides and not body.startswith(scene.ARM_PREFIX) and body != "world":
            assert m.geom_group[g] == scene.COLLISION_GROUP, body   # hidden from every camera


def test_a_scene_without_look_has_no_look(plain_xml):
    text = plain_xml.read_text()
    for word in ("<mesh", "<material", "<texture", "<quality", "<light name", "group="):
        assert word not in text
    spec = scene.load_yaml(YAML)
    assert scene.is_look(spec) and "visual" in spec["places"][0]


def body_frame_vertices(m, d, body):
    """All mesh vertices of a body, in the body's own frame."""
    out = []
    for g in np.flatnonzero(m.geom_bodyid == body):
        if m.geom_type[g] != mujoco.mjtGeom.mjGEOM_MESH:
            continue
        mid = m.geom_dataid[g]
        v = m.mesh_vert[m.mesh_vertadr[mid]:m.mesh_vertadr[mid] + m.mesh_vertnum[mid]]
        world = d.geom_xpos[g] + v @ d.geom_xmat[g].reshape(3, 3).T
        out.append((world - d.xpos[body]) @ d.xmat[body].reshape(3, 3))
    return np.vstack(out)


def test_every_object_mesh_fits_its_collision_envelope():
    p = plant.Plant(XML, settle_s=0.0)
    m, d = p.model, p.data
    mujoco.mj_forward(m, d)
    for o in scene.resolve_objects(scene.load_yaml(YAML)):
        lo, hi = scene.class_aabb(o["cls"])
        v = body_frame_vertices(m, d, m.body(o["name"]).id)
        assert v.min(0) == pytest.approx(lo, abs=TOL_M), o["name"]
        assert v.max(0) == pytest.approx(hi, abs=TOL_M), o["name"]


def test_fixtures_sit_on_the_collision_surfaces():
    p = plant.Plant(XML, settle_s=0.0)
    m, d = p.model, p.data
    mujoco.mj_forward(m, d)
    for pl in scene.load_yaml(YAML)["places"]:
        if not pl.get("visual"):
            continue
        ox, oy, oz = pl["origin"]
        v = body_frame_vertices(m, d, m.body("place_" + pl["name"].replace("/", "_")).id)
        sx, sy = pl["size"][0] / 2, pl["size"][1] / 2
        assert v[:, 0].min() >= ox - sx - 0.0026 and v[:, 0].max() <= ox + sx + 0.0026, pl["name"]
        assert v[:, 1].min() >= oy - sy - 0.0026 and v[:, 1].max() <= oy + sy + 0.0026, pl["name"]
        if pl["kind"] == "container":
            assert v[:, 2].min() == pytest.approx(oz, abs=TOL_M), pl["name"]
            assert v[:, 2].max() == pytest.approx(oz + pl["size"][2], abs=TOL_M), pl["name"]
        else:   # a top surface: the highest point is the surface the objects rest on
            assert v[:, 2].max() == pytest.approx(oz, abs=TOL_M), pl["name"]


def test_depth_seen_through_the_look_matches_the_primitives(plain_xml):
    seen = {}
    for key, path in (("plain", plain_xml), ("look", XML)):
        p = plant.Plant(path)
        cam = camera.Camera(p.model)
        _, depth_mm, _ = cam.render(p.data)
        seen[key] = (p, depth_mm / 1000.0, cam.geom_ids(p.data))
        cam.close()
    (p, plain, seg), (_, look, _) = seen["plain"], seen["look"]
    m = p.model
    checked = 0
    for o in scene.resolve_objects(scene.load_yaml(YAML)):
        body = m.body(o["name"]).id
        mask = (seg >= 0) & (m.geom_bodyid[np.maximum(seg, 0)] == body)
        for _ in range(2):   # a taller neighbour's rim shifts a silhouette by a pixel or two
            mask[1:-1, 1:-1] &= mask[:-2, 1:-1] & mask[2:, 1:-1] & mask[1:-1, :-2] & mask[1:-1, 2:]
        if mask.sum() < 8:
            continue    # hidden under the arm or too small to see from 1.1 m
        both = mask & (plain > 0) & (look > 0)
        assert abs(look[both].min() - plain[both].min()) < DEPTH_TOL_M, o["name"]
        # nothing may rise above the primitive: only recesses and holes make the look deeper
        assert np.mean(look[both] < plain[both] - DEPTH_TOL_M) < 0.01, o["name"]
        checked += 1
    assert checked >= 12


def test_the_arm_emblem_is_hidden():
    m = scene.load_model(XML)
    glyph = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_MESH, "arm_link6_1")
    assert glyph >= 0
    users = [g for g in range(m.ngeom) if m.geom_type[g] == mujoco.mjtGeom.mjGEOM_MESH
             and m.geom_dataid[g] == glyph]
    assert users and all(m.geom_group[g] == scene.HIDDEN_GROUP for g in users)
    assert scene.HIDDEN_GROUP > 2        # no camera and not the viewer's default draws it


def test_assets_stay_small():
    objs = sorted(ASSETS.glob("*.obj"))
    assert len(objs) >= 25
    for f in objs:
        assert f.stat().st_size < MAX_OBJ_BYTES, f.name
        text = f.read_text()
        assert len(re.findall(r"^f ", text, re.M)) <= MAX_TRIS, f.name
        assert not re.search(r"^(mtllib|usemtl)", text, re.M), f.name
    for f in ASSETS.glob("*.png"):
        assert f.stat().st_size < MAX_PNG_BYTES, f.name


def test_every_file_the_xml_names_exists():
    text = XML.read_text()
    names = re.findall(r'file="\.\./host/plant/assets/([^"]+)"', text)
    assert len(names) > 25
    assert all((ASSETS / n).is_file() for n in names)
