"""Host-only physics rehearsal of one move (lane L16).

    truth (MuJoCo plant) -> wfs_scene_t -> referee_judge (where it rests, how fast)
        -> segments_plan_move (the real C planner, built as a shared library)
        -> a 1 kHz stand-in streams the samples to the plant in lock-step
        -> check the truth: is the object where the planner meant it to be?

Nothing here is wfs-ctrl: the stand-in only forwards each trajectory sample as one position
command with the gripper target the sample carries. It adds no gravity compensation, no grip
force logic and no retries, so what fails here is what the real controller would also be handed.

The plant is host/plant/plant.py, stepped directly: one apply_cmd, one step and one state() per
tick is what lockstep_once does without the UDP socket. C side: dry_native.py.
"""
import ctypes
import hashlib
import json
import math
import os
import subprocess
import sys
import time
from ctypes import byref, c_double, c_uint32, c_void_p
from pathlib import Path

import numpy as np

from dry_obstacles import object_box, place_solids, support_index, yaw_of
from dry_native import (MAX_SAMPLES, N_GRASPS, NJ, ROOT, Attempt, MoveReq, MovePlan, Obb, Pose,
                        Scene, Slot, have_gcc, native)  # noqa: F401  (have_gcc: for the tests)

ARM_DIR = Path("host/plant/models/menagerie/franka_emika_panda")


def _arm_model_fallback():
    """A lane worktree has no arm model; use the one in the main checkout (read only)."""
    if os.environ.get("WFS_ARM_MODEL_DIR") or (ROOT / ARM_DIR / "panda.xml").is_file():
        return
    try:
        out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                             cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return
    main = Path(out).parent
    if (main / ARM_DIR / "panda.xml").is_file():
        os.environ["WFS_ARM_MODEL_DIR"] = str(main / ARM_DIR)


_arm_model_fallback()
sys.path.insert(0, str(ROOT / "host" / "plant"))

import bridges  # noqa: E402
import cfg  # noqa: E402
import plant as plant_mod  # noqa: E402
import scene  # noqa: E402

SCENE_XML = ROOT / "data" / "warehouse_scene.xml"
SCENE_YAML = ROOT / "tests" / "scenes" / "warehouse.yaml"
WALKTHROUGH_MOVE = ("gear", "orders/1042")
SHAPE = {"box": 0, "cylinder": 1, "sphere": 2}
NOW_NS = 100 * 10**9

# Success criteria: fixed, never loosened after a result. The slip and drop numbers only label
# events in the report; they decide nothing.
SUCCESS_Z_TOL_M = 0.005
SUCCESS_TILT_MAX_DEG = 10.0
OTHERS_MOVED_MAX_M = 0.005
NOISE_POS_M = 0.002          # --noise: every object moved by up to this in x and y ...
NOISE_YAW_DEG = 2.0          # ... and turned by up to this about the vertical
SETTLE_TICKS = 1000          # 1 s of simulated time after the last sample
SLIP_M = 0.003               # the object moved this far in the hand after the grasp: a slip
SLIP_ROT_DEG = 5.0
DROP_M = 0.020               # ... this far: it has left the hand
GRASP_SETTLE_TICKS = 50      # the reference hand-to-object pose is taken this long after closing

SEG_ERR = {-1: "WFS_SEG_ERR_ARGS", -2: "WFS_SEG_ERR_GRASP", -3: "WFS_SEG_ERR_IK",
           -4: "WFS_SEG_ERR_BLOCKED", -5: "WFS_SEG_ERR_NO_PATH", -6: "WFS_SEG_ERR_TRAJ"}
STAGE_NAME = {0: "grasp or IK", 1: "start to approach (arm only, RRT)", 2: "descent to the grasp",
              3: "lift with the object", 4: "carry (object in hand, RRT)",
              5: "lowering onto the destination", 6: "retreat"}
PART_NAME = {1: "link1", 2: "link2", 3: "link3", 4: "link4", 5: "link5", 6: "link6",
             7: "link7", 8: "hand", 9: "left_finger", 10: "right_finger", 11: "held object"}
