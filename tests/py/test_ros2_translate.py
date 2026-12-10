"""host/ros2/translate.py: the ROS 2 bridge's translation layer (P1-26), tested without rclpy.

wfs_node.py, the rclpy wrapper, is NOT tested here: rclpy is not installed on this machine. It is a
PLACEHOLDER until someone runs it on a ROS 2 machine. The tests below cover only what can be said
about it without rclpy: it loads without rclpy, and it holds no decision of its own.
"""
import ast
import importlib
import json
import os
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "mount"))
sys.path.insert(0, str(ROOT / "host" / "ros2"))

import scripted                                               # noqa: E402
import translate                                              # noqa: E402
import world_backend as wb                                    # noqa: E402


@pytest.fixture
def world():
    w, cleanup = scripted.open_scripted()
    yield w
    cleanup()


def tree(w):
    return sorted(os.path.relpath(os.path.join(d, n), w.root)
                  for d, dn, fn in os.walk(w.root) for n in dn + fn)


def msg(src, dst):
    return json.dumps({"from": src, "to": dst})


def result(world, text, **kw):
    return json.loads(translate.move_result(world, text, **kw))


# ---- parse_move --------------------------------------------------------------------------------

def test_a_good_message_is_two_paths():
    assert translate.parse_move(msg("shelf/gear", "orders/1042/gear")) == ("shelf/gear", "orders/1042/gear")
    assert translate.parse_move('{"to": "b", "from": "a"}') == ("a", "b")          # order does not matter


@pytest.mark.parametrize("text", [
    "", "x", "{", "[]", "null", "1", '"a"', "{}", '{"from": "a"}', '{"to": "a"}',
    '{"from": "a", "to": "b", "force": true}', '{"from": 1, "to": "b"}', '{"from": "a", "to": null}',
    '{"from": ["a"], "to": "b"}', "[" * 5000, '{"from": "a", "to": "b"} trailing',
    msg("/etc/passwd", "b"), msg("a", "/etc/passwd"), msg("../x", "b"), msg("a", "b/../../x"),
    msg("a//b", "c"), msg("a\\b", "c"), msg("C:/x", "c"), msg("a", "C:\\x"), msg("a/./b", "c"),
    msg("a\x00b", "c"), msg("a b", "c"), msg("a", "b" * 65), msg("a/" * 9 + "b", "c"), msg("a.", "c"),
])
def test_anything_but_exactly_from_and_to_names_in_the_tree_is_einval(text):
    with pytest.raises(wb.WorldError) as e:
        translate.parse_move(text)
    assert e.value.name == "EINVAL"


def test_a_message_over_the_cap_and_one_that_is_not_text_are_einval():
    big = json.dumps({"from": "a", "to": "b", "pad": "x" * translate.MSG_MAX})
    for bad in (big, None, 5, b'{"from": "a", "to": "b"}', ["a"]):
        with pytest.raises(wb.WorldError) as e:
            translate.parse_move(bad)
        assert e.value.name == "EINVAL"


# ---- move_result -------------------------------------------------------------------------------

def test_a_good_move_is_one_rename_and_the_result_says_so(world):
    r = result(world, msg("shelf/gear", "orders/1042/gear"))
    assert r == {"ok": True, "from": "shelf/gear", "to": "orders/1042/gear"}
    assert "gear" in [e.name for e in world.listdir("orders/1042")]
    assert "gear" not in [e.name for e in world.listdir("shelf")]


@pytest.mark.parametrize("src, dst, name, words", [
    ("bench/motor", "shelf/motor", "EFBIG", "motor is about 3.1 kg"),
    ("shelf/solvent", "bench/solvent", "EACCES", "solvent belongs to stock:supervisor"),
    ("shelf/vial", "shelf/gear/vial", "ENOTDIR", "shelf/gear is not a place"),
    ("shelf/none", "bench/none", "ENOENT", ""),
    ("shelf/gear", "bench/apple", "EEXIST", ""),
    ("shelf/gear", "shelf/gear/inner", "EINVAL", ""),
    ("shelf/gear", "nowhere/gear", "ENOENT", ""),
    ("", "bench/x", "EPERM", ""),
])
def test_a_refusal_is_the_errno_and_the_sentence_and_nothing_moves(world, src, dst, name, words):
    before = tree(world)
    r = result(world, msg(src, dst))
    assert r["ok"] is False and r["errno"] == name and words in r["why"]
    assert (r["from"], r["to"]) == (src, dst)
    assert tree(world) == before


def test_a_bad_message_is_einval_with_empty_paths_and_never_reaches_the_world(world):
    class Spy(wb.World):
        def move(self, src, dst):
            raise AssertionError("must not be called")
    for text in ("not json", msg("/etc/x", "b"), '{"from": "a"}'):
        r = result(Spy(), text)
        assert r["ok"] is False and r["errno"] == "EINVAL"
    before = tree(world)
    assert result(world, msg("../x", "b"))["errno"] == "EINVAL"
    assert tree(world) == before


