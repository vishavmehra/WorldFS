"""host/mount/world_backend.py: the interface every host bridge uses to reach /world.

Run against the scripted tree (host/mount/scripted.py: the dashboard's own scripted world written out
as directories) and against plain directories. Nothing here touches QNX or a real /world.
"""
import errno
import os
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "mount"))

import scripted                                               # noqa: E402
import world_backend as wb                                    # noqa: E402
from world_backend import DirWorld, WorldError                # noqa: E402


@pytest.fixture
def world():
    w, cleanup = scripted.open_scripted()
    yield w
    cleanup()


def make_link(link, target):
    """A symbolic link, or on Windows (where that needs a privilege) a junction: both leave the tree."""
    try:
        os.symlink(target, link, target_is_directory=True)
    except OSError:
        if os.name != "nt":
            raise
        subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], check=True,
                       capture_output=True)


def tree(w):
    return sorted(os.path.relpath(os.path.join(d, n), w.root) for d, dn, fn in os.walk(w.root)
                  for n in dn + fn)


# ---- names -------------------------------------------------------------------------------------

@pytest.mark.parametrize("path, parts", [
    ("", ()), ("shelf", ("shelf",)), ("shelf/upper/gear.2", ("shelf", "upper", "gear.2")),
    ("shelf/gear/.pose", ("shelf", "gear", ".pose")), (".wfs/status", (".wfs", "status")),
    ("lost+found/unknown.1", ("lost+found", "unknown.1")),
])
def test_names_the_tree_uses_are_accepted(path, parts):
    assert wb.split_path(path) == parts


@pytest.mark.parametrize("path", [
    "/etc/passwd", "/", "../x", "a/../b", "a/./b", ".", "..", "a/..", "a//b", "a/", "a\\b",
    "C:\\Windows", "C:", "c:/x", "a:b", "a b", "a\x00b", "a\nb", "x" * 65, "a/" * 9 + "b", "...", "a.",
    "%2e%2e", "a/%2e%2e/b", "\u00e9", "a;b", "a*b", "a?b", "~", "$HOME", "a|b",
])
def test_everything_else_is_refused_before_a_file_is_touched(path):
    with pytest.raises(WorldError) as e:
        wb.split_path(path)
    assert e.value.name == "EINVAL"


@pytest.mark.skipif(os.name != "nt", reason="device names are only a hazard on Windows")
@pytest.mark.parametrize("seg", ["nul", "CON", "aux.txt", "com1", "LPT9.x"])
def test_windows_device_names_are_refused(seg):
    with pytest.raises(WorldError):
        wb.split_path("shelf/" + seg)


def test_a_path_that_is_not_a_string_is_refused():
    for bad in (None, 5, b"shelf", ["shelf"]):
        with pytest.raises(WorldError):
            wb.split_path(bad)


# ---- reading -----------------------------------------------------------------------------------

def test_stat_names_a_place_an_object_and_a_property(world):
    assert world.stat("shelf").kind == "place"
    assert world.stat("shelf/gear").kind == "object"
    p = world.stat("shelf/gear/.mass")
    assert p.kind == "property" and p.size == len(b"0.310 kg (estimated)\n") and not p.is_dir
    assert world.stat("").kind == "place" and world.stat("").name == ""


def test_listdir_is_sorted_and_includes_property_files(world):
    names = [e.name for e in world.listdir("shelf/gear")]
    assert names == sorted(names) == [".class", ".mass", ".state"]
    assert [e.name for e in world.listdir("shelf")] == ["bearing", "gear", "solvent", "vial"]
    assert {e.name for e in world.listdir("")} >= {".wfs", "bench", "inbox", "orders", "shelf", "unsorted"}


def test_read_gives_the_text_of_a_property_and_of_a_control_file(world):
    assert world.read("shelf/gear/.mass") == b"0.310 kg (estimated)\n"
    assert world.read("shelf/gear/.class") == b"gear\n"
    assert world.read(".wfs/status").startswith(b"WorldFS 0.1.0")


def test_read_stops_at_the_limit(world):
    assert world.read(".wfs/status", 7) == b"WorldFS"