# stage -> (from, to, object in hand, which support). Keys index Attempt.q, except "start".
STAGE_PATH = {1: ("start", 0, False, None), 2: (0, 1, False, "pick"), 3: (1, 2, True, "pick"),
              4: (2, 3, True, None), 5: (3, 4, True, "place"), 6: (4, 5, False, "place")}


# ---- the scene block, filled from the plant's truth -------------------------------------------

def _set_pose(dst, p, q=(1.0, 0.0, 0.0, 0.0)):
    for i in range(3):
        dst.p[i] = p[i]
    for i in range(4):
        dst.q[i] = q[i]


def tilt_deg(q):
    """Angle between the body's z axis and the world z axis."""
    w, x, y, z = q
    c = max(-1.0, min(1.0, 1 - 2 * (x * x + y * y)))
    return math.degrees(math.acos(c))


class World:
    """The scene block for the warehouse scene, with the plant's settled poses in it.

    Places come from the scene YAML, objects from MuJoCo. A container's place pose is its rim
    (the top of the opening) and `opening` is the inside, as the referee reads them; a surface's
    pose is the centre of its top."""

    def __init__(self, plant, at=None, edit=None):
        """at: {object name: place name} for objects that are no longer where the YAML left
        them (an earlier move of the same script). edit(yaml) may change the YAML and returns
        {name: (plant body, (dx, dy, dz))} for objects whose pose is another body's, shifted
        (for a paper-only scene: names the plant does not have)."""
        self.yaml = scene.load_yaml(SCENE_YAML)
        for ob in self.yaml["objects"]:
            ob["at"] = (at or {}).get(ob["name"], ob["at"])
        alias = edit(self.yaml) if edit else {}
        self.sc = Scene()
        self.sc.version = 1
        self.sc.t_frame_ns = NOW_NS
        self.place_id, self.object_id, self.place_def, self.object_def = {}, {}, {}, {}
        for i, pl in enumerate(self.yaml["places"]):
            self._add_place(i + 1, pl)
        for i, ob in enumerate(self.yaml["objects"]):
            body, (dx, dy, dz) = alias.get(ob["name"], (ob["name"], (0, 0, 0)))
            (x, y, z), q = plant.object_pose(body)
            self._add_object(100 + i, ob, ((x + dx, y + dy, z + dz), q))
        self.sc.n_places = len(self.place_id)
        self.sc.n_objects = len(self.object_id)

    def _add_place(self, pid, pl):
        c = self.sc.places[pid - 1]
        c.id = pid
        c.name = pl["name"].encode()
        ox, oy, oz = pl["origin"]
        dx, dy = pl["size"][0], pl["size"][1]
        c.extent[0], c.extent[1] = dx, dy
        if pl["kind"] == "container":
            h, t = pl["size"][2], scene.FLOOR_T
            _set_pose(c.pose, (ox, oy, oz + h))
            c.opening[0], c.opening[1], c.opening[2] = dx - 2 * t, dy - 2 * t, h - t
            c.is_container = 1
        else:
            _set_pose(c.pose, (ox, oy, oz))
            c.is_zone = 1 if pl["kind"] == "zone" else 0
        self.place_id[pl["name"]] = pid
        self.place_def[pl["name"]] = pl

    def _add_object(self, oid, ob, pose):
        model = ob["model"]
        cls = scene.CLASSES[model]
        idx = len(self.object_id)
        c = self.sc.objects[idx]
        c.id = oid
        c.parent_id = self.place_id[ob["at"]]
        c.name = ob["name"].encode()
        c.cls = model.encode()
        c.shape = SHAPE[cls["shape"]]
        for i, s in enumerate(scene.shm_size(model)):
            c.size[i] = s
        _set_pose(c.pose, *pose)
        c.pos_var = 1e-6
        c.mass_kg = cls["mass"]
        c.mass_src = 2                                  # MASS_MEASURED
        c.confidence = 0.95
        rgba = cls.get("rgba") or cls["parts"][0][5]
        for i in range(3):
            c.color_rgb[i] = int(round(255 * rgba[i]))
        c.fragile = 1 if ob.get("fragile") else 0
        c.state = 0                                     # ST_RESTING
        c.t_first_ns = c.t_seen_ns = NOW_NS - 100 * 10**6
        self.object_id[ob["name"]] = oid
        self.object_def[ob["name"]] = (idx, ob)

    def obj(self, name):
        return self.sc.objects[self.object_def[name][0]]

    def place_of(self, name):
        return self.object_def[name][1]["at"]

    def move_on_paper(self, name, dst, placement):
        """Pretend an approved move happened: the object is in dst, at the referee's pose."""
        o = self.obj(name)
        o.parent_id = self.place_id[dst]
        _set_pose(o.pose, placement[:3], placement[3:7])
        self.object_def[name][1]["at"] = dst

    def half_height(self, name):
        o = self.obj(name)
        return o.size[0] if o.shape == 2 else o.size[2] / 2


