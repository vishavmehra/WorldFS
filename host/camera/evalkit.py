"""Evaluation maths for the camera detector. Pure: no network, no mujoco, no files.

Four parts, all used by eval_frames.py and eval_detect.py and checked by tests/py/test_camera_eval.py:

  1. The desk-plane footprint, a Python mirror of plane_pixel_ray, plane_intersect_z and
     plane_box_footprint in qnx/eyes/plane_ray.c (lane L14). The mirror exists only so the eval
     can place a detected box on the desk without the QNX build; it is checked against L14's C
     test vectors. Same order of tests, same error codes, same clipped bits.
  2. Truth boxes: the pinhole projection of a shape's 3D points through K and the frame's pose.
  3. Pixel conventions. Pixel centres are at integer coordinates (as in host/plant/camera.py), so
     a truth box is in "centre" coordinates. The coprocessor's DETECT boxes are integer pixel
     edges, x1 exclusive (L17 detect.py), so an edge e becomes e - 0.5.
  4. Scoring: greedy one-to-one matching at an IoU threshold, then recall, precision, label
     accuracy against the class table, box-centre error and desk-plane position error.
"""
import math
import statistics

import numpy as np

# ---- constants mirrored from L14 (not in config.h yet; pinned by the vector tests) ---------------

CAM_W, CAM_H = 640, 480                  # WFS_CAM_W, WFS_CAM_H
MIN_RAY_ANGLE_RAD = 0.05                 # WFS_PLANE_MIN_RAY_ANGLE_RAD in plane_ray.h
PLANE_OK, PLANE_E_ARG, PLANE_E_PARALLEL, PLANE_E_BEHIND, PLANE_E_BELOW = 0, -1, -2, -3, -4
CLIP_LEFT, CLIP_TOP, CLIP_RIGHT, CLIP_BOTTOM = 1, 2, 4, 8
IOU_MATCH = 0.5


# ---- 1. the desk-plane footprint ----------------------------------------------------------------

def _finite(*vals):
    return all(math.isfinite(v) for v in vals)


def _rotate(q, v):
    """v rotated by the unit quaternion q = (w, x, y, z)."""
    w, x, y, z = q
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
                  [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
                  [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]])
    return r @ np.asarray(v, float)


def pixel_ray(intr, pose, u, v):
    """(rc, origin, unit direction) of the bench-frame ray through pixel (u, v).
    intr = (fx, fy, cx, cy); pose = (p[3], q[4] as w, x, y, z), camera to bench."""
    fx, fy, cx, cy = intr
    p, q = pose
    if not (fx > 0 and fy > 0 and _finite(fx, fy, cx, cy, u, v, *p, *q)):
        return PLANE_E_ARG, None, None
    n = math.sqrt(sum(c * c for c in q))
    if n < 1e-12:
        return PLANE_E_ARG, None, None
    dc = [(u - cx) / fx, (v - cy) / fy, 1.0]
    m = max(abs(dc[0]), abs(dc[1]), 1.0)          # as in C: scale first so nothing overflows
    dc = [c / m for c in dc]
    norm = math.sqrt(sum(c * c for c in dc))
    d = _rotate([c / n for c in q], [c / norm for c in dc])
    if not _finite(*d):
        return PLANE_E_ARG, None, None
    return PLANE_OK, np.array(p, float), d


def intersect_z(o, d, z0):
    """(rc, hit, range_m): the ray meets z = z0. Tests in C's order: arguments, parallel, behind."""
    if o is None or not _finite(z0, *o, *d):
        return PLANE_E_ARG, None, None
    n = math.sqrt(sum(c * c for c in d))
    if n == 0:
        return PLANE_E_ARG, None, None
    d = np.asarray(d, float) / n
    if abs(d[2]) < math.sin(MIN_RAY_ANGLE_RAD):
        return PLANE_E_PARALLEL, None, None
    t = (z0 - o[2]) / d[2]
    if not t > 0.0:
        return PLANE_E_BEHIND, None, None
    hit = np.asarray(o, float) + t * d
    hit[2] = z0
    if not (_finite(*hit) and math.isfinite(t)):
        return PLANE_E_ARG, None, None
    return PLANE_OK, hit, t