def test_read_of_a_place_and_of_a_missing_name_are_refused_with_the_errno(world):
    with pytest.raises(WorldError) as e:
        world.read("shelf")
    assert e.value.name == "EISDIR"
    with pytest.raises(WorldError) as e:
        world.read("shelf/nothing/.mass")
    assert e.value.name == "ENOENT"
    with pytest.raises(WorldError) as e:
        world.listdir("shelf/gear/.mass")
    assert e.value.name == "ENOTDIR"


@pytest.mark.skipif(not hasattr(os, "mkfifo"), reason="a stream that never ends needs a FIFO (POSIX)")
def test_read_does_not_wait_for_a_stream_that_has_no_data(tmp_path):
    # .wfs/events never ends (FS-77): a read must return what is there and not block
    (tmp_path / ".wfs").mkdir()
    fifo = tmp_path / ".wfs" / "events"
    os.mkfifo(fifo)
    keep = os.open(fifo, os.O_RDWR)                  # a writer, so open() does not wait either
    try:
        os.write(keep, b"10:41:07.000 appear bench/apple\n")
        assert DirWorld(tmp_path).read(".wfs/events") == b"10:41:07.000 appear bench/apple\n"
        assert DirWorld(tmp_path).read(".wfs/events") == b""
    finally:
        os.close(keep)


# ---- moving ------------------------------------------------------------------------------------

def test_a_move_is_one_rename_and_the_name_follows_it(world):
    world.move("shelf/gear", "orders/1042/gear")
    assert world.stat("orders/1042/gear").kind == "object"
    with pytest.raises(WorldError):
        world.stat("shelf/gear")
    world.move("orders/1042/gear", "orders/1042/cog")          # a relabel in the same place
    assert world.read("orders/1042/cog/.class") == b"gear\n"


def test_the_three_scripted_refusals_carry_the_errno_and_the_sentence(world):
    before = tree(world)
    for src, dst, name, words in [
        ("bench/motor", "shelf/motor", "EFBIG", "motor is about 3.1 kg"),
        ("shelf/solvent", "bench/solvent", "EACCES", "solvent belongs to stock:supervisor"),
        ("shelf/vial", "shelf/gear/vial", "ENOTDIR", "shelf/gear is not a place"),
    ]:
        with pytest.raises(WorldError) as e:
            world.move(src, dst)
        assert e.value.name == name and words in e.value.why, e.value
        assert words in world.why()
    assert tree(world) == before                              # zero motion on a refusal


def test_a_move_that_works_clears_the_last_refusal(world):
    with pytest.raises(WorldError):
        world.move("bench/motor", "shelf/motor")
    assert world.why() != ""
    world.move("shelf/vial", "orders/1042/vial")
    assert world.why() == ""


@pytest.mark.parametrize("src, dst, name", [
    ("shelf/none", "bench/none", "ENOENT"),
    ("shelf/gear", "bench/apple", "EEXIST"),                  # matter is never replaced (FS-53)
    ("shelf/gear", "orders", "EEXIST"),                       # not even an empty place
    ("shelf/gear", "shelf/gear/inner", "EINVAL"),             # into itself (FS-55)
    ("shelf/gear", "shelf/gear", "EINVAL"),
    ("", "shelf/x", "EPERM"),
    ("shelf/gear", "", "EPERM"),
    ("shelf/gear", "nowhere/at/all", "ENOENT"),
])
def test_refusals_the_bridge_makes_itself(world, src, dst, name):
    before = tree(world)
    with pytest.raises(WorldError) as e:
        world.move(src, dst)
    assert e.value.name == name
    assert tree(world) == before


def test_a_move_of_a_bad_path_is_refused_before_anything_is_looked_up(world):
    for src, dst in [("shelf/gear", "../outside"), ("/etc", "shelf/x"), ("shelf/gear", "C:\\x")]:
        with pytest.raises(WorldError) as e:
            world.move(src, dst)
        assert e.value.name == "EINVAL"


def test_an_oserror_from_the_tree_becomes_its_errno_name_and_why_sentence(tmp_path):
    (tmp_path / ".wfs").mkdir()
    (tmp_path / ".wfs" / "why").write_text("No free spot for gear.\n", newline="\n")
    (tmp_path / "a" / "gear").mkdir(parents=True)
    (tmp_path / "b").mkdir()

    class Full(DirWorld):
        def _rename(self, s, d):
            raise OSError(errno.ENOSPC, "No space left on device")

    with pytest.raises(WorldError) as e:
        Full(tmp_path).move("a/gear", "b/gear")
    assert (e.value.name, e.value.why) == ("ENOSPC", "No free spot for gear.")