def _obb(centre, half, yaw=0.0):
    o = Obb()
    _set_pose(o.pose, centre, (math.cos(yaw / 2), 0.0, 0.0, math.sin(yaw / 2)))
    for i in range(3):
        o.half[i] = half[i]
    return o


class Plan:
    """One planning request, kept whole so a failure can be diagnosed afterwards."""

    def __init__(self, world, plant, obj, dst, placement, speed, req_id):
        lib = native()
        sc = world.sc
        solids = place_solids(sc)
        self.tags = [(n, k) for n, k, _, _ in solids]
        boxes = [_obb(c, h) for _, _, c, h in solids]
        for i in range(sc.n_objects):
            ob = sc.objects[i]
            if ob.name.decode() != obj:
                c, h, yaw = object_box(ob)
                boxes.append(_obb(c, h, yaw))
                self.tags.append((ob.name.decode(), "object"))
        self.n_obs = len(boxes)
        self.arr = (Obb * self.n_obs)(*boxes)

        def support(place, xy):
            kind = "floor" if world.place_def[place]["kind"] == "container" else "block"
            return support_index(solids, place, kind, xy)

        self.pick_sup = support(world.object_def[obj][1]["at"], world.obj(obj).pose.p[:2])
        self.place_sup = support(dst, placement[:2])
        self.dest = Pose()
        _set_pose(self.dest, placement[0:3], placement[3:7])
        self.obj = world.obj(obj)
        self.q_start = tuple(plant.state().q)
        r = self.req = MoveReq()
        r.req_id, r.dest_id = req_id, world.place_id[dst]
        r.obj = ctypes.cast(byref(self.obj), c_void_p).value
        r.dest = self.dest
        r.obstacles = ctypes.cast(self.arr, c_void_p).value
        r.n_obstacles, r.pick_support, r.place_support = self.n_obs, self.pick_sup, self.place_sup
        for i, q in enumerate(self.q_start):
            r.q_start[i] = q
        r.speed_frac = speed
        r.now_ms = lib.now_ms_addr
        self.scratch = ctypes.create_string_buffer(lib.scratch_size)
        self.slot = Slot()
        self.slot.object_id = world.object_id[obj]
        self.mp = MovePlan()

    def run(self):
        """segments_plan_move. Returns (samples (n, 22) float64 or None, info dict)."""
        lib = native()
        t0 = time.perf_counter()
        n = lib.segments_plan_move(byref(self.req), self.scratch, self.slot.s, MAX_SAMPLES,
                                   byref(self.mp))
        info = {"code": n, "name": "OK" if n > 0 else SEG_ERR.get(n, str(n)),
                "plan_ms": round(1000 * (time.perf_counter() - t0), 1), "n_obstacles": self.n_obs}
        if n <= 0:
            return None, info
        mp = self.mp
        info.update({"n_samples": mp.n_samples, "n_wp": mp.n_wp, "n_transit_wp": mp.n_transit_wp,
                     "grasp_index": mp.grasp_index, "idx_grasped": mp.idx_grasped,
                     "idx_released": mp.idx_released, "tool_pick": list(mp.tool_pick.p),
                     "tool_place": list(mp.tool_place.p)})
        raw = np.frombuffer(self.slot, dtype=np.float64, count=n * 22, offset=Slot.s.offset)
        return raw.reshape(n, 22).copy(), info

    def tag(self, i):
        name, kind = self.tags[i]
        if kind == "object":
            return name
        return f"{name}:{kind}" + (f"#{i}" if self.tags.count((name, kind)) > 1 else "")

    def diagnose(self):
        """Why the plan failed: every grasp's stage and error, and for the grasp that got
        furthest, which obstacles the arm (or the object in its hand) is too close to."""
        lib = native()
        atts = (Attempt * N_GRASPS)()
        n = lib.dry_diagnose(byref(self.req), self.scratch, atts)
        out = {"grasps": [], "detail": None}
        for i in range(n):
            a = atts[i]
            g = {"i": i, "err": SEG_ERR.get(a.err, str(a.err)),
                 "failed_stage": STAGE_NAME.get(a.stage, a.stage),
                 "ik_ok": bool(a.ik_ok), "width_m": a.width_m,
                 "yaw_deg": math.degrees(a.yaw_rad), "depth_m": a.depth_m}
            if a.err != 0 and a.stage in STAGE_PATH:
                g["nearest"] = self._scan(a, i)["nearest"][:2]
            out["grasps"].append(g)
        if n > 0:
            best = max(range(n), key=lambda i: (atts[i].stage, -i))
            out["detail"] = self._scan(atts[best], best)
        return out

    def _scan(self, a, gi):
        """Clearance of the arm along the failing stage, per obstacle, worst first."""
        if a.stage not in STAGE_PATH:
            return {"grasp": gi, "stage": STAGE_NAME.get(a.stage, a.stage)}
        lib = native()
        k0, k1, held, sup = STAGE_PATH[a.stage]
        q0 = np.array(self.q_start if k0 == "start" else a.q[k0])
        q1 = np.array(a.q[k1])
        support = {None: -1, "pick": self.pick_sup, "place": self.place_sup}[sup]
        steps = 1 if a.stage in (1, 4) else 12     # an RRT stage has no straight line to scan
        n = self.n_obs
        worst = np.full(n + 2, 1e9)
        at_t = np.zeros(n + 2)
        dist, part = (c_double * (n + 2))(), (ctypes.c_int * (n + 2))()
        extra = (c_double * 2)()
        self_clear = joint_margin = 1e9
        nearest_part = np.zeros(n + 2, dtype=int)
        for j in range(steps + 1):
            t = j / steps
            q = (c_double * NJ)(*(q0 + (q1 - q0) * t))
            lib.dry_clearances(q, ctypes.cast(byref(self.obj), c_void_p).value,
                               byref(a.tool) if held else None,
                               ctypes.cast(self.arr, c_void_p).value, n, support, dist, part, extra)
            self_clear, joint_margin = min(self_clear, extra[0]), min(joint_margin, extra[1])
            d = np.frombuffer(dist, dtype=np.float64)
            better = d < worst
            worst[better], at_t[better] = d[better], t
            nearest_part[better] = np.frombuffer(part, dtype=np.int32)[better]
        order = np.argsort(worst[:n])[:4]
        return {"grasp": gi, "stage": STAGE_NAME[a.stage], "object_in_hand": held,
                "margin_m": cfg.get("WFS_COLLISION_MARGIN_M"),
                "nearest": [{"obstacle": self.tag(int(i)), "clearance_m": float(worst[i]),
                             "part": PART_NAME.get(int(nearest_part[i]), "?"),
                             "at": round(float(at_t[i]), 2)} for i in order],
                "arm_self_clearance_m": float(self_clear),
                "joint_limit_margin_rad": float(joint_margin),
                "links_to_support_m": float(worst[n]) if support >= 0 else None,
                "fingertip_above_support_m": float(worst[n + 1]) if support >= 0 else None,
                "tool_pick": list(a.tool.p)}


