"""The planner's obstacle boxes, built from the scene block.

wfs-plan's real glue (lane L8) does not exist yet, so this is the harness's reading of the scene
block, written to be physically right rather than convenient:
  * a surface is a solid block from the bench (or a slab below it) up to its top;
  * a container is a floor and four walls (pose = rim, extent = outside, opening = inside);
  * a container that stands on the bench takes the bench's place under it: its floor reaches
    down to the bench's underside and the bench slab has a hole where the container stands, so
    the floor is one solid with the bench beneath it. Without that, an object resting on the
    1 cm floor would sit 10 mm above a second box, inside the planner's 15 mm margin, which is
    a fact about this model of the scene and not about the move;
  * every object other than the one being moved is its bounding box (a cylinder's is the box
    around it, a sphere's the cube around it), upright, turned by its yaw.
"""
import math

BENCH_T = 0.04     # scene.BENCH_T: thickness of the bench slab, m
ON_BENCH_M = 0.001  # a container this close to z = 0 stands on the bench


def yaw_of(q):
    w, x, y, z = q
    return math.atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z))


def carve(rect, holes):
    """The rectangle (x0, x1, y0, y1) minus the holes, as a list of rectangles."""
    xs = sorted({rect[0], rect[1]} | {v for h in holes for v in h[:2] if rect[0] < v < rect[1]})
    out = []
    for xa, xb in zip(xs, xs[1:]):
        spans = sorted((max(h[2], rect[2]), min(h[3], rect[3])) for h in holes
                       if h[0] <= xa + 1e-9 and h[1] >= xb - 1e-9)
        y = rect[2]
        for a, b in spans:
            if a > y + 1e-9:
                out.append((xa, xb, y, a))
            y = max(y, b)
        if rect[3] > y + 1e-9:
            out.append((xa, xb, y, rect[3]))
    return out


def _rect_box(r, z0, z1):
    return ((r[0] + r[1]) / 2, (r[2] + r[3]) / 2, (z0 + z1) / 2), \
           ((r[1] - r[0]) / 2, (r[3] - r[2]) / 2, (z1 - z0) / 2)


def _container_walls(pl, floor_bottom):
    cx, cy, cz = pl.pose.p
    ow, od, depth = pl.opening
    tx, ty = (pl.extent[0] - ow) / 2, (pl.extent[1] - od) / 2
    floor_top = cz - depth
    zc = floor_top + depth / 2
    ex, ey = pl.extent[0] / 2, pl.extent[1] / 2
    c, h = _rect_box((cx - ex, cx + ex, cy - ey, cy + ey), floor_bottom, floor_top)
    return [
        ("floor", c, h),
        ("wall_xp", (cx + ow / 2 + tx / 2, cy, zc), (tx / 2, ey, depth / 2)),
        ("wall_xm", (cx - ow / 2 - tx / 2, cy, zc), (tx / 2, ey, depth / 2)),
        ("wall_yp", (cx, cy + od / 2 + ty / 2, zc), (ow / 2, ty / 2, depth / 2)),
        ("wall_ym", (cx, cy - od / 2 - ty / 2, zc), (ow / 2, ty / 2, depth / 2)),
    ]


def _floor_bottom(pl):
    """Underside of a container's floor: rim, less the inside depth, less the floor's thickness
    (taken equal to the wall thickness along x)."""
    return pl.pose.p[2] - pl.opening[2] - (pl.extent[0] - pl.opening[0]) / 2


def place_solids(sc):
    """[(place name, kind, centre, half)] for every place of the scene block sc. kind is
    "block" (a surface or a piece of the bench), "floor" or "wall_*"."""
    places = [sc.places[i] for i in range(sc.n_places) if not sc.places[i].is_zone]
    on_bench = [p for p in places if p.is_container and abs(_floor_bottom(p)) < ON_BENCH_M]
    bench_names = {p.name for p in on_bench}
    out = []
    for pl in places:
        cx, cy, cz = pl.pose.p
        name = pl.name.decode()
        if pl.is_container:
            bottom = -BENCH_T if pl.name in bench_names else _floor_bottom(pl)
            out += [(name, k, c, h) for k, c, h in _container_walls(pl, bottom)]
            continue
        bottom = min(cz - BENCH_T, 0.0)
        rect = (cx - pl.extent[0] / 2, cx + pl.extent[0] / 2,
                cy - pl.extent[1] / 2, cy + pl.extent[1] / 2)
        pieces = [rect]
        if cz <= 0.0:                      # the bench: leave holes for what stands on it
            holes = [(p.pose.p[0] - p.extent[0] / 2, p.pose.p[0] + p.extent[0] / 2,
                      p.pose.p[1] - p.extent[1] / 2, p.pose.p[1] + p.extent[1] / 2)
                     for p in on_bench]
            pieces = carve(rect, holes)
        out += [(name, "block") + _rect_box(r, bottom, cz) for r in pieces]
    return out


def object_box(ob):
    """(centre, half, yaw) of an object's bounding box."""
    s = ob.size
    if ob.shape == 0:
        half = (s[0] / 2, s[1] / 2, s[2] / 2)
    else:
        half = (s[0], s[0], s[2] / 2 if ob.shape == 1 else s[0])
    return tuple(ob.pose.p), half, yaw_of(tuple(ob.pose.q))


def support_index(solids, place, kind, xy):
    """Index in solids of the box the object stands on: the place's floor (a container) or the
    piece of its block that lies under xy."""
    cand = [i for i, s in enumerate(solids) if s[0] == place and s[1] == kind]
    if len(cand) == 1:
        return cand[0]

    def off(i):
        c, h = solids[i][2], solids[i][3]
        return max(abs(xy[0] - c[0]) - h[0], abs(xy[1] - c[1]) - h[1], 0.0)

    return min(cand, key=off)