def test_a_read_only_bridge_answers_erofs_for_a_good_message_and_moves_nothing(world):
    before = tree(world)
    r = result(world, msg("shelf/gear", "orders/1042/gear"), read_only=True)
    assert r["ok"] is False and r["errno"] == "EROFS" and "read-only" in r["why"]
    assert tree(world) == before


def test_an_errno_name_that_is_not_a_name_is_cleaned_before_it_is_published():
    class Odd(wb.World):
        def move(self, src, dst):
            raise wb.WorldError("E<script>\n", "line one\nline two \x07 \u00e9")
    r = result(Odd(), msg("a", "b"))
    assert r["errno"] == "Escript" and r["why"] == "line one line two"


def test_the_result_is_one_line_of_json(world):
    out = translate.move_result(world, msg("bench/motor", "shelf/motor"))
    assert "\n" not in out and json.loads(out)


# ---- inventory ---------------------------------------------------------------------------------

def disk_objects(root):
    """The oracle: a directory holding a .class file is an object, whatever else is in the tree."""
    out = []
    for d, dn, fn in os.walk(root):
        rel = os.path.relpath(d, root).replace(os.sep, "/")
        if rel == ".wfs" or rel.startswith(".wfs/"):
            continue
        if ".class" in fn and rel != ".":
            cls = Path(d, ".class").read_text().strip()
            out.append({"path": rel, "class": cls})
    return sorted(out, key=lambda o: o["path"])


def test_inventory_lists_every_object_and_its_class_like_a_walk_of_the_disk(world):
    inv = json.loads(translate.inventory(world))
    assert inv["v"] == 1 and inv["truncated"] is False
    assert sorted(inv["objects"], key=lambda o: o["path"]) == disk_objects(world.root)
    paths = [o["path"] for o in inv["objects"]]
    assert "shelf/gear" in paths and not any(p.startswith(".wfs") for p in paths)
    assert {"path": "shelf/gear", "class": "gear"} in inv["objects"]


def test_inventory_follows_a_move(world):
    translate.move_result(world, msg("shelf/gear", "orders/1042/gear"))
    paths = [o["path"] for o in json.loads(translate.inventory(world))["objects"]]
    assert "orders/1042/gear" in paths and "shelf/gear" not in paths


def test_inventory_is_cut_at_the_cap_and_says_so(world, monkeypatch):
    monkeypatch.setattr(translate, "INVENTORY_MAX", 3)
    inv = json.loads(translate.inventory(world))
    assert len(inv["objects"]) == 3 and inv["truncated"] is True


def test_an_object_with_no_class_file_is_unknown_and_a_failed_listing_is_a_truncated_inventory():
    class Odd(wb.World):
        def listdir(self, path):
            if path == "":
                return [wb.Entry("cup", "object"), wb.Entry("bad", "place")]
            raise wb.WorldError("EIO")

        def read(self, path, limit=0):
            raise wb.WorldError("ENOENT")
    inv = json.loads(translate.inventory(Odd()))
    assert inv["objects"] == [{"path": "cup", "class": "unknown"}] and inv["truncated"] is True


def test_inventory_of_an_empty_world_is_empty():
    class Empty(wb.World):
        def listdir(self, path):
            return []
    assert json.loads(translate.inventory(Empty())) == {"v": 1, "objects": [], "truncated": False}


def test_a_container_object_is_listed_with_what_is_inside_it(tmp_path):
    root = tmp_path / "w"
    for p, cls in (("bench/tote", "tote"), ("bench/tote/gear", "gear")):
        (root / p).mkdir(parents=True)
        (root / p / ".class").write_text(cls + "\n")
    inv = json.loads(translate.inventory(wb.DirWorld(root)))
    assert inv["objects"] == [{"path": "bench/tote", "class": "tote"},
                              {"path": "bench/tote/gear", "class": "gear"}]


# ---- the wrapper -------------------------------------------------------------------------------

def test_the_node_file_loads_without_rclpy_and_keeps_every_decision_in_translate():
    node = importlib.import_module("wfs_node")                   # must not need rclpy to be imported
    assert callable(node.main)
    src = (ROOT / "host" / "ros2" / "wfs_node.py").read_text()
    tree_ = ast.parse(src)
    top = {n.name for n in tree_.body if isinstance(n, ast.FunctionDef)}
    assert top == {"main"}                                       # nothing outside main to test
    assert "PLACEHOLDER" in src and "VERIFY with ROS 2" in src
    for call in ("move_result", "inventory"):
        assert f"translate.{call}(" in src
    for banned in ("json.", "split_path", ".move("):             # the wrapper must not decide anything
        assert banned not in src


def test_topics_are_the_documented_ones():
    assert (translate.TOPIC_MOVE, translate.TOPIC_MOVE_RESULT, translate.TOPIC_INVENTORY) == (
        "/wfs/move", "/wfs/move_result", "/wfs/inventory")