# ---- the stand-in controller and its measurements ---------------------------------------------

def _classify_geoms(plant):
    """Class code per geom: 0 other, 1 arm link, 2 hand or finger, 3 free object, 4 place."""
    import mujoco
    m = plant.model
    code = np.zeros(m.ngeom, dtype=np.int8)
    names = {}
    for g in range(m.ngeom):
        bn = mujoco.mj_id2name(m, mujoco.mjtObj.mjOBJ_BODY, int(m.geom_bodyid[g])) or ""
        names[g] = bn
        if bn in ("arm_hand", "arm_left_finger", "arm_right_finger"):
            code[g] = 2
        elif bn.startswith("arm_") and bn != "arm_mount":
            code[g] = 1
        elif bn in plant.objects:
            code[g] = 3
        elif bn.startswith("place_"):
            code[g] = 4
    return code, names


def stream(plant, world, obj, samples, info, grip_extra_m=0.0, req_id=1):
    """One position command per sample, one tick each, lock-step; then 1 s of hold. Returns the
    measurements. grip_extra_m > 0 is an experiment, never the faithful run: it commands the
    closed gripper that much tighter than the sample says."""
    import mujoco
    m, d = plant.model, plant.data
    code, gnames = _classify_geoms(plant)
    body = lambda n: mujoco.mj_name2id(m, mujoco.mjtObj.mjOBJ_BODY, n)  # noqa: E731
    hand, obody = body("arm_hand"), body(obj)
    others = {n: body(n) for n in plant.objects if n != obj}
    start_pos = {n: d.xpos[b].copy() for n, b in others.items()}
    force = cfg.get("WFS_ARM_GRIP_FORCE_FRAGILE_N" if world.obj(obj).fragile
                    else "WFS_ARM_GRIP_FORCE_N")
    grip_max = cfg.get("WFS_ARM_GRIP_MAX_M")
    n = len(samples)
    ig, ir = info["idx_grasped"], info["idx_released"]
    ref_p = ref_R = None
    track, rel_disp, rel_rot = np.zeros(n), np.zeros(n), np.zeros(n)
    events = {}
    slip_on = drop_on = False
    n_slip = n_drop = 0
    first_slip = first_drop = None
    max_other = {k: 0.0 for k in others}
    for k in range(n + SETTLE_TICKS):
        s = samples[min(k, n - 1)]
        grip = float(s[21])
        if grip_extra_m and grip < grip_max - 1e-9:
            grip = max(0.0, grip - grip_extra_m)
        plant.apply_cmd(bridges.ArmCmd(k, bridges.MODE_POSITION, tuple(map(float, s[:NJ])), grip,
                                       force, req_id))
        plant.step()
        st = plant.state(req_id)
        if k < n:
            track[k] = np.max(np.abs(np.asarray(st.q) - s[:NJ]))
        if d.ncon:                                         # the arm touching what it should not
            g1, g2 = d.contact.geom1, d.contact.geom2
            c1, c2 = code[g1], code[g2]
            arm1, arm2 = (c1 == 1) | (c1 == 2), (c2 == 1) | (c2 == 2)
            for i in np.nonzero(arm1 != arm2)[0]:
                a, b = (g1[i], g2[i]) if arm1[i] else (g2[i], g1[i])
                if code[b] == 4 or (code[b] == 3 and gnames[b] != obj):
                    kind = "arm_touches_place" if code[b] == 4 else "arm_touches_object"
                    e = events.setdefault((kind, f"{gnames[a]}|{gnames[b]}"), [k, 0])
                    e[1] += 1
        if ig <= k <= ir:                                  # the object in the hand
            Rh = d.xmat[hand].reshape(3, 3)
            p_rel = Rh.T @ (d.xpos[obody] - d.xpos[hand])
            R_rel = Rh.T @ d.xmat[obody].reshape(3, 3)
            if k == ig + GRASP_SETTLE_TICKS:
                ref_p, ref_R = p_rel, R_rel
            elif ref_p is not None and k > ig + GRASP_SETTLE_TICKS:
                disp = float(np.linalg.norm(p_rel - ref_p))
                c = max(-1.0, min(1.0, (np.trace(ref_R.T @ R_rel) - 1) / 2))
                rot = math.degrees(math.acos(c))
                if k < n:
                    rel_disp[k], rel_rot[k] = disp, rot
                is_slip = disp > SLIP_M or rot > SLIP_ROT_DEG
                if is_slip and not slip_on:
                    n_slip += 1
                    first_slip = k if first_slip is None else first_slip
                slip_on = is_slip
                is_drop = disp > DROP_M
                if is_drop and not drop_on:
                    n_drop += 1
                    first_drop = k if first_drop is None else first_drop
                drop_on = is_drop
        if k % 10 == 0:
            for nme, b in others.items():
                gone = float(np.linalg.norm(d.xpos[b] - start_pos[nme]))
                max_other[nme] = max(max_other[nme], gone)
    moved = {nme: float(np.linalg.norm(d.xpos[b] - start_pos[nme])) for nme, b in others.items()}
    for nme in moved:
        max_other[nme] = max(max_other[nme], moved[nme])
    imax = int(np.argmax(track))
    return {
        "final_pose": plant.object_pose(obj),
        "max_track_err_rad": float(track.max()), "max_track_err_tick": imax,
        "track_err_before_grasp": float(track[:ig].max()) if ig > 0 else 0.0,
        "track_err_holding": float(track[ig:ir].max()) if ir > ig else 0.0,
        "n_slip": n_slip, "first_slip_tick": first_slip, "n_drop": n_drop,
        "first_drop_tick": first_drop,
        "max_hand_disp_m": float(rel_disp.max()), "max_hand_rot_deg": float(rel_rot.max()),
        "others_moved_final_m": moved, "others_moved_max_m": max(max_other.values(), default=0.0),
        "worst_other": max(moved, key=moved.get) if moved else None,
        "arm_contacts": [{"kind": kind, "pair": key, "first_tick": e[0], "ticks": e[1]}
                         for (kind, key), e in sorted(events.items(),
                                                      key=lambda kv: kv[1][0])][:12],
        "state_hash": plant.state_hash(), "grip_force_n": force,
    }


