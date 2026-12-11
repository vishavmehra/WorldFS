"""The C side of the dry run: ctypes mirrors of the shared structs, and the shared library.

The library is the repository's own planner and referee sources plus tests/dry/dry_shim.c,
built by gcc into a temporary folder keyed by the source text (never into the repo). Every
mirror is checked against the sizes the headers pin with _Static_assert (shm.h) or against the
library itself, so a changed layout stops the run instead of reading garbage.
"""
import ctypes
import hashlib
import os
import shutil
import subprocess
import tempfile
from ctypes import (POINTER, Structure, c_char, c_double, c_float, c_int, c_uint8, c_uint32,
                    c_uint64, c_void_p, sizeof)
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NJ = 7
MAX_OBJECTS, MAX_PLACES, MAX_SAMPLES, N_STAGES, N_GRASPS = 64, 32, 40000, 6, 8

# shm.h: _Static_assert(sizeof(...) == N). The mirrors must agree.
SHM_SIZES = {"Pose": 56, "Object": 256, "Place": 184, "Scene": 22312, "Sample": 176,
             "Slot": 7040024}


class Pose(Structure):
    _fields_ = [("p", c_double * 3), ("q", c_double * 4)]


class Object(Structure):
    _fields_ = [("id", c_uint32), ("parent_id", c_uint32), ("name", c_char * 48),
                ("cls", c_char * 36), ("shape", c_uint32),
                ("size", c_double * 3), ("pose", Pose), ("pos_var", c_double),
                ("mass_kg", c_double), ("mass_src", c_uint32), ("confidence", c_float),
                ("color_rgb", c_uint8 * 3), ("fragile", c_uint8), ("container", c_uint8),
                ("height_unknown", c_uint8), ("_pad1", c_uint8 * 2), ("state", c_uint32),
                ("uid", c_uint32), ("gid", c_uint32), ("mode", c_uint32), ("t_first_ns", c_uint64),
                ("t_seen_ns", c_uint64), ("t_moved_ns", c_uint64), ("locked_by_pid", c_uint32),
                ("_pad2", c_uint32)]


class Place(Structure):
    _fields_ = [("id", c_uint32), ("parent_id", c_uint32), ("name", c_char * 48),
                ("pose", Pose), ("extent", c_double * 2), ("load_limit_kg", c_double),
                ("opening", c_double * 3), ("is_container", c_uint8), ("is_zone", c_uint8),
                ("_pad0", c_uint8 * 2), ("uid", c_uint32), ("gid", c_uint32), ("mode", c_uint32),
                ("t_changed_ns", c_uint64)]


class Scene(Structure):
    _fields_ = [("version", c_uint32), ("seq", c_uint32), ("t_frame_ns", c_uint64),
                ("n_objects", c_uint32), ("n_places", c_uint32),
                ("objects", Object * MAX_OBJECTS), ("places", Place * MAX_PLACES),
                ("hand_present", c_uint32), ("_pad_hand", c_uint32), ("t_hand_ns", c_uint64)]


class Sample(Structure):
    _fields_ = [("q", c_double * NJ), ("qd", c_double * NJ), ("qdd", c_double * NJ),
                ("grip_m", c_double)]


class Slot(Structure):
    _fields_ = [("handle", c_uint32), ("n_samples", c_uint32), ("object_id", c_uint32),
                ("_pad0", c_uint32), ("duration_s", c_double), ("s", Sample * MAX_SAMPLES)]


class Obb(Structure):
    _fields_ = [("pose", Pose), ("half", c_double * 3)]


class MoveReq(Structure):
    _fields_ = [("req_id", c_uint32), ("dest_id", c_uint32), ("obj", c_void_p), ("dest", Pose),
                ("obstacles", c_void_p), ("n_obstacles", c_int), ("pick_support", c_int),
                ("place_support", c_int), ("q_start", c_double * NJ), ("speed_frac", c_double),
                ("now_ms", c_void_p), ("clock_ctx", c_void_p), ("place_top_unknown", c_int)]


class MovePlan(Structure):
    _fields_ = [("n_samples", c_int), ("n_wp", c_int), ("n_transit_wp", c_int),
                ("grasp_index", c_int), ("idx_grasped", c_int), ("idx_released", c_int),
                ("tool_pick", Pose), ("tool_place", Pose), ("place_index", c_int),
                ("place_yaw_rad", c_double), ("grip_hold_m", c_double), ("grip_close_m", c_double),
                ("fail_step", c_int), ("idx_home", c_int), ("idx_place_app", c_int)]


class Attempt(Structure):                 # dry_attempt_t in tests/dry/dry_shim.c
    _fields_ = [("err", c_int), ("stage", c_int), ("ik_ok", c_int), ("_pad0", c_int),
                ("width_m", c_double), ("yaw_rad", c_double), ("depth_m", c_double),
                ("tool", Pose), ("q", (c_double * NJ) * N_STAGES)]


class LayoutError(RuntimeError):
    pass


# ---- the shared library -----------------------------------------------------------------------