def test_a_refusal_sentence_is_one_clean_line_of_ascii(tmp_path):
    (tmp_path / ".wfs").mkdir()
    (tmp_path / ".wfs" / "why").write_bytes(b"line one\r\nline\ttwo \x1b[31mred\x00 \xc3\xa9" + b"z" * 400)
    out = DirWorld(tmp_path).why()
    assert out.startswith("line one line two [31mred") and len(out) <= wb.WHY_MAX
    assert all(" " <= c <= "~" for c in out)


# ---- links that leave the tree -----------------------------------------------------------------

@pytest.fixture
def linked(tmp_path):
    out = tmp_path / "outside"
    out.mkdir()
    (out / "secret.txt").write_text("not for the bridge\n", newline="\n")
    root = tmp_path / "world"
    (root / "shelf" / "gear").mkdir(parents=True)
    (root / "shelf" / "gear" / ".class").write_text("gear\n", newline="\n")
    make_link(root / "escape", out)
    make_link(root / "shelf" / "gear" / "via", out)
    return DirWorld(root), out


def test_a_link_out_of_the_tree_is_not_listed_and_not_followed(linked):
    w, out = linked
    assert "escape" not in [e.name for e in w.listdir("")]
    assert "via" not in [e.name for e in w.listdir("shelf/gear")]
    for fn, args in ((w.stat, ("escape",)), (w.listdir, ("escape",)), (w.read, ("escape/secret.txt",)),
                     (w.stat, ("shelf/gear/via/secret.txt",))):
        with pytest.raises(WorldError) as e:
            fn(*args)
        assert e.value.name == "EACCES"


def test_a_move_through_a_link_out_of_the_tree_is_refused_both_ways(linked):
    w, out = linked
    with pytest.raises(WorldError) as e:
        w.move("shelf/gear", "escape/gear")
    assert e.value.name == "EACCES" and not (out / "gear").exists()
    with pytest.raises(WorldError) as e:
        w.move("escape/secret.txt", "shelf/secret.txt")
    assert e.value.name == "EACCES" and (out / "secret.txt").exists()
    assert (Path(w.root) / "shelf" / "gear").exists()


def test_a_link_that_stays_inside_the_tree_is_served(tmp_path):
    root = tmp_path / "world"
    (root / "shelf" / "gear").mkdir(parents=True)
    (root / "shelf" / "gear" / ".class").write_text("gear\n", newline="\n")
    (root / "by-class").mkdir()
    make_link(root / "by-class" / "gear", root / "shelf" / "gear")
    w = DirWorld(root)
    assert [e.name for e in w.listdir("by-class")] == ["gear"]
    assert w.read("by-class/gear/.class") == b"gear\n"


# ---- the table ---------------------------------------------------------------------------------

SPEC_8_1 = ("EACCES EPERM EMLINK EEXIST ENOTDIR EINVAL EFBIG ENOSPC ERANGE EHOSTUNREACH ENOTEMPTY EBUSY "
            "ESTALE EIO ECANCELED EROFS EAGAIN EINTR ENOENT").split()


def test_every_errno_of_spec_8_1_has_a_status_and_the_statuses_are_the_documented_ones(world):
    assert set(SPEC_8_1) <= set(wb.HTTP_STATUS)
    assert [wb.http_status(n) for n in "EFBIG ENOSPC EACCES EBUSY EEXIST ENOENT EROFS".split()] == \
        [413, 507, 403, 423, 412, 404, 403]
    assert wb.http_status("EWHATEVER") == 500
    assert all(400 <= s < 600 for s in wb.HTTP_STATUS.values())


def test_the_world_interface_has_five_methods_and_nothing_is_implemented_by_default():
    base = wb.World()
    for call in (lambda: base.stat(""), lambda: base.listdir(""), lambda: base.read(""),
                 lambda: base.move("a", "b")):
        with pytest.raises(NotImplementedError):
            call()
    assert base.why() == ""