def judge_physics(world, obj, dst, ph, referee):
    """The fixed success criteria, applied to the truth read back from MuJoCo."""
    pl = world.place_def[dst]
    ox, oy, oz = pl["origin"]
    if pl["kind"] == "container":
        t = scene.FLOOR_T
        ix, iy = pl["size"][0] / 2 - t, pl["size"][1] / 2 - t
        rest_z = oz + t + world.half_height(obj)
    else:
        ix, iy = pl["size"][0] / 2, pl["size"][1] / 2
        rest_z = oz + world.half_height(obj)
    (x, y, z), q = ph["final_pose"]
    tilt = 0.0 if world.obj(obj).shape == 2 else tilt_deg(q)   # a sphere has no upright
    plan = referee["placement"]
    checks = {
        "inside_footprint": abs(x - ox) <= ix and abs(y - oy) <= iy,
        "rests_on_floor": abs(z - rest_z) <= SUCCESS_Z_TOL_M,
        "tilt_ok": tilt < SUCCESS_TILT_MAX_DEG,
        "others_still": max(ph["others_moved_final_m"].values(), default=0.0)
        <= OTHERS_MOVED_MAX_M,
    }
    return {"checks": {k: bool(v) for k, v in checks.items()}, "success": all(checks.values()),
            "pos_err_m": float(np.linalg.norm(np.array([x, y, z]) - np.array(plan[:3]))),
            "xy_err_m": float(math.hypot(x - plan[0], y - plan[1])), "z_err_m": z - rest_z,
            "tilt_deg": tilt, "final_xyz": [x, y, z], "rest_z": rest_z}