LIB_SOURCES = [
    "tests/dry/dry_shim.c",                  # includes qnx/plan/segments.c itself
    "qnx/plan/collide.c", "qnx/plan/grasp.c", "qnx/plan/path.c", "qnx/plan/rrt.c",
    "qnx/plan/traj.c", "qnx/plan/kin.c", "qnx/plan/ik.c",
    "qnx/common/math3d.c", "qnx/common/matn.c",
    "qnx/referee/checks.c", "qnx/referee/placement.c", "qnx/referee/stability.c",
    "qnx/referee/rules.c", "qnx/referee/rules_match.c", "qnx/referee/rules_form.c",
    "qnx/referee/why.c", "qnx/referee/payload.c", "qnx/referee/inputs.c", "qnx/referee/upright.c",
]
LIB_INCLUDES = ["qnx/common", "qnx/plan", "qnx/referee"]


def have_gcc():
    return shutil.which("gcc") is not None


def _source_digest():
    h = hashlib.sha256()
    for d in LIB_INCLUDES:
        for f in sorted((ROOT / d).glob("*.[ch]")):
            h.update(f.name.encode())
            h.update(f.read_bytes())
    h.update((ROOT / "tests/dry/dry_shim.c").read_bytes())
    return h.hexdigest()[:16]


def build_library():
    """gcc -shared into a temporary folder keyed by the sources, so a second run reuses it."""
    ext = ".dll" if os.name == "nt" else ".so"
    out_dir = Path(tempfile.gettempdir()) / f"worldfs_dry_{_source_digest()}"
    lib = out_dir / f"worldfs_plan{ext}"
    if lib.is_file():
        return lib
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp = out_dir / f"build_{os.getpid()}{ext}"
    cmd = ["gcc", "-shared", "-O2", "-std=c11", "-Wall", "-Wextra"]
    if os.name == "nt":
        cmd.append("-static-libgcc")           # the DLL then needs no MSYS2 runtime on its path
    cmd += [f"-I{ROOT / d}" for d in LIB_INCLUDES]
    if "collide_check_arm_contact" in (ROOT / "qnx/plan/collide.h").read_text():
        cmd.append("-DDRY_HAVE_CONTACT=1")     # the planner with support-aware contact stages
    if "collide_check_arm_contact" in (ROOT / "qnx/plan/collide.h").read_text():
        cmd.append("-DDRY_HAVE_CONTACT=1")       # the planner with support-aware contact stages
    cmd += ["-o", str(tmp)] + [str(ROOT / s) for s in LIB_SOURCES]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    if r.returncode != 0:
        raise RuntimeError(f"gcc failed:\n{r.stderr[-3000:]}")
    os.replace(tmp, lib)
    return lib


@lru_cache(maxsize=1)
def native():
    """Load the library and check every mirrored struct against the C side."""
    mirrors = {name: globals()[name] for name in SHM_SIZES}
    for name, want in SHM_SIZES.items():
        if sizeof(mirrors[name]) != want:
            raise LayoutError(f"ctypes {name} is {sizeof(mirrors[name])} bytes, shm.h says {want}")
    lib = ctypes.CDLL(str(build_library()))
    lib.dry_size_of.restype = ctypes.c_size_t
    lib.dry_size_of.argtypes = [ctypes.c_char_p]
    for cname, cls in (("wfs_obb_t", Obb), ("wfs_move_req_t", MoveReq),
                       ("wfs_move_plan_t", MovePlan), ("dry_attempt_t", Attempt)):
        want = lib.dry_size_of(cname.encode())
        if want != sizeof(cls):
            raise LayoutError(f"ctypes {cname} is {sizeof(cls)} bytes, the library says {want}")
    lib.scratch_size = lib.dry_size_of(b"wfs_seg_scratch_t")
    lib.segments_plan_move.restype = c_int
    lib.segments_plan_move.argtypes = [POINTER(MoveReq), c_void_p, POINTER(Sample), c_int,
                                       POINTER(MovePlan)]
    lib.dry_judge.restype = c_int
    lib.dry_judge.argtypes = [POINTER(Scene), c_uint32, c_uint32, c_uint64, c_uint32, c_uint32,
                              POINTER(c_uint32), c_uint32, POINTER(c_double), POINTER(c_double),
                              ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    lib.dry_rules_load.restype = c_int
    lib.dry_rules_load.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
    lib.dry_errno.restype = c_int
    lib.dry_errno.argtypes = [ctypes.c_char_p]
    lib.dry_diagnose.restype = c_int
    lib.dry_diagnose.argtypes = [POINTER(MoveReq), c_void_p, POINTER(Attempt)]
    lib.dry_clearances.restype = None
    lib.dry_clearances.argtypes = [POINTER(c_double), c_void_p, POINTER(Pose), c_void_p, c_int,
                                   c_int, POINTER(c_double), POINTER(c_int), POINTER(c_double)]
    lib.now_ms_addr = ctypes.cast(lib.dry_now_ms, c_void_p).value
    rules = (ROOT / "data" / "site.rules").read_bytes()    # the warehouse's site rules, always on
    bad = lib.dry_rules_load(rules, len(rules))
    if bad:
        raise RuntimeError(f"data/site.rules: the referee's parser refuses line {bad}")
    return lib


def errno_of(name):
    """The value of an errno name in the C headers the referee was built with."""
    value = native().dry_errno(name.encode())
    if value < 0:
        raise KeyError(name)
    return value