def box_footprint(intr, pose, box, z0, image=(CAM_W, CAM_H)):
    """(rc, footprint) for box = (x0, y0, x1, y1) in centre-sample pixels. footprint is a dict
    pos[3], width_m, range_m, height_unknown, clipped, or None when rc != PLANE_OK."""
    x0, y0, x1, y1 = box
    if not (_finite(z0, x0, y0, x1, y1) and x1 >= x0 and y1 >= y0):
        return PLANE_E_ARG, None
    ub = 0.5 * (x0 + x1)
    rc, o, d = pixel_ray(intr, pose, ub, y1)          # also validates K and pose
    if rc != PLANE_OK:
        return rc, None
    if not o[2] > z0:
        return PLANE_E_BELOW, None
    rc, pos, rng = intersect_z(o, d, z0)
    hits = []
    for u in (x0, x1):
        if rc != PLANE_OK:
            break
        rc, o2, d2 = pixel_ray(intr, pose, u, y1)
        if rc == PLANE_OK:
            rc, h, _ = intersect_z(o2, d2, z0)
            hits.append(h)
    if rc != PLANE_OK:
        return rc, None
    w, h = image
    clipped = ((CLIP_LEFT if x0 <= 0 else 0) | (CLIP_TOP if y0 <= 0 else 0)
               | (CLIP_RIGHT if x1 >= w - 1 else 0) | (CLIP_BOTTOM if y1 >= h - 1 else 0))
    return PLANE_OK, {"pos": pos, "width_m": float(np.linalg.norm(hits[0] - hits[1])),
                      "range_m": rng, "height_unknown": 1, "clipped": clipped}


# ---- 2. truth boxes -----------------------------------------------------------------------------

def quat_matrix(q):
    """3x3 rotation matrix of the unit quaternion q = (w, x, y, z)."""
    w, x, y, z = (float(c) for c in q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
                     [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
                     [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]])


def project_points(intr, pose, pts):
    """(N, 3) bench-frame points -> (N, 3) of u, v and depth z (OpenCV camera: x right, y down, z
    forward), the pinhole of host/plant/camera.py. Depth is not clipped: callers test z > 0."""
    fx, fy, cx, cy = intr
    p, q = pose
    pc = (np.asarray(pts, float) - np.asarray(p, float)) @ quat_matrix(q)      # R^T (P - o)
    with np.errstate(divide="ignore", invalid="ignore"):
        return np.column_stack([fx * pc[:, 0] / pc[:, 2] + cx, fy * pc[:, 1] / pc[:, 2] + cy,
                                pc[:, 2]])