# docs/walkthrough.md 1.3. The gids must equal DRY_GID_* in dry_shim.c, which is the stand-in for
# /etc/group that lets the rules file's `unless group=supervisor` find its group.
GID = {"mover": 1000, "supervisor": 2000, "operator": 3000}
USERS = {"alex": (1001, ["mover"]), "sam": (1002, ["mover", "supervisor"]),
         "ops": (1003, ["operator"])}


def referee_verdict(world, obj, dst, user="alex", age_s=0.05):
    """The referee's answer. age_s is how long ago the camera last confirmed the object (it
    is 0.05 s in a healthy scene; scene 8 of the walkthrough is the vision process dead for a while)."""
    lib = native()
    uid, groups = USERS[user]
    gids = (c_uint32 * len(groups))(*[GID[g] for g in groups])
    placement, speed = (c_double * 7)(), c_double()
    check, why = ctypes.create_string_buffer(32), ctypes.create_string_buffer(300)
    now = world.sc.objects[0].t_seen_ns + int(age_s * 1e9)
    err = lib.dry_judge(byref(world.sc), world.object_id[obj], world.place_id[dst], now,
                        uid, GID[groups[0]], gids, len(groups), placement, byref(speed), check,
                        32, why, 300)
    return {"err": err, "check": check.value.decode(), "why": why.value.decode().strip(),
            "placement": list(placement), "speed_frac": speed.value, "user": user}


