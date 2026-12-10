"""codelab/greenhouse.py (a five-method world over a dict) and the scripted.py command line.

The greenhouse is the codelab's example of "mount anything", so it is held to the same World
contract the bridges rely on: names and kinds, refusals as WorldError with an errno name and a
sentence, and no change to the tree for a refused move. scripted.py DIR is the codelab's way of
writing the scripted tree to disk.
"""
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "codelab"))
sys.path.insert(0, str(ROOT / "host" / "mount"))

import greenhouse                                          # noqa: E402
import scripted                                            # noqa: E402
from world_backend import WorldError                       # noqa: E402


@pytest.fixture
def gh():
    return greenhouse.Greenhouse()


def refusal_of(fn, *args):
    with pytest.raises(WorldError) as e:
        fn(*args)
    return e.value


def refusal(world, src, dst):
    return refusal_of(world.move, src, dst)


def names(world, path):
    return [(e.name, e.kind) for e in world.listdir(path)]


def test_the_tree_has_places_plants_and_properties(gh):
    assert names(gh, "") == [(".temp", "property"), ("bench", "place"), ("cold-frame", "place")]
    assert ("basil", "object") in names(gh, "bench")
    assert names(gh, "bench/basil") == [(".class", "property"), (".min_temp", "property")]
    assert gh.read("bench/basil/.class") == b"basil\n"
    assert gh.read("cold-frame/.temp") == b"4 C\n"
    assert gh.stat("bench/basil").kind == "object" and gh.stat("bench").kind == "place"
    assert gh.stat("bench/basil/.class").kind == "property" and gh.stat("bench/basil/.class").size == 6


def test_a_read_honours_the_limit_and_refuses_places_and_unknown_names(gh):
    assert gh.read("bench/basil/.class", 2) == b"ba"
    assert refusal_of(gh.read, "bench").name == "EISDIR"
    assert refusal_of(gh.read, "bench/nothing").name == "ENOENT"
    assert refusal_of(gh.stat, "bench/basil/.nothing").name == "ENOENT"
    assert refusal_of(gh.listdir, "bench/basil/.class").name == "ENOTDIR"


def test_a_path_the_bridges_would_refuse_is_refused_here_too(gh):
    for bad in ("/bench", "bench//basil", "bench/../x", "bench/ba sil", "a" * 65):
        assert refusal_of(gh.stat, bad).name == "EINVAL", bad


def test_a_good_move_changes_the_tree_and_clears_the_last_refusal(gh):
    refusal(gh, "bench/orchid", "cold-frame/orchid")
    assert gh.why() != ""
    gh.move("cold-frame/kale", "bench/kale")
    assert ("kale", "object") in names(gh, "bench") and ("kale", "object") not in names(gh, "cold-frame")
    assert gh.why() == ""
    gh.move("bench/kale", "bench/leaf")                       # a rename in place is a move too
    assert ("leaf", "object") in names(gh, "bench")


def test_a_refused_move_names_the_errno_and_changes_nothing(gh):
    before = (names(gh, "bench"), names(gh, "cold-frame"))
    e = refusal(gh, "bench/orchid", "cold-frame/orchid")
    assert (e.name, e.why) == ("ERANGE", "orchid needs 15 C or more; cold-frame is 4 C.")
    assert gh.why() == e.why
    assert refusal(gh, "bench/basil", "bench/orchid").name == "EEXIST"
    assert refusal(gh, "bench/basil", "bench/orchid/basil").name == "ENOTDIR"
    assert refusal(gh, "bench/basil", "shed/basil").name == "ENOENT"
    assert refusal(gh, "bench/nothing", "cold-frame/x").name == "ENOENT"
    assert refusal(gh, "bench", "cold-frame/bench").name == "EPERM"
    assert refusal(gh, "", "bench/x").name == "EPERM"
    assert (names(gh, "bench"), names(gh, "cold-frame")) == before


def test_each_end_can_be_served_by_its_own_bridge(gh):
    import davserver
    import rest_server
    for make in (davserver.make_server, rest_server.make_server):
        srv = make(gh, "127.0.0.1", 0)
        assert srv.server_port > 0
        srv.server_close()


def test_scripted_py_writes_the_tree_into_a_new_or_empty_directory_and_refuses_a_full_one(tmp_path):
    target = tmp_path / "w"
    run = lambda *a: subprocess.run([sys.executable, str(ROOT / "host" / "mount" / "scripted.py"), *a],
                                    capture_output=True, text=True)
    r = run(str(target))
    assert r.returncode == 0 and "not WorldFS" in r.stdout
    assert (target / "shelf" / "gear" / ".class").read_text() == "gear\n"
    again = run(str(target))
    assert again.returncode == 2 and "not empty" in again.stderr
    empty = tmp_path / "e"
    empty.mkdir()
    assert run(str(empty)).returncode == 0
    for args in ((), ("--help",), ("a", "b")):
        assert run(*args).returncode == 2
