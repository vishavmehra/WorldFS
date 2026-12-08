"""Totes, the two-level shelf and the bench. Runs inside Blender.

These are visual only: the plant's collision stays the box walls and slabs from scene.py, so the
inside faces, floors and top surfaces here sit exactly where those boxes do. Dimensions come from
the scene YAML through the spec file. Mesh frames: a tote's origin is the centre of its base; a
shelf level's and the bench's is the centre of their top surface, with the body below it.
"""
import math

import geo as g

WALL = 0.01   # tote wall and floor thickness, the same FLOOR_T the plant uses


def _rounded_rect(dx, dy, r, seg=5):
    pts = []
    for cx, cy, a0 in ((dx / 2 - r, dy / 2 - r, 0), (-dx / 2 + r, dy / 2 - r, 90),
                       (-dx / 2 + r, -dy / 2 + r, 180), (dx / 2 - r, -dy / 2 + r, 270)):
        for i in range(seg + 1):
            a = math.radians(a0 + 90 * i / seg)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def tote(dx, dy, h):
    outer = g.prism(_rounded_rect(dx, dy, 0.012), 0.0, h, "tote")
    g.bevel_all(outer, 0.0015, 1)
    lip = g.prism(_rounded_rect(dx + 0.004, dy + 0.004, 0.013), h - 0.009, h, "lip")
    g.union(outer, [lip])
    cavity = g.prism(_rounded_rect(dx - 2 * WALL, dy - 2 * WALL, 0.002, 2), WALL, h + 0.01,
                     "cavity")
    cuts = [cavity]
    if h >= 0.06:   # a label recess on the face toward the arm; it holds a card, nothing printed
        cuts.append(g.box((0.006, 0.07, 0.024), "slot", center=(-dx / 2 - 0.0005, 0, h * 0.55)))
    g.cut(outer, cuts)
    if h >= 0.06:   # two plain vertical ribs per end face, clear of the label recess
        ribs = [g.box((0.004, 0.012, h - 0.032), "rib", center=(sx * (dx / 2 + 0.0005), y,
                                                                 0.016 + (h - 0.032) / 2))
                for sx in (-1, 1) for y in (-0.38 * dy / 1.0 * 0.5, 0.38 * dy / 1.0 * 0.5)]
        g.union(outer, ribs)
    return {"": (g.shade(outer), False)}


def _frame_boxes(dx, dy, h, plate):
    """Steel angle frame under a shelf level: corner posts, a rail under the plate on each
    side, and a lower rail."""
    s, post = 0.004, 0.012
    out, drop = [], h - plate
    for sx in (-1, 1):
        for sy in (-1, 1):
            out.append(g.box((post, post, drop), "post", center=(
                sx * (dx / 2 - s - post / 2), sy * (dy / 2 - s - post / 2),
                -plate - drop / 2), bevel=0.0008, segments=1))
    for sx in (-1, 1):
        out.append(g.box((0.006, dy - 2 * (s + post), 0.014), "rail", center=(
            sx * (dx / 2 - s - 0.003), 0, -plate - 0.007), bevel=0.0008, segments=1))
    for sy in (-1, 1):
        out.append(g.box((dx - 2 * (s + post), 0.006, 0.014), "rail", center=(
            0, sy * (dy / 2 - s - 0.003), -plate - 0.007), bevel=0.0008, segments=1))
    if drop > 0.03:
        for sy in (-1, 1):
            out.append(g.box((dx - 2 * (s + post), 0.004, 0.010), "low", center=(
                0, sy * (dy / 2 - s - 0.002), -h + 0.016), bevel=0.0006, segments=1))
    return out


def shelf_level(dx, dy, h):
    plate = 0.012
    top = g.box((dx, dy, plate), "shelf_top", center=(0, 0, -plate / 2), bevel=0.0015,
                segments=2)
    g.box_uv(g.shade(top), 1 / 0.30)
    parts = _frame_boxes(dx, dy, h, plate)
    frame = g.join(parts, "shelf_frame")
    return {"_top": (top, True), "_frame": (g.shade(frame), False)}


def bench(dx, dy, h=None):
    t, floor = 0.04, -0.999
    top = g.box((dx, dy, t), "bench_top", center=(0, 0, -t / 2), bevel=0.003, segments=2)
    g.box_uv(g.shade(top), 1 / 0.30)
    parts = []
    lx, ly, lw = dx / 2 - 0.05, dy / 2 - 0.05, 0.05
    for sx in (-1, 1):
        for sy in (-1, 1):
            parts.append(g.box((lw, lw, -t - floor - 0.012), "leg",
                               center=(sx * lx, sy * ly, (floor + 0.012 - t) / 2),
                               bevel=0.002, segments=1))
            parts.append(g.box((0.075, 0.075, 0.012), "foot", center=(sx * lx, sy * ly,
                                                                     floor + 0.006),
                               bevel=0.002, segments=1))
    for sx in (-1, 1):
        parts.append(g.box((0.04, dy - 2 * (lw + 0.02), 0.08), "apron", center=(
            sx * (lx - 0.0225), 0, -t - 0.04), bevel=0.0015, segments=1))
        parts.append(g.box((0.04, dy - 2 * (lw + 0.02), 0.04), "brace", center=(
            sx * (lx - 0.0225), 0, -0.62), bevel=0.0015, segments=1))
    for sy in (-1, 1):
        parts.append(g.box((dx - 2 * (lw + 0.02), 0.04, 0.08), "apron", center=(
            0, sy * (ly - 0.0225), -t - 0.04), bevel=0.0015, segments=1))
        parts.append(g.box((dx - 2 * (lw + 0.02), 0.04, 0.04), "brace", center=(
            0, sy * (ly - 0.0225), -0.62), bevel=0.0015, segments=1))
    frame = g.join(parts, "bench_frame")
    return {"_top": (top, True), "_frame": (g.shade(frame), False)}


FAMILIES = {"tote": tote, "shelf": shelf_level, "bench": bench}