def shape_points(kind, half, centre, rot, n=48):
    """Surface points of a convex shape whose silhouette they bound: a box (half sizes x, y, z),
    a cylinder (radius, half height; axis along local z) or a sphere (radius). rot is the 3x3
    rotation of the shape's frame. For a cylinder and a sphere the box of the projected points
    is within a pixel of the true silhouette at n = 48."""
    if kind == "box":
        c = np.array([[sx, sy, sz] for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)], float)
        local = c * np.asarray(half, float)
    elif kind == "cylinder":
        t = np.linspace(0, 2 * math.pi, n, endpoint=False)
        ring = np.column_stack([half[0] * np.cos(t), half[0] * np.sin(t)])
        local = np.vstack([np.column_stack([ring, np.full(n, h)]) for h in (-half[1], half[1])])
    elif kind == "sphere":
        g = np.linspace(0, math.pi, n // 2 + 1)[:, None]
        t = np.linspace(0, 2 * math.pi, n, endpoint=False)[None, :]
        local = half[0] * np.stack([(np.sin(g) * np.cos(t)).ravel(), (np.sin(g) * np.sin(t)).ravel(),
                                    np.broadcast_to(np.cos(g), (len(g), n)).ravel()], axis=1)
    else:
        raise ValueError(f"shape {kind!r}")
    return local @ np.asarray(rot, float).T + np.asarray(centre, float)


def box_of_points(intr, pose, pts, image=(CAM_W, CAM_H), min_depth=0.02):
    """The pixel box (x0, y0, x1, y1), centre coordinates, that the 3D points project to, clipped
    to the image, and the unclipped box: (clipped, full). None when any point is nearer than
    min_depth (the shape crosses the camera plane) or the box is wholly outside the image."""
    uvz = project_points(intr, pose, pts)
    if not (np.all(np.isfinite(uvz)) and np.all(uvz[:, 2] > min_depth)):
        return None
    full = (float(uvz[:, 0].min()), float(uvz[:, 1].min()), float(uvz[:, 0].max()),
            float(uvz[:, 1].max()))
    w, h = image
    clip = (max(full[0], -0.5), max(full[1], -0.5), min(full[2], w - 0.5), min(full[3], h - 0.5))
    if clip[2] <= clip[0] or clip[3] <= clip[1]:
        return None
    return clip, full


def edge_box_to_px(box):
    """A DETECT box (integer pixel edges, x1 and y1 exclusive) in centre coordinates."""
    return tuple(float(v) - 0.5 for v in box)


def px_box_to_edge(box):
    """The inverse of edge_box_to_px, rounded to whole pixels."""
    return [int(round(v + 0.5)) for v in box]


# ---- 4. scoring ---------------------------------------------------------------------------------

def box_iou(a, b):
    ix = max(0.0, min(a[2], b[2]) - max(a[0], b[0]))
    iy = max(0.0, min(a[3], b[3]) - max(a[1], b[1]))
    inter = ix * iy
    union = (a[2] - a[0]) * (a[3] - a[1]) + (b[2] - b[0]) * (b[3] - b[1]) - inter
    return inter / union if union > 0 else 0.0


def centre(b):
    return 0.5 * (b[0] + b[2]), 0.5 * (b[1] + b[3])


def match_boxes(truth, dets, thr=IOU_MATCH):
    """Greedy one-to-one matching, best IoU first. Returns [(truth index, det index, iou)]."""
    pairs = sorted(((box_iou(t, d), ti, di) for ti, t in enumerate(truth)
                    for di, d in enumerate(dets)), reverse=True)
    used_t, used_d, out = set(), set(), []
    for iou, ti, di in pairs:
        if iou < thr:
            break
        if ti not in used_t and di not in used_d:
            used_t.add(ti)
            used_d.add(di)
            out.append((ti, di, iou))
    return out


def score_frame(truth, dets, image=(CAM_W, CAM_H), thr=IOU_MATCH):
    """Score one frame. truth is a frame record of truth.json: K, pose, desk_z, objects (name,
    class, box, ignore, on_desk, center) and furniture (box). dets are the coprocessor's DETECT
    entries {"label": a class of the table or "unknown", "conf", "box": [x0, y0, x1, y1]}."""
    objs = truth["objects"]
    scored = [o for o in objs if not o.get("ignore")]
    ignored = [o for o in objs if o.get("ignore") and o.get("box")]
    det_px = [edge_box_to_px(d["box"]) for d in dets]
    pairs = match_boxes([o["box"] for o in scored], det_px, thr)
    used = {di for _, di, _ in pairs}
    rec = {"file": truth["file"], "n_truth": len(scored), "n_ignored": len(objs) - len(scored),
           "n_det": len(dets), "tp": len(pairs), "matches": [], "plane": [], "plane_failures": 0,
           "on_furniture": 0, "on_ignored": 0,
           "missed": [o["class"] for i, o in enumerate(scored)
                      if i not in {ti for ti, _, _ in pairs}]}
    for ti, di, iou in pairs:
        o, d = scored[ti], dets[di]
        (cu, cv), (tu, tv) = centre(det_px[di]), centre(o["box"])
        rec["matches"].append({"name": o["name"], "class": o["class"], "label": d["label"],
                               "label_ok": d["label"] == o["class"], "iou": iou,
                               "centre_err_px": math.hypot(cu - tu, cv - tv)})
        if o.get("on_desk"):
            rec["plane"].append(_plane_error(truth, o, det_px[di], image))
    for di in range(len(dets)):
        if di in used:
            continue
        if any(box_iou(o["box"], det_px[di]) >= thr for o in ignored):
            rec["on_ignored"] += 1
        elif any(box_iou(f["box"], det_px[di]) >= thr for f in truth.get("furniture", [])):
            rec["on_furniture"] += 1
    rec["fp"] = len(dets) - len(pairs) - rec["on_ignored"] - rec["on_furniture"]
    rec["fn"] = len(scored) - len(pairs)
    rec["plane_failures"] = sum(1 for p in rec["plane"] if p["err_m"] is None)
    return rec


def _plane_error(truth, obj, det_box, image):
    """Desk-plane position error of one matched on-desk object, in metres: where the detector's
    box puts it (err_m), where the truth box would put it (floor_m, the footprint method's own
    error: the bottom-centre of a box is not the middle of the object), and how far the detector
    moved it from there (det_m)."""
    intr, pose, z0 = truth["K"], (truth["pose"]["p"], truth["pose"]["q"]), truth["desk_z"]
    tx, ty = obj["center"][0], obj["center"][1]
    rc_d, f_d = box_footprint(intr, pose, det_box, z0, image)
    rc_t, f_t = box_footprint(intr, pose, obj["box"], z0, image)
    out = {"name": obj["name"], "class": obj["class"], "err_m": None, "floor_m": None,
           "det_m": None, "rc": rc_d}
    if rc_t == PLANE_OK:
        out["floor_m"] = math.hypot(f_t["pos"][0] - tx, f_t["pos"][1] - ty)
    if rc_d == PLANE_OK:
        out["err_m"] = math.hypot(f_d["pos"][0] - tx, f_d["pos"][1] - ty)
        if rc_t == PLANE_OK:
            out["det_m"] = float(np.linalg.norm((f_d["pos"] - f_t["pos"])[:2]))
    return out


def _stats(vals, scale=1.0):
    v = sorted(x * scale for x in vals)
    if not v:
        return None
    return {"n": len(v), "mean": statistics.fmean(v), "median": statistics.median(v),
            "p90": v[min(len(v) - 1, int(0.9 * len(v)))], "max": v[-1]}


def class_table(frames):
    """Per class of the truth: scored objects, hits (matched at the IoU threshold), misses, hits
    whose label is not the class (wrong_label), the labels the hits got, and the position error
    of the hits: box centre in pixels, desk plane in millimetres (on-desk objects only)."""
    out = {}

    def row(cls):
        return out.setdefault(cls, {"truth": 0, "hits": 0, "misses": 0, "wrong_label": 0,
                                    "labels": {}, "px": [], "mm": []})

    for f in frames:
        for cls in f["missed"]:
            r = row(cls)
            r["truth"] += 1
            r["misses"] += 1
        for m in f["matches"]:
            r = row(m["class"])
            r["truth"] += 1
            r["hits"] += 1
            r["wrong_label"] += not m["label_ok"]
            r["labels"][m["label"]] = r["labels"].get(m["label"], 0) + 1
            r["px"].append(m["centre_err_px"])
        for p in f["plane"]:
            if p["err_m"] is not None:
                row(p["class"])["mm"].append(p["err_m"])
    for r in out.values():
        r["centre_error_px"] = _stats(r.pop("px"))
        r["plane_error_mm"] = _stats(r.pop("mm"), 1000)
    return dict(sorted(out.items()))


def aggregate(frames, latencies_s=()):
    """Totals over per-frame records (score_frame outputs) and wall latencies in seconds."""
    tp = sum(f["tp"] for f in frames)
    n_truth = sum(f["n_truth"] for f in frames)
    fp = sum(f["fp"] for f in frames)
    matches = [m for f in frames for m in f["matches"]]
    plane = [p for f in frames for p in f["plane"]]
    lat = list(latencies_s)
    return {
        "frames": len(frames), "truth_objects": n_truth,
        "ignored_objects": sum(f["n_ignored"] for f in frames),
        "detections": sum(f["n_det"] for f in frames), "tp": tp, "fp": fp,
        "fn": sum(f["fn"] for f in frames),
        "dets_on_furniture": sum(f["on_furniture"] for f in frames),
        "dets_on_ignored": sum(f["on_ignored"] for f in frames),
        "recall": tp / n_truth if n_truth else None,
        "precision": tp / (tp + fp) if tp + fp else None,
        "label_accuracy": (sum(m["label_ok"] for m in matches) / len(matches)) if matches
        else None,
        "labels_unknown": sum(m["label"] == "unknown" for m in matches),
        "matched": len(matches), "mean_iou": statistics.fmean(m["iou"] for m in matches)
        if matches else None,
        "centre_error_px": _stats([m["centre_err_px"] for m in matches]),
        "plane_error_mm": _stats([p["err_m"] for p in plane if p["err_m"] is not None], 1000),
        "plane_floor_mm": _stats([p["floor_m"] for p in plane if p["floor_m"] is not None], 1000),
        "plane_detector_mm": _stats([p["det_m"] for p in plane if p["det_m"] is not None], 1000),
        "plane_objects": len(plane), "plane_failures": sum(f["plane_failures"] for f in frames),
        "latency_s": {"n": len(lat), "median": statistics.median(lat), "max": max(lat)}
        if lat else None,
    }
