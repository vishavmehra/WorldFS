"""Calibrate the real camera against a plane (the desk): pixels + desk points -> desk_cal.json.

You give one JPEG from the camera and four or more points on the desk plane: where each shows
in the image (pixels) and where it really is (metres, bench frame, at height desk_z). An A4 sheet
on the desk is enough: --a4 gives its four corners. The tool then

  1. fits the homography desk -> pixel (DLT with Hartley normalisation),
  2. picks the intrinsics: a horizontal field of view guess (--hfov-deg, default 70; principal
     point at the image centre, square pixels), or a focal length from two or more views of the
     sheet (--extra-views, Zhang's constraints with the principal point fixed at the centre),
  3. splits the homography into the camera pose (orthonormalised rotation), then polishes the
     pose by Levenberg-Marquardt on the pixel reprojection error with K fixed,
  4. reports the reprojection RMS in pixels, and REFUSES to write the file when it is above 3 px.

Conventions match host/plant/camera.py: pixel centres at integer coordinates, OpenCV camera axes
(x right, y down, z forward), pose = camera to bench with quaternion (w, x, y, z), SI units.
With exactly four points the homography fits them exactly, so the RMS only checks the field of
view guess, not how well you clicked: use six or more points to check the clicking too.
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sources  # noqa: E402

DEFAULT_OUT = HERE.parent.parent / "data" / "camera" / "desk_cal.json"
MAX_RMS_PX = 3.0
A4_LONG_M, A4_SHORT_M = 0.297, 0.210
CAL_VERSION = 1


class CalibrationError(ValueError):
    """The inputs cannot give a trustworthy calibration; the message says why."""


def _hom(xy):
    return np.hstack([xy, np.ones((len(xy), 1))])


def _normalizer(pts):
    c = pts.mean(axis=0)
    d = np.sqrt(((pts - c) ** 2).sum(axis=1)).mean()
    if d < 1e-12:
        raise CalibrationError("all points are the same point")
    s = math.sqrt(2) / d
    return np.array([[s, 0, -s * c[0]], [0, s, -s * c[1]], [0, 0, 1.0]])


def dlt_homography(src, dst):
    """H (3x3, scaled so ||H|| = 1 and H[2,2] > 0) with dst ~ H src, from n >= 4 point pairs."""
    src, dst = np.asarray(src, float), np.asarray(dst, float)
    if len(src) < 4 or src.shape != dst.shape or src.shape[1] != 2:
        raise CalibrationError("need at least 4 matching point pairs")
    ts, td = _normalizer(src), _normalizer(dst)
    a, b = (ts @ _hom(src).T).T, (td @ _hom(dst).T).T
    m = np.zeros((2 * len(a), 9))
    for i, ((x, y, _), (u, v, _)) in enumerate(zip(a, b)):
        m[2 * i] = [-x, -y, -1, 0, 0, 0, u * x, u * y, u]
        m[2 * i + 1] = [0, 0, 0, -x, -y, -1, v * x, v * y, v]
    _, s, vt = np.linalg.svd(m)
    if len(s) >= 8 and s[7] < 1e-9 * s[0]:
        raise CalibrationError("the points are collinear or repeated; spread them out")
    h = np.linalg.inv(td) @ vt[-1].reshape(3, 3) @ ts
    h /= np.linalg.norm(h)
    return h if h[2, 2] > 0 else -h


def k_matrix(intr):
    fx, fy, cx, cy = intr
    return np.array([[fx, 0, cx], [0, fy, cy], [0, 0, 1.0]])


def intrinsics_from_hfov(width, height, hfov_deg):
    """Square pixels, principal point at the pixel-centre origin convention of the plant."""
    if not 5 < hfov_deg < 175:
        raise CalibrationError("--hfov-deg must be between 5 and 175")
    f = (width / 2) / math.tan(math.radians(hfov_deg) / 2)
    return (f, f, (width - 1) / 2, (height - 1) / 2)


def intrinsics_zhang(views, width, height):
    """Focal length from n >= 2 views of a plane. views = [(px, plane_xy), ...].

    Principal point fixed at the centre, zero skew, square pixels: one unknown a = 1/f^2. Each
    homography H = K [r1 r2 t] gives r1.r2 = 0 and |r1| = |r2|, both linear in a.
    """
    if len(views) < 2:
        raise CalibrationError("Zhang needs at least 2 views")
    cx, cy = (width - 1) / 2, (height - 1) / 2
    shift = np.array([[1, 0, -cx], [0, 1, -cy], [0, 0, 1.0]])
    rows, rhs = [], []
    for px, xy in views:
        h = shift @ dlt_homography(xy, px)
        h = h / np.linalg.norm(h[:, 0])
        rows.append(h[0, 0] * h[0, 1] + h[1, 0] * h[1, 1])
        rhs.append(-h[2, 0] * h[2, 1])
        rows.append(h[0, 0] ** 2 - h[0, 1] ** 2 + h[1, 0] ** 2 - h[1, 1] ** 2)
        rhs.append(-(h[2, 0] ** 2 - h[2, 1] ** 2))
    a = np.linalg.lstsq(np.array(rows)[:, None], np.array(rhs), rcond=None)[0][0]
    if not a > 1e-12:
        raise CalibrationError("Zhang failed: the views are too alike (tilt the sheet more, "
                               "in different directions) or the points are wrong")
    f = 1 / math.sqrt(a)
    return (f, f, cx, cy)


def quat_from_matrix(r):
    """(w, x, y, z) of a rotation matrix, with w >= 0."""
    t = np.trace(r)
    if t > 0:
        s = 2 * math.sqrt(t + 1)
        q = [s / 4, (r[2, 1] - r[1, 2]) / s, (r[0, 2] - r[2, 0]) / s, (r[1, 0] - r[0, 1]) / s]
    else:
        i = int(np.argmax(np.diag(r)))
        j, k = (i + 1) % 3, (i + 2) % 3
        s = 2 * math.sqrt(1 + r[i, i] - r[j, j] - r[k, k])
        v = [0.0] * 3
        v[i], v[j], v[k] = s / 4, (r[j, i] + r[i, j]) / s, (r[k, i] + r[i, k]) / s
        q = [(r[k, j] - r[j, k]) / s, *v]
    q = np.array(q) / np.linalg.norm(q)
    return tuple(float(x) for x in (q if q[0] >= 0 else -q))


def pose_from_homography(h, intr, desk_xy, desk_z):
    """Camera-to-bench (R, p) from H = lambda K [r1 r2 t'], t' = t + desk_z r3. R is a proper
    rotation: the raw [r1 r2 r1xr2] is projected onto SO(3) by SVD."""
    m = np.linalg.inv(k_matrix(intr)) @ h
    m = m * (2 / (np.linalg.norm(m[:, 0]) + np.linalg.norm(m[:, 1])))
    if (m[2] @ np.append(np.mean(desk_xy, axis=0), 1.0)) < 0:     # the sheet must be in front
        m = -m
    u, _, vt = np.linalg.svd(np.column_stack([m[:, 0], m[:, 1], np.cross(m[:, 0], m[:, 1])]))
    r_cb = u @ vt
    t = m[:, 2] - desk_z * r_cb[:, 2]
    return r_cb.T, -r_cb.T @ t


def _rodrigues(w):
    th = float(np.linalg.norm(w))
    if th < 1e-12:
        return np.eye(3)
    k = np.asarray(w) / th
    kx = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return np.eye(3) + math.sin(th) * kx + (1 - math.cos(th)) * kx @ kx


def refine_pose(intr, r0, p0, desk_xy, desk_z, px, iters=40):
    """Levenberg-Marquardt on the pixel residuals, K fixed. The decomposition of a noisy
    homography is not the best pose for the points; this is (a few mm and a fraction of a
    degree better with 0.5 px of noise). Parameters: rotation increment (3) and position (3)."""
    def resid(x):
        return (project(intr, r0 @ _rodrigues(x[:3]), p0 + x[3:], desk_xy, desk_z) - px).ravel()

    x, lam = np.zeros(6), 1e-3
    r = resid(x)
    for _ in range(iters):
        jac = np.empty((len(r), 6))
        for j in range(6):
            d = np.zeros(6)
            d[j] = 1e-6
            jac[:, j] = (resid(x + d) - resid(x - d)) / 2e-6
        a = jac.T @ jac
        step = np.linalg.solve(a + lam * np.diag(np.diag(a)) + 1e-12 * np.eye(6), -jac.T @ r)
        r_new = resid(x + step)
        if r_new @ r_new < r @ r:
            x, r, lam = x + step, r_new, max(lam / 10, 1e-9)
        else:
            lam *= 10
        if np.linalg.norm(step) < 1e-10:
            break
    return r0 @ _rodrigues(x[:3]), p0 + x[3:]


def project(intr, r_bc, p, desk_xy, desk_z):
    """Pixels of desk points (x, y) at height desk_z for a camera-to-bench pose (r_bc, p)."""
    xb = np.column_stack([desk_xy, np.full(len(desk_xy), desk_z)])
    xc = (xb - p) @ r_bc                       # == (R^T (x - p)) for every row
    uvw = xc @ k_matrix(intr).T
    return uvw[:, :2] / uvw[:, 2:3]


def rms_px(pred, px):
    return float(np.sqrt(((pred - px) ** 2).sum(axis=1).mean()))


def desk_from_pixel(cal, u, v):
    """Desk (x, y) in metres under pixel (u, v): intersect the viewing ray with the plane."""
    r, p = _rot_from_quat(cal["pose"]["q"]), np.array(cal["pose"]["p"])
    k = cal["K"]
    ray = r @ np.array([(u - k["cx"]) / k["fx"], (v - k["cy"]) / k["fy"], 1.0])
    if abs(ray[2]) < 1e-9:
        raise CalibrationError("that pixel looks along the desk plane")
    s = (cal["desk_z_m"] - p[2]) / ray[2]
    if s <= 0:
        raise CalibrationError("that pixel looks away from the desk plane")
    hit = p + s * ray
    return float(hit[0]), float(hit[1])


def _rot_from_quat(q):
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
                     [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
                     [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]])


def calibrate(px, desk_xy, width, height, hfov_deg=70.0, desk_z=0.0, extra_views=()):
    """Return the calibration dict, or raise CalibrationError (including when RMS > MAX_RMS_PX)."""
    px, desk_xy = np.asarray(px, float), np.asarray(desk_xy, float)
    if len(px) != len(desk_xy):
        raise CalibrationError(f"{len(px)} pixel points but {len(desk_xy)} desk points")
    h = dlt_homography(desk_xy, px)
    if extra_views:
        intr = intrinsics_zhang([(px, desk_xy), *extra_views], width, height)
        source = f"zhang, {1 + len(extra_views)} views"
    else:
        intr = intrinsics_from_hfov(width, height, hfov_deg)
        source = f"hfov guess {hfov_deg:g} deg, one view"
    r_bc, p = pose_from_homography(h, intr, desk_xy, desk_z)
    r_bc, p = refine_pose(intr, r_bc, p, desk_xy, desk_z, px)
    err = rms_px(project(intr, r_bc, p, desk_xy, desk_z), px)
    if not err <= MAX_RMS_PX:
        raise CalibrationError(
            f"refusing to write: reprojection RMS {err:.2f} px is above {MAX_RMS_PX:g} px. "
            "A pixel was probably misread or paired with the wrong desk point; if the points "
            "are right, the --hfov-deg guess is off.")
    return {"v": CAL_VERSION, "width": width, "height": height,
            "K": dict(zip(("fx", "fy", "cx", "cy"), map(float, intr))),
            "pose": {"p": [float(x) for x in p], "q": list(quat_from_matrix(r_bc))},
            "desk_z_m": float(desk_z), "H": h.tolist(), "rms_px": err, "n_points": len(px),
            "intrinsics": source,
            "notes": "pose is camera to bench; H maps desk (x_m, y_m, 1) to pixel (u, v, 1)"}


# ---- command line -------------------------------------------------------------------------

def _floats(text, n, what):
    try:
        v = [float(x) for x in text.split(",")]
    except ValueError:
        v = []
    if len(v) != n or not all(math.isfinite(x) for x in v):
        raise CalibrationError(f"{what}: want {n} comma-separated numbers, got {text!r}")
    return v


def _a4_corners(x0, y0):
    return [(x0, y0), (x0 + A4_LONG_M, y0), (x0 + A4_LONG_M, y0 + A4_SHORT_M),
            (x0, y0 + A4_SHORT_M)]


def _load_extra(path):
    try:
        views = json.loads(Path(path).read_text())["views"]
        return [(np.array(v["px"], float).reshape(-1, 2), np.array(v["desk"], float).reshape(-1, 2))
                for v in views]
    except (OSError, KeyError, TypeError, ValueError) as e:
        raise CalibrationError(f"--extra-views {path}: {e}") from e


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 epilog="A4: corners in this order: (x0,y0), (x0+0.297,y0), "
                                        "(x0+0.297,y0+0.210), (x0,y0+0.210); give --px in the "
                                        "same order. More points go in with --desk, after them.")
    ap.add_argument("image", help="a JPEG from the camera (size is read from it)")
    ap.add_argument("--px", action="append", default=[], metavar="U,V",
                    help="pixel of a desk point; repeat, same order as the desk points")
    ap.add_argument("--a4", metavar="X0,Y0", help="desk corner (m) of an A4 sheet, long side +x")
    ap.add_argument("--desk", action="append", default=[], metavar="X,Y",
                    help="desk point in metres, bench frame; repeat")
    ap.add_argument("--desk-z", type=float, default=0.0, help="height of the desk plane (m)")
    ap.add_argument("--hfov-deg", type=float, default=70.0)
    ap.add_argument("--extra-views", metavar="FILE",
                    help='JSON {"views": [{"px": [[u,v]..], "desk": [[x,y]..]}, ..]}: other '
                         "photos of the sheet, tilted differently; desk is in the sheet's "
                         "own frame")
    ap.add_argument("--probe", action="append", default=[], metavar="U,V",
                    help="after calibrating, print the desk point under this pixel; repeat")
    ap.add_argument("--out", default=str(DEFAULT_OUT))
    a = ap.parse_args(argv)
    try:
        jpeg = Path(a.image).read_bytes()
        width, height = sources.jpeg_size(jpeg)
        desk = (_a4_corners(*_floats(a.a4, 2, "--a4")) if a.a4 else [])
        desk += [_floats(d, 2, "--desk") for d in a.desk]
        px = [_floats(s, 2, "--px") for s in a.px]
        if len(px) < 4:
            raise CalibrationError("need at least 4 --px points")
        extra = _load_extra(a.extra_views) if a.extra_views else []
        cal = calibrate(px, desk, width, height, a.hfov_deg, a.desk_z, extra)
        probes = [(s, desk_from_pixel(cal, *_floats(s, 2, "--probe"))) for s in a.probe]
    except (OSError, ValueError) as e:      # CalibrationError and jpeg_size are ValueErrors
        print(f"calibrate: {e}", file=sys.stderr)
        return 2
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(cal, indent=2) + "\n")
    p, k = cal["pose"]["p"], cal["K"]
    axis = _rot_from_quat(cal["pose"]["q"])[:, 2]
    look = p[2] - a.desk_z
    print(f"wrote {out}")
    print(f"  {width}x{height}  intrinsics: {cal['intrinsics']}, fx={k['fx']:.1f} px")
    print(f"  camera at x={p[0]:.3f} y={p[1]:.3f} z={p[2]:.3f} m, {look:.3f} m above the desk "
          "plane (this height follows the field of view guess)")
    if axis[2] < -1e-6:
        hit = np.array(p) + axis * (a.desk_z - p[2]) / axis[2]
        print(f"  the image centre looks at desk x={hit[0]:.3f} y={hit[1]:.3f}")
    print(f"  reprojection RMS {cal['rms_px']:.2f} px over {cal['n_points']} points")
    if cal["n_points"] == 4:
        print("  note: 4 points fit exactly, so this RMS does not measure your clicking")
    for s, (x, y) in probes:
        print(f"  pixel {s} -> desk x={x:.3f} y={y:.3f} m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
