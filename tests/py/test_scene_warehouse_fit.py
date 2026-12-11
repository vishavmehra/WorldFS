"""The warehouse scene leaves the arm room to work, and tote 1042 takes exactly one more gear.

The numbers come from the planner's hand model (a 0.245 m wide hand plus margin must fit between
neighbours and inside a tote) and from the referee's placement rule (qnx/referee/placement.c).
"""
import math

import cfg
import scene

YAML = cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
SPEC = scene.load_yaml(YAML)
PLACES = {p["name"]: p for p in SPEC["places"]}
WALL_M = 0.01                  # tote wall: the inner opening is the size minus two walls
MIN_OPENING_M = 0.32           # the hand opened to 0.08 m plus margin has to go in
MIN_SPACING_M = 0.15           # centre to centre, objects standing on a shelf or the bench


def _foot(model):
    """Half sizes (x, y) of an object's footprint; round things use their bounding square, as
    the referee does."""
    s = scene.CLASSES[model]["size"]
    return (s[0], s[0]) if scene.CLASSES[model]["shape"] in ("cylinder", "sphere")         else (s[0] / 2, s[1] / 2)


def _objects_at(place):
    return [o for o in SPEC["objects"] if o["at"] == place]


def test_every_tote_opens_at_least_the_hand_width():
    for name, p in PLACES.items():
        if p["kind"] == "container":
            assert p["size"][0] - 2 * WALL_M >= MIN_OPENING_M - 1e-9, name
            assert p["size"][1] - 2 * WALL_M >= MIN_OPENING_M - 1e-9, name


def test_objects_on_shelves_and_the_bench_are_far_enough_apart():
    for name, p in PLACES.items():
        if p["kind"] != "surface":
            continue
        objs = _objects_at(name)
        for i, a in enumerate(objs):
            for b in objs[i + 1:]:
                d = math.dist(a["pos"], b["pos"])
                assert d >= MIN_SPACING_M - 1e-9, f"{a['name']} and {b['name']} on {name}: {d:.3f} m"


def test_every_object_stands_inside_its_place():
    for o in SPEC["objects"]:
        p = PLACES[o["at"]]
        hx, hy = _foot(o["model"])
        sx, sy = p["size"][0], p["size"][1]
        dx, dy = abs(o["pos"][0] - p["origin"][0]), abs(o["pos"][1] - p["origin"][1])
        assert dx + hx <= sx / 2 + 1e-9 and dy + hy <= sy / 2 + 1e-9, f"{o['name']} on {o['at']}"


def _free_spots(place, foot):
    """Grid cells where a square object of this half size fits in the place's inner opening,
    the way placement_find() judges it: edge margin and clearance, 5 mm grid."""
    p = PLACES[place]
    w, d = p["size"][0] - 2 * WALL_M, p["size"][1] - 2 * WALL_M
    rim, clear, cell = cfg.get("WFS_CONTAINER_RIM_M"), cfg.get("WFS_CLEARANCE_M"), cfg.get("WFS_GRID_M")
    rects = [(o["pos"][0] - p["origin"][0], o["pos"][1] - p["origin"][1], *_foot(o["model"]))
             for o in _objects_at(place)]
    xmax, ymax = w / 2 - rim - foot[0], d / 2 - rim - foot[1]
    n, spots = int(xmax / cell + 1e-9), []
    m = int(ymax / cell + 1e-9)
    for j in range(-m, m + 1):
        for i in range(-n, n + 1):
            x, y = i * cell, j * cell
            if all(abs(x - cx) >= hx + clear + foot[0] - 1e-9
                   or abs(y - cy) >= hy + clear + foot[1] - 1e-9 for cx, cy, hx, hy in rects):
                spots.append((x, y))
    return spots


def test_tote_1042_takes_one_more_gear_and_not_a_second():
    foot = _foot("gear")
    spots = _free_spots("orders/1042", foot)
    assert spots, "a gear must fit: the walkthrough moves one in"
    # put the first gear where the referee would (the free spot nearest the middle) and look again
    x, y = min(spots, key=lambda s: s[0] ** 2 + s[1] ** 2)
    o = PLACES["orders/1042"]["origin"]
    SPEC["objects"].append({"model": "gear", "name": "gear.new", "at": "orders/1042",
                            "pos": [o[0] + x, o[1] + y]})
    try:
        assert _free_spots("orders/1042", foot) == [], "the warehouse's scene 4b needs 1042 to be full"
    finally:
        SPEC["objects"].pop()


def test_the_other_orders_are_empty_and_take_several_things():
    for name in ("orders/1043", "orders/1044"):
        assert _objects_at(name) == []
        assert _free_spots(name, _foot("gear")), name


def test_the_solvent_is_a_can_of_at_most_100_mm():
    assert scene.CLASSES["solvent"]["size"][1] <= 0.100 + 1e-9    # size is (radius, height)