def apply_noise(plant, seed, pos_m=NOISE_POS_M, yaw_deg=NOISE_YAW_DEG):
    """Every free object is moved by up to pos_m in x and in y and turned by up to yaw_deg about
    the vertical (uniform, from the seed), then let settle for 0.3 s as at start-up. The scene
    block is filled afterwards, so the planner sees the moved layout. Returns the offsets."""
    import mujoco
    rng = np.random.default_rng(seed)
    d = plant.data
    shifts = {}
    for name in sorted(plant.objects):
        adr = plant.objects[name]
        dx, dy = rng.uniform(-pos_m, pos_m, 2)
        dyaw = math.radians(rng.uniform(-yaw_deg, yaw_deg))
        turn = np.array([math.cos(dyaw / 2), 0.0, 0.0, math.sin(dyaw / 2)])
        q = np.zeros(4)
        mujoco.mju_mulQuat(q, turn, d.qpos[adr + 3:adr + 7].copy())
        d.qpos[adr + 3:adr + 7] = q
        d.qpos[adr] += dx
        d.qpos[adr + 1] += dy
        shifts[name] = (float(dx), float(dy), math.degrees(dyaw))
    mujoco.mj_forward(plant.model, d)
    plant.step(round(0.3 / plant.dt))
    d.time = 0.0
    plant.tick = 0
    return shifts


def execute(p, world, obj, dst, ref, grip_extra_m=0.0):
    """Plan an approved move from the world's scene block and stream it to the plant p, which
    carries on from wherever it is. Returns the result dict (stage, plan, physics, success)."""
    res = {"object": obj, "dest": dst, "success": False, "stage": "referee", "fail": None,
           "grip_extra_m": grip_extra_m, "referee": ref}
    plan = Plan(world, p, obj, dst, ref["placement"], ref["speed_frac"], req_id=1)
    samples, res["plan"] = plan.run()
    res["stage"] = "plan"
    if samples is None:
        res["fail"] = res["plan"]["name"]
        res["plan"]["diag"] = plan.diagnose()
        return res
    res["sample_hash"] = hashlib.sha256(samples.tobytes()).hexdigest()[:16]
    res["duration_s"] = (len(samples) - 1) * cfg.get("WFS_CTRL_PERIOD_US") * 1e-6
    res["stage"] = "physics"
    ph = stream(p, world, obj, samples, res["plan"], grip_extra_m)
    res["physics"] = {**ph, **judge_physics(world, obj, dst, ph, ref)}
    res["success"] = res["physics"]["success"]
    if not res["success"]:
        res["fail"] = ", ".join(k for k, v in res["physics"]["checks"].items() if not v)
    return res


def fresh_plant(model_opts=None, noise_seed=None):
    p = plant_mod.Plant(SCENE_XML)
    for name, value in (model_opts or {}).items():
        setattr(p.model.opt, name, value)
    if noise_seed is not None:
        apply_noise(p, noise_seed)
    return p


def save(res, out_dir, name):
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    (out / name).write_text(json.dumps(res, indent=1, default=float))


def run_move(obj, dst, grip_extra_m=0.0, out_dir=None, tag="", model_opts=None,
             noise_seed=None, user="alex", age_s=0.05):
    """The whole rehearsal of one move from a fresh plant. Returns the result dict.
    grip_extra_m and model_opts (MuJoCo option name -> value, e.g. {"cone": 1}) are experiments
    for the plant's owner; a faithful run leaves both empty. noise_seed moves every object a
    little first (apply_noise)."""
    t_wall = time.perf_counter()
    p = fresh_plant(model_opts, noise_seed)
    world = World(p)
    ref = referee_verdict(world, obj, dst, user, age_s)
    if ref["err"] != 0:
        res = {"object": obj, "dest": dst, "success": False, "stage": "referee",
               "fail": f"{ref['check']}: {ref['why']}", "referee": ref}
    else:
        res = execute(p, world, obj, dst, ref, grip_extra_m)
    res.update(grip_extra_m=grip_extra_m, model_opts=dict(model_opts or {}),
               noise_seed=noise_seed, user=user)
    res["wall_s"] = round(time.perf_counter() - t_wall, 2)
    if out_dir is not None:
        save(res, out_dir, f"{obj}__to__{dst.replace('/', '_')}{tag}.json")
    return res
