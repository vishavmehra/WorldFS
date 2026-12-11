"""The warehouse scene loads, holds the objects the docs name, and is the YAML's generated twin."""
import csv
import math
from pathlib import Path

import mujoco
import pytest

import cfg
import scene

ROOT = cfg.REPO
YAML = ROOT / "tests" / "scenes" / "warehouse.yaml"
XML = ROOT / "data" / "warehouse_scene.xml"

# walkthrough.md 1.2: every object the warehouse names
NAMED = ["gear", "gear.2", "gear.3", "bracket", "sensor-box", "oil-bottle", "vial", "solvent", "motor",
         "ball-bearing", "apple"]
PLACES = ["bench", "shelf_lower", "shelf_upper", "orders_1042", "orders_1043", "orders_1044",
          "inbox", "bin"]


def _bid(m, name):
    i = mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, name)
    assert i >= 0, f"no body {name!r}"
    return i


def test_warehouse_scene_loads_and_names_objects():
    m = scene.load_model(XML)
    for name in NAMED:
        want = scene.CLASSES[name.split(".")[0]]["mass"]
        assert m.body_mass[_bid(m, name)] == pytest.approx(want)
    for p in PLACES:
        _bid(m, "place_" + p)
    for j in range(1, 8):
        assert mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_JOINT, f"arm_joint{j}") >= 0
    assert mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_CAMERA, "overhead") >= 0
    assert m.opt.timestep == pytest.approx(cfg.get("WFS_CTRL_PERIOD_US") * 1e-6)
    # assets.md 4.2: the motor is deliberately over the arm's payload limit
    assert m.body_mass[_bid(m, "motor")] > cfg.get("WFS_ARM_PAYLOAD_KG")


def test_warehouse_scene_xml_is_generated_from_the_yaml():
    rel = scene.arm_ref(XML.parent)
    want = scene.build_mjcf(scene.load_yaml(YAML), rel, name=XML.stem,
                            asset_dir=scene.asset_ref(XML.parent))
    assert XML.read_text() == want, "run: python host/plant/scene.py tests/scenes/warehouse.yaml " \
                                    "data/warehouse_scene.xml"


def test_missing_arm_model_names_make_models(monkeypatch, tmp_path):
    monkeypatch.setenv(scene.ENV_ARM_DIR, str(tmp_path))
    with pytest.raises(scene.ArmModelMissing, match="make models"):
        scene.load_model(XML)


def test_class_table_estimates_warehouse_masses_within_20_percent():
    rows = {r["class"]: r for r in csv.DictReader((ROOT / "data" / "class_properties.csv").open())}
    for name, spec in scene.CLASSES.items():
        s = spec["size"]
        vol = {"box": lambda: s[0] * s[1] * s[2], "cylinder": lambda: math.pi * s[0] ** 2 * s[1],
               "sphere": lambda: 4 / 3 * math.pi * s[0] ** 3}[spec["shape"]]()
        r = rows[name]
        est = vol * float(r["density_kg_m3"]) * float(r["fill_factor"])
        assert est == pytest.approx(spec["mass"], rel=0.20), name
